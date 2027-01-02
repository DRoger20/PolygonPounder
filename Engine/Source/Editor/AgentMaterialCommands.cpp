#include "Editor/AgentApi.h"

#include "Core/Material.h"
#include "Core/PathUtf8.h"
#include "Editor/AgentArguments.h"
#include "Editor/Editor.h"
#include "Editor/MaterialDocument.h"

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

using namespace AgentArguments;

namespace
{
/** A number, or a list of them, as materials have them in their files. */
FJson WriteNumbers(const glm::vec4& Numbers, uint32 NumComponents)
{
	if (NumComponents == 1)
	{
		return Numbers.x;
	}
	FJson List = FJson::array();
	for (glm::length_t Index = 0; Index < static_cast<glm::length_t>(NumComponents); ++Index)
	{
		List.push_back(Numbers[Index]);
	}
	return List;
}

/** How many numbers there are; those that take any say so. */
FJson WriteCount(uint32 NumComponents)
{
	return NumComponents == 0 ? FJson("Any") : FJson(NumComponents);
}

FJson DescribeProperty(const FMaterialPropertyType& Type)
{
	FJson Result{{"Name", Type.Name}};
	switch (Type.Type)
	{
		case EMaterialPropertyType::Numbers:
		case EMaterialPropertyType::Color:
			Result["Type"] = Type.Type == EMaterialPropertyType::Color ? "Color" : "Numbers";
			Result["Count"] = Type.NumComponents;
			Result["Default"] = WriteNumbers(Type.Default, Type.NumComponents);
			break;
		case EMaterialPropertyType::Bool:
			Result["Type"] = "Bool";
			Result["Default"] = Type.Default.x != 0.0f;
			break;
		case EMaterialPropertyType::Choice:
		{
			Result["Type"] = "Choice";
			FJson Choices = FJson::array();
			for (std::string_view Rest = Type.Choices; !Rest.empty();)
			{
				const size_t End = std::min(Rest.find(','), Rest.size());
				Choices.push_back(std::string(Rest.substr(0, End)));
				Rest.remove_prefix(std::min(End + 1, Rest.size()));
			}
			Result["Choices"] = std::move(Choices);
			break;
		}
		case EMaterialPropertyType::Text:
			Result["Type"] = "Text";
			break;
		case EMaterialPropertyType::Texture:
			Result["Type"] = "Texture";
			break;
	}
	Result["Description"] = Type.Tooltip;
	return Result;
}

FJson DescribeNode(const FMaterialNodeType& Type)
{
	FJson Result{{"Type", Type.Name}, {"Category", Type.Category}, {"Description", Type.Tooltip}};
	for (const FMaterialInputType& Input : Type.Inputs)
	{
		FJson Described{{"Name", Input.Name}, {"Count", WriteCount(Input.NumComponents)}};
		Described["Default"] = Input.DefaultName != nullptr ? FJson(Input.DefaultName) : FJson(Input.Default);
		Result["Inputs"].push_back(std::move(Described));
	}
	for (const FMaterialOutputType& Output : Type.Outputs)
	{
		Result["Outputs"].push_back({{"Name", Output.Name}, {"Count", WriteCount(Output.NumComponents)}});
	}
	for (const FMaterialPropertyType& Property : Type.Properties)
	{
		Result["Properties"].push_back(DescribeProperty(Property));
	}
	return Result;
}

/** What children can change of a material, with the values it has. */
FJson DescribeParameters(const FMaterialInstance& Instance)
{
	FJson Result = FJson::object();
	for (size_t Index = 0; Index < Instance.Values.size(); ++Index)
	{
		const FMaterialValue& Value = Instance.Material->Values[Index];
		if (!Value.Name.empty())
		{
			Result[Value.Name] = WriteNumbers(Instance.Values[Index], Value.NumComponents);
		}
	}
	for (size_t Index = 0; Index < Instance.Textures.size(); ++Index)
	{
		const FMaterialTexture& Texture = Instance.Material->Textures[Index];
		if (!Texture.Name.empty())
		{
			Result[Texture.Name] = Instance.Textures[Index];
		}
	}
	return Result;
}

bool ReadMaterialPath(FAgentCall& Call, std::string& OutReference)
{
	std::string Path;
	if (!ReadString(Call, "Path", Path, true))
	{
		return false;
	}
	const std::optional<std::string> Reference = FAssetManager::NormalizeReference(Path);
	if (!Reference || !IsMaterialFileName(*Reference))
	{
		return Call.Fail("\"" + Path + "\" is not the path of a " + MaterialFileSuffix + " file inside the project");
	}
	OutReference = *Reference;
	return true;
}

/**
 * The material that a document makes, as the file that it is for. Without one, with the call's error set, if it
 * cannot be used.
 */
FMaterialInstance
MakeMaterial(FAgentCall& Call, FEditor& Editor, const std::string& Reference, const FMaterialDocument& Document)
{
	FMaterialCompiler& Compiler = Editor.GetMaterials().GetCompiler();
	if (const FMaterialGraph* const Graph = std::get_if<FMaterialGraph>(&Document))
	{
		std::vector<FMaterialProblem> Problems;
		FMaterialInstance Instance(Compiler.Compile(*Graph, Problems));
		if (Instance.Material == nullptr)
		{
			Call.Fail("It cannot be compiled: " + JoinMaterialProblems(Problems));
			return {};
		}
		for (const FMaterialProblem& Problem : Problems)
		{
			Call.Warnings.push_back(Problem.Message);
		}
		return Instance;
	}
	const FMaterialChild& Child = std::get<FMaterialChild>(Document);
	FMaterialLoadResult Parent =
		LoadMaterial(Editor.GetAssets().GetProjectRoot(), Child.Parent, Editor.GetMaterials().GetSource());
	if (std::find(Parent.Files.begin(), Parent.Files.end(), Reference) != Parent.Files.end())
	{
		Call.Fail("Its parent \"" + Child.Parent + "\" is a child of it");
		return {};
	}
	if (Parent.Instance.Material == nullptr)
	{
		Call.Fail("Its parent \"" + Child.Parent + "\" cannot be used: " + Parent.Error);
		return {};
	}
	Parent.Instance.Apply(Child.Parameters, Call.Warnings);
	return std::move(Parent.Instance);
}
} // namespace

// ---- Commands: materials ----

void FAgentApi::AddMaterialCommands()
{
	Add("ListMaterialNodes",
		"The nodes that the graph of a material can be made of (SaveMaterial), by category, with their inputs, outputs "
		"and properties, and Material, the node that everything leads to. Count is how many numbers flow, such as 3 "
		"for a colour; inputs that take Any all get as many as the largest",
		Arguments({{"Category", Property("string", "Only those of this category, such as \"Math\"")}}),
		false,
		[](FAgentCall& Call)
		{
			std::string Category;
			if (!ReadString(Call, "Category", Category, false))
			{
				return false;
			}
			FJson Nodes = FJson::array();
			for (const FMaterialNodeType& Type : GetMaterialNodeTypes())
			{
				if (Category.empty() || Category == Type.Category)
				{
					Nodes.push_back(DescribeNode(Type));
				}
			}
			if (Nodes.empty())
			{
				return Call.Fail("There is no category \"" + Category + "\"");
			}
			if (Category.empty())
			{
				Call.Result["Material"] = DescribeNode(GetMaterialSurfaceType())["Inputs"];
			}
			Call.Result["Nodes"] = std::move(Nodes);
			return true;
		});

	Add("GetMaterial",
		"Reads a material of the project: its document, as SaveMaterial takes it, and its parameters, which children "
		"can change, with the values it has",
		Arguments({{"Path", Property("string", "The file, relative to the project folder")}}, {"Path"}),
		false,
		[this](FAgentCall& Call)
		{
			std::string Reference;
			if (!ReadMaterialPath(Call, Reference))
			{
				return false;
			}
			std::string Error;
			const std::optional<FMaterialDocument> Document =
				LoadMaterialDocument(ResolvePath(Reference), Call.Warnings, Error);
			if (!Document)
			{
				return Call.Fail("Cannot read \"" + Reference + "\": " + Error);
			}
			// One that does not compile can be read all the same, to be put right.
			FAgentCall Made(Call.Args);
			const FMaterialInstance Instance = MakeMaterial(Made, Editor, Reference, *Document);
			Call.Warnings.insert(Call.Warnings.end(), Made.Warnings.begin(), Made.Warnings.end());
			if (Instance.Material == nullptr)
			{
				Call.Warnings.push_back(Made.Error);
			}
			Call.Result["Material"] = WriteMaterialDocument(*Document);
			Call.Result["Parameters"] = DescribeParameters(Instance);
			return true;
		});

	Add("SaveMaterial",
		"Writes a material file (folders are created), in place of the one that is there, for the Material property "
		"of MeshRenderer components; meshes that have it follow at once. Nothing is written if it cannot be compiled. "
		"It is a graph of nodes, such as "
		"{\"AlphaMode\": \"Opaque\", \"Shading\": \"DefaultLit\", \"TwoSided\": false, \"AlphaCutoff\": 0.5, "
		"\"Material\": {\"Inputs\": {\"BaseColor\": \"2.RGB\", \"Roughness\": 0.4}}, \"Nodes\": ["
		"{\"Id\": 1, \"Type\": \"TextureCoordinate\", \"UTiling\": 4, \"VTiling\": 4}, "
		"{\"Id\": 2, \"Type\": \"TextureSample\", \"Texture\": \"Textures/Bricks.png\", \"Inputs\": {\"UV\": \"1\"}}"
		"]}: an input is \"node\" or \"node.output\" that is connected to it, or numbers (ListMaterialNodes has all "
		"nodes; without a Position [x, y] they are arranged for the Material Editor). Or it is a child of another "
		"material, with "
		"other values for its parameters: {\"Parent\": \"Materials/Brick.material\", \"Parameters\": {\"Tint\": "
		"[1, 0.5, 0.4, 1]}}",
		Arguments({{"Path",
					Property("string",
							 "Where to save, relative to the project folder, such as \"Materials/Brick.material\"")},
				   {"Material", Property("object", "The graph or the child")}},
				  {"Path", "Material"}),
		false,
		[this](FAgentCall& Call)
		{
			std::string Reference;
			if (!ReadMaterialPath(Call, Reference))
			{
				return false;
			}
			const FJson* const Given = FindArgument(Call.Args, "Material");
			if (Given == nullptr || !Given->is_object())
			{
				return Call.Fail("\"Material\" must be an object");
			}
			FJson Json{{"Format", MaterialFormat}, {"Version", MaterialVersion}};
			Json.update(*Given);
			std::string Error;
			const std::optional<FMaterialDocument> Document = ReadMaterialDocument(Json, Call.Warnings, Error);
			if (!Document)
			{
				return Call.Fail("\"Material\": " + Error);
			}
			const FMaterialInstance Instance = MakeMaterial(Call, Editor, Reference, *Document);
			if (Instance.Material == nullptr)
			{
				return false;
			}
			const std::filesystem::path File = ResolvePath(Reference);
			std::error_code FolderError;
			std::filesystem::create_directories(File.parent_path(), FolderError);
			if (FolderError || !SaveJsonFile(File, WriteMaterialDocument(*Document)))
			{
				return Call.Fail("Cannot write \"" + PathToUtf8(File) + "\"");
			}
			Editor.GetMaterials().Refresh(Editor.GetAssets(), Editor.GetRenderer(), Reference);
			Editor.GetContentBrowser().Refresh();
			Call.Result["Material"] = Reference;
			Call.Result["Parameters"] = DescribeParameters(Instance);
			return true;
		});
}
