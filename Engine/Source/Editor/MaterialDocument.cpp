#include "Editor/MaterialDocument.h"

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <utility>

namespace
{
/** How many numbers flow through a pin; 0 is any. */
ImU32 GetPinColor(uint32 NumComponents)
{
	constexpr ImU32 Colors[] = {IM_COL32(190, 190, 190, 255),
								IM_COL32(150, 215, 120, 255),
								IM_COL32(110, 200, 215, 255),
								IM_COL32(240, 200, 80, 255),
								IM_COL32(225, 130, 195, 255)};
	return Colors[std::min<size_t>(NumComponents, std::size(Colors) - 1)];
}

ImU32 GetCategoryColor(std::string_view Category)
{
	constexpr std::pair<std::string_view, ImU32> Colors[] = {{"Constants", IM_COL32(72, 104, 52, 255)},
															 {"Parameters", IM_COL32(34, 108, 120, 255)},
															 {"Textures", IM_COL32(130, 54, 58, 255)},
															 {"Coordinates", IM_COL32(140, 84, 36, 255)},
															 {"World", IM_COL32(116, 46, 104, 255)},
															 {"Math", IM_COL32(62, 84, 62, 255)},
															 {"Vectors", IM_COL32(66, 68, 122, 255)},
															 {"Effects", IM_COL32(40, 88, 128, 255)}};
	const auto Found = std::find_if(
		std::begin(Colors), std::end(Colors), [Category](const auto& Color) { return Color.first == Category; });
	return Found == std::end(Colors) ? IM_COL32(110, 92, 70, 255) : Found->second;
}

std::string DescribeCount(uint32 NumComponents)
{
	switch (NumComponents)
	{
		case 0:
			return "1 to 4 numbers";
		case 1:
			return "1 number";
		default:
			return std::to_string(NumComponents) + " numbers";
	}
}

ImU32 ToColor(const glm::vec4& Color)
{
	return ImGui::ColorConvertFloat4ToU32(ImVec4(
		std::clamp(Color.x, 0.0f, 1.0f), std::clamp(Color.y, 0.0f, 1.0f), std::clamp(Color.z, 0.0f, 1.0f), 1.0f));
}

/** What tells a node from others of its type: the name of its parameter, its numbers, its image. */
std::string MakeSubtitle(const FMaterialNode& Node)
{
	std::string Subtitle;
	for (const FMaterialPropertyType& Property : Node.Type->Properties)
	{
		std::string Part;
		switch (Property.Type)
		{
			case EMaterialPropertyType::Numbers:
			case EMaterialPropertyType::Color:
				Part = FormatMaterialNumbers(Node.GetNumbers(Property.Name), Property.NumComponents);
				break;
			case EMaterialPropertyType::Text:
				Part = Node.GetText(Property.Name);
				break;
			case EMaterialPropertyType::Texture:
			{
				const std::string Path = Node.GetText(Property.Name);
				// Of a path, the file's name only. This is npos, and so the whole text, if it has no slash.
				Part = Path.substr(Path.rfind('/') + 1);
				break;
			}
			case EMaterialPropertyType::Bool:
				Part = Node.GetNumbers(Property.Name).x != 0.0f ? Property.Name : "";
				break;
			case EMaterialPropertyType::Choice:
				break;
		}
		if (!Part.empty())
		{
			Subtitle += (Subtitle.empty() ? "" : "  ") + Part;
		}
	}
	return Subtitle;
}

FGraphNode MakeNode(const FMaterialGraph& Graph, const FMaterialNode& Node, std::span<const FMaterialProblem> Problems)
{
	FGraphNode Result;
	Result.Id = Node.Id;
	Result.Title = Node.Type->Title;
	Result.Tooltip = Node.Type->Tooltip;
	Result.Color = GetCategoryColor(Node.Type->Category);
	Result.Position = Node.Position;
	Result.Subtitle = MakeSubtitle(Node);
	for (const FMaterialInputType& Type : Node.Type->Inputs)
	{
		FGraphPin Pin;
		Pin.Name = Type.Name;
		Pin.Label = Type.Name;
		Pin.Color = GetPinColor(Type.NumComponents);
		Pin.Tooltip = "Takes " + DescribeCount(Type.NumComponents);
		const auto Input = Node.Inputs.find(Type.Name);
		if (Input != Node.Inputs.end() && Input->second.NumComponents > 0)
		{
			Pin.Value = FormatMaterialNumbers(Input->second.Numbers, Input->second.NumComponents);
		}
		else
		{
			Pin.Value = Type.DefaultName != nullptr ? "(" + std::string(Type.DefaultName) + ")"
													: FormatMaterialNumbers(glm::vec4(Type.Default), 1);
		}
		if (Node.Id == 0 && !IsMaterialInputUsed(Graph, Type.Name))
		{
			Pin.bUnused = true;
			Pin.Tooltip += ". It has no effect with the material's alpha mode and shading";
		}
		Result.Inputs.push_back(std::move(Pin));
	}
	for (const FMaterialOutputType& Type : Node.Type->Outputs)
	{
		FGraphPin Pin;
		Pin.Name = Type.Name;
		Pin.Label = Type.Name;
		Pin.Color = GetPinColor(Type.NumComponents);
		Pin.Tooltip = "Gives " + DescribeCount(Type.NumComponents);
		Result.Outputs.push_back(std::move(Pin));
	}
	for (const FMaterialPropertyType& Property : Node.Type->Properties)
	{
		if (Property.Type == EMaterialPropertyType::Color)
		{
			Result.Swatch = ToColor(Node.GetNumbers(Property.Name));
		}
		Result.bHasImage |= Property.Type == EMaterialPropertyType::Texture;
	}
	for (const FMaterialProblem& Problem : Problems)
	{
		if (Problem.Node == Node.Id)
		{
			Result.Problem += (Result.Problem.empty() ? "" : "\n") + Problem.Message;
		}
	}
	return Result;
}

/** Gives the nodes of a graph places if it was written by somebody who does not know where they belong. */
void ArrangeNodes(FMaterialGraph& Graph)
{
	const bool bOnTopOfEachOther =
		Graph.Nodes.size() > 1 &&
		std::all_of(Graph.Nodes.begin(),
					Graph.Nodes.end(),
					[&Graph](const FMaterialNode& Node) { return Node.Position == Graph.Nodes.front().Position; });
	if (!bOnTopOfEachOther)
	{
		return;
	}
	for (const auto& [Id, Place] : ArrangeGraph(MakeMaterialContent(Graph, {})))
	{
		Graph.FindNode(Id)->Position = Place;
	}
}
} // namespace

std::string FormatMaterialNumbers(const glm::vec4& Numbers, uint32 NumComponents)
{
	std::string Text;
	for (uint32 Index = 0; Index < NumComponents; ++Index)
	{
		char Buffer[32];
		std::snprintf(Buffer, sizeof(Buffer), "%.3g", static_cast<double>(Numbers[static_cast<glm::length_t>(Index)]));
		Text += (Index == 0 ? "" : ", ") + std::string(Buffer);
	}
	return Text;
}

std::optional<FMaterialDocument>
ReadMaterialDocument(const FJson& Json, std::vector<std::string>& OutWarnings, std::string& OutError)
{
	if (!CheckMaterialDocument(Json, OutError))
	{
		return std::nullopt;
	}
	if (IsMaterialChild(Json))
	{
		return ReadMaterialChild(Json, OutWarnings, OutError);
	}
	std::optional<FMaterialGraph> Graph = ReadMaterialGraph(Json, OutWarnings, OutError);
	if (Graph)
	{
		ArrangeNodes(*Graph);
	}
	return Graph;
}

std::optional<FMaterialDocument>
LoadMaterialDocument(const std::filesystem::path& File, std::vector<std::string>& OutWarnings, std::string& OutError)
{
	const std::optional<FJson> Json = LoadJsonFile(File, &OutError);
	return Json ? ReadMaterialDocument(*Json, OutWarnings, OutError) : std::nullopt;
}

FJson WriteMaterialDocument(const FMaterialDocument& Document)
{
	if (const FMaterialChild* const Child = std::get_if<FMaterialChild>(&Document))
	{
		return WriteMaterialChild(*Child);
	}
	return WriteMaterialGraph(std::get<FMaterialGraph>(Document));
}

FMaterialGraph MakeNewMaterial()
{
	FMaterialGraph Graph;
	Graph.Surface.Position = glm::vec2(400.0f, 0.0f);
	std::string Error;
	const uint32 Color = Graph.AddNode(*FindMaterialNodeType("VectorParameter"), glm::vec2(0.0f));
	Graph.FindNode(Color)->SetProperty("Name", "Color");
	Graph.FindNode(Color)->SetProperty("Value", glm::vec4(0.5f, 0.5f, 0.5f, 1.0f));
	Graph.Connect(Color, "RGB", 0, "BaseColor", Error);
	const uint32 Roughness = Graph.AddNode(*FindMaterialNodeType("ScalarParameter"), glm::vec2(0.0f, 240.0f));
	Graph.FindNode(Roughness)->SetProperty("Name", "Roughness");
	Graph.FindNode(Roughness)->SetProperty("Value", glm::vec4(0.5f));
	Graph.Connect(Roughness, "", 0, "Roughness", Error);
	return Graph;
}

FGraphContent MakeMaterialContent(const FMaterialGraph& Graph, std::span<const FMaterialProblem> Problems)
{
	FGraphContent Content;
	Content.Nodes.push_back(MakeNode(Graph, Graph.Surface, Problems));
	for (const FMaterialNode& Node : Graph.Nodes)
	{
		Content.Nodes.push_back(MakeNode(Graph, Node, Problems));
	}
	const auto AddLinks = [&Content](const FMaterialNode& Node)
	{
		for (const auto& [Name, Input] : Node.Inputs)
		{
			if (Input.Node != 0)
			{
				Content.Links.push_back({Input.Node, Input.Output, Node.Id, Name});
			}
		}
	};
	AddLinks(Graph.Surface);
	std::for_each(Graph.Nodes.begin(), Graph.Nodes.end(), AddLinks);
	return Content;
}

std::vector<FGraphMenuItem> MakeMaterialMenu()
{
	std::vector<FGraphMenuItem> Items;
	for (const FMaterialNodeType& Type : GetMaterialNodeTypes())
	{
		Items.push_back({Type.Category, Type.Title, Type.Tooltip, Type.Name});
	}
	return Items;
}

uint32 AddMaterialNode(FMaterialGraph& Graph,
					   const FMaterialNodeType& Type,
					   const glm::vec2& Position,
					   const std::optional<FGraphPinRef>& From)
{
	const uint32 Id = Graph.AddNode(Type, Position);
	std::string Error;
	if (From && From->bOutput)
	{
		static_cast<void>(std::any_of(Type.Inputs.begin(),
									  Type.Inputs.end(),
									  [&](const FMaterialInputType& Input)
									  { return Graph.Connect(From->Node, From->Pin, Id, Input.Name, Error); }));
	}
	else if (From && !Type.Outputs.empty())
	{
		Graph.Connect(Id, Type.Outputs.front().Name, From->Node, From->Pin, Error);
	}
	return Id;
}

std::string CopyMaterialNodes(const FMaterialGraph& Graph, std::span<const uint32> Nodes)
{
	const auto IsCopied = [Nodes](uint32 Id) { return std::find(Nodes.begin(), Nodes.end(), Id) != Nodes.end(); };
	FMaterialGraph Copied;
	for (const FMaterialNode& Node : Graph.Nodes)
	{
		if (IsCopied(Node.Id))
		{
			Copied.Nodes.push_back(Node);
			std::erase_if(Copied.Nodes.back().Inputs,
						  [&IsCopied](const auto& Input)
						  { return Input.second.Node != 0 && !IsCopied(Input.second.Node); });
		}
	}
	return Copied.Nodes.empty() ? std::string() : WriteJson(WriteMaterialGraph(Copied), /*bPretty*/ true);
}

std::vector<uint32> PasteMaterialNodes(FMaterialGraph& Graph, std::string_view Text, const glm::vec2& Position)
{
	const std::optional<FJson> Json = ParseJson(Text);
	std::vector<std::string> Warnings;
	std::string Error;
	if (!Json || !CheckMaterialDocument(*Json, Error) || IsMaterialChild(*Json))
	{
		return {};
	}
	const std::optional<FMaterialGraph> Pasted = ReadMaterialGraph(*Json, Warnings, Error);
	if (!Pasted || Pasted->Nodes.empty())
	{
		return {};
	}
	glm::vec2 Corner = Pasted->Nodes.front().Position;
	for (const FMaterialNode& Node : Pasted->Nodes)
	{
		Corner = glm::min(Corner, Node.Position);
	}
	std::vector<uint32> Ids;
	std::map<uint32, uint32> NewIds;
	for (const FMaterialNode& Node : Pasted->Nodes)
	{
		const uint32 Id = Graph.AddNode(*Node.Type, Position + Node.Position - Corner);
		Graph.FindNode(Id)->Properties = Node.Properties;
		NewIds[Node.Id] = Id;
		Ids.push_back(Id);
	}
	for (const FMaterialNode& Node : Pasted->Nodes)
	{
		FMaterialNode& New = *Graph.FindNode(NewIds[Node.Id]);
		New.Inputs = Node.Inputs;
		for (auto& [Name, Input] : New.Inputs)
		{
			if (Input.Node != 0)
			{
				Input.Node = NewIds.at(Input.Node);
			}
		}
	}
	return Ids;
}
