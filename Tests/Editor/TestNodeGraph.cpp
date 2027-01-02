#include "Editor/GraphMenu.h"
#include "Editor/NodeGraph.h"
#include "HeadlessImGui.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace
{
FGraphPin MakePin(const char* Name)
{
	FGraphPin Pin;
	Pin.Name = Name;
	Pin.Label = Name;
	return Pin;
}

FGraphNode MakeNode(uint32 Id, const glm::vec2& Position)
{
	FGraphNode Node;
	Node.Id = Id;
	Node.Title = "Node " + std::to_string(Id);
	Node.Position = Position;
	Node.Inputs = {MakePin("A"), MakePin("B")};
	Node.Outputs = {MakePin("Out")};
	return Node;
}

/** A canvas that fills the screen, whose graph does what it asks for. */
struct FCanvasDriver
{
	FCanvasDriver()
	{
		Content.Nodes = {MakeNode(1, {0.0f, 0.0f}), MakeNode(2, {300.0f, 0.0f}), MakeNode(3, {300.0f, 200.0f})};
		Frame();
		Frame();
	}

	void Frame()
	{
		Ui.Frame(
			[this]
			{
				ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
				ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
				ImGui::Begin("Graph", nullptr, ImGuiWindowFlags_NoDecoration);
				Actions = Canvas.Draw("##Canvas", Content, [this](const FGraphLink&) { return Refusal; });
				if (Actions.Menu)
				{
					Menu.Open(*Actions.Menu);
				}
				Added = Menu.Draw(Items, Actions);
				ImGui::End();
			});
		for (FGraphNode& Node : Content.Nodes)
		{
			Node.Position += Canvas.IsSelected(Node.Id) ? Actions.Moved : glm::vec2(0.0f);
		}
		if (Actions.Connect)
		{
			Content.Links.push_back(*Actions.Connect);
		}
		if (Actions.Break)
		{
			Broken = Actions.Break;
		}
		if (Actions.Menu)
		{
			LastMenu = Actions.Menu;
		}
		if (Actions.DoubleClicked)
		{
			DoubleClicked = Actions.DoubleClicked;
		}
	}

	void MoveTo(const glm::vec2& Place)
	{
		ImGui::GetIO().AddMousePosEvent(Place.x, Place.y);
		Frame();
	}

	void Button(ImGuiMouseButton Which, bool bDown)
	{
		ImGui::GetIO().AddMouseButtonEvent(Which, bDown);
		Frame();
	}

	void Click(const glm::vec2& Place, ImGuiMouseButton Which = ImGuiMouseButton_Left)
	{
		MoveTo(Place);
		Button(Which, true);
		Button(Which, false);
	}

	void Drag(const glm::vec2& From, const glm::vec2& To, ImGuiMouseButton Which = ImGuiMouseButton_Left)
	{
		MoveTo(From);
		Button(Which, true);
		MoveTo(glm::mix(From, To, 0.5f));
		MoveTo(To);
		Button(Which, false);
	}

	/** Presses a key with a modifier, or ImGuiMod_None, and says what was asked for in the frame it went down. */
	FGraphActions Press(ImGuiKey Key, ImGuiKey Modifier = ImGuiMod_None)
	{
		ImGuiIO& Io = ImGui::GetIO();
#if defined(__APPLE__)
		Modifier = Modifier == ImGuiMod_Ctrl ? ImGuiMod_Super : Modifier;
#endif
		if (Modifier != ImGuiMod_None)
		{
			Io.AddKeyEvent(Modifier, true);
		}
		Io.AddKeyEvent(Key, true);
		Frame();
		const FGraphActions Result = Actions;
		Io.AddKeyEvent(Key, false);
		if (Modifier != ImGuiMod_None)
		{
			Io.AddKeyEvent(Modifier, false);
		}
		Frame();
		return Result;
	}

	void Hold(ImGuiKey Modifier, bool bDown)
	{
#if defined(__APPLE__)
		Modifier = Modifier == ImGuiMod_Ctrl ? ImGuiMod_Super : Modifier;
#endif
		ImGui::GetIO().AddKeyEvent(Modifier, bDown);
		Frame();
	}

	glm::vec2 Title(uint32 Node) const
	{
		const std::optional<glm::vec2> Place = Canvas.FindTitle(Node);
		REQUIRE(Place.has_value());
		return *Place;
	}

	glm::vec2 Pin(uint32 Node, const char* Name, bool bOutput) const
	{
		const std::optional<glm::vec2> Place = Canvas.FindPin({Node, Name, bOutput});
		REQUIRE(Place.has_value());
		return *Place;
	}

	const glm::vec2& GetPosition(uint32 Node) const { return Content.Nodes[Node - 1].Position; }

	using FIds = std::vector<uint32>;

	FHeadlessImGui Ui;
	FGraphContent Content;
	FNodeGraphCanvas Canvas;
	FGraphMenu Menu;
	std::vector<FGraphMenuItem> Items;
	FGraphActions Actions;
	std::string Refusal;
	std::optional<size_t> Added;
	std::optional<FGraphPinRef> Broken;
	std::optional<FGraphMenuRequest> LastMenu;
	std::optional<uint32> DoubleClicked;
};

/** An empty place of the canvas. */
constexpr glm::vec2 Nowhere(30.0f, 690.0f);
} // namespace

TEST_CASE("Graph nodes are selected by clicks, with Ctrl and with a box")
{
	FCanvasDriver Driver;
	using FIds = FCanvasDriver::FIds;
	CHECK(Driver.Canvas.GetSelection().empty());
	Driver.Click(Driver.Title(1));
	CHECK(Driver.Canvas.GetSelection() == FIds{1});
	Driver.Click(Driver.Title(2));
	CHECK(Driver.Canvas.GetSelection() == FIds{2});
	Driver.Hold(ImGuiMod_Ctrl, true);
	Driver.Click(Driver.Title(3));
	CHECK(Driver.Canvas.GetSelection() == FIds{2, 3});
	Driver.Click(Driver.Title(2));
	CHECK(Driver.Canvas.GetSelection() == FIds{3});
	Driver.Hold(ImGuiMod_Ctrl, false);

	// A click on one of several selected ones selects it alone.
	Driver.Canvas.Select({1, 2});
	Driver.Click(Driver.Title(2));
	CHECK(Driver.Canvas.GetSelection() == FIds{2});
	Driver.Click(Nowhere);
	CHECK(Driver.Canvas.GetSelection().empty());

	// Around the two on the right.
	const glm::vec2 Corner = Driver.Title(2) - glm::vec2(90.0f, 60.0f);
	Driver.Drag(Corner, Driver.Title(3) + glm::vec2(0.0f, 5.0f));
	CHECK(Driver.Canvas.GetSelection() == FIds{2, 3});
	CHECK(Driver.GetPosition(2) == glm::vec2(300.0f, 0.0f));

	Driver.DoubleClicked.reset();
	Driver.Click(Driver.Title(1));
	CHECK_FALSE(Driver.DoubleClicked.has_value());
	Driver.Click(Driver.Title(1));
	CHECK(Driver.DoubleClicked == 1u);
}

TEST_CASE("Dragging a graph node moves all that are selected, in steps of the grid")
{
	FCanvasDriver Driver;
	Driver.Canvas.Select({2, 3});
	const float Zoom = Driver.Canvas.GetZoom();
	const glm::vec2 From = Driver.Title(2);
	Driver.MoveTo(From);
	Driver.Button(ImGuiMouseButton_Left, true);
	CHECK(Driver.Canvas.IsDragging());
	Driver.MoveTo(From + glm::vec2(33.0f, 48.0f) * Zoom);
	Driver.Button(ImGuiMouseButton_Left, false);
	CHECK_FALSE(Driver.Canvas.IsDragging());
	CHECK(Driver.GetPosition(1) == glm::vec2(0.0f));
	CHECK(Driver.GetPosition(2) == glm::vec2(330.0f, 50.0f));
	CHECK(Driver.GetPosition(3) == glm::vec2(330.0f, 250.0f));
	CHECK(Driver.Canvas.GetSelection() == FCanvasDriver::FIds{2, 3});

	// One that is not selected goes alone.
	Driver.Drag(Driver.Title(1), Driver.Title(1) + glm::vec2(-20.0f, 0.0f) * Zoom);
	CHECK(Driver.GetPosition(1) == glm::vec2(-20.0f, 0.0f));
	CHECK(Driver.GetPosition(2) == glm::vec2(330.0f, 50.0f));
}

TEST_CASE("Dragging between pins of a graph connects them, whichever way")
{
	FCanvasDriver Driver;
	Driver.Drag(Driver.Pin(1, "Out", true), Driver.Pin(2, "B", false));
	REQUIRE(Driver.Content.Links.size() == 1);
	CHECK(Driver.Content.Links[0] == FGraphLink{1, "Out", 2, "B"});
	Driver.Drag(Driver.Pin(3, "A", false), Driver.Pin(1, "Out", true));
	REQUIRE(Driver.Content.Links.size() == 2);
	CHECK(Driver.Content.Links[1] == FGraphLink{1, "Out", 3, "A"});
	// The nodes stay, and two inputs are no connection.
	Driver.Drag(Driver.Pin(2, "A", false), Driver.Pin(3, "B", false));
	CHECK(Driver.Content.Links.size() == 2);
	CHECK(Driver.GetPosition(2) == glm::vec2(300.0f, 0.0f));
	CHECK_FALSE(Driver.LastMenu.has_value());

	Driver.Refusal = "It would go in a circle";
	Driver.Drag(Driver.Pin(2, "Out", true), Driver.Pin(3, "B", false));
	CHECK(Driver.Content.Links.size() == 2);

	// A line that ends nowhere asks what to connect it with.
	const glm::vec2 Empty = Driver.Pin(1, "Out", true) + glm::vec2(10.0f, 200.0f);
	Driver.Drag(Driver.Pin(1, "Out", true), Empty);
	REQUIRE(Driver.LastMenu.has_value());
	CHECK(Driver.LastMenu->Pin == FGraphPinRef{1, "Out", true});
	CHECK_FALSE(Driver.LastMenu->Node.has_value());
	CHECK(Driver.LastMenu->Position.y > 100.0f);

	CHECK_FALSE(Driver.Broken.has_value());
	// The menu takes the first click.
	Driver.Press(ImGuiKey_Escape);
	Driver.Hold(ImGuiMod_Alt, true);
	Driver.Click(Driver.Pin(2, "B", false));
	Driver.Hold(ImGuiMod_Alt, false);
	CHECK(Driver.Broken == FGraphPinRef{2, "B", false});
}

TEST_CASE("The right button moves a graph's view, and asks for a menu when it does not")
{
	FCanvasDriver Driver;
	const glm::vec2 Before = Driver.Title(1);
	Driver.Drag(Nowhere, Nowhere + glm::vec2(80.0f, -40.0f), ImGuiMouseButton_Right);
	Driver.Frame();
	CHECK_FALSE(Driver.LastMenu.has_value());
	CHECK(glm::distance(Driver.Title(1), Before + glm::vec2(80.0f, -40.0f)) < 0.01f);

	Driver.Click(Driver.Title(2), ImGuiMouseButton_Right);
	REQUIRE(Driver.LastMenu.has_value());
	CHECK(Driver.LastMenu->Node == 2u);
	CHECK(Driver.Canvas.GetSelection() == FCanvasDriver::FIds{2});
	Driver.Press(ImGuiKey_Escape);
	Driver.Click(Nowhere, ImGuiMouseButton_Right);
	CHECK_FALSE(Driver.LastMenu->Node.has_value());
	CHECK_FALSE(Driver.LastMenu->Pin.has_value());
	Driver.Press(ImGuiKey_Escape);

	// The wheel keeps what is below the mouse in its place.
	const glm::vec2 Title = Driver.Title(3);
	Driver.MoveTo(Title);
	const float Zoom = Driver.Canvas.GetZoom();
	ImGui::GetIO().AddMouseWheelEvent(0.0f, -2.0f);
	Driver.Frame();
	Driver.Frame();
	CHECK(Driver.Canvas.GetZoom() < Zoom * 0.8f);
	CHECK(glm::distance(Driver.Title(3), Title) < 0.1f);
	for (int32 Index = 0; Index < 30; ++Index)
	{
		ImGui::GetIO().AddMouseWheelEvent(0.0f, -2.0f);
		Driver.Frame();
	}
	CHECK(Driver.Canvas.GetZoom() == FNodeGraphCanvas::MinZoom);
}

TEST_CASE("A graph's keys work while it has the keyboard")
{
	FCanvasDriver Driver;
	// Nothing was clicked yet.
	Driver.Click(Driver.Title(1));
	CHECK(Driver.Press(ImGuiKey_Delete).bDelete);
	CHECK(Driver.Press(ImGuiKey_Backspace).bDelete);
	CHECK(Driver.Press(ImGuiKey_D, ImGuiMod_Ctrl).bDuplicate);
	CHECK(Driver.Press(ImGuiKey_C, ImGuiMod_Ctrl).bCopy);
	CHECK(Driver.Press(ImGuiKey_X, ImGuiMod_Ctrl).bCut);
	CHECK(Driver.Press(ImGuiKey_V, ImGuiMod_Ctrl).bPaste);
	CHECK_FALSE(Driver.Press(ImGuiKey_D).bDuplicate);
	Driver.Press(ImGuiKey_A, ImGuiMod_Ctrl);
	CHECK(Driver.Canvas.GetSelection() == FCanvasDriver::FIds{1, 2, 3});

	// F brings back what is selected, and Home all.
	Driver.Drag(Nowhere, Nowhere + glm::vec2(900.0f, 0.0f), ImGuiMouseButton_Right);
	Driver.Canvas.Select({3});
	Driver.Press(ImGuiKey_F);
	const glm::vec2 Middle(640.0f, 360.0f);
	CHECK(glm::distance(Driver.Title(3), Middle) < 80.0f);
	Driver.Press(ImGuiKey_Home);
	CHECK(Driver.Title(1).x > 0.0f);
	CHECK(Driver.Title(1).x < Middle.x);
	CHECK(Driver.Title(2).x > Middle.x);

	// A node that is gone is not selected any more.
	Driver.Content.Nodes.pop_back();
	Driver.Frame();
	CHECK(Driver.Canvas.GetSelection().empty());
}

TEST_CASE("A graph without places is arranged in columns, each node left of what it leads to")
{
	FGraphContent Content;
	for (const uint32 Id : {1u, 2u, 3u, 4u, 5u})
	{
		Content.Nodes.push_back(MakeNode(Id, {}));
	}
	// 1 is the end; 4 leads to it directly and through 2; 5 to nothing.
	Content.Links = {{3, "Out", 1, "A"}, {2, "Out", 1, "B"}, {4, "Out", 2, "A"}, {4, "Out", 1, "B"}};
	const std::map<uint32, glm::vec2> Places = ArrangeGraph(Content);
	REQUIRE(Places.size() == 5);
	CHECK(Places.at(2).x < Places.at(1).x);
	CHECK(Places.at(3).x == Places.at(2).x);
	CHECK(Places.at(4).x < Places.at(2).x);
	CHECK(Places.at(5).x == Places.at(1).x);
	// The one that leads to the upper pin is above, and none covers another one.
	CHECK(Places.at(3).y + 80.0f < Places.at(2).y);
	CHECK(Places.at(1).y + 80.0f < Places.at(5).y);

	// A circle, as graphs that run may have, ends somewhere.
	Content.Links.push_back({1, "Out", 4, "A"});
	CHECK(ArrangeGraph(Content).size() == 5);
	CHECK(ArrangeGraph({}).empty());
}

TEST_CASE("The menu of a graph finds nodes by their name, and Enter takes the first")
{
	FCanvasDriver Driver;
	Driver.Items = {{"Math", "Add", "", ""},
					{"Math", "Multiply", "", "times"},
					{"Textures", "Texture Sample", "", "TextureSample"}};
	Driver.Click(Nowhere, ImGuiMouseButton_Right);
	Driver.Frame();
	CHECK_FALSE(Driver.Added.has_value());
	ImGui::GetIO().AddInputCharactersUTF8("times");
	Driver.Frame();
	Driver.Frame();
	ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
	Driver.Frame();
	CHECK(Driver.Added == size_t{1});
	ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
	Driver.Frame();
	CHECK_FALSE(Driver.Added.has_value());

	// Nothing fits: Enter does nothing, and what was typed is gone the next time.
	Driver.Click(Nowhere, ImGuiMouseButton_Right);
	ImGui::GetIO().AddInputCharactersUTF8("xyz");
	Driver.Frame();
	Driver.Press(ImGuiKey_Enter);
	CHECK_FALSE(Driver.Added.has_value());
}
