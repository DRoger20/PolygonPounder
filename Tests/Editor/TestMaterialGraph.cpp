#include "Editor/MaterialGraph.h"

#include <doctest/doctest.h>

#include <set>
#include <string>

namespace
{
const char* const Bricks = R"({
	"Format": "PolygonPounderMaterial", "Version": 1,
	"AlphaMode": "Cutout", "Shading": "DefaultLit", "TwoSided": true, "AlphaCutoff": 0.25,
	"Material": { "Position": [600, 20], "Inputs": { "BaseColor": "3", "Roughness": 0.4, "Opacity": "2.A" } },
	"Nodes": [
		{ "Id": 1, "Type": "TextureCoordinate", "Position": [0, 0], "UTiling": 4, "VTiling": 2 },
		{ "Id": 2, "Type": "TextureSample", "Position": [300, 0], "Texture": "Textures/Bricks.png", "Name": "Bricks",
		  "Kind": "Data", "Inputs": { "UV": "1" } },
		{ "Id": 3, "Type": "Multiply", "Inputs": { "A": "2.RGB", "B": [1, 0.5, 0.25] } },
		{ "Id": 7, "Type": "ComponentMask", "G": false, "B": true, "Inputs": { "Value": "2.RGBA" } } ] })";

std::optional<FMaterialGraph>
Read(const std::string& Text, std::vector<std::string>& OutWarnings, std::string& OutError)
{
	const std::optional<FJson> Document = ParseJson(Text);
	REQUIRE(Document);
	return ReadMaterialGraph(*Document, OutWarnings, OutError);
}

FMaterialGraph ReadBricks()
{
	std::vector<std::string> Warnings;
	std::string Error;
	std::optional<FMaterialGraph> Graph = Read(Bricks, Warnings, Error);
	REQUIRE_MESSAGE(Graph, Error);
	CHECK(Warnings.empty());
	return std::move(*Graph);
}
} // namespace

TEST_CASE("A material graph is read from its document, and written as it was")
{
	const FMaterialGraph Graph = ReadBricks();
	CHECK(Graph.AlphaMode == EAlphaMode::Cutout);
	CHECK(Graph.Shading == EMaterialShading::DefaultLit);
	CHECK(Graph.AlphaCutoff == 0.25f);
	CHECK(Graph.bTwoSided);
	CHECK(Graph.Surface.Position == glm::vec2(600.0f, 20.0f));
	REQUIRE(Graph.Nodes.size() == 4);
	const FMaterialNode& Texture = *Graph.FindNode(2);
	CHECK(Texture.Describe() == "Texture Sample 'Bricks' (node 2)");
	CHECK(Texture.GetText("Texture") == "Textures/Bricks.png");
	CHECK(Texture.GetText("Kind") == "Data");
	CHECK(Texture.Inputs.at("UV").Node == 1);
	CHECK(Graph.FindNode(1)->GetNumbers("UTiling").x == 4.0f);
	// A node alone stands for its first output.
	CHECK(Graph.Surface.Inputs.at("BaseColor").Node == 3);
	CHECK(Graph.Surface.Inputs.at("Opacity").Output == "A");
	CHECK(Graph.Surface.Inputs.at("Roughness").NumComponents == 1);
	CHECK(Graph.FindNode(3)->Inputs.at("B").Numbers == glm::vec4(1.0f, 0.5f, 0.25f, 0.0f));
	const FMaterialNode& Mask = *Graph.FindNode(7);
	CHECK(Mask.GetNumbers("R").x == 1.0f);
	CHECK(Mask.GetNumbers("G").x == 0.0f);
	CHECK(Mask.GetNumbers("B").x == 1.0f);

	std::vector<std::string> Warnings;
	std::string Error;
	const std::optional<FMaterialGraph> Again = ReadMaterialGraph(WriteMaterialGraph(Graph), Warnings, Error);
	REQUIRE(Again);
	CHECK(Warnings.empty());
	CHECK(*Again == Graph);

	// The least that a material can be.
	const std::optional<FMaterialGraph> Empty =
		Read(R"({ "Format": "PolygonPounderMaterial", "Version": 1 })", Warnings, Error);
	REQUIRE(Empty);
	CHECK(*Empty == FMaterialGraph());
}

TEST_CASE("What a material's document has that cannot be used is left out and named")
{
	std::vector<std::string> Warnings;
	std::string Error;
	const std::optional<FMaterialGraph> Graph = Read(R"({
		"Format": "PolygonPounderMaterial", "Version": 1, "AlphaMode": "Clear", "Shading": 1,
		"Material": { "Inputs": { "BaseColor": "9", "Shine": 1, "Metallic": [1, 2], "Roughness": "2.Q", "Normal": "x",
			"Opacity": "1" } },
		"Nodes": [
			{ "Id": 1, "Type": "Warp" },
			{ "Id": 2, "Type": "Multiply", "Speed": 4, "Inputs": { "A": "3", "B": "2" } },
			{ "Id": 3, "Type": "Add", "Inputs": { "A": "2" } },
			{ "Id": 4, "Type": "Constant", "Value": "much" },
			{ "Id": 5, "Type": "TextureSample", "Kind": "Sound", "Texture": 5 },
			{ "Id": 6, "Type": "Abs", "Inputs": [1] } ] })",
													 Warnings,
													 Error);
	REQUIRE_MESSAGE(Graph, Error);
	CHECK(Warnings ==
		  std::vector<std::string>{
			  "AlphaMode has to be one of Opaque, Cutout, Blend",
			  "Shading has to be one of DefaultLit, Unlit",
			  "The Material node has no input 'Shine'",
			  "The Material node: its input 'Metallic' has to be \"node.output\" or 1 numbers",
			  "Node 1 is left out: there are no nodes of the Type 'Warp'",
			  "Multiply (node 2) has no property 'Speed'",
			  "Constant (node 4): its Value has to be a number",
			  "Texture Sample (node 5): its Kind has to be Color,Data,Normal",
			  "Texture Sample (node 5): its Texture has to be the path of a texture",
			  "Abs (node 6): Inputs has to be an object with a value for each input",
			  "The Material node: its input 'BaseColor' is not connected: There is no node 9",
			  "The Material node: its input 'Roughness' is not connected: Multiply (node 2) has no output 'Q'",
			  "The Material node: its input 'Normal' is not connected: 'x' is no \"node.output\"",
			  "Multiply (node 2): its input 'B' is not connected: Multiply (node 2) would depend on itself",
			  "Add (node 3): its input 'A' is not connected: Add (node 3) would depend on itself"});
	CHECK(Graph->Nodes.size() == 5);
	CHECK(Graph->FindNode(2)->Inputs.at("A").Node == 3);
}

TEST_CASE("Documents that are no graph are refused with the reason")
{
	const auto Refuse = [](const std::string& Rest)
	{
		std::vector<std::string> Warnings;
		std::string Error;
		CHECK_FALSE(Read(R"({ "Format": "PolygonPounderMaterial", "Version": 1, )" + Rest + " }", Warnings, Error));
		return Error;
	};
	CHECK(Refuse(R"("Parent": "A.material")") == "it has a Parent, so it has no nodes of its own");
	CHECK(Refuse(R"("Material": 1)") == "its Material has to be an object, the node with the surface's Inputs");
	CHECK(Refuse(R"("Nodes": {})") == "its Nodes have to be a list");
	const std::string NoId = "each of its Nodes has to be an object with an Id, a whole number above 0";
	CHECK(Refuse(R"("Nodes": [1])") == NoId);
	CHECK(Refuse(R"("Nodes": [{ "Type": "Add" }])") == NoId);
	CHECK(Refuse(R"("Nodes": [{ "Id": 0, "Type": "Add" }])") == NoId);
	CHECK(Refuse(R"("Nodes": [{ "Id": -1, "Type": "Add" }])") == NoId);
	CHECK(Refuse(R"("Nodes": [{ "Id": 4294967296, "Type": "Add" }])") == NoId);
	CHECK(Refuse(R"("Nodes": [{ "Id": 1, "Type": "Add" }, { "Id": 1, "Type": "Abs" }])") ==
		  "it has two nodes with the Id 1");
}

TEST_CASE("Nodes are added, connected, disconnected and removed")
{
	FMaterialGraph Graph = ReadBricks();
	const uint32 Noise = Graph.AddNode(*FindMaterialNodeType("Noise"), glm::vec2(10.0f, 20.0f));
	CHECK(Noise == 8);
	std::string Error;
	// What was there before is replaced, and its own numbers wait for when nothing is connected.
	REQUIRE(Graph.Connect(Noise, "", 0, "Roughness", Error));
	CHECK(Graph.Surface.Inputs.at("Roughness").Node == Noise);
	Graph.Disconnect(0, "Roughness");
	CHECK(Graph.Surface.Inputs.at("Roughness").Node == 0);
	CHECK(Graph.Surface.Inputs.at("Roughness").Numbers.x == 0.4f);
	REQUIRE(Graph.Connect(2, "G", Noise, "Scale", Error));
	Graph.Disconnect(Noise, "Scale");
	CHECK(Graph.FindNode(Noise)->Inputs.empty());
	Graph.Disconnect(Noise, "Scale");
	Graph.Disconnect(99, "Scale");

	CHECK(Graph.DependsOn(3, 1));
	CHECK(Graph.DependsOn(3, 3));
	CHECK_FALSE(Graph.DependsOn(1, 3));
	CHECK_FALSE(Graph.Connect(3, "", 1, "Coordinate", Error));
	CHECK(Error == "Texture Coordinate (node 1) has no input 'Coordinate'");
	CHECK_FALSE(Graph.Connect(3, "", 2, "UV", Error));
	CHECK(Error == "Texture Sample 'Bricks' (node 2) would depend on itself");
	CHECK_FALSE(Graph.Connect(0, "", 2, "UV", Error));
	CHECK_FALSE(Graph.Connect(2, "", 99, "UV", Error));

	Graph.RemoveNode(2);
	CHECK(Graph.FindNode(2) == nullptr);
	CHECK_FALSE(Graph.Surface.Inputs.contains("Opacity"));
	CHECK_FALSE(Graph.FindNode(3)->Inputs.contains("A"));
	CHECK(Graph.Surface.Inputs.at("BaseColor").Node == 3);
	Graph.RemoveNode(0);
	CHECK(Graph.FindNode(0) == &Graph.Surface);
}

TEST_CASE("Every type of node has a name of its own, and something to say about it")
{
	std::set<std::string> Names;
	for (const FMaterialNodeType& Type : GetMaterialNodeTypes())
	{
		CAPTURE(Type.Name);
		CHECK(Names.insert(Type.Name).second);
		CHECK_FALSE(std::string(Type.Title).empty());
		CHECK_FALSE(std::string(Type.Category).empty());
		CHECK_FALSE(std::string(Type.Tooltip).empty());
		CHECK_FALSE(Type.Outputs.empty());
		CHECK(FindMaterialNodeType(Type.Name) == &Type);
		for (const FMaterialPropertyType& Property : Type.Properties)
		{
			// The document's own.
			CHECK(std::string(Property.Name) != "Id");
			CHECK(std::string(Property.Name) != "Type");
			CHECK(std::string(Property.Name) != "Position");
			CHECK(std::string(Property.Name) != "Inputs");
		}
	}
	CHECK(FindMaterialNodeType("Material") == nullptr);
	CHECK(FindMaterialNodeType("") == nullptr);
}
