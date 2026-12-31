#include "../EmbeddedFbx.h"
#include "GraphicsTestUtils.h"

#include "Core/Font.h"
#include "Core/HdrImage.h"
#include "Core/ImageIO.h"
#include "Core/Log.h"
#include "Core/Scene.h"
#include "Graphics/RendererAssets.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>

namespace
{
/** A throwaway project folder in the temp directory, removed again on destruction. */
struct FTempProject
{
	std::filesystem::path Root = std::filesystem::temp_directory_path() / "pp_test_renderer_assets";

	FTempProject()
	{
		std::filesystem::remove_all(Root);
		std::filesystem::create_directories(Root / "Textures");
		std::filesystem::create_directories(Root / "Hdr");
		std::filesystem::create_directories(Root / "Models");
	}

	~FTempProject() { std::filesystem::remove_all(Root); }

	FTempProject(const FTempProject&) = delete;
	FTempProject& operator=(const FTempProject&) = delete;

	void WriteBytes(const std::filesystem::path& Relative, const std::vector<uint8>& Bytes) const
	{
		std::ofstream File(Root / Relative, std::ios::binary | std::ios::trunc);
		REQUIRE(File);
		File.write(reinterpret_cast<const char*>(Bytes.data()), static_cast<std::streamsize>(Bytes.size()));
	}

	void WriteText(const std::filesystem::path& Relative, std::string_view Text) const
	{
		WriteBytes(Relative, std::vector<uint8>(Text.begin(), Text.end()));
	}
};

// A 1 m quad in the XY plane facing +Z, its texture coordinates counted from the bottom as model files do.
constexpr std::string_view FacingQuadObj = R"(v -0.5 -0.5 0
v 0.5 -0.5 0
v 0.5 0.5 0
v -0.5 0.5 0
vt 0 0
vt 1 0
vt 1 1
vt 0 1
f 1/1 2/2 3/3 4/4
)";
} // namespace

TEST_CASE("Renderer assets provide built-in meshes and load texture, environment and font files")
{
	REQUIRE_TEST_DEVICE(Device);
	std::unique_ptr<FRenderer> Renderer = FRenderer::Create(*Device);
	REQUIRE(Renderer != nullptr);

	FTempProject Project;
	Project.WriteBytes("Textures/Red.png", EncodePng(FImageData::CreateSolid(8, 8, FColor8{255, 0, 0, 255})));
	Project.WriteBytes("Hdr/Sky.hdr", EncodeHdr(FHdrImage::CreateSolid(16, 8, glm::vec3(0.5f, 0.6f, 0.7f))));
	Project.WriteBytes("Textures/Broken.png", std::vector<uint8>(64, 0x42));
	const std::span<const uint8> Roboto = GetDefaultFontData();
	Project.WriteBytes("Title.ttf", std::vector<uint8>(Roboto.begin(), Roboto.end()));

	FAssetManager Assets(Project.Root);
	RegisterRendererAssets(Assets, *Renderer);
	CHECK(Assets.HasLoader(EAssetType::Texture));
	CHECK(Assets.HasLoader(EAssetType::Environment));
	CHECK(Assets.HasLoader(EAssetType::Mesh));
	CHECK(Assets.HasLoader(EAssetType::Font));

	CHECK(Renderer->GetNumMeshes() == 3);
	for (const char* Name : {"builtin:Cube", "builtin:Sphere", "builtin:Plane"})
	{
		CAPTURE(Name);
		CHECK(Renderer->IsValidMesh(Assets.Find(EAssetType::Mesh, Name)));
	}

	const FTextureId Texture = Assets.Load(EAssetType::Texture, "Textures/Red.png");
	CHECK(Renderer->IsValidTexture(Texture));
	CHECK(Assets.Load(EAssetType::Texture, "Textures/Red.png") == Texture);
	const FEnvironmentId Environment = Assets.Load(EAssetType::Environment, "Hdr/Sky.hdr");
	const FFontId Font = Assets.Load(EAssetType::Font, "Title.ttf");
	CHECK(Renderer->IsValidFont(Font));
	CHECK(Assets.GetAssetPath(EAssetType::Font, Font) == "Title.ttf");
	{
		FScopedLogCapture Capture;
		CHECK(Assets.Load(EAssetType::Font, "Textures/Red.png") == InvalidAssetId);
		CHECK(Capture.Count("Red.png is no TrueType or OpenType font") == 1);
	}
	CHECK(Renderer->IsValidEnvironment(Environment));

	FLog::SetSink([](ELogVerbosity, const char*, const std::string&) {});
	CHECK(Assets.Load(EAssetType::Texture, "Textures/Missing.png") == InvalidTextureId);
	CHECK(Assets.Load(EAssetType::Texture, "Textures/Broken.png") == InvalidTextureId);
	CHECK(Assets.Load(EAssetType::Environment, "Textures/Broken.png") == InvalidEnvironmentId);
	FLog::SetSink(nullptr);
	// Besides the built-in smoke.
	CHECK(Renderer->GetNumTextures() == 2);
	CHECK(Renderer->GetNumEnvironments() == 1);

	// 8-bit panoramas work as environments too.
	CHECK(Renderer->IsValidEnvironment(Assets.Load(EAssetType::Environment, "Textures/Red.png")));

	Renderer.reset();
	CHECK(Device->GetErrorCount() == 0);
}

TEST_CASE("Model files load as meshes, and ones that cannot be drawn are refused with the reason logged")
{
	REQUIRE_TEST_DEVICE(Device);
	std::unique_ptr<FRenderer> Renderer = FRenderer::Create(*Device);
	REQUIRE(Renderer != nullptr);
	FTempProject Project;
	Project.WriteText("Models/Quad.obj", FacingQuadObj);
	Project.WriteText("Models/Lines.obj", "v 0 0 0\nv 1 0 0\nl 1 2\n");
	Project.WriteText("Models/Broken.fbx", "Not a model");

	FAssetManager Assets(Project.Root);
	RegisterRendererAssets(Assets, *Renderer);
	const FMeshId Quad = Assets.Load(EAssetType::Mesh, "Models/Quad.obj");
	CHECK(Renderer->IsValidMesh(Quad));
	CHECK(Assets.Load(EAssetType::Mesh, "Models/Quad.obj") == Quad);

	std::vector<std::string> Logged;
	FLog::SetSink([&Logged](ELogVerbosity, const char*, const std::string& Message) { Logged.push_back(Message); });
	CHECK(Assets.Load(EAssetType::Mesh, "Models/Lines.obj") == InvalidMeshId);
	CHECK(Assets.Load(EAssetType::Mesh, "Models/Broken.fbx") == InvalidMeshId);
	CHECK(Assets.Load(EAssetType::Mesh, "Models/Missing.obj") == InvalidMeshId);
	FLog::SetSink(nullptr);
	const auto WasLogged = [&Logged](std::string_view Text)
	{
		return std::any_of(Logged.begin(),
						   Logged.end(),
						   [Text](const std::string& Line) { return Line.find(Text) != std::string::npos; });
	};
	CHECK(WasLogged("Lines.obj: skipped 1 points and lines"));
	CHECK(WasLogged("'Lines.obj' has no triangles to draw"));
	CHECK(WasLogged("Cannot read 'Broken.fbx': "));
	CHECK(Renderer->GetNumMeshes() == 4);

	// Drawn facing the camera with a 2x2 checker whose top left is red, the texture is upright and unmirrored.
	const FImageData Checker =
		FImageData::CreateCheckerboard(2, 2, 1, FColor8{255, 0, 0, 255}, FColor8{0, 0, 255, 255});
	const FTextureId Texture = Renderer->CreateTexture(Checker, /*bGenerateMips*/ false);
	FScene Scene;
	const FEntity Camera = Scene.CreateEntity("Camera");
	Scene.GetRegistry().AddComponent<FCameraComponent>(Camera);
	Scene.GetRegistry().GetComponent<FTransformComponent>(Camera).Position = glm::vec3(0.0f, 0.0f, 1.2f);
	Scene.GetRegistry().AddComponent<FDirectionalLightComponent>(Scene.CreateEntity("Light"));
	FMeshRendererComponent Drawn;
	Drawn.MeshId = Quad;
	Drawn.TextureId = Texture;
	Scene.GetRegistry().AddComponent<FMeshRendererComponent>(Scene.CreateEntity("Quad"), Drawn);
	nvrhi::TextureHandle Target = Device->CreateRenderTarget(64, 64, nvrhi::Format::RGBA8_UNORM, "Imported");
	REQUIRE(Renderer->Render(Scene, Target));
	std::vector<uint8> Pixels;
	REQUIRE(Device->ReadbackTexture(Target, Pixels));
	const FPixel TopLeft = GetPixel(Pixels, 64, 20, 20);
	const FPixel TopRight = GetPixel(Pixels, 64, 44, 20);
	const FPixel BottomLeft = GetPixel(Pixels, 64, 20, 44);
	const FPixel BottomRight = GetPixel(Pixels, 64, 44, 44);
	// Red or blue clearly dominates each quarter (the light adds a little specular white).
	const auto IsRed = [](const FPixel& Pixel) { return Pixel.R > 150 && Pixel.R > Pixel.B + 100; };
	const auto IsBlue = [](const FPixel& Pixel) { return Pixel.B > 150 && Pixel.B > Pixel.R + 100; };
	CHECK(IsRed(TopLeft));
	CHECK(IsBlue(TopRight));
	CHECK(IsBlue(BottomLeft));
	CHECK(IsRed(BottomRight));

	Renderer.reset();
	CHECK(Device->GetErrorCount() == 0);
}

TEST_CASE("Parts of models load as meshes, rereading a model only when it changed")
{
	REQUIRE_TEST_DEVICE(Device);
	std::unique_ptr<FRenderer> Renderer = FRenderer::Create(*Device);
	REQUIRE(Renderer != nullptr);
	FTempProject Project;
	Project.WriteText("Models/Pair.obj",
					  "o Left\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n"
					  "o Right\nv 2 0 0\nv 3 0 0\nv 2 1 0\nf 4 5 6\n");
	FAssetManager Assets(Project.Root);
	RegisterRendererAssets(Assets, *Renderer);

	const FMeshId Left = Assets.Load(EAssetType::Mesh, "Models/Pair.obj#Left");
	const FMeshId Right = Assets.Load(EAssetType::Mesh, "Models/Pair.obj#Right");
	CHECK(Renderer->IsValidMesh(Left));
	CHECK(Renderer->IsValidMesh(Right));
	CHECK(Left != Right);
	CHECK(Assets.Load(EAssetType::Mesh, "Models/Pair.obj#Left") == Left);
	CHECK(Assets.GetAssetPath(EAssetType::Mesh, Right) == "Models/Pair.obj#Right");
	const std::vector<std::string> Parts = {"Models/Pair.obj#Left", "Models/Pair.obj#Right"};
	CHECK(Assets.ListParts(EAssetType::Mesh, "Models/Pair.obj#Right") == Parts);
	CHECK(Assets.ListParts(EAssetType::Texture, "Models/Pair.obj").empty());
	CHECK(Assets.ListParts(EAssetType::Mesh, "builtin:Cube").empty());
	CHECK(Assets.ListParts(EAssetType::Mesh, "Models/Pair.png").empty());

	std::vector<std::string> Logged;
	FLog::SetSink([&Logged](ELogVerbosity, const char*, const std::string& Message) { Logged.push_back(Message); });
	CHECK(Assets.Load(EAssetType::Mesh, "Models/Pair.obj#Middle") == InvalidMeshId);
	CHECK(Assets.Load(EAssetType::Mesh, "Models/Gone.obj#Left") == InvalidMeshId);

	// A part that only the new version of the file has loads once the file changed.
	Project.WriteText("Models/Pair.obj", "o Middle\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");
	const std::filesystem::path File = Project.Root / "Models" / "Pair.obj";
	std::filesystem::last_write_time(File, std::filesystem::last_write_time(File) + std::chrono::hours(1));
	const FMeshId Middle = Assets.Load(EAssetType::Mesh, "Models/Pair.obj#Middle");
	FLog::SetSink(nullptr);
	CHECK(Renderer->IsValidMesh(Middle));
	REQUIRE(Logged.size() >= 3);
	CHECK(Logged[0] == "'Pair.obj' has no part 'Middle'; its parts are 'Left', 'Right'");
	CHECK(std::find(Logged.begin(), Logged.end(), "Cannot load Mesh \"Models/Gone.obj#Left\"") != Logged.end());
	CHECK(Renderer->GetNumMeshes() == 3 + 3);

	Renderer.reset();
	CHECK(Device->GetErrorCount() == 0);
}

TEST_CASE("Images inside models load as textures, and the reason is logged when they cannot")
{
	REQUIRE_TEST_DEVICE(Device);
	std::unique_ptr<FRenderer> Renderer = FRenderer::Create(*Device);
	REQUIRE(Renderer != nullptr);
	FTempProject Project;
	const FImageData Checker =
		FImageData::CreateCheckerboard(64, 64, 32, FColor8{255, 0, 0, 255}, FColor8{0, 0, 255, 255});
	Project.WriteText("Models/Board.fbx",
					  MakeTexturedFbx({{"DiffuseColor", "Paint", "Board.fbm\\Paint.png", EncodePng(Checker)},
									   {"NormalMap", "Bumps", "Bumps.dds", {'D', 'D', 'S', ' ', 1, 2, 3}}}));
	Project.WriteText("Models/Quad.obj", FacingQuadObj);
	Project.WriteBytes("Textures/Paint.png", EncodePng(Checker));

	FAssetManager Assets(Project.Root);
	RegisterRendererAssets(Assets, *Renderer);
	const FMeshId Board = Assets.Load(EAssetType::Mesh, "Models/Board.fbx#Board");
	const FTextureId Paint = Assets.Load(EAssetType::Texture, "Models/Board.fbx#Paint.png");
	REQUIRE(Renderer->IsValidMesh(Board));
	REQUIRE(Renderer->IsValidTexture(Paint));
	CHECK(Assets.Load(EAssetType::Texture, "Models/Board.fbx#Paint.png") == Paint);
	CHECK(Assets.GetAssetPath(EAssetType::Texture, Paint) == "Models/Board.fbx#Paint.png");

	std::vector<std::string> Logged;
	FLog::SetSink([&Logged](ELogVerbosity, const char*, const std::string& Message) { Logged.push_back(Message); });
	CHECK(Assets.Load(EAssetType::Texture, "Models/Board.fbx#Bumps.dds") == InvalidTextureId);
	CHECK(Assets.Load(EAssetType::Texture, "Models/Board.fbx#Gold.png") == InvalidTextureId);
	CHECK(Assets.Load(EAssetType::Texture, "Models/Quad.obj#Gold.png") == InvalidTextureId);
	CHECK(Assets.Load(EAssetType::Texture, "Textures/Paint.png#Gold") == InvalidTextureId);
	CHECK(Assets.Load(EAssetType::Texture, "Models/Missing.fbx#Gold.png") == InvalidTextureId);
	FLog::SetSink(nullptr);
	const auto WasLogged = [&Logged](std::string_view Text)
	{ return std::find(Logged.begin(), Logged.end(), Text) != Logged.end(); };
	CHECK(WasLogged("Cannot read the texture 'Bumps.dds' inside 'Board.fbx': it is damaged, or not a PNG, JPEG, BMP or "
					"TGA image"));
	CHECK(WasLogged("'Board.fbx' has no texture 'Gold.png' inside it; its textures are 'Paint.png', 'Bumps.dds'"));
	CHECK(WasLogged("'Quad.obj' has no texture 'Gold.png' inside it; it has none"));
	CHECK(WasLogged("'Paint.png' is not a model file: only those have textures inside them"));
	CHECK(WasLogged("Cannot load Texture \"Models/Missing.fbx#Gold.png\""));
	// Besides the built-in smoke.
	CHECK(Renderer->GetNumTextures() == 2);

	// The model's own texture on its own mesh: upright and unmirrored, the checker's top left is red.
	FScene Scene;
	const FEntity Camera = Scene.CreateEntity("Camera");
	Scene.GetRegistry().AddComponent<FCameraComponent>(Camera);
	Scene.GetRegistry().GetComponent<FTransformComponent>(Camera).Position = glm::vec3(0.0f, 0.0f, 1.2f);
	Scene.GetRegistry().AddComponent<FDirectionalLightComponent>(Scene.CreateEntity("Light"));
	FMeshRendererComponent Drawn;
	Drawn.MeshId = Board;
	Drawn.TextureId = Paint;
	Scene.GetRegistry().AddComponent<FMeshRendererComponent>(Scene.CreateEntity("Board"), Drawn);
	nvrhi::TextureHandle Target = Device->CreateRenderTarget(64, 64, nvrhi::Format::RGBA8_UNORM, "Embedded");
	REQUIRE(Renderer->Render(Scene, Target));
	std::vector<uint8> Pixels;
	REQUIRE(Device->ReadbackTexture(Target, Pixels));
	const FPixel TopLeft = GetPixel(Pixels, 64, 20, 20);
	const FPixel TopRight = GetPixel(Pixels, 64, 44, 20);
	CHECK(TopLeft.R > TopLeft.B + 100);
	CHECK(TopRight.B > TopRight.R + 100);

	Renderer.reset();
	CHECK(Device->GetErrorCount() == 0);
}
