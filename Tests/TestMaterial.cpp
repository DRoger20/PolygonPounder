#include "Core/AssetManager.h"
#include "Core/Material.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <system_error>

namespace
{
FCompiledMaterial MakeMaterial()
{
	FCompiledMaterial Material;
	Material.InterfaceId = 7;
	Material.SourceId = 0xFEDCBA9876543210u;
	Material.AlphaMode = EAlphaMode::Cutout;
	Material.Shading = EMaterialShading::Unlit;
	Material.AlphaCutoff = 0.25f;
	Material.bTwoSided = true;
	Material.Values = {{"Tint", 4, glm::vec4(1.0f, 0.5f, 0.25f, 1.0f)}, {"", 1, glm::vec4(3.0f, 0.0f, 0.0f, 0.0f)}};
	Material.Textures = {{"Bricks", "Textures/Bricks.png", EMaterialTextureKind::Color},
						 {"", "Textures/Bumps.png", EMaterialTextureKind::Normal}};
	Material.Shaders = {{{1, 2, 3}, {4, 5}, {6}, {7, 8, 9, 10}}};
	return Material;
}

/** A project in the system's temporary folder, whose graphs are all the same material. */
struct FMaterialProject
{
	std::filesystem::path Root = std::filesystem::temp_directory_path() / "pp_materials";
	std::vector<std::string> Compiled;

	FMaterialProject()
	{
		std::filesystem::remove_all(Root);
		Write("Brick.material", R"({ "Format": "PolygonPounderMaterial", "Version": 1 })");
	}
	~FMaterialProject()
	{
		std::error_code Error;
		std::filesystem::remove_all(Root, Error);
	}
	FMaterialProject(const FMaterialProject&) = delete;
	FMaterialProject& operator=(const FMaterialProject&) = delete;

	void Write(const std::string& File, const std::string& Text) const
	{
		std::filesystem::create_directories((Root / File).parent_path());
		std::ofstream(Root / File) << Text;
	}
	void WriteChild(const std::string& File, const std::string& Parent, const std::string& Parameters) const
	{
		Write(File,
			  R"({ "Format": "PolygonPounderMaterial", "Version": 1, "Parent": ")" + Parent + R"(", "Parameters": )" +
				  Parameters + " }");
	}

	FMaterialLoadResult Load(const std::string& Reference)
	{
		return LoadMaterial(Root,
							Reference,
							[this](std::string_view Graph, const FJson&, std::string&)
							{
								Compiled.emplace_back(Graph);
								return std::make_shared<const FCompiledMaterial>(MakeMaterial());
							});
	}
};
} // namespace

TEST_CASE("A compiled material is read as it was written")
{
	const FCompiledMaterial Material = MakeMaterial();
	const std::vector<uint8> Bytes = WriteCompiledMaterial(Material);
	std::string Error;
	const std::optional<FCompiledMaterial> Read = ReadCompiledMaterial(Bytes, Error);
	REQUIRE_MESSAGE(Read, Error);
	CHECK(Read->InterfaceId == 7);
	CHECK(Read->SourceId == 0xFEDCBA9876543210u);
	CHECK(Read->AlphaMode == EAlphaMode::Cutout);
	CHECK(Read->Shading == EMaterialShading::Unlit);
	CHECK(Read->AlphaCutoff == 0.25f);
	CHECK(Read->bTwoSided);
	REQUIRE(Read->Values.size() == 2);
	CHECK(Read->Values[0].Name == "Tint");
	CHECK(Read->Values[0].NumComponents == 4);
	CHECK(Read->Values[0].Default == glm::vec4(1.0f, 0.5f, 0.25f, 1.0f));
	CHECK(Read->Values[1].NumComponents == 1);
	CHECK(Read->Values[1].Default.x == 3.0f);
	CHECK(Read->Textures == Material.Textures);
	CHECK(Read->Shaders == Material.Shaders);
	CHECK(Read->FindValue("Tint") == &Read->Values[0]);
	CHECK(Read->FindTexture("Bricks") == &Read->Textures[0]);
	// Those without a name are nobody's to find.
	CHECK(Read->FindValue("") == nullptr);
	CHECK(Read->FindTexture("") == nullptr);
	CHECK(Read->FindValue("Bricks") == nullptr);
}

TEST_CASE("Files that are no compiled materials are refused, wherever they end")
{
	const std::vector<uint8> Bytes = WriteCompiledMaterial(MakeMaterial());
	std::string Error;
	for (size_t Size = 0; Size < Bytes.size(); ++Size)
	{
		Error.clear();
		CHECK_FALSE(ReadCompiledMaterial(std::span(Bytes).first(Size), Error).has_value());
		CHECK_FALSE(Error.empty());
	}
	std::vector<uint8> Wrong = Bytes;
	Wrong[0] = 'X';
	CHECK_FALSE(ReadCompiledMaterial(Wrong, Error).has_value());
	CHECK(Error == "it is no compiled material");
	Wrong = Bytes;
	Wrong[8] = 99;
	CHECK_FALSE(ReadCompiledMaterial(Wrong, Error).has_value());
	CHECK(Error == "it was compiled by another version of the engine");
	// Of more words than there are bytes, which is not to be tried.
	Wrong = Bytes;
	Wrong[Wrong.size() - 4 * 4 - 1] = 0x7F;
	CHECK_FALSE(ReadCompiledMaterial(Wrong, Error).has_value());
	CHECK(Error == "it ends too early");
	// A material has to look like something.
	FCompiledMaterial Empty = MakeMaterial();
	Empty.Shaders[0].clear();
	CHECK_FALSE(ReadCompiledMaterial(WriteCompiledMaterial(Empty), Error).has_value());
	CHECK(Error == "it is damaged");
}

TEST_CASE("Material files are known by the end of their names")
{
	CHECK(IsMaterialFileName("Brick.material"));
	CHECK(IsMaterialFileName("Brick.Wet.MATERIAL"));
	CHECK_FALSE(IsMaterialFileName("Brick.material.compiled"));
	CHECK_FALSE(IsMaterialFileName("material"));
	CHECK_FALSE(IsMaterialFileName(""));
	CHECK(GetCompiledMaterialPath("Game", "Materials/Brick.material") ==
		  std::filesystem::path("Game") / "Intermediate/Materials" / "Materials/Brick.material.compiled");
}

TEST_CASE("The document of a child is read as it was written, and what cannot be used is named")
{
	FMaterialChild Child;
	Child.Parent = "Materials/Brick.material";
	Child.Parameters["Bricks"] = std::string("Textures/Old.png");
	Child.Parameters["Roughness"] = glm::vec4(0.3f);
	Child.Parameters["Tint"] = glm::vec4(1.0f, 0.5f, 0.0f, 1.0f);
	const FJson Document = WriteMaterialChild(Child);
	CHECK(IsMaterialChild(Document));
	CHECK(Document["Parameters"]["Roughness"] == 0.3f);
	std::vector<std::string> Warnings;
	std::string Error;
	std::optional<FMaterialChild> Read = ReadMaterialChild(Document, Warnings, Error);
	REQUIRE(Read);
	CHECK(Read->Parent == Child.Parent);
	CHECK(Read->Parameters == Child.Parameters);
	CHECK(Warnings.empty());

	const auto Parse = [&](const char* Text)
	{
		Warnings.clear();
		Error.clear();
		return ReadMaterialChild(*ParseJson(Text), Warnings, Error);
	};
	Read = Parse(R"({ "Format": "PolygonPounderMaterial", "Version": 1, "Parent": "A.material", "Parameters": {
		"Two": [1, 2], "Three": [1, 2, 3], "Five": [1, 2, 3, 4, 5], "One": [1], "Flag": true, "Mixed": [1, "2"] } })");
	REQUIRE(Read);
	CHECK(std::get<glm::vec4>(Read->Parameters.at("Two")) == glm::vec4(1.0f, 2.0f, 0.0f, 1.0f));
	// Colours are solid unless they say something else.
	CHECK(std::get<glm::vec4>(Read->Parameters.at("Three")) == glm::vec4(1.0f, 2.0f, 3.0f, 1.0f));
	CHECK(Read->Parameters.size() == 2);
	REQUIRE(Warnings.size() == 4);
	CHECK(Warnings[0] == "The parameter 'Five' has to be a number, a list of 2 to 4 numbers or the path of a texture");

	Read = Parse(R"({ "Format": "PolygonPounderMaterial", "Version": 1, "Parent": "A.material", "Parameters": 5 })");
	REQUIRE(Read);
	CHECK(Warnings == std::vector<std::string>{"Parameters has to be an object with a value for each name"});
	CHECK_FALSE(Parse(R"({ "Format": "PolygonPounderMaterial", "Version": 1, "Parent": "" })"));
	CHECK(Error == "its Parent has to be the path of a material");
	CHECK_FALSE(Parse(R"({ "Format": "PolygonPounderMaterial", "Version": 2, "Parent": "A.material" })"));
	CHECK(Error == "its Version has to be 1");
	CHECK_FALSE(Parse(R"({ "Format": "PolygonPounderScene", "Version": 1, "Parent": "A.material" })"));
	CHECK(Error == "it is no material: its Format has to be \"PolygonPounderMaterial\"");
	CHECK_FALSE(Parse("[]"));
}

TEST_CASE("A material has the values of its graph, and those of its children where they say something else")
{
	FMaterialProject Project;
	FMaterialLoadResult Result = Project.Load("Brick.material");
	REQUIRE(Result.Instance.Material != nullptr);
	CHECK(Result.Files == std::vector<std::string>{"Brick.material"});
	CHECK(Result.Instance.Values[0] == glm::vec4(1.0f, 0.5f, 0.25f, 1.0f));
	CHECK(Result.Instance.Textures == std::vector<std::string>{"Textures/Bricks.png", "Textures/Bumps.png"});

	Project.WriteChild("Wet/Old.material", "./Brick.material", R"({ "Tint": [0, 1, 0], "Bricks": "Old.png" })");
	Project.WriteChild("Older.material", "Wet/Old.material", R"({ "Tint": 0.5 })");
	Result = Project.Load("Older.material");
	REQUIRE(Result.Instance.Material != nullptr);
	CHECK(Result.Instance.Values[0] == glm::vec4(0.5f));
	CHECK(Result.Instance.Textures == std::vector<std::string>{"Old.png", "Textures/Bumps.png"});
	CHECK(Result.Files == std::vector<std::string>{"Older.material", "Wet/Old.material", "Brick.material"});
	CHECK(Result.Warnings.empty());
	CHECK(Project.Compiled == std::vector<std::string>{"Brick.material", "Brick.material"});

	Project.WriteChild("Wrong.material", "Brick.material", R"({ "Tint": "A.png", "Bricks": 3, "Shine": 1 })");
	Result = Project.Load("Wrong.material");
	REQUIRE(Result.Instance.Material != nullptr);
	CHECK(Result.Warnings == std::vector<std::string>{"The parameter 'Bricks' is a texture, not numbers",
													  "The material has no parameter 'Shine'",
													  "The parameter 'Tint' is made of numbers, not a texture"});
}

TEST_CASE("A material that cannot be loaded says why, and which files it is about")
{
	FMaterialProject Project;
	FMaterialLoadResult Result = Project.Load("Missing.material");
	CHECK(Result.Instance.Material == nullptr);
	CHECK_FALSE(Result.Error.empty());

	Project.WriteChild("A.material", "B.material", "{}");
	Result = Project.Load("A.material");
	CHECK(Result.Instance.Material == nullptr);
	CHECK(Result.Error.starts_with("its parent B.material: "));
	// Whoever waits for it to get better knows what to look at.
	CHECK(Result.Files == std::vector<std::string>{"A.material", "B.material"});

	Project.WriteChild("B.material", "A.material", "{}");
	CHECK(Project.Load("A.material").Error == "it is its own parent, by way of B.material");
	Project.WriteChild("B.material", "../Secret.material", "{}");
	CHECK(Project.Load("A.material").Error == "'../Secret.material' is not a path inside the project");
	Project.Write("B.material", "{ nonsense");
	CHECK(Project.Load("A.material").Error.starts_with("its parent B.material: "));

	const FMaterialLoadResult Refused = LoadMaterial(
		Project.Root,
		"Brick.material",
		[](std::string_view, const FJson&, std::string& OutError) -> std::shared_ptr<const FCompiledMaterial>
		{
			OutError = "no";
			return nullptr;
		});
	CHECK(Refused.Instance.Material == nullptr);
	CHECK(Refused.Error == "no");
}

TEST_CASE("Games take materials as the editor has compiled them")
{
	FMaterialProject Project;
	const FMaterialShaderSource Source = MakeCompiledMaterialSource(Project.Root, 7);
	FMaterialLoadResult Result = LoadMaterial(Project.Root, "Brick.material", Source);
	CHECK(Result.Instance.Material == nullptr);
	CHECK(Result.Error == "there is no compiled material; the editor compiles materials");

	REQUIRE(SaveCompiledMaterial(MakeMaterial(), GetCompiledMaterialPath(Project.Root, "Brick.material")));
	Result = LoadMaterial(Project.Root, "Brick.material", Source);
	REQUIRE(Result.Instance.Material != nullptr);
	CHECK(Result.Instance.Material->SourceId == MakeMaterial().SourceId);

	Result = LoadMaterial(Project.Root, "Brick.material", MakeCompiledMaterialSource(Project.Root, 8));
	CHECK(Result.Instance.Material == nullptr);
	CHECK(Result.Error == "it was compiled for another version of the engine; the editor compiles it again");
}
