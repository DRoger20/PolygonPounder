#include "Core/PathUtf8.h"
#include "Editor/MaterialCompiler.h"
#include "Editor/MaterialShader.h"
#include "Graphics/MaterialInterface.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <future>
#include <string>
#include <system_error>

// Compiles materials with the program that the engine's shaders were compiled with.

namespace
{
struct FCompilerProject
{
	std::filesystem::path Root = std::filesystem::temp_directory_path() / "pp_material_compiler";
	FMaterialCompiler Compiler{Root, PP_SHADER_COMPILER};

	FCompilerProject() { std::filesystem::remove_all(Root); }
	~FCompilerProject()
	{
		std::error_code Error;
		std::filesystem::remove_all(Root, Error);
	}
	FCompilerProject(const FCompilerProject&) = delete;
	FCompilerProject& operator=(const FCompilerProject&) = delete;

	void Write(const std::string& File, const std::string& Text) const
	{
		std::filesystem::create_directories((Root / File).parent_path());
		std::ofstream(Root / File) << Text;
	}
	size_t CountWorkFiles() const
	{
		size_t Count = 0;
		std::error_code Error;
		for (std::filesystem::directory_iterator It(Root / CompiledMaterialsFolder / "Work", Error), End;
			 !Error && It != End;
			 It.increment(Error))
		{
			++Count;
		}
		return Count;
	}
};

std::string MakeDocument(const std::string& Rest)
{
	return R"({ "Format": "PolygonPounderMaterial", "Version": 1, )" + Rest + " }";
}

FMaterialGraph ReadGraph(const std::string& Rest)
{
	std::vector<std::string> Warnings;
	std::string Error;
	std::optional<FMaterialGraph> Graph = ReadMaterialGraph(*ParseJson(MakeDocument(Rest)), Warnings, Error);
	REQUIRE_MESSAGE(Graph, Error);
	for (const std::string& Warning : Warnings)
	{
		FAIL_CHECK(Warning);
	}
	return std::move(*Graph);
}

/** The problems of a graph that cannot be compiled. */
std::vector<FMaterialProblem> GetProblems(const std::string& Rest)
{
	std::vector<FMaterialProblem> Problems;
	CHECK_FALSE(MakeMaterialSource(ReadGraph(Rest), Problems).has_value());
	return Problems;
}
} // namespace

TEST_CASE("Every node compiles, with each of its outputs, for surfaces of all kinds")
{
	FCompilerProject Project;
	// As many as can be in one graph, so that the compiler is not started for each.
	std::vector<FMaterialGraph> Graphs;
	FMaterialGraph Graph;
	uint32 Sum = 0;
	std::string Error;
	const auto Finish = [&]()
	{
		if (Sum != 0)
		{
			REQUIRE(Graph.Connect(Sum, "", 0, "EmissiveColor", Error));
			REQUIRE(Graph.Connect(Sum, "", 0, "Opacity", Error));
			Graphs.push_back(std::move(Graph));
		}
		Graph = FMaterialGraph();
		Graph.AlphaMode = static_cast<EAlphaMode>(Graphs.size() % 3);
		Graph.Shading = static_cast<EMaterialShading>(Graphs.size() % 2);
		Sum = 0;
	};
	uint32 NumTextures = 0;
	for (const FMaterialNodeType& Type : GetMaterialNodeTypes())
	{
		if (Sum != 0 && (Graph.Nodes.size() > 80 || NumTextures > 8))
		{
			Finish();
			NumTextures = 0;
		}
		const uint32 Node = Graph.AddNode(Type, glm::vec2(0.0f));
		if (Type.FindProperty("Name") != nullptr)
		{
			Graph.FindNode(Node)->Properties["Name"] = "P" + std::to_string(Node);
			++NumTextures;
		}
		if (Type.FindProperty("G") != nullptr)
		{
			// Nothing is connected to it, which is one number, its R.
			Graph.FindNode(Node)->Properties["G"] = glm::vec4(0.0f);
		}
		for (const FMaterialOutputType& Output : Type.Outputs)
		{
			// Whatever it gives, one number of it.
			const uint32 Parts = Graph.AddNode(*FindMaterialNodeType("BreakOutComponents"), glm::vec2(0.0f));
			REQUIRE(Graph.Connect(Node, Output.Name, Parts, "Value", Error));
			const uint32 Add = Graph.AddNode(*FindMaterialNodeType("Add"), glm::vec2(0.0f));
			REQUIRE(Graph.Connect(Parts, "R", Add, "A", Error));
			if (Sum != 0)
			{
				REQUIRE(Graph.Connect(Sum, "", Add, "B", Error));
			}
			Sum = Add;
		}
	}
	Finish();
	CHECK(Graphs.size() >= 3);
	std::vector<std::future<std::string>> Results;
	for (const FMaterialGraph& Compiled : Graphs)
	{
		Results.push_back(std::async(std::launch::async,
									 [&Project, &Compiled]()
									 {
										 std::vector<FMaterialProblem> Problems;
										 Project.Compiler.Compile(Compiled, Problems);
										 return JoinMaterialProblems(Problems);
									 }));
	}
	for (std::future<std::string>& Result : Results)
	{
		CHECK(Result.get() == "");
	}
	CHECK(Project.CountWorkFiles() == 0);
}

TEST_CASE("The inputs of nodes take what is connected to them as far as it makes sense")
{
	// A number for all components, a colour without its alpha, and solid where it has none.
	std::vector<FMaterialProblem> Problems;
	const std::optional<FMaterialSource> Source =
		MakeMaterialSource(ReadGraph(R"("Material": { "Inputs": { "BaseColor": "3", "EmissiveColor": "1" } }, "Nodes": [
			{ "Id": 1, "Type": "Constant", "Value": 2 },
			{ "Id": 2, "Type": "Constant4Vector" },
			{ "Id": 3, "Type": "Lerp", "Inputs": { "A": "2.RGBA", "B": "2.RGB", "Alpha": "1" } } ])"),
						   Problems);
	REQUIRE_MESSAGE(Source, JoinMaterialProblems(Problems));
	CHECK(Problems.empty());

	CHECK(GetProblems(R"("Material": { "Inputs": { "Roughness": "1" } }, "Nodes": [
			{ "Id": 1, "Type": "Constant3Vector" } ])") ==
		  std::vector<FMaterialProblem>{{0,
										 "The Material node: its input 'Roughness' takes 1 number, but gets 3 numbers. "
										 "Connect one of them, such as "
										 "R, or a Component Mask"}});
	CHECK(GetProblems(R"("Material": { "Inputs": { "BaseColor": "1" } }, "Nodes": [
			{ "Id": 1, "Type": "TextureCoordinate" } ])") ==
		  std::vector<FMaterialProblem>{
			  {0,
			   "The Material node: its input 'BaseColor' takes 3 numbers, but gets 2 numbers. A Component Mask or an "
			   "Append Vector makes them fit"}});
	CHECK(
		GetProblems(R"("Material": { "Inputs": { "BaseColor": "2" } }, "Nodes": [
			{ "Id": 1, "Type": "TextureCoordinate" },
			{ "Id": 2, "Type": "Add", "Inputs": { "A": "1", "B": [1, 2, 3] } } ])") ==
		std::vector<FMaterialProblem>{{2,
									   "Add (node 2) gets 2 numbers and 3, which do not go together. A Component Mask "
									   "or an Append Vector makes them fit"}});
	CHECK(GetProblems(R"("Material": { "Inputs": { "BaseColor": "2" } }, "Nodes": [
			{ "Id": 1, "Type": "TextureCoordinate" },
			{ "Id": 2, "Type": "ComponentMask", "B": true, "Inputs": { "Value": "1" } } ])") ==
		  std::vector<FMaterialProblem>{{2, "Component Mask (node 2) gets 2 numbers, so there is no B"}});
	CHECK(GetProblems(R"("Material": { "Inputs": { "BaseColor": "2" } }, "Nodes": [
			{ "Id": 2, "Type": "ComponentMask", "R": false, "G": false } ])")[0]
			  .Message == "Component Mask (node 2) lets nothing through: choose R, G, B or A");
	CHECK(GetProblems(R"("Material": { "Inputs": { "BaseColor": "2" } }, "Nodes": [
			{ "Id": 1, "Type": "Constant3Vector" },
			{ "Id": 2, "Type": "AppendVector", "Inputs": { "A": "1", "B": "1" } } ])")[0]
			  .Message == "Append Vector (node 2) makes more than 4 numbers");
	// What nobody asks for is no problem.
	CHECK(MakeMaterialSource(ReadGraph(R"("Shading": "Unlit", "Material": { "Inputs": { "Roughness": "1" } }, "Nodes": [
			{ "Id": 1, "Type": "Constant3Vector" }, { "Id": 2, "Type": "ScalarParameter" } ])"),
							 Problems)
			  .has_value());
}

TEST_CASE("Parameters come first, have names of their own, and there is room for so many")
{
	std::vector<FMaterialProblem> Problems;
	const std::optional<FMaterialSource> Source = MakeMaterialSource(
		ReadGraph(R"("Material": { "Inputs": { "BaseColor": "3", "Roughness": 0.25, "Metallic": "4" } }, "Nodes": [
			{ "Id": 1, "Type": "Constant", "Value": 2 },
			{ "Id": 2, "Type": "VectorParameter", "Name": "Tint", "Value": [1, 0, 0] },
			{ "Id": 3, "Type": "Multiply", "Inputs": { "A": "2", "B": "1" } },
			{ "Id": 4, "Type": "ScalarParameter", "Name": "Metal", "Value": 0.5 },
			{ "Id": 5, "Type": "ScalarParameter", "Name": "Unused" } ])"),
		Problems);
	REQUIRE_MESSAGE(Source, JoinMaterialProblems(Problems));
	const std::vector<FMaterialValue>& Values = Source->Material.Values;
	REQUIRE(Values.size() == 4);
	CHECK(Values[0].Name == "Tint");
	CHECK(Values[0].Default == glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
	CHECK(Values[1].Name == "Metal");
	CHECK(Values[2].Name.empty());
	CHECK(Values[2].Default.x == 2.0f);
	CHECK(Values[3].Default.x == 0.25f);

	const auto GetMessage = [](const std::string& Nodes)
	{
		return JoinMaterialProblems(
			GetProblems(R"("Material": { "Inputs": { "BaseColor": "9" } }, "Nodes": [ )" + Nodes + " ]"));
	};
	CHECK(GetMessage(R"({ "Id": 9, "Type": "ScalarParameter" })") == "Scalar Parameter (node 9) needs a Name");
	CHECK(GetMessage(R"({ "Id": 1, "Type": "ScalarParameter", "Name": "A" },
						{ "Id": 2, "Type": "TextureSample", "Name": "A" },
						{ "Id": 9, "Type": "Add", "Inputs": { "A": "1", "B": "2" } })") ==
		  "Texture Sample 'A' (node 2): there is a parameter of another kind with its name");

	std::string Many;
	for (int32 Index = 1; Index <= 13; ++Index)
	{
		const std::string Id = std::to_string(Index * 2 + 10);
		Many += R"({ "Id": )" + Id + R"(, "Type": "TextureSample", "Texture": ")" + Id + R"(.png" }, { "Id": )" +
				(Index == 13 ? "9" : std::to_string(Index * 2 + 11)) + R"(, "Type": "Add", "Inputs": { "A": ")" + Id +
				R"(" )" + (Index > 1 ? R"(, "B": ")" + std::to_string(Index * 2 + 9) + R"(")" : "") + " } }" +
				(Index == 13 ? "" : ", ");
	}
	CHECK(GetMessage(Many) == "Texture Sample (node 36) is one texture too many: there can be 12");
}

TEST_CASE("A material with more numbers than there is room for has the last ones in its code")
{
	FCompilerProject Project;
	std::string Nodes;
	for (int32 Index = 1; Index <= 70; ++Index)
	{
		const std::string Before = std::to_string(Index - 1);
		Nodes += std::string(Index == 1 ? "" : ", ") + R"({ "Id": )" + std::to_string(Index) +
				 R"(, "Type": "Add", "Inputs": { "A": )" + (Index == 1 ? "1" : "\"" + Before + "\"") +
				 R"(, "B": [0.001, 1e-9, 100000000] } })";
	}
	std::vector<FMaterialProblem> Problems;
	const std::shared_ptr<const FCompiledMaterial> Material = Project.Compiler.Compile(
		ReadGraph(R"("Material": { "Inputs": { "BaseColor": "70" } }, "Nodes": [ )" + Nodes + " ]"), Problems);
	REQUIRE_MESSAGE(Material != nullptr, JoinMaterialProblems(Problems));
	CHECK(Material->Values.size() == MaxMaterialValues);
}

TEST_CASE("Solid materials need one shader, others one for each pass")
{
	FCompilerProject Project;
	std::vector<FMaterialProblem> Problems;
	std::shared_ptr<const FCompiledMaterial> Material =
		Project.Compiler.Compile(ReadGraph(R"("TwoSided": true)"), Problems);
	REQUIRE_MESSAGE(Material != nullptr, JoinMaterialProblems(Problems));
	CHECK(Material->bTwoSided);
	CHECK_FALSE(Material->Shaders[0].empty());
	CHECK(Material->Shaders[1].empty());
	CHECK(Material->InterfaceId == GetMaterialInterfaceId());

	Material = Project.Compiler.Compile(ReadGraph(R"("AlphaMode": "Cutout", "AlphaCutoff": 0.75, "Shading": "Unlit")"),
										Problems);
	REQUIRE_MESSAGE(Material != nullptr, JoinMaterialProblems(Problems));
	CHECK(Material->AlphaCutoff == 0.75f);
	for (const std::vector<uint32>& Shader : Material->Shaders)
	{
		CHECK_FALSE(Shader.empty());
	}
}

TEST_CASE("Materials of the project are only compiled again when their code changes")
{
	FCompilerProject Project;
	const auto MakeText = [](const std::string& Roughness, const std::string& Color)
	{
		return MakeDocument(R"("Material": { "Inputs": { "Roughness": )" + Roughness +
							R"(, "BaseColor": "1" } }, "Nodes": [ { "Id": 1, "Type": ")" + Color + R"(" } ])");
	};
	const auto Load = [](FMaterialCompiler& Compiler, const std::string& Text)
	{
		std::string Error;
		const std::shared_ptr<const FCompiledMaterial> Material =
			Compiler.Load("Materials/Wall.material", *ParseJson(Text), Error);
		return std::pair(Material, Error);
	};
	const auto [First, FirstError] = Load(Project.Compiler, MakeText("0.5", "Constant3Vector"));
	REQUIRE_MESSAGE(First != nullptr, FirstError);
	const std::filesystem::path File = GetCompiledMaterialPath(Project.Root, "Materials/Wall.material");
	CHECK(std::filesystem::is_regular_file(File));

	// As it is in games, and in editors that have no compiler.
	FMaterialCompiler Without(Project.Root, "");
	CHECK_FALSE(Without.CanCompile());
	const auto [Same, SameError] = Load(Without, MakeText("0.5", "Constant3Vector"));
	REQUIRE_MESSAGE(Same != nullptr, SameError);
	CHECK(Same->Shaders == First->Shaders);
	const auto [Rough, RoughError] = Load(Without, MakeText("1", "Constant3Vector"));
	REQUIRE_MESSAGE(Rough != nullptr, RoughError);
	CHECK(Rough->SourceId == First->SourceId);
	std::string Error;
	const std::optional<FCompiledMaterial> OnDisk = LoadCompiledMaterial(File, Error);
	REQUIRE(OnDisk);
	CHECK(std::any_of(OnDisk->Values.begin(),
					  OnDisk->Values.end(),
					  [](const FMaterialValue& Value) { return Value.NumComponents == 1 && Value.Default.x == 1.0f; }));

	const auto [Other, OtherError] = Load(Without, MakeText("1", "ObjectColor"));
	CHECK(Other == nullptr);
	CHECK(OtherError == "it is not compiled, and there is no compiler for shaders (glslangValidator)");
	const auto [Compiled, CompiledError] = Load(Project.Compiler, MakeText("1", "ObjectColor"));
	REQUIRE_MESSAGE(Compiled != nullptr, CompiledError);
	CHECK(Compiled->SourceId != First->SourceId);

	// A file that is damaged is made again.
	std::ofstream(File, std::ios::binary | std::ios::trunc) << "PPSHADER";
	FMaterialCompiler Another(Project.Root, PP_SHADER_COMPILER);
	CHECK(Load(Another, MakeText("1", "ObjectColor")).first != nullptr);
	CHECK(LoadCompiledMaterial(File, Error).has_value());
	CHECK(Project.CountWorkFiles() == 0);
}

TEST_CASE("All materials of a project are compiled at once, and those that cannot be are named")
{
	FCompilerProject Project;
	Project.Write("Materials/Good.material", MakeDocument(R"("Shading": "Unlit")"));
	Project.Write("Materials/Child.material", MakeDocument(R"("Parent": "Materials/Good.material")"));
	Project.Write("Notes.txt", "no material");
	Project.Write(".hidden/Bad.material", "{");
	{
		CHECK(Project.Compiler.CompileAll() == std::vector<std::string>{});
	}
	CHECK(std::filesystem::is_regular_file(GetCompiledMaterialPath(Project.Root, "Materials/Good.material")));
	CHECK_FALSE(std::filesystem::exists(GetCompiledMaterialPath(Project.Root, "Materials/Child.material")));

	Project.Write("Bad.material", MakeDocument(R"("Material": { "Inputs": { "BaseColor": "1" } }, "Nodes": [
		{ "Id": 1, "Type": "ScalarParameter" } ])"));
	const std::vector<std::string> Errors = Project.Compiler.CompileAll();
	REQUIRE(Errors.size() == 1);
	CHECK(Errors[0] == "The material Bad.material cannot be used: Scalar Parameter (node 1) needs a Name");
}

TEST_CASE("A compiler that does not work is named")
{
	FCompilerProject Project;
	FMaterialCompiler Missing(Project.Root, PathToUtf8(Project.Root / "no-such-program"));
	std::vector<FMaterialProblem> Problems;
	CHECK(Missing.Compile(FMaterialGraph(), Problems) == nullptr);
	REQUIRE(Problems.size() == 1);
	CHECK(Problems[0].Message.starts_with("the compiler for shaders"));
	CHECK(Project.CountWorkFiles() == 0);
}
