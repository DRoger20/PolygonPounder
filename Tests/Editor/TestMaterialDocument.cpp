#include "Editor/MaterialDocument.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <vector>

namespace
{
FMaterialGraph Read(const char* Text)
{
	std::vector<std::string> Warnings;
	std::string Error;
	const std::optional<FJson> Json = ParseJson(Text);
	REQUIRE(Json);
	const std::optional<FMaterialDocument> Document = ReadMaterialDocument(*Json, Warnings, Error);
	REQUIRE_MESSAGE(Document, Error);
	REQUIRE(Warnings.empty());
	return std::get<FMaterialGraph>(*Document);
}

const FGraphNode& FindNode(const FGraphContent& Content, uint32 Id)
{
	const auto Found = std::find_if(
		Content.Nodes.begin(), Content.Nodes.end(), [Id](const FGraphNode& Node) { return Node.Id == Id; });
	REQUIRE(Found != Content.Nodes.end());
	return *Found;
}

const FGraphPin& FindPin(const std::vector<FGraphPin>& Pins, const std::string& Name)
{
	const auto Found =
		std::find_if(Pins.begin(), Pins.end(), [&Name](const FGraphPin& Pin) { return Pin.Name == Name; });
	REQUIRE(Found != Pins.end());
	return *Found;
}

constexpr const char* Bricks = R"({ "Format": "PolygonPounderMaterial", "Version": 1, "Shading": "Unlit",
	"Material": { "Position": [600, 0], "Inputs": { "EmissiveColor": "3", "Roughness": 0.25 } },
	"Nodes": [
		{ "Id": 1, "Type": "TextureSample", "Position": [0, 0], "Texture": "Textures/Bricks.png", "Name": "Bricks" },
		{ "Id": 2, "Type": "VectorParameter", "Position": [0, 300], "Name": "Tint", "Value": [1, 0.5, 0.25, 1] },
		{ "Id": 3, "Type": "Multiply", "Position": [300, 100], "Inputs": { "A": "1.RGB", "B": "2.RGB" } } ] })";
} // namespace

TEST_CASE("A material graph is drawn with its numbers, names and problems")
{
	const FMaterialGraph Graph = Read(Bricks);
	const std::vector<FMaterialProblem> Problems = {{3, "First"}, {3, "Second"}};
	const FGraphContent Content = MakeMaterialContent(Graph, Problems);
	CHECK(Content.Nodes.size() == 4);
	CHECK(Content.Links.size() == 3);
	CHECK(std::find(Content.Links.begin(), Content.Links.end(), FGraphLink{1, "RGB", 3, "A"}) != Content.Links.end());
	CHECK(std::find(Content.Links.begin(), Content.Links.end(), FGraphLink{3, "", 0, "EmissiveColor"}) !=
		  Content.Links.end());

	const FGraphNode& Surface = FindNode(Content, 0);
	CHECK(Surface.Title == "Material");
	CHECK(Surface.Position == glm::vec2(600.0f, 0.0f));
	CHECK(FindPin(Surface.Inputs, "Roughness").Value == "0.25");
	CHECK(FindPin(Surface.Inputs, "Roughness").bUnused);
	CHECK_FALSE(FindPin(Surface.Inputs, "EmissiveColor").bUnused);
	CHECK(FindPin(Surface.Inputs, "Normal").Value == "(flat)");

	CHECK(FindNode(Content, 1).Subtitle == "Bricks.png  Bricks");
	CHECK(FindPin(FindNode(Content, 1).Inputs, "UV").Value == "(the mesh's)");
	CHECK(FindNode(Content, 2).Subtitle == "Tint  1, 0.5, 0.25, 1");
	CHECK(FindNode(Content, 2).Swatch.has_value());
	CHECK(FindNode(Content, 3).Problem == "First\nSecond");
	CHECK(FindNode(Content, 1).Problem.empty());
}

TEST_CASE("A material node that is added from a pin is connected to it")
{
	FMaterialGraph Graph = Read(Bricks);
	const FMaterialNodeType& Lerp = *FindMaterialNodeType("Lerp");
	const uint32 After = AddMaterialNode(Graph, Lerp, {900.0f, 0.0f}, FGraphPinRef{2, "RGB", true});
	CHECK(Graph.FindNode(After)->Position == glm::vec2(900.0f, 0.0f));
	CHECK(Graph.FindNode(After)->Inputs.at("A") == FMaterialInput{2, "RGB", 0, glm::vec4(0.0f)});

	const uint32 Before = AddMaterialNode(Graph, Lerp, {0.0f, 0.0f}, FGraphPinRef{0, "BaseColor", false});
	CHECK(Graph.Surface.Inputs.at("BaseColor").Node == Before);
	const uint32 Alone = AddMaterialNode(Graph, *FindMaterialNodeType("Time"), {}, FGraphPinRef{2, "RGB", true});
	CHECK(Graph.FindNode(Alone)->Inputs.empty());
	CHECK(AddMaterialNode(Graph, Lerp, {}, std::nullopt) == Alone + 1);
}

TEST_CASE("Material nodes are copied as text with the connections between them")
{
	FMaterialGraph Graph = Read(Bricks);
	const std::vector<uint32> Copied = {2, 3, 0};
	const std::string Text = CopyMaterialNodes(Graph, Copied);
	const std::vector<uint32> Pasted = PasteMaterialNodes(Graph, Text, {1000.0f, 500.0f});
	REQUIRE(Pasted == std::vector<uint32>{4, 5});
	CHECK(Graph.Nodes.size() == 5);
	const FMaterialNode& Tint = *Graph.FindNode(4);
	CHECK(Tint.GetText("Name") == "Tint");
	// The upper left corner of both is where they were pasted.
	CHECK(Tint.Position == glm::vec2(1000.0f, 700.0f));
	const FMaterialNode& Multiply = *Graph.FindNode(5);
	CHECK(Multiply.Position == glm::vec2(1300.0f, 500.0f));
	CHECK(Multiply.Inputs.at("B").Node == 4);
	// What it was connected to was not copied.
	CHECK_FALSE(Multiply.Inputs.contains("A"));
	CHECK(Graph.Surface.Inputs.at("EmissiveColor").Node == 3);

	CHECK(CopyMaterialNodes(Graph, std::vector<uint32>{0}).empty());
	CHECK(CopyMaterialNodes(Graph, {}).empty());
	const FMaterialGraph Unchanged = Graph;
	for (const char* Other : {"", "Hello", "{}", R"({ "Format": "PolygonPounderScene", "Version": 2 })"})
	{
		CHECK(PasteMaterialNodes(Graph, Other, {}).empty());
	}
	CHECK(Graph == Unchanged);
}

TEST_CASE("Material documents are graphs or children, and come back from their files as they were")
{
	std::vector<std::string> Warnings;
	std::string Error;
	const FMaterialDocument New = MakeNewMaterial();
	CHECK(ReadMaterialDocument(WriteMaterialDocument(New), Warnings, Error) == New);
	CHECK(std::get<FMaterialGraph>(New).Nodes.size() == 2);

	const FMaterialDocument Child =
		FMaterialChild{"Materials/Brick.material", {{"Tint", glm::vec4(1.0f)}, {"Bricks", "Textures/Old.png"}}};
	CHECK(ReadMaterialDocument(WriteMaterialDocument(Child), Warnings, Error) == Child);
	CHECK(Warnings.empty());
	CHECK_FALSE(ReadMaterialDocument(FJson::object(), Warnings, Error));
	CHECK_FALSE(Error.empty());

	// A property that is set to its default is none that is set.
	FMaterialGraph Graph;
	FMaterialNode& Node = *Graph.FindNode(Graph.AddNode(*FindMaterialNodeType("TextureCoordinate"), {}));
	Node.SetProperty("UTiling", glm::vec4(4.0f));
	CHECK(Node.GetNumbers("UTiling").x == 4.0f);
	Node.SetProperty("UTiling", Node.Type->FindProperty("UTiling")->Default);
	CHECK(Node.Properties.empty());
}

TEST_CASE("Material nodes that were written without places get some")
{
	const FMaterialGraph Graph = Read(R"({ "Format": "PolygonPounderMaterial", "Version": 1,
		"Material": { "Inputs": { "BaseColor": "2.RGB" } },
		"Nodes": [ { "Id": 1, "Type": "TextureCoordinate" },
				   { "Id": 2, "Type": "TextureSample", "Texture": "A.png", "Inputs": { "UV": "1" } } ] })");
	CHECK(Graph.FindNode(1)->Position.x < Graph.FindNode(2)->Position.x);
	CHECK(Graph.FindNode(2)->Position.x < Graph.Surface.Position.x);
}

TEST_CASE("The menu of materials has every node")
{
	const std::vector<FGraphMenuItem> Items = MakeMaterialMenu();
	REQUIRE(Items.size() == GetMaterialNodeTypes().size());
	CHECK(Items.front().Title == std::string(GetMaterialNodeTypes().front().Title));
	// Those of a category follow each other, which the menu relies on.
	std::vector<std::string> Categories;
	for (const FGraphMenuItem& Item : Items)
	{
		if (Categories.empty() || Categories.back() != Item.Category)
		{
			CHECK(std::find(Categories.begin(), Categories.end(), Item.Category) == Categories.end());
			Categories.push_back(Item.Category);
		}
	}
}

TEST_CASE("Numbers of materials are written as short as they can be")
{
	CHECK(FormatMaterialNumbers(glm::vec4(0.5f), 1) == "0.5");
	CHECK(FormatMaterialNumbers(glm::vec4(1.0f, 0.25f, 0.0f, 9.0f), 3) == "1, 0.25, 0");
	CHECK(FormatMaterialNumbers(glm::vec4(0.0f), 0).empty());
}
