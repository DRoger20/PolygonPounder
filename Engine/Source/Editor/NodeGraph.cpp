#include "Editor/NodeGraph.h"

#include "Ui/ImGuiRenderer.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace
{
// In the graph's units, which are pixels at a zoom of 1.
constexpr float RowHeight = 22.0f;
constexpr float TitleHeight = 26.0f;
constexpr float SubtitleHeight = 16.0f;
constexpr float SidePadding = 12.0f;
constexpr float PinRadius = 5.0f;
constexpr float PinGap = 8.0f;
/** Between the texts of inputs and those of outputs. */
constexpr float ColumnGap = 20.0f;
constexpr float MinNodeWidth = 100.0f;
constexpr float ImageSize = 72.0f;
constexpr float SwatchHeight = 22.0f;
constexpr float CornerRadius = 5.0f;
/** How far beside a pin it can be hit. */
constexpr float PinReach = 12.0f;
/** What fits into what is shown has this much room around it. */
constexpr float FramingMargin = 60.0f;

constexpr ImU32 BackgroundColor = IM_COL32(24, 24, 24, 255);
constexpr ImU32 GridColor = IM_COL32(36, 36, 36, 255);
constexpr ImU32 CoarseGridColor = IM_COL32(14, 14, 14, 255);
constexpr ImU32 BodyColor = IM_COL32(44, 44, 44, 240);
constexpr ImU32 OutlineColor = IM_COL32(10, 10, 10, 255);
constexpr ImU32 SelectedColor = IM_COL32(240, 160, 30, 255);
constexpr ImU32 ProblemColor = IM_COL32(225, 50, 45, 255);
constexpr ImU32 TextColor = IM_COL32(215, 215, 215, 255);
constexpr ImU32 DimTextColor = IM_COL32(150, 150, 150, 255);
constexpr ImU32 UnusedColor = IM_COL32(95, 95, 95, 255);

ImVec2 ToImVec2(const glm::vec2& Value)
{
	return ImVec2(Value.x, Value.y);
}

glm::vec2 ToVec2(const ImVec2& Value)
{
	return glm::vec2(Value.x, Value.y);
}

float GetTextWidth(const std::string& Text)
{
	return Text.empty() ? 0.0f : ImGui::CalcTextSize(Text.data(), Text.data() + Text.size()).x;
}

/** What is written at an input that nothing is connected to. */
std::string GetInputText(const FGraphPin& Pin, bool bConnected)
{
	return bConnected || Pin.Value.empty() ? Pin.Label : Pin.Label + "  " + Pin.Value;
}

bool IsConnected(const FGraphContent& Content, uint32 Node, const std::string& Pin, bool bOutput)
{
	return std::any_of(
		Content.Links.begin(),
		Content.Links.end(),
		[&](const FGraphLink& Link)
		{ return bOutput ? Link.From == Node && Link.Output == Pin : Link.To == Node && Link.Input == Pin; });
}

bool IsInBox(const glm::vec2& Place, const glm::vec2& Min, const glm::vec2& Max)
{
	return Place.x >= Min.x && Place.y >= Min.y && Place.x <= Max.x && Place.y <= Max.y;
}

float GetTitleHeight(const FGraphNode& Node)
{
	return TitleHeight + (Node.Subtitle.empty() ? 0.0f : SubtitleHeight);
}

float GetNodeHeight(const FGraphNode& Node)
{
	const size_t NumRows = std::max(Node.Inputs.size(), Node.Outputs.size());
	const float PictureHeight = Node.bHasImage ? ImageSize + 6.0f : Node.Swatch ? SwatchHeight + 6.0f : 0.0f;
	return GetTitleHeight(Node) + (NumRows == 0 ? 4.0f : 8.0f) + static_cast<float>(NumRows) * RowHeight +
		   PictureHeight;
}

/** How many links it is at most from a node to the end of what it leads to. Links in a circle count once. */
size_t GetDepth(const FGraphContent& Content, uint32 Node, std::map<uint32, size_t>& Known)
{
	const auto [Found, bNew] = Known.try_emplace(Node, 0);
	if (!bNew)
	{
		return Found->second;
	}
	size_t Depth = 0;
	for (const FGraphLink& Link : Content.Links)
	{
		if (Link.From == Node)
		{
			Depth = std::max(Depth, GetDepth(Content, Link.To, Known) + 1);
		}
	}
	return Known[Node] = Depth;
}
} // namespace

std::map<uint32, glm::vec2> ArrangeGraph(const FGraphContent& Content)
{
	constexpr float ColumnWidth = 280.0f;
	constexpr float Gap = 30.0f;
	std::map<uint32, size_t> Depths;
	size_t NumColumns = 0;
	for (const FGraphNode& Node : Content.Nodes)
	{
		NumColumns = std::max(NumColumns, GetDepth(Content, Node.Id, Depths) + 1);
	}
	std::map<uint32, glm::vec2> Places;
	// From the right, so that what a node leads to has its place already.
	for (size_t Column = 0; Column < NumColumns; ++Column)
	{
		std::vector<std::pair<float, const FGraphNode*>> Nodes;
		for (const FGraphNode& Node : Content.Nodes)
		{
			if (Depths.at(Node.Id) != Column)
			{
				continue;
			}
			float Height = 0.0f;
			bool bLeadsSomewhere = false;
			for (const FGraphLink& Link : Content.Links)
			{
				const auto Target = Places.find(Link.To);
				const auto To = std::find_if(Content.Nodes.begin(),
											 Content.Nodes.end(),
											 [&Link](const FGraphNode& Other) { return Other.Id == Link.To; });
				if (Link.From != Node.Id || Target == Places.end() || To == Content.Nodes.end())
				{
					continue;
				}
				const auto Pin = std::find_if(To->Inputs.begin(),
											  To->Inputs.end(),
											  [&Link](const FGraphPin& Input) { return Input.Name == Link.Input; });
				const float PinHeight = Target->second.y + RowHeight * static_cast<float>(Pin - To->Inputs.begin());
				Height = bLeadsSomewhere ? std::min(Height, PinHeight) : PinHeight;
				bLeadsSomewhere = true;
			}
			Nodes.emplace_back(Height, &Node);
		}
		std::stable_sort(
			Nodes.begin(), Nodes.end(), [](const auto& Left, const auto& Right) { return Left.first < Right.first; });
		float Top = 0.0f;
		const float Left = ColumnWidth * static_cast<float>(NumColumns - 1 - Column);
		for (size_t Index = 0; Index < Nodes.size(); ++Index)
		{
			const auto& [Wanted, Node] = Nodes[Index];
			Top = Index == 0 ? Wanted : std::max(Top, Wanted);
			constexpr float Grid = FNodeGraphCanvas::GridSize;
			Places[Node->Id] = glm::vec2(Left, std::ceil(Top / Grid) * Grid);
			Top = Places[Node->Id].y + GetNodeHeight(*Node) + Gap;
		}
	}
	return Places;
}

bool FNodeGraphCanvas::IsSelected(uint32 Node) const
{
	return std::find(Selection.begin(), Selection.end(), Node) != Selection.end();
}

void FNodeGraphCanvas::FrameContent(bool bSelectionOnly)
{
	Framing = bSelectionOnly ? 1 : 2;
}

glm::vec2 FNodeGraphCanvas::GetCenter() const
{
	return Scroll + Extent * 0.5f / Zoom;
}

std::optional<glm::vec2> FNodeGraphCanvas::FindPin(const FGraphPinRef& Pin) const
{
	const auto Found =
		std::find_if(DrawnPins.begin(), DrawnPins.end(), [&Pin](const FDrawnPin& Drawn) { return Drawn.Pin == Pin; });
	return Found == DrawnPins.end() ? std::nullopt : std::optional(Found->Place);
}

std::optional<glm::vec2> FNodeGraphCanvas::FindTitle(uint32 Node) const
{
	const auto Found =
		std::find_if(DrawnTitles.begin(), DrawnTitles.end(), [Node](const auto& Drawn) { return Drawn.first == Node; });
	return Found == DrawnTitles.end() ? std::nullopt : std::optional(Found->second);
}

FNodeGraphCanvas::FLayout FNodeGraphCanvas::MakeLayout(const FGraphNode& Node)
{
	FLayout Layout;
	Layout.Node = &Node;
	Layout.TitleHeight = GetTitleHeight(Node);
	float InputWidth = 0.0f;
	for (const FGraphPin& Pin : Node.Inputs)
	{
		// As if nothing was connected, or nodes would get smaller and larger with their lines.
		InputWidth = std::max(InputWidth, GetTextWidth(GetInputText(Pin, false)));
	}
	float OutputWidth = 0.0f;
	for (const FGraphPin& Pin : Node.Outputs)
	{
		OutputWidth = std::max(OutputWidth, GetTextWidth(Pin.Label));
	}
	const bool bBothSides = !Node.Inputs.empty() && !Node.Outputs.empty();
	const float PinWidth = 2.0f * SidePadding + InputWidth + OutputWidth + (bBothSides ? ColumnGap : 0.0f) +
						   (Node.Inputs.empty() ? 0.0f : PinGap) + (Node.Outputs.empty() ? 0.0f : PinGap);
	const float TitleWidth = 2.0f * SidePadding + std::max(GetTextWidth(Node.Title), GetTextWidth(Node.Subtitle));
	Layout.Size.x = std::ceil(std::max({PinWidth, TitleWidth, MinNodeWidth}));

	const float FirstRow = Layout.TitleHeight + 4.0f + RowHeight * 0.5f;
	for (size_t Index = 0; Index < Node.Inputs.size(); ++Index)
	{
		Layout.Inputs.push_back(Node.Position +
								glm::vec2(SidePadding, FirstRow + static_cast<float>(Index) * RowHeight));
	}
	for (size_t Index = 0; Index < Node.Outputs.size(); ++Index)
	{
		Layout.Outputs.push_back(
			Node.Position + glm::vec2(Layout.Size.x - SidePadding, FirstRow + static_cast<float>(Index) * RowHeight));
	}
	Layout.Size.y = GetNodeHeight(Node);
	return Layout;
}

const FNodeGraphCanvas::FLayout* FNodeGraphCanvas::FindLayout(uint32 Node) const
{
	const auto Found =
		std::find_if(Layouts.begin(), Layouts.end(), [Node](const FLayout& Layout) { return Layout.Node->Id == Node; });
	return Found == Layouts.end() ? nullptr : &*Found;
}

const FNodeGraphCanvas::FLayout* FNodeGraphCanvas::FindNodeAt(const glm::vec2& Place) const
{
	// The last one is on top.
	const auto Found =
		std::find_if(Layouts.rbegin(),
					 Layouts.rend(),
					 [&Place](const FLayout& Layout)
					 { return IsInBox(Place, Layout.Node->Position, Layout.Node->Position + Layout.Size); });
	return Found == Layouts.rend() ? nullptr : &*Found;
}

std::optional<FGraphPinRef> FNodeGraphCanvas::FindPinAt(const glm::vec2& Place) const
{
	for (auto Layout = Layouts.rbegin(); Layout != Layouts.rend(); ++Layout)
	{
		const FGraphNode& Node = *Layout->Node;
		const glm::vec2 Min = Node.Position - glm::vec2(PinReach, 0.0f);
		if (!IsInBox(Place, Min, Node.Position + Layout->Size + glm::vec2(PinReach, 0.0f)))
		{
			continue;
		}
		const auto FindIn = [&](const std::vector<FGraphPin>& Pins,
								const std::vector<glm::vec2>& Places,
								bool bOutput) -> std::optional<FGraphPinRef>
		{
			for (size_t Index = 0; Index < Pins.size(); ++Index)
			{
				// The pin and its name.
				const float Reach = PinReach + PinGap + GetTextWidth(Pins[Index].Label);
				const float Beside = (Place.x - Places[Index].x) * (bOutput ? -1.0f : 1.0f);
				if (std::abs(Place.y - Places[Index].y) <= RowHeight * 0.5f && Beside >= -2.0f * PinReach &&
					Beside <= Reach)
				{
					return FGraphPinRef{Node.Id, Pins[Index].Name, bOutput};
				}
			}
			return std::nullopt;
		};
		if (std::optional<FGraphPinRef> Pin = FindIn(Node.Inputs, Layout->Inputs, false))
		{
			return Pin;
		}
		if (std::optional<FGraphPinRef> Pin = FindIn(Node.Outputs, Layout->Outputs, true))
		{
			return Pin;
		}
		if (IsInBox(Place, Node.Position, Node.Position + Layout->Size))
		{
			// What is below it cannot be seen.
			return std::nullopt;
		}
	}
	return std::nullopt;
}

std::optional<glm::vec2> FNodeGraphCanvas::FindPin(const FLayout& Layout, const FGraphPinRef& Pin)
{
	const std::vector<FGraphPin>& Pins = Pin.bOutput ? Layout.Node->Outputs : Layout.Node->Inputs;
	const auto Found =
		std::find_if(Pins.begin(), Pins.end(), [&Pin](const FGraphPin& Other) { return Other.Name == Pin.Pin; });
	if (Found == Pins.end())
	{
		return std::nullopt;
	}
	return (Pin.bOutput ? Layout.Outputs : Layout.Inputs)[static_cast<size_t>(Found - Pins.begin())];
}

void FNodeGraphCanvas::ApplyFraming()
{
	const int32 Wanted = std::exchange(Framing, 0);
	std::optional<std::pair<glm::vec2, glm::vec2>> Box;
	for (const FLayout& Layout : Layouts)
	{
		if (Wanted == 1 && !Selection.empty() && !IsSelected(Layout.Node->Id))
		{
			continue;
		}
		const glm::vec2 Min = Layout.Node->Position;
		const glm::vec2 Max = Min + Layout.Size;
		Box = Box ? std::pair(glm::min(Box->first, Min), glm::max(Box->second, Max)) : std::pair(Min, Max);
	}
	if (Box)
	{
		const glm::vec2 Size = Box->second - Box->first + glm::vec2(2.0f * FramingMargin);
		Zoom = std::clamp(std::min(Extent.x / Size.x, Extent.y / Size.y), MinZoom, 1.0f);
		Scroll = (Box->first + Box->second) * 0.5f - Extent * 0.5f / Zoom;
	}
}

void FNodeGraphCanvas::MoveView(bool bHovered)
{
	const ImGuiIO& Io = ImGui::GetIO();
	const glm::vec2 Cursor = ToVec2(Io.MousePos);
	if (bHovered && Io.MouseWheel != 0.0f)
	{
		// What is below the mouse stays there.
		const glm::vec2 Place = ToGraph(Cursor);
		Zoom = std::clamp(Zoom * std::pow(1.15f, Io.MouseWheel), MinZoom, MaxZoom);
		Scroll = Place - (Cursor - Origin) / Zoom;
	}
	const bool bRight = ImGui::IsMouseClicked(ImGuiMouseButton_Right);
	if (Drag == EDrag::None && bHovered && (bRight || ImGui::IsMouseClicked(ImGuiMouseButton_Middle)))
	{
		Drag = EDrag::View;
		// The middle button asks for no menu.
		bViewMoved = !bRight;
	}
	else if (Drag == EDrag::View)
	{
		if (!ImGui::IsMouseDown(ImGuiMouseButton_Right) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle))
		{
			return;
		}
		bViewMoved = bViewMoved || ImGui::IsMouseDragging(ImGuiMouseButton_Right);
		if (bViewMoved)
		{
			Scroll -= ToVec2(Io.MouseDelta) / Zoom;
			ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
		}
	}
}

void FNodeGraphCanvas::HandleMouse(bool bHovered, const FCheckLink& CheckLink, FGraphActions& Actions)
{
	const ImGuiIO& Io = ImGui::GetIO();
	const bool bAdd = Io.KeyCtrl || Io.KeyShift;
	const std::optional<FGraphPinRef> PinBelow = bHovered ? FindPinAt(Mouse) : std::nullopt;
	const FLayout* const NodeBelow = bHovered ? FindNodeAt(Mouse) : nullptr;

	if (Drag == EDrag::View)
	{
		if (ImGui::IsMouseDown(ImGuiMouseButton_Right) || ImGui::IsMouseDown(ImGuiMouseButton_Middle))
		{
			return;
		}
		Drag = EDrag::None;
		if (!bViewMoved && bHovered)
		{
			FGraphMenuRequest& Menu = Actions.Menu.emplace();
			Menu.Position = Mouse;
			if (NodeBelow != nullptr)
			{
				Menu.Node = NodeBelow->Node->Id;
				if (!IsSelected(*Menu.Node))
				{
					Selection = {*Menu.Node};
				}
			}
		}
		return;
	}

	if (Drag == EDrag::None)
	{
		if (!bHovered)
		{
			return;
		}
		if (NodeBelow != nullptr && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
		{
			Actions.DoubleClicked = NodeBelow->Node->Id;
		}
		if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left))
		{
			return;
		}
		DragStart = Mouse;
		DragMoved = glm::vec2(0.0f);
		ClickedNode.reset();
		if (PinBelow)
		{
			if (Io.KeyAlt)
			{
				Actions.Break = PinBelow;
				return;
			}
			Drag = EDrag::Line;
			DragPin = *PinBelow;
		}
		else if (NodeBelow != nullptr)
		{
			const uint32 Id = NodeBelow->Node->Id;
			if (bAdd && IsSelected(Id))
			{
				std::erase(Selection, Id);
				return;
			}
			if (!IsSelected(Id))
			{
				if (!bAdd)
				{
					Selection.clear();
				}
				Selection.push_back(Id);
			}
			else
			{
				ClickedNode = Id;
			}
			Drag = EDrag::Nodes;
		}
		else
		{
			BoxSelection = bAdd ? Selection : std::vector<uint32>();
			Selection = BoxSelection;
			Drag = EDrag::Box;
		}
		return;
	}

	const bool bHeld = ImGui::IsMouseDown(ImGuiMouseButton_Left);
	if (Drag == EDrag::Nodes)
	{
		// In steps of the grid, so that what stood in line stays in line.
		const glm::vec2 Wanted = glm::round((Mouse - DragStart) / GridSize) * GridSize;
		Actions.Moved = Wanted - DragMoved;
		DragMoved = Wanted;
		if (DragMoved != glm::vec2(0.0f))
		{
			ClickedNode.reset();
		}
		if (!bHeld && ClickedNode)
		{
			Selection = {*ClickedNode};
		}
	}
	else if (Drag == EDrag::Box)
	{
		const glm::vec2 Min = glm::min(DragStart, Mouse);
		const glm::vec2 Max = glm::max(DragStart, Mouse);
		Selection = BoxSelection;
		for (const FLayout& Layout : Layouts)
		{
			const glm::vec2& Place = Layout.Node->Position;
			const bool bTouched = Place.x <= Max.x && Place.y <= Max.y && Place.x + Layout.Size.x >= Min.x &&
								  Place.y + Layout.Size.y >= Min.y;
			if (bTouched && Min != Max && !IsSelected(Layout.Node->Id))
			{
				Selection.push_back(Layout.Node->Id);
			}
		}
	}
	else if (Drag == EDrag::Line)
	{
		const bool bFits = PinBelow && PinBelow->bOutput != DragPin.bOutput;
		FGraphLink Link;
		std::string Reason;
		if (bFits)
		{
			const FGraphPinRef& From = DragPin.bOutput ? DragPin : *PinBelow;
			const FGraphPinRef& To = DragPin.bOutput ? *PinBelow : DragPin;
			Link = {From.Node, From.Pin, To.Node, To.Pin};
			Reason = CheckLink ? CheckLink(Link) : std::string();
			if (!Reason.empty())
			{
				ImGui::SetTooltip("%s", Reason.c_str());
			}
		}
		if (!bHeld)
		{
			if (bFits && Reason.empty())
			{
				Actions.Connect = Link;
			}
			else if (bHovered && !PinBelow && NodeBelow == nullptr)
			{
				Actions.Menu = FGraphMenuRequest{Mouse, std::nullopt, DragPin};
			}
		}
	}
	if (!bHeld)
	{
		Drag = EDrag::None;
	}
}

void FNodeGraphCanvas::HandleKeys(FGraphActions& Actions)
{
	if (ImGui::GetIO().WantTextInput)
	{
		return;
	}
	const auto Pressed = [](ImGuiKeyChord Keys) { return ImGui::Shortcut(Keys, ImGuiInputFlags_RouteFocused); };
	Actions.bDelete = Pressed(ImGuiKey_Delete) || Pressed(ImGuiKey_Backspace);
	Actions.bDuplicate = Pressed(ImGuiMod_Ctrl | ImGuiKey_D);
	Actions.bCopy = Pressed(ImGuiMod_Ctrl | ImGuiKey_C);
	Actions.bCut = Pressed(ImGuiMod_Ctrl | ImGuiKey_X);
	Actions.bPaste = Pressed(ImGuiMod_Ctrl | ImGuiKey_V);
	if (Pressed(ImGuiMod_Ctrl | ImGuiKey_A))
	{
		Selection.clear();
		for (const FLayout& Layout : Layouts)
		{
			Selection.push_back(Layout.Node->Id);
		}
	}
	if (Pressed(ImGuiKey_F) || Pressed(ImGuiKey_Home))
	{
		FrameContent(!Selection.empty() && !ImGui::IsKeyPressed(ImGuiKey_Home));
	}
}

FGraphActions FNodeGraphCanvas::Draw(const char* Id, const FGraphContent& Content, const FCheckLink& CheckLink)
{
	FGraphActions Actions;
	constexpr ImGuiWindowFlags Flags = static_cast<ImGuiWindowFlags>(ImGuiWindowFlags_NoScrollbar) |
									   ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoMove |
									   ImGuiWindowFlags_NoNav;
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
	const bool bVisible = ImGui::BeginChild(Id, ImVec2(0.0f, 0.0f), ImGuiChildFlags_None, Flags);
	ImGui::PopStyleVar();
	Layouts.clear();
	DrawnPins.clear();
	DrawnTitles.clear();
	if (!bVisible)
	{
		ImGui::EndChild();
		return Actions;
	}
	Origin = ToVec2(ImGui::GetCursorScreenPos());
	Extent = glm::max(ToVec2(ImGui::GetContentRegionAvail()), glm::vec2(1.0f));
	for (const FGraphNode& Node : Content.Nodes)
	{
		Layouts.push_back(MakeLayout(Node));
	}
	std::erase_if(Selection, [this](uint32 Node) { return FindLayout(Node) == nullptr; });
	if (Framing != 0)
	{
		ApplyFraming();
	}

	ImGui::InvisibleButton("##Canvas",
						   ToImVec2(Extent),
						   static_cast<ImGuiButtonFlags>(ImGuiButtonFlags_MouseButtonLeft) |
							   ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
	const bool bHovered = ImGui::IsItemHovered();
	MoveView(bHovered);
	Mouse = ToGraph(ToVec2(ImGui::GetIO().MousePos));
	HandleMouse(bHovered, CheckLink, Actions);
	if (ImGui::IsWindowFocused())
	{
		HandleKeys(Actions);
	}

	ImDrawList& DrawList = *ImGui::GetWindowDrawList();
	DrawList.AddRectFilled(ToImVec2(Origin), ToImVec2(Origin + Extent), BackgroundColor);
	DrawGrid(DrawList);
	DrawLinks(DrawList, Content);
	for (const FLayout& Layout : Layouts)
	{
		DrawNode(DrawList, Layout, Content);
		DrawnTitles.emplace_back(Layout.Node->Id,
								 ToScreen(Layout.Node->Position + glm::vec2(Layout.Size.x * 0.5f, TitleHeight * 0.5f)));
		for (size_t Index = 0; Index < Layout.Inputs.size(); ++Index)
		{
			DrawnPins.push_back(
				{{Layout.Node->Id, Layout.Node->Inputs[Index].Name, false}, ToScreen(Layout.Inputs[Index])});
		}
		for (size_t Index = 0; Index < Layout.Outputs.size(); ++Index)
		{
			DrawnPins.push_back(
				{{Layout.Node->Id, Layout.Node->Outputs[Index].Name, true}, ToScreen(Layout.Outputs[Index])});
		}
	}
	if (Drag == EDrag::Box)
	{
		const ImVec2 Min = ToImVec2(ToScreen(glm::min(DragStart, Mouse)));
		const ImVec2 Max = ToImVec2(ToScreen(glm::max(DragStart, Mouse)));
		DrawList.AddRectFilled(Min, Max, IM_COL32(240, 160, 30, 30));
		DrawList.AddRect(Min, Max, SelectedColor);
	}
	if (Drag == EDrag::Line)
	{
		const FLayout* const Layout = FindLayout(DragPin.Node);
		const std::optional<glm::vec2> Place = Layout != nullptr ? FindPin(*Layout, DragPin) : std::nullopt;
		if (Place)
		{
			DrawLine(DrawList, DragPin.bOutput ? *Place : Mouse, DragPin.bOutput ? Mouse : *Place, TextColor);
		}
		else
		{
			Drag = EDrag::None;
		}
	}
	else if (Drag == EDrag::None && bHovered)
	{
		const std::optional<FGraphPinRef> Pin = FindPinAt(Mouse);
		const FLayout* const Below = Pin ? FindLayout(Pin->Node) : FindNodeAt(Mouse);
		if (Below != nullptr)
		{
			const FGraphNode& Node = *Below->Node;
			std::string Tooltip = Node.Problem.empty() ? Node.Tooltip : Node.Problem;
			if (Pin)
			{
				const std::vector<FGraphPin>& Pins = Pin->bOutput ? Node.Outputs : Node.Inputs;
				const auto Found = std::find_if(
					Pins.begin(), Pins.end(), [&Pin](const FGraphPin& Other) { return Other.Name == Pin->Pin; });
				Tooltip = Found->Tooltip;
			}
			if (!Tooltip.empty())
			{
				ImGui::SetItemTooltip("%s", Tooltip.c_str());
			}
		}
	}
	ImGui::EndChild();
	// The nodes belong to the caller.
	Layouts.clear();
	return Actions;
}

void FNodeGraphCanvas::DrawGrid(ImDrawList& DrawList) const
{
	constexpr int32 CoarseEvery = 8;
	float Step = GridSize * 2.0f;
	while (Step * Zoom < 12.0f)
	{
		Step *= 2.0f;
	}
	for (int32 Axis = 0; Axis < 2; ++Axis)
	{
		const auto First = static_cast<int32>(std::ceil(Scroll[Axis] / Step));
		const auto Last = static_cast<int32>(std::floor((Scroll[Axis] + Extent[Axis] / Zoom) / Step));
		for (int32 Line = First; Line <= Last; ++Line)
		{
			glm::vec2 From = Origin;
			From[Axis] += std::floor((static_cast<float>(Line) * Step - Scroll[Axis]) * Zoom);
			glm::vec2 To = From;
			To[1 - Axis] += Extent[1 - Axis];
			DrawList.AddLine(ToImVec2(From), ToImVec2(To), Line % CoarseEvery == 0 ? CoarseGridColor : GridColor);
		}
	}
}

void FNodeGraphCanvas::DrawLine(ImDrawList& DrawList, const glm::vec2& From, const glm::vec2& To, ImU32 Color) const
{
	const glm::vec2 Begin = ToScreen(From);
	const glm::vec2 End = ToScreen(To);
	// Lines that go back swing out, or they would be behind their nodes.
	const float Bend = std::clamp(std::abs(End.x - Begin.x) * 0.5f, 20.0f * Zoom, 160.0f * Zoom);
	DrawList.AddBezierCubic(ToImVec2(Begin),
							ImVec2(Begin.x + Bend, Begin.y),
							ImVec2(End.x - Bend, End.y),
							ToImVec2(End),
							Color,
							std::max(2.0f * Zoom, 1.0f));
}

void FNodeGraphCanvas::DrawLinks(ImDrawList& DrawList, const FGraphContent& Content) const
{
	for (const FGraphLink& Link : Content.Links)
	{
		const FLayout* const From = FindLayout(Link.From);
		const FLayout* const To = FindLayout(Link.To);
		const std::optional<glm::vec2> Begin =
			From != nullptr ? FindPin(*From, {Link.From, Link.Output, true}) : std::nullopt;
		const std::optional<glm::vec2> End = To != nullptr ? FindPin(*To, {Link.To, Link.Input, false}) : std::nullopt;
		if (Begin && End)
		{
			const auto Output = std::find_if(From->Node->Outputs.begin(),
											 From->Node->Outputs.end(),
											 [&Link](const FGraphPin& Pin) { return Pin.Name == Link.Output; });
			DrawLine(DrawList, *Begin, *End, Output->Color);
		}
	}
}

void FNodeGraphCanvas::DrawPin(
	ImDrawList& DrawList, const FGraphPin& Pin, const glm::vec2& Place, bool bOutput, bool bConnected) const
{
	const ImVec2 Middle = ToImVec2(ToScreen(Place));
	const ImU32 Color = Pin.bUnused ? UnusedColor : Pin.Color;
	const ImU32 LabelColor = Pin.bUnused ? UnusedColor : TextColor;
	const float Radius = PinRadius * Zoom;
	const float Thickness = std::max(1.5f * Zoom, 1.0f);
	if (Pin.Shape == EGraphPinShape::Arrow)
	{
		const ImVec2 Corners[] = {ImVec2(Middle.x - Radius, Middle.y - Radius),
								  ImVec2(Middle.x, Middle.y - Radius),
								  ImVec2(Middle.x + Radius, Middle.y),
								  ImVec2(Middle.x, Middle.y + Radius),
								  ImVec2(Middle.x - Radius, Middle.y + Radius)};
		if (bConnected)
		{
			DrawList.AddConvexPolyFilled(Corners, IM_ARRAYSIZE(Corners), Color);
		}
		else
		{
			DrawList.AddPolyline(Corners, IM_ARRAYSIZE(Corners), Color, Thickness, ImDrawFlags_Closed);
		}
	}
	else if (bConnected)
	{
		DrawList.AddCircleFilled(Middle, Radius, Color);
	}
	else
	{
		DrawList.AddCircle(Middle, Radius, Color, 0, Thickness);
	}

	const float FontSize = ImGui::GetFontSize() * Zoom;
	const std::string Text = bOutput ? Pin.Label : GetInputText(Pin, bConnected);
	// Too small to be read.
	if (FontSize < 5.0f || Text.empty())
	{
		return;
	}
	const float Offset = PinGap * Zoom;
	const float Top = Middle.y - FontSize * 0.5f;
	ImFont* const Font = ImGui::GetFont();
	if (bOutput)
	{
		DrawList.AddText(
			Font, FontSize, ImVec2(Middle.x - Offset - GetTextWidth(Text) * Zoom, Top), LabelColor, Text.c_str());
		return;
	}
	DrawList.AddText(Font, FontSize, ImVec2(Middle.x + Offset, Top), LabelColor, Pin.Label.c_str());
	if (Text.size() > Pin.Label.size())
	{
		const float Left = Middle.x + Offset + GetTextWidth(Text.substr(0, Pin.Label.size())) * Zoom;
		DrawList.AddText(Font,
						 FontSize,
						 ImVec2(Left, Top),
						 Pin.bUnused ? UnusedColor : DimTextColor,
						 Text.c_str() + Pin.Label.size());
	}
}

void FNodeGraphCanvas::DrawNode(ImDrawList& DrawList, const FLayout& Layout, const FGraphContent& Content) const
{
	const FGraphNode& Node = *Layout.Node;
	const glm::vec2 Min = ToScreen(Node.Position);
	const glm::vec2 Max = ToScreen(Node.Position + Layout.Size);
	if (Max.x < Origin.x || Max.y < Origin.y || Min.x > Origin.x + Extent.x || Min.y > Origin.y + Extent.y)
	{
		return;
	}
	const float Rounding = CornerRadius * Zoom;
	const float TitleBottom = Min.y + Layout.TitleHeight * Zoom;
	DrawList.AddRectFilled(ToImVec2(Min), ToImVec2(Max), BodyColor, Rounding);
	DrawList.AddRectFilled(ToImVec2(Min), ImVec2(Max.x, TitleBottom), Node.Color, Rounding, ImDrawFlags_RoundTop);

	const float FontSize = ImGui::GetFontSize() * Zoom;
	if (FontSize >= 5.0f)
	{
		ImFont* const Font = ImGui::GetFont();
		const float Left = Min.x + SidePadding * Zoom;
		DrawList.AddText(Font,
						 FontSize,
						 ImVec2(Left, Min.y + (TitleHeight * Zoom - FontSize) * 0.5f),
						 IM_COL32_WHITE,
						 Node.Title.c_str());
		if (!Node.Subtitle.empty())
		{
			DrawList.AddText(Font,
							 FontSize * 0.85f,
							 ImVec2(Left, Min.y + (TitleHeight - 2.0f) * Zoom),
							 IM_COL32(255, 255, 255, 170),
							 Node.Subtitle.c_str());
		}
	}
	for (size_t Index = 0; Index < Node.Inputs.size(); ++Index)
	{
		const FGraphPin& Pin = Node.Inputs[Index];
		DrawPin(DrawList, Pin, Layout.Inputs[Index], false, IsConnected(Content, Node.Id, Pin.Name, false));
	}
	for (size_t Index = 0; Index < Node.Outputs.size(); ++Index)
	{
		const FGraphPin& Pin = Node.Outputs[Index];
		DrawPin(DrawList, Pin, Layout.Outputs[Index], true, IsConnected(Content, Node.Id, Pin.Name, true));
	}

	const float Bottom = Max.y - 6.0f * Zoom;
	if (Node.bHasImage && Node.Image != nullptr)
	{
		const float Side = ImageSize * Zoom;
		const float Left = (Min.x + Max.x - Side) * 0.5f;
		DrawList.AddImage(ImTextureRef(FImGuiRenderer::GetTextureId(Node.Image)),
						  ImVec2(Left, Bottom - Side),
						  ImVec2(Left + Side, Bottom));
	}
	else if (Node.Swatch)
	{
		DrawList.AddRectFilled(ImVec2(Min.x + SidePadding * Zoom, Bottom - SwatchHeight * Zoom),
							   ImVec2(Max.x - SidePadding * Zoom, Bottom),
							   *Node.Swatch,
							   2.0f * Zoom);
	}

	const bool bSelected = IsSelected(Node.Id);
	const ImU32 Outline = !Node.Problem.empty() ? ProblemColor : bSelected ? SelectedColor : OutlineColor;
	const float Thickness = std::max((bSelected || !Node.Problem.empty() ? 2.0f : 1.0f) * Zoom, 1.0f);
	DrawList.AddRect(ToImVec2(Min), ToImVec2(Max), Outline, Rounding, Thickness);
	if (bSelected && !Node.Problem.empty())
	{
		const float Gap = 3.0f * Zoom;
		DrawList.AddRect(ImVec2(Min.x - Gap, Min.y - Gap),
						 ImVec2(Max.x + Gap, Max.y + Gap),
						 SelectedColor,
						 Rounding,
						 std::max(2.0f * Zoom, 1.0f));
	}
}
