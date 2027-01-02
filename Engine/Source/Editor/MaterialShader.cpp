#include "Editor/MaterialShader.h"

#include "Core/Hash.h"
#include "Graphics/MaterialInterface.h"

#include <algorithm>
#include <map>
#include <set>
#include <string_view>
#include <utility>

namespace
{
constexpr const char* TypeNames[] = {"", "float", "vec2", "vec3", "vec4"};
constexpr const char* Swizzles[] = {"", ".x", ".xy", ".xyz", ""};

/** Shader code for some numbers. */
struct FExpression
{
	std::string Code;
	/** 0 if there was a problem. */
	uint32 NumComponents = 0;
};

/** What of a graph has a place of its own in memory: a node's property or input. */
using FPlace = std::pair<uint32, std::string>;

std::string CountNumbers(uint32 Count)
{
	return Count == 1 ? "1 number" : std::to_string(Count) + " numbers";
}

/** Text as it can stand in a comment of a shader. */
std::string MakeComment(std::string_view Text)
{
	std::string Comment(Text);
	for (char& Letter : Comment)
	{
		const bool bPlain = Letter >= ' ' && Letter <= '~' && Letter != '\\';
		Letter = bPlain ? Letter : '_';
	}
	return Comment;
}

/** The inputs of the Material node that a graph with these settings uses. */
std::vector<const FMaterialInputType*> GetUsedInputs(const FMaterialGraph& Graph)
{
	std::vector<const FMaterialInputType*> Used;
	for (const FMaterialInputType& Input : GetMaterialSurfaceType().Inputs)
	{
		if (IsMaterialInputUsed(Graph, Input.Name))
		{
			Used.push_back(&Input);
		}
	}
	return Used;
}

/** Puts the text of included files where they are included, each once. */
class FIncluder
{
public:
	std::string Expand(std::string_view Text)
	{
		std::string Expanded;
		while (!Text.empty())
		{
			const size_t End = std::min(Text.find('\n'), Text.size() - 1) + 1;
			const std::string_view Line = Text.substr(0, End);
			Text.remove_prefix(End);
			constexpr std::string_view Directive = "#include \"";
			if (!Line.starts_with(Directive))
			{
				Expanded += Line;
				continue;
			}
			const std::string_view Name =
				Line.substr(Directive.size(), Line.find('"', Directive.size()) - Directive.size());
			const FShaderInclude* const Include = FindMaterialInclude(Name);
			if (Include != nullptr && Included.insert(Name).second)
			{
				Expanded += Expand(Include->Text);
				Expanded += '\n';
			}
		}
		return Expanded;
	}

private:
	std::set<std::string_view> Included;
};

/** The numbers and textures of a graph, and where they are in memory. */
class FMaterialTable
{
public:
	FMaterialTable(const FMaterialGraph& InGraph,
				   FCompiledMaterial& InMaterial,
				   std::vector<FMaterialProblem>& InProblems)
		: Graph(InGraph), Material(InMaterial), Problems(InProblems)
	{
		std::set<uint32> Found;
		for (const FMaterialInputType* Input : GetUsedInputs(Graph))
		{
			const auto Connected = Graph.Surface.Inputs.find(Input->Name);
			if (Connected != Graph.Surface.Inputs.end() && Connected->second.Node != 0)
			{
				AddNodes(Connected->second.Node, Found);
			}
		}
		for (const uint32 Id : Found)
		{
			AddParameters(*Graph.FindNode(Id));
		}
		for (const uint32 Id : Found)
		{
			AddConstants(*Graph.FindNode(Id));
		}
		AddInputs(Graph.Surface);
	}

	/** Shader code for a property's or an input's numbers. */
	std::string GetValue(const FPlace& Place, uint32 NumComponents, const glm::vec4& Numbers) const
	{
		const auto Found = ValuePlaces.find(Place);
		if (Found != ValuePlaces.end())
		{
			return "MaterialValues[" + std::to_string(Found->second) + "]" + Swizzles[NumComponents];
		}
		// There was no more room for it.
		std::string Code = NumComponents == 1 ? "" : std::string(TypeNames[NumComponents]) + "(";
		for (uint32 Index = 0; Index < NumComponents; ++Index)
		{
			Code += (Index == 0 ? "" : ", ") + WriteJson(FJson(Numbers[static_cast<glm::length_t>(Index)]), false);
			Code += Code.find_first_of(".e", Code.rfind(' ') + 1) == std::string::npos ? ".0" : "";
		}
		return Code + (NumComponents == 1 ? "" : ")");
	}

	std::string GetTexture(uint32 Node) const
	{
		const auto Found = TexturePlaces.find(Node);
		return "MaterialTexture" + std::to_string(Found != TexturePlaces.end() ? Found->second : 0);
	}

private:
	void AddNodes(uint32 Id, std::set<uint32>& OutNodes) const
	{
		std::vector<uint32> Open = {Id};
		while (!Open.empty())
		{
			const FMaterialNode* const Node = Graph.FindNode(Open.back());
			Open.pop_back();
			if (Node == nullptr || !OutNodes.insert(Node->Id).second)
			{
				continue;
			}
			for (const auto& [Name, Input] : Node->Inputs)
			{
				if (Input.Node != 0)
				{
					Open.push_back(Input.Node);
				}
			}
		}
	}

	void Say(const FMaterialNode& Node, const std::string& What)
	{
		Problems.push_back({Node.Id, Node.Describe() + What});
	}

	/** What children can change: first, since all of it needs a place. */
	void AddParameters(const FMaterialNode& Node)
	{
		const bool bNamed = Node.Type->FindProperty("Name") != nullptr;
		const std::string Name = bNamed ? Node.GetText("Name") : std::string();
		const FMaterialPropertyType* const Value = bNamed ? Node.Type->FindProperty("Value") : nullptr;
		if (Node.Type->FindProperty("Texture") != nullptr)
		{
			AddTexture(Node, Name);
		}
		else if (Value != nullptr && Name.empty())
		{
			Say(Node, " needs a Name");
		}
		else if (Value != nullptr)
		{
			const FMaterialValue* const Known = Material.FindValue(Name);
			if (Material.FindTexture(Name) != nullptr ||
				(Known != nullptr && Known->NumComponents != Value->NumComponents))
			{
				Say(Node, ": there is a parameter of another kind with its name");
				return;
			}
			if (Known == nullptr && Material.Values.size() >= MaxMaterialValues)
			{
				Say(Node, " is one parameter too many: there can be " + std::to_string(MaxMaterialValues));
				return;
			}
			const size_t Index =
				Known != nullptr ? static_cast<size_t>(Known - Material.Values.data()) : Material.Values.size();
			if (Known == nullptr)
			{
				Material.Values.push_back({Name, Value->NumComponents, Node.GetNumbers("Value")});
			}
			ValuePlaces[{Node.Id, "Value"}] = Index;
		}
	}

	void AddTexture(const FMaterialNode& Node, const std::string& Name)
	{
		const std::string Kind = Node.GetText("Kind");
		const FMaterialTexture Texture{Name,
									   Node.GetText("Texture"),
									   Kind == "Normal" ? EMaterialTextureKind::Normal
									   : Kind == "Data" ? EMaterialTextureKind::Data
														: EMaterialTextureKind::Color};
		std::vector<FMaterialTexture>& Textures = Material.Textures;
		const FMaterialTexture* const Known = Material.FindTexture(Name);
		if (Material.FindValue(Name) != nullptr || (Known != nullptr && Known->Kind != Texture.Kind))
		{
			Say(Node, ": there is a parameter of another kind with its name");
			return;
		}
		// Nodes that show the same image share it.
		const auto Same = Known != nullptr ? Textures.begin() + (Known - Textures.data())
										   : std::find(Textures.begin(), Textures.end(), Texture);
		TexturePlaces[Node.Id] = static_cast<size_t>(Same - Textures.begin());
		if (Same == Textures.end())
		{
			if (Textures.size() >= MaxMaterialTextures)
			{
				Say(Node, " is one texture too many: there can be " + std::to_string(MaxMaterialTextures));
				return;
			}
			Textures.push_back(Texture);
		}
	}

	void AddPlace(const FPlace& Place, uint32 NumComponents, const glm::vec4& Numbers)
	{
		if (!ValuePlaces.contains(Place) && Material.Values.size() < MaxMaterialValues)
		{
			ValuePlaces[Place] = Material.Values.size();
			Material.Values.push_back({"", NumComponents, Numbers});
		}
	}

	/** Everything else that is made of numbers, as far as there is room, so that it can change without compiling. */
	void AddConstants(const FMaterialNode& Node)
	{
		for (const FMaterialPropertyType& Property : Node.Type->Properties)
		{
			if (!Property.bCompiledIn &&
				(Property.Type == EMaterialPropertyType::Numbers || Property.Type == EMaterialPropertyType::Color))
			{
				AddPlace({Node.Id, Property.Name}, Property.NumComponents, Node.GetNumbers(Property.Name));
			}
		}
		AddInputs(Node);
	}

	void AddInputs(const FMaterialNode& Node)
	{
		for (const auto& [Name, Input] : Node.Inputs)
		{
			if (Input.Node == 0 && Input.NumComponents != 0 && (Node.Id != 0 || IsMaterialInputUsed(Graph, Name)))
			{
				AddPlace({Node.Id, Name}, Input.NumComponents, Input.Numbers);
			}
		}
	}

	const FMaterialGraph& Graph;
	FCompiledMaterial& Material;
	std::vector<FMaterialProblem>& Problems;
	std::map<FPlace, size_t> ValuePlaces;
	std::map<uint32, size_t> TexturePlaces;
};

/** Writes the body of a function that works out inputs of the Material node. */
class FFunctionWriter
{
public:
	FFunctionWriter(const FMaterialGraph& InGraph,
					const FMaterialTable& InTable,
					std::vector<FMaterialProblem>& InProblems)
		: Graph(InGraph), Table(InTable), Problems(InProblems)
	{
	}

	/** The code for an input of the Material node. */
	std::string GetSurfaceInput(const FMaterialInputType& Input)
	{
		return Convert(GetInput(Graph.Surface, Input), Input.NumComponents, Graph.Surface, Input.Name);
	}

	/** What has to come before it. */
	const std::string& GetStatements() const { return Statements; }

private:
	struct FNodeState
	{
		std::map<std::string, std::string, std::less<>> Inputs;
		std::map<std::string, FExpression, std::less<>> Outputs;
		/** Of the inputs that take any number. */
		uint32 NumComponents = 1;
		bool bFailed = false;
	};

	void Say(const FMaterialNode& Node, const std::string& What)
	{
		const FMaterialProblem Problem{Node.Id, Node.Describe() + What};
		if (std::find(Problems.begin(), Problems.end(), Problem) == Problems.end())
		{
			Problems.push_back(Problem);
		}
	}

	FExpression GetInput(const FMaterialNode& Node, const FMaterialInputType& Type)
	{
		const auto Found = Node.Inputs.find(Type.Name);
		if (Found != Node.Inputs.end() && Found->second.Node != 0)
		{
			return GetOutput(*Graph.FindNode(Found->second.Node), Found->second.Output);
		}
		if (Found != Node.Inputs.end() && Found->second.NumComponents != 0)
		{
			const FMaterialInput& Input = Found->second;
			return {Table.GetValue({Node.Id, Type.Name}, Input.NumComponents, Input.Numbers), Input.NumComponents};
		}
		if (Type.DefaultCode != nullptr)
		{
			return {Type.DefaultCode, Type.NumComponents};
		}
		const std::string Number = WriteJson(FJson(Type.Default), false);
		return {Number, 1};
	}

	/** Numbers as the input of a node takes them. */
	std::string Convert(const FExpression& From, uint32 Wanted, const FMaterialNode& Node, const char* Input)
	{
		if (From.NumComponents == Wanted || From.NumComponents == 0)
		{
			return From.Code;
		}
		if (From.NumComponents == 1)
		{
			return std::string(TypeNames[Wanted]) + "(" + From.Code + ")";
		}
		if (From.NumComponents == 4 && Wanted == 3)
		{
			return From.Code + ".rgb";
		}
		if (From.NumComponents == 3 && Wanted == 4)
		{
			return "vec4(" + From.Code + ", 1.0)";
		}
		Say(Node,
			std::string(": its input '") + Input + "' takes " + CountNumbers(Wanted) + ", but gets " +
				CountNumbers(From.NumComponents) +
				(Wanted == 1 ? ". Connect one of them, such as R, or a Component Mask"
							 : ". A Component Mask or an Append Vector makes them fit"));
		return From.Code;
	}

	FNodeState& Prepare(const FMaterialNode& Node)
	{
		const auto Known = States.find(Node.Id);
		if (Known != States.end())
		{
			return Known->second;
		}
		std::vector<FExpression> Inputs;
		bool bFailed = false;
		uint32 Smallest = 4;
		uint32 Largest = 1;
		for (const FMaterialInputType& Type : Node.Type->Inputs)
		{
			const FExpression& Input = Inputs.emplace_back(GetInput(Node, Type));
			bFailed = bFailed || Input.NumComponents == 0;
			if (Type.NumComponents == 0 && Input.NumComponents > 1)
			{
				Smallest = std::min(Smallest, Input.NumComponents);
				Largest = std::max(Largest, Input.NumComponents);
			}
		}
		FNodeState& State = States[Node.Id];
		State.bFailed = bFailed;
		// Colours with and without alpha go together.
		State.NumComponents = std::min(Smallest, Largest);
		const bool bKeepsSizes = Node.Type->Name == std::string_view("AppendVector");
		if (!bKeepsSizes && Smallest < Largest && !(Smallest == 3 && Largest == 4))
		{
			Say(Node,
				" gets " + std::to_string(Smallest) + " numbers and " + std::to_string(Largest) +
					", which do not go together. A Component Mask or an Append Vector makes them fit");
			State.bFailed = true;
		}
		Statements += "\t// " + MakeComment(Node.Describe()) + "\n";
		for (size_t Index = 0; Index < Inputs.size() && !State.bFailed; ++Index)
		{
			const FMaterialInputType& Type = Node.Type->Inputs[Index];
			const uint32 Wanted = bKeepsSizes				? Inputs[Index].NumComponents
								  : Type.NumComponents != 0 ? Type.NumComponents
															: State.NumComponents;
			State.Inputs[Type.Name] = Convert(Inputs[Index], Wanted, Node, Type.Name);
		}
		if (bKeepsSizes && !State.bFailed)
		{
			State.NumComponents = Inputs[0].NumComponents + Inputs[1].NumComponents;
			if (State.NumComponents > 4)
			{
				Say(Node, " makes more than 4 numbers");
				State.bFailed = true;
			}
		}
		if (Node.Type->Setup != nullptr && !State.bFailed)
		{
			Statements += "\tconst " + Fill(Node, State, Node.Type->Setup) + "\n";
		}
		return State;
	}

	/** Code with everything in braces replaced. */
	std::string Fill(const FMaterialNode& Node, const FNodeState& State, std::string_view Code) const
	{
		std::string Filled;
		while (!Code.empty())
		{
			const size_t Begin = std::min(Code.find('{'), Code.size());
			Filled += Code.substr(0, Begin);
			Code.remove_prefix(Begin);
			if (Code.empty())
			{
				break;
			}
			const size_t End = Code.find('}');
			Filled += GetFilling(Node, State, Code.substr(1, End - 1));
			Code.remove_prefix(End + 1);
		}
		return Filled;
	}

	std::string GetFilling(const FMaterialNode& Node, const FNodeState& State, std::string_view Name) const
	{
		if (Name == "Node")
		{
			return "N" + std::to_string(Node.Id);
		}
		const auto Input = State.Inputs.find(Name);
		if (Input != State.Inputs.end())
		{
			return Input->second;
		}
		const FMaterialPropertyType* const Property = Node.Type->FindProperty(Name);
		if (Property == nullptr)
		{
			return std::string();
		}
		switch (Property->Type)
		{
			case EMaterialPropertyType::Numbers:
			case EMaterialPropertyType::Color:
				return Table.GetValue(
					{Node.Id, Property->Name}, Property->NumComponents, Node.GetNumbers(Property->Name));
			case EMaterialPropertyType::Texture:
				return Table.GetTexture(Node.Id);
			case EMaterialPropertyType::Bool:
			case EMaterialPropertyType::Choice:
			case EMaterialPropertyType::Text:
				break;
		}
		return Node.GetText(Property->Name);
	}

	/** Those of its inputs' numbers that a Component Mask lets through. */
	FExpression MakeMask(const FMaterialNode& Node, const FNodeState& State)
	{
		std::string Letters;
		constexpr const char* Names[] = {"R", "G", "B", "A"};
		for (uint32 Index = 0; Index < 4; ++Index)
		{
			if (Node.GetNumbers(Names[Index]).x == 0.0f)
			{
				continue;
			}
			if (Index >= State.NumComponents)
			{
				Say(Node, " gets " + CountNumbers(State.NumComponents) + ", so there is no " + Names[Index]);
				return {};
			}
			Letters += "rgba"[Index];
		}
		if (Letters.empty())
		{
			Say(Node, " lets nothing through: choose R, G, B or A");
			return {};
		}
		const std::string& Value = State.Inputs.at("Value");
		return {State.NumComponents == 1 ? Value : Value + "." + Letters, static_cast<uint32>(Letters.size())};
	}

	FExpression GetOutput(const FMaterialNode& Node, const std::string& Name)
	{
		FNodeState& State = Prepare(Node);
		const auto Known = State.Outputs.find(Name);
		if (Known != State.Outputs.end())
		{
			return Known->second;
		}
		const FMaterialOutputType* const Type = Node.Type->FindOutput(Name);
		FExpression Output;
		if (Type != nullptr && !State.bFailed)
		{
			const std::string_view TypeName = Node.Type->Name;
			if (TypeName == "ComponentMask")
			{
				Output = MakeMask(Node, State);
			}
			else if (TypeName == "AppendVector")
			{
				Output = {std::string(TypeNames[State.NumComponents]) + "(" + State.Inputs.at("A") + ", " +
							  State.Inputs.at("B") + ")",
						  State.NumComponents};
			}
			else
			{
				Output = {Fill(Node, State, Type->Code),
						  Type->NumComponents != 0 ? Type->NumComponents : State.NumComponents};
			}
		}
		// What a Setup made has a name already.
		if (Output.NumComponents != 0 && Node.Type->Setup == nullptr)
		{
			const std::string Variable = "N" + std::to_string(Node.Id) + "_" + Name;
			Statements += std::string("\tconst ") + TypeNames[Output.NumComponents] + " " + Variable + " = " +
						  Output.Code + ";\n";
			Output.Code = Variable;
		}
		State.Outputs[Name] = Output;
		return Output;
	}

	const FMaterialGraph& Graph;
	const FMaterialTable& Table;
	std::vector<FMaterialProblem>& Problems;
	/** References to them stay valid. */
	std::map<uint32, FNodeState> States;
	std::string Statements;
};

std::string MakeHeader(const FCompiledMaterial& Material, std::span<const char* const> Includes)
{
	std::string Code = "#version 450\n";
	Code += Material.Shading == EMaterialShading::Unlit ? "#define MATERIAL_UNLIT\n" : "";
	for (const char* Include : Includes)
	{
		Code += std::string("#include \"") + Include + "\"\n";
	}
	for (size_t Index = 0; Index < Material.Textures.size(); ++Index)
	{
		Code += "layout(set = 1, binding = " + std::to_string(16 + Index) + ") uniform texture2D MaterialTexture" +
				std::to_string(Index) + ";\n";
	}
	return Code;
}
} // namespace

bool IsMaterialInputUsed(const FMaterialGraph& Graph, std::string_view Input)
{
	if (Input == "Opacity")
	{
		return Graph.AlphaMode != EAlphaMode::Opaque;
	}
	return Graph.Shading != EMaterialShading::Unlit || Input == "EmissiveColor";
}

std::optional<FMaterialSource> MakeMaterialSource(const FMaterialGraph& Graph,
												  std::vector<FMaterialProblem>& OutProblems)
{
	FMaterialSource Source;
	FCompiledMaterial& Material = Source.Material;
	Material.AlphaMode = Graph.AlphaMode;
	Material.Shading = Graph.Shading;
	Material.AlphaCutoff = Graph.AlphaCutoff;
	Material.bTwoSided = Graph.bTwoSided;
	Material.InterfaceId = GetMaterialInterfaceId();

	std::vector<FMaterialProblem> Problems;
	const FMaterialTable Table(Graph, Material, Problems);

	FFunctionWriter Look(Graph, Table, Problems);
	std::string Assignments;
	for (const FMaterialInputType& Input : GetMaterialSurfaceType().Inputs)
	{
		std::string Value = Input.DefaultCode != nullptr ? Input.DefaultCode
														 : std::string(TypeNames[Input.NumComponents]) + "(" +
															   WriteJson(FJson(Input.Default), false) + ")";
		if (IsMaterialInputUsed(Graph, Input.Name))
		{
			Value = Look.GetSurfaceInput(Input);
		}
		Assignments += std::string("\tLook.") + Input.Name + " = " + Value + ";\n";
	}
	constexpr const char* ColorIncludes[] = {"Coverage.glsl", "Object.glsl", "Lighting.glsl", "MaterialNodes.glsl"};
	const std::string Color = MakeHeader(Material, ColorIncludes) + "FMaterialLook GetLook()\n{\n" +
							  Look.GetStatements() + "\tFMaterialLook Look;\n" + Assignments +
							  "\treturn Look;\n}\n#include \"MaterialColor.glsl\"\n";
	Source.Shaders[static_cast<size_t>(EMaterialShader::Color)] = FIncluder().Expand(Color);

	if (Graph.AlphaMode != EAlphaMode::Opaque)
	{
		FFunctionWriter Opacity(Graph, Table, Problems);
		const std::string Value = Opacity.GetSurfaceInput(*GetMaterialSurfaceType().FindInput("Opacity"));
		constexpr const char* AlphaIncludes[] = {"Coverage.glsl", "Object.glsl", "View.glsl", "MaterialNodes.glsl"};
		const std::string Alpha = "float GetOpacity()\n{\n" + Opacity.GetStatements() + "\treturn " + Value +
								  ";\n}\n#include \"MaterialAlpha.glsl\"\n";
		const auto AddShader = [&](EMaterialShader Shader, const char* Define)
		{
			Source.Shaders[static_cast<size_t>(Shader)] =
				FIncluder().Expand(MakeHeader(Material, AlphaIncludes) + Define + Alpha);
		};
		AddShader(EMaterialShader::AlphaTest, "");
		AddShader(EMaterialShader::Pick, "#define MATERIAL_PICK\n");
		AddShader(EMaterialShader::OutlineMask, "#define MATERIAL_OUTLINE\n");
	}

	const bool bFailed = !Problems.empty();
	OutProblems.insert(OutProblems.end(), Problems.begin(), Problems.end());
	if (bFailed)
	{
		return std::nullopt;
	}
	FTextHash Hash;
	for (const std::string& Shader : Source.Shaders)
	{
		Hash.Add(Shader);
	}
	Material.SourceId = Hash.Get();
	return Source;
}
