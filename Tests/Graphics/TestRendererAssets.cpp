#include "GraphicsTestUtils.h"

#include "Core/HdrImage.h"
#include "Core/ImageIO.h"
#include "Graphics/RendererAssets.h"

#include <filesystem>
#include <fstream>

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
};
} // namespace

TEST_CASE("Renderer assets provide built-in meshes and load texture and environment files")
{
	REQUIRE_TEST_DEVICE(Device);
	std::unique_ptr<FRenderer> Renderer = FRenderer::Create(*Device);
	REQUIRE(Renderer != nullptr);

	FTempProject Project;
	Project.WriteBytes("Textures/Red.png", EncodePng(FImageData::CreateSolid(8, 8, FColor8{255, 0, 0, 255})));
	Project.WriteBytes("Hdr/Sky.hdr", EncodeHdr(FHdrImage::CreateSolid(16, 8, glm::vec3(0.5f, 0.6f, 0.7f))));
	Project.WriteBytes("Textures/Broken.png", std::vector<uint8>(64, 0x42));

	FAssetManager Assets(Project.Root);
	RegisterRendererAssets(Assets, *Renderer);
	CHECK(Assets.HasLoader(EAssetType::Texture));
	CHECK(Assets.HasLoader(EAssetType::Environment));
	CHECK_FALSE(Assets.HasLoader(EAssetType::Mesh));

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
	CHECK(Renderer->IsValidEnvironment(Environment));

	FLog::SetSink([](ELogVerbosity, const char*, const std::string&) {});
	CHECK(Assets.Load(EAssetType::Texture, "Textures/Missing.png") == InvalidTextureId);
	CHECK(Assets.Load(EAssetType::Texture, "Textures/Broken.png") == InvalidTextureId);
	CHECK(Assets.Load(EAssetType::Environment, "Textures/Broken.png") == InvalidEnvironmentId);
	FLog::SetSink(nullptr);
	CHECK(Renderer->GetNumTextures() == 1);
	CHECK(Renderer->GetNumEnvironments() == 1);

	// 8-bit panoramas work as environments too.
	CHECK(Renderer->IsValidEnvironment(Assets.Load(EAssetType::Environment, "Textures/Red.png")));

	Renderer.reset();
	CHECK(Device->GetErrorCount() == 0);
}
