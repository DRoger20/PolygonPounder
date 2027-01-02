#include "../Graphics/RenderFixture.h"

#include "Core/AssetManager.h"
#include "Core/ImageIO.h"
#include "Core/PathUtf8.h"
#include "Editor/MaterialCompiler.h"
#include "Editor/MaterialGraph.h"
#include "Graphics/RendererAssets.h"

#include <doctest/doctest.h>

#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>
#include <system_error>

// What materials from the Material Editor look like, compiled for real. Surfaces that only shine with a colour
// (EmissiveColor) have exactly that in the image, without tone mapping.

namespace
{
struct FMaterialFixture : FRenderFixture
{
	std::filesystem::path Root = std::filesystem::temp_directory_path() / "pp_material_rendering";
	FMaterialCompiler Compiler{Root, PP_SHADER_COMPILER};
	/** In front of the camera, and as large as the image. */
	FEntity Wall;

	~FMaterialFixture()
	{
		std::error_code Error;
		std::filesystem::remove_all(Root, Error);
	}

	bool Init()
	{
		std::filesystem::remove_all(Root);
		if (!FRenderFixture::Init())
		{
			return false;
		}
		AddCamera(glm::vec3(0.0f, 0.0f, 2.0f));
		Wall = AddBox(glm::vec3(0.0f), glm::vec3(4.0f, 4.0f, 1.0f), glm::vec4(1.0f));
		return true;
	}

	FMeshRendererComponent& GetMesh(FEntity Entity)
	{
		return Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Entity);
	}

	FMaterialInstance Compile(const std::string& Rest)
	{
		const std::optional<FJson> Document =
			ParseJson(R"({ "Format": "PolygonPounderMaterial", "Version": 1, )" + Rest + " }");
		REQUIRE(Document);
		std::vector<std::string> Warnings;
		std::string Error;
		const std::optional<FMaterialGraph> Graph = ReadMaterialGraph(*Document, Warnings, Error);
		REQUIRE_MESSAGE(Graph, Error);
		CHECK(Warnings.empty());
		std::vector<FMaterialProblem> Problems;
		const std::shared_ptr<const FCompiledMaterial> Material = Compiler.Compile(*Graph, Problems);
		REQUIRE_MESSAGE(Material != nullptr, JoinMaterialProblems(Problems));
		return FMaterialInstance(Material);
	}

	FMaterialId Make(const std::string& Rest, std::initializer_list<FTextureId> Textures = {})
	{
		return Renderer->CreateMaterial(Compile(Rest), std::span(Textures.begin(), Textures.size()));
	}

	/** One whose light is what Node 1 gives, which Nodes describes. */
	static std::string Shine(const std::string& Nodes, const std::string& Output = "1")
	{
		return R"("Shading": "Unlit", "Material": { "Inputs": { "EmissiveColor": ")" + Output +
			   R"(" } }, "Nodes": [ )" + Nodes + " ]";
	}

	FPixel RenderMiddle()
	{
		REQUIRE(RenderAndRead());
		CHECK(Device->GetErrorCount() == 0);
		return At(Size / 2, Size / 2);
	}
};

#define REQUIRE_MATERIAL_FIXTURE(Name)                                                                                 \
	FMaterialFixture Name;                                                                                             \
	if (!Name.Init())                                                                                                  \
	{                                                                                                                  \
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());                                   \
		return;                                                                                                        \
	}

void CheckColor(const FPixel& Pixel, int32 R, int32 G, int32 B)
{
	CAPTURE(static_cast<int32>(Pixel.R));
	CAPTURE(static_cast<int32>(Pixel.G));
	CAPTURE(static_cast<int32>(Pixel.B));
	CHECK(std::abs(static_cast<int32>(Pixel.R) - R) <= 1);
	CHECK(std::abs(static_cast<int32>(Pixel.G) - G) <= 1);
	CHECK(std::abs(static_cast<int32>(Pixel.B) - B) <= 1);
}

/** An image whose left half has one colour and whose right half another. */
FImageData MakeHalves(const std::array<uint8, 4>& Left, const std::array<uint8, 4>& Right)
{
	FImageData Image;
	Image.Width = 64;
	Image.Height = 64;
	for (uint32 Index = 0; Index < 64 * 64; ++Index)
	{
		const std::array<uint8, 4>& Color = Index % 64 < 32 ? Left : Right;
		Image.Pixels.insert(Image.Pixels.end(), Color.begin(), Color.end());
	}
	return Image;
}
} // namespace

TEST_CASE("A material shows what its graph says: numbers, places, the mesh's own values and the time")
{
	REQUIRE_MATERIAL_FIXTURE(Fixture);
	FMeshRendererComponent& Mesh = Fixture.GetMesh(Fixture.Wall);
	Mesh.MaterialId =
		Fixture.Make(FMaterialFixture::Shine(R"({ "Id": 1, "Type": "Constant3Vector", "Value": [1, 0.5, 0] })"));
	CheckColor(Fixture.RenderMiddle(), 255, 128, 0);

	Mesh.BaseColor = glm::vec4(0.25f, 0.5f, 1.0f, 1.0f);
	Mesh.CustomData = glm::vec4(0.0f, 1.0f, 0.5f, 0.0f);
	Mesh.MaterialId = Fixture.Make(FMaterialFixture::Shine(R"(
		{ "Id": 1, "Type": "Multiply", "Inputs": { "A": "2.RGB", "B": "3.XYZ" } },
		{ "Id": 2, "Type": "ObjectColor" }, { "Id": 3, "Type": "CustomData" })"));
	CheckColor(Fixture.RenderMiddle(), 0, 128, 128);

	// The wall's front is at 0.5 m, and the camera 1.5 m in front of it.
	Mesh.MaterialId = Fixture.Make(FMaterialFixture::Shine(R"(
		{ "Id": 1, "Type": "AppendVector", "Inputs": { "A": "2", "B": "3.Z" } },
		{ "Id": 2, "Type": "AppendVector", "Inputs": { "A": "5", "B": "4.Z" } },
		{ "Id": 3, "Type": "WorldPosition" }, { "Id": 4, "Type": "VertexNormal" },
		{ "Id": 5, "Type": "Divide", "Inputs": { "A": "6", "B": 2 } }, { "Id": 6, "Type": "CameraDistance" })"));
	CheckColor(Fixture.RenderMiddle(), 191, 255, 128);

	Mesh.MaterialId = Fixture.Make(FMaterialFixture::Shine(R"({ "Id": 1, "Type": "Time" })"));
	CheckColor(Fixture.RenderMiddle(), 0, 0, 0);
	Fixture.Renderer->SetTime(0.5);
	CheckColor(Fixture.RenderMiddle(), 128, 128, 128);
}

TEST_CASE("A lit material is as bright as the engine's own with the same values")
{
	REQUIRE_MATERIAL_FIXTURE(Fixture);
	Fixture.AddLight();
	FMeshRendererComponent& Mesh = Fixture.GetMesh(Fixture.Wall);
	Mesh.BaseColor = glm::vec4(0.8f, 0.4f, 0.1f, 1.0f);
	Mesh.Metallic = 0.25f;
	Mesh.Roughness = 0.4f;
	const FPixel Expected = Fixture.RenderMiddle();
	CHECK(Expected.R > 100);
	Mesh.MaterialId = Fixture.Make(
		R"("Material": { "Inputs": { "BaseColor": [0.8, 0.4, 0.1], "Metallic": 0.25, "Roughness": 0.4 } })");
	const FPixel Drawn = Fixture.RenderMiddle();
	CheckColor(Drawn, Expected.R, Expected.G, Expected.B);
}

TEST_CASE("Textures of a material are colours, data or normals, where its coordinates say")
{
	REQUIRE_MATERIAL_FIXTURE(Fixture);
	const FTextureId Texture = Fixture.Renderer->CreateTexture(
		MakeHalves({255, 188, 0, 255}, {0, 0, 255, 255}), /*bGenerateMips*/ false, /*bSRGB*/ true);
	FMeshRendererComponent& Mesh = Fixture.GetMesh(Fixture.Wall);
	const std::string Sample = R"({ "Id": 1, "Type": "TextureSample", "Inputs": { "UV": [0.25, 0.5] } })";
	Mesh.MaterialId = Fixture.Make(FMaterialFixture::Shine(Sample, "1.RGB"), {Texture});
	// 188 of 255 is half as bright as white.
	CheckColor(Fixture.RenderMiddle(), 255, 128, 0);
	Mesh.MaterialId = Fixture.Make(
		FMaterialFixture::Shine(
			R"({ "Id": 1, "Type": "TextureSample", "Kind": "Data", "Inputs": { "UV": [0.25, 0.5] } })", "1.RGB"),
		{Texture});
	CheckColor(Fixture.RenderMiddle(), 255, 188, 0);
	Mesh.MaterialId = Fixture.Make(
		FMaterialFixture::Shine(
			R"({ "Id": 1, "Type": "TextureSample", "Kind": "Normal", "Inputs": { "UV": [0.25, 0.5] } })", "1.RGB"),
		{Texture});
	CHECK(Fixture.RenderMiddle().R > 200);
	// The mesh's own coordinates: what is left of the middle and right of it.
	Mesh.MaterialId =
		Fixture.Make(FMaterialFixture::Shine(R"({ "Id": 1, "Type": "TextureSample" })", "1.RGB"), {Texture});
	REQUIRE(Fixture.RenderAndRead());
	CheckColor(Fixture.At(20, 32), 255, 128, 0);
	CheckColor(Fixture.At(44, 32), 0, 0, 255);
	// Without one it is white.
	Mesh.MaterialId = Fixture.Make(FMaterialFixture::Shine(Sample, "1.RGB"));
	CheckColor(Fixture.RenderMiddle(), 255, 255, 255);
	Mesh.MaterialId = Fixture.Make(FMaterialFixture::Shine(Sample, "1.RGB"), {InvalidTextureId});
	CheckColor(Fixture.RenderMiddle(), 255, 255, 255);
}

TEST_CASE("Copies of a mesh with the same material are drawn together, and others apart")
{
	REQUIRE_MATERIAL_FIXTURE(Fixture);
	const std::string Red = FMaterialFixture::Shine(R"({ "Id": 1, "Type": "VectorParameter", "Name": "Color",
		"Value": [1, 0, 0] })",
													"1.RGB");
	const FMaterialInstance Parent = Fixture.Compile(Red);
	const FMaterialId RedId = Fixture.Renderer->CreateMaterial(Parent, {});
	FMaterialInstance Child = Parent;
	std::vector<std::string> Warnings;
	Child.Apply({{"Color", glm::vec4(0.0f, 1.0f, 0.0f, 1.0f)}}, Warnings);
	const FMaterialId GreenId = Fixture.Renderer->CreateMaterial(Child, {});
	Fixture.Scene.DestroyEntity(Fixture.Wall);
	const FEntity Left = Fixture.AddBox(glm::vec3(-0.4f, 0.4f, 0.0f), glm::vec3(0.4f), glm::vec4(1.0f));
	const FEntity Right = Fixture.AddBox(glm::vec3(0.4f, 0.4f, 0.0f), glm::vec3(0.4f), glm::vec4(1.0f));
	const FEntity Below = Fixture.AddBox(glm::vec3(0.4f, -0.4f, 0.0f), glm::vec3(0.4f), glm::vec4(1.0f));
	Fixture.GetMesh(Left).MaterialId = RedId;
	Fixture.GetMesh(Right).MaterialId = RedId;
	Fixture.GetMesh(Below).MaterialId = RedId;
	REQUIRE(Fixture.RenderAndRead());
	const uint32 CallsTogether = Fixture.Renderer->GetStats().NumDrawCalls;
	CheckColor(Fixture.At(19, 19), 255, 0, 0);
	CheckColor(Fixture.At(45, 45), 255, 0, 0);

	Fixture.GetMesh(Below).MaterialId = GreenId;
	REQUIRE(Fixture.RenderAndRead());
	CheckColor(Fixture.At(19, 19), 255, 0, 0);
	CheckColor(Fixture.At(45, 19), 255, 0, 0);
	CheckColor(Fixture.At(45, 45), 0, 255, 0);
	CHECK(Fixture.Renderer->GetStats().NumDrawCalls > CallsTogether);
	CHECK(Fixture.Device->GetErrorCount() == 0);

	// All that have a material follow it.
	Child.Apply({{"Color", glm::vec4(0.0f, 0.0f, 1.0f, 1.0f)}}, Warnings);
	CHECK(Warnings.empty());
	REQUIRE(Fixture.Renderer->ReplaceMaterial(RedId, Child, {}));
	REQUIRE(Fixture.RenderAndRead());
	CheckColor(Fixture.At(19, 19), 0, 0, 255);
	CheckColor(Fixture.At(45, 45), 0, 255, 0);
	REQUIRE(Fixture.Renderer->ReplaceMaterial(
		RedId, Fixture.Compile(FMaterialFixture::Shine(R"({ "Id": 1, "Type": "Constant" })")), {}));
	REQUIRE(Fixture.RenderAndRead());
	CheckColor(Fixture.At(19, 19), 0, 0, 0);
	CheckColor(Fixture.At(45, 45), 0, 255, 0);
	CHECK_FALSE(Fixture.Renderer->ReplaceMaterial(999, Child, {}));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Holes of a material are absent: in the image, in shadows, for clicks and for outlines")
{
	REQUIRE_MATERIAL_FIXTURE(Fixture);
	// Nothing is left of the middle of the world.
	const FMaterialId Half = Fixture.Make(R"("AlphaMode": "Cutout", "Shading": "Unlit",
		"Material": { "Inputs": { "EmissiveColor": [0, 1, 0], "Opacity": "1" } },
		"Nodes": [ { "Id": 1, "Type": "Step", "Inputs": { "Edge": 0, "Value": "2.X" } },
			{ "Id": 2, "Type": "WorldPosition" } ])");
	Fixture.GetMesh(Fixture.Wall).MaterialId = Half;
	REQUIRE(Fixture.RenderAndRead());
	CheckColor(Fixture.At(20, 32), ClearR, ClearG, ClearB);
	CheckColor(Fixture.At(44, 32), 0, 255, 0);
	FRenderView View;
	View.CameraToWorld = Fixture.Scene.GetWorldMatrix(Fixture.Scene.FindEntityByName("Camera"));
	CHECK(Fixture.Renderer->Pick(Fixture.Scene, View, glm::uvec2(Size), glm::vec2(20.5f, 32.5f)).IsNull());
	CHECK(Fixture.Renderer->Pick(Fixture.Scene, View, glm::uvec2(Size), glm::vec2(44.5f, 32.5f)) == Fixture.Wall);

	// Its outline goes along the edge of the hole.
	View.Outlined = {Fixture.Wall};
	View.OutlineColor = glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
	REQUIRE(Fixture.Renderer->Render(Fixture.Scene, Fixture.Target, &View));
	REQUIRE(Fixture.Device->ReadbackTexture(Fixture.Target, Fixture.Pixels));
	CHECK(Fixture.At(31, 32).R > 200);
	CheckColor(Fixture.At(20, 32), ClearR, ClearG, ClearB);

	// A wall behind it is lit through the hole.
	Fixture.GetMesh(Fixture.Wall).BaseColor = glm::vec4(1.0f);
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Fixture.Wall).Position.z = 3.0f;
	Fixture.AddBox(glm::vec3(0.0f, 0.0f, -2.0f), glm::vec3(8.0f, 8.0f, 1.0f), glm::vec4(1.0f));
	Fixture.AddLight();
	REQUIRE(Fixture.RenderAndRead());
	CHECK(Fixture.At(16, 32).R > Fixture.At(48, 32).R + 60);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Blended materials let through what is behind them, and two-sided ones have a back")
{
	REQUIRE_MATERIAL_FIXTURE(Fixture);
	FMeshRendererComponent& Mesh = Fixture.GetMesh(Fixture.Wall);
	Mesh.MaterialId =
		Fixture.Make(FMaterialFixture::Shine(R"({ "Id": 1, "Type": "Constant3Vector", "Value": [0, 0, 1] })"));
	const FEntity Glass = Fixture.AddBox(glm::vec3(0.0f, 0.0f, 0.7f), glm::vec3(1.0f, 1.0f, 0.01f), glm::vec4(1.0f));
	const std::string Red = R"("AlphaMode": "Blend", "Shading": "Unlit",
		"Material": { "Inputs": { "EmissiveColor": [1, 0, 0], "Opacity": 0.5 } })";
	Fixture.GetMesh(Glass).MaterialId = Fixture.Make(Red);
	const FPixel Mixed = Fixture.RenderMiddle();
	CHECK(Mixed.B > 100);
	CHECK(Mixed.B < 140);
	CHECK(Mixed.R > 100);

	// From within the box, whose far side faces away from the camera.
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Glass).Position = glm::vec3(0.0f, 0.0f, 2.0f);
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Glass).Scale = glm::vec3(1.0f);
	Fixture.GetMesh(Glass).MaterialId = Fixture.Make(FMaterialFixture::Shine(R"({ "Id": 1, "Type": "Constant" })"));
	CheckColor(Fixture.RenderMiddle(), 0, 0, 255);
	Fixture.GetMesh(Glass).MaterialId =
		Fixture.Make(R"("TwoSided": true, )" +
					 FMaterialFixture::Shine(R"({ "Id": 1, "Type": "Constant3Vector", "Value": [0, 1, 0] })"));
	CheckColor(Fixture.RenderMiddle(), 0, 255, 0);
}

TEST_CASE("A material that is not compiled is drawn in a colour that nobody overlooks, until it is")
{
	REQUIRE_MATERIAL_FIXTURE(Fixture);
	const FMaterialId Id = Fixture.Renderer->CreateMaterial(FMaterialInstance(), {});
	CHECK(Fixture.Renderer->IsValidMaterial(Id));
	CHECK(Fixture.Renderer->GetCompiledMaterial(Id) == nullptr);
	CHECK_FALSE(Fixture.Renderer->IsValidMaterial(InvalidMaterialId));
	Fixture.GetMesh(Fixture.Wall).MaterialId = Id;
	FPixel Pixel = Fixture.RenderMiddle();
	CHECK(Pixel.R > 200);
	CHECK(Pixel.G < 20);
	CHECK(Pixel.B > 200);

	FMaterialInstance Other =
		Fixture.Compile(FMaterialFixture::Shine(R"({ "Id": 1, "Type": "Constant", "Value": 1 })"));
	FCompiledMaterial Old = *Other.Material;
	Old.InterfaceId += 1;
	Other.Material = std::make_shared<const FCompiledMaterial>(Old);
	REQUIRE(Fixture.Renderer->ReplaceMaterial(Id, Other, {}));
	Pixel = Fixture.RenderMiddle();
	CHECK(Pixel.G < 20);

	Old.InterfaceId -= 1;
	Other.Material = std::make_shared<const FCompiledMaterial>(Old);
	REQUIRE(Fixture.Renderer->ReplaceMaterial(Id, Other, {}));
	CheckColor(Fixture.RenderMiddle(), 255, 255, 255);
	CHECK(Fixture.Renderer->GetCompiledMaterial(Id) == Other.Material);
}

TEST_CASE("Materials of a project load with their textures, in the background too, and again when they change")
{
	REQUIRE_MATERIAL_FIXTURE(Fixture);
	const auto Write = [&Fixture](const std::string& File, const std::string& Text)
	{
		std::filesystem::create_directories((Fixture.Root / File).parent_path());
		std::ofstream(Fixture.Root / File) << Text;
	};
	const auto WritePicture = [&Fixture](const std::string& File, const std::array<uint8, 4>& Color)
	{ REQUIRE(SavePng(PathToUtf8(Fixture.Root / File), MakeHalves(Color, Color))); };
	std::filesystem::create_directories(Fixture.Root);
	WritePicture("Red.png", {255, 0, 0, 255});
	WritePicture("Blue.png", {0, 0, 255, 255});
	Write("Sign.material",
		  R"({ "Format": "PolygonPounderMaterial", "Version": 1, )" +
			  FMaterialFixture::Shine(
				  R"({ "Id": 1, "Type": "TextureSample", "Name": "Picture", "Texture": "Red.png" })", "1.RGB") +
			  " }");
	const std::string Child = R"({ "Format": "PolygonPounderMaterial", "Version": 1, "Parent": "Sign.material",
		"Parameters": { "Picture": ")";
	Write("Blue.material", Child + "Blue.png\" } }");

	FAssetManager Assets(Fixture.Root);
	const FMaterialShaderSource Source =
		[&Fixture](std::string_view Reference, const FJson& Document, std::string& OutError)
	{ return Fixture.Compiler.Load(Reference, Document, OutError); };
	RegisterRendererAssets(Assets, *Fixture.Renderer, Source);
	FMeshRendererComponent& Mesh = Fixture.GetMesh(Fixture.Wall);
	Mesh.MaterialId = Assets.Load(EAssetType::Material, "Sign.material");
	CheckColor(Fixture.RenderMiddle(), 255, 0, 0);
	Mesh.MaterialId = Assets.Load(EAssetType::Material, "Blue.material");
	CheckColor(Fixture.RenderMiddle(), 0, 0, 255);
	CHECK(Assets.GetAssets(EAssetType::Material).size() == 2);

	Write("Blue.material", Child + "Red.png\" } }");
	CHECK(ReloadMaterial(Assets, *Fixture.Renderer, "Blue.material", Source));
	CheckColor(Fixture.RenderMiddle(), 255, 0, 0);
	CHECK_FALSE(ReloadMaterial(Assets, *Fixture.Renderer, "Other.material", Source));

	{
		// It stays, as scenes have references to it.
		const FScopedLogCapture Log;
		Write("Blue.material", "{");
		CHECK(ReloadMaterial(Assets, *Fixture.Renderer, "Blue.material", Source));
		CHECK(Log.Count("The material \"Blue.material\" cannot be used") == 1);
		const FPixel Broken = Fixture.RenderMiddle();
		CHECK(Broken.G < 20);
		CHECK(Broken.B > 200);
		CHECK(Assets.Load(EAssetType::Material, "Missing.material") == InvalidMaterialId);
	}

	// As a game has them.
	FAssetManager GameAssets(Fixture.Root);
	RegisterRendererAssets(GameAssets, *Fixture.Renderer);
	Mesh.MaterialId = GameAssets.Load(EAssetType::Material, "Sign.material");
	CheckColor(Fixture.RenderMiddle(), 255, 0, 0);
	CHECK(GameAssets.Find(EAssetType::Texture, "Red.png") != InvalidTextureId);
}
