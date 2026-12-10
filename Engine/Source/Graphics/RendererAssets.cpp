#include "Graphics/RendererAssets.h"

#include "Core/HdrImage.h"
#include "Core/ImageIO.h"
#include "Core/Log.h"
#include "Core/MeshData.h"
#include "Core/MeshImport.h"
#include "Core/PathUtf8.h"

#include <fstream>
#include <iterator>
#include <optional>
#include <vector>

namespace
{
std::optional<std::vector<uint8>> ReadFile(const std::filesystem::path& File)
{
	std::ifstream Stream(File, std::ios::binary);
	if (!Stream)
	{
		return std::nullopt;
	}
	std::vector<uint8> Bytes{std::istreambuf_iterator<char>(Stream), std::istreambuf_iterator<char>()};
	if (Stream.bad())
	{
		return std::nullopt;
	}
	return Bytes;
}
} // namespace

void RegisterRendererAssets(FAssetManager& Assets, FRenderer& Renderer)
{
	// Files are read here (rather than by path in the image loaders) so non-ASCII paths work on every platform.
	Assets.SetLoader(EAssetType::Texture,
					 [&Renderer](const std::filesystem::path& File) -> uint32
					 {
						 const std::optional<std::vector<uint8>> Bytes = ReadFile(File);
						 if (!Bytes)
						 {
							 return InvalidAssetId;
						 }
						 const std::optional<FImageData> Image = LoadImageFromMemory(Bytes->data(), Bytes->size());
						 if (!Image)
						 {
							 return InvalidAssetId;
						 }
						 return Renderer.CreateTexture(*Image, /*bGenerateMips*/ true, /*bSRGB*/ true);
					 });

	Assets.SetLoader(EAssetType::Environment,
					 [&Renderer](const std::filesystem::path& File) -> uint32
					 {
						 const std::optional<std::vector<uint8>> Bytes = ReadFile(File);
						 if (!Bytes)
						 {
							 return InvalidAssetId;
						 }
						 const std::optional<FHdrImage> Image = LoadHdrImageFromMemory(Bytes->data(), Bytes->size());
						 if (!Image)
						 {
							 return InvalidAssetId;
						 }
						 return Renderer.CreateEnvironment(*Image);
					 });

	Assets.SetLoader(EAssetType::Mesh,
					 [&Renderer](const std::filesystem::path& File) -> uint32
					 {
						 const std::optional<std::vector<uint8>> Bytes = ReadFile(File);
						 if (!Bytes)
						 {
							 return InvalidAssetId;
						 }
						 const FMeshImportResult Import =
							 ImportMeshFromMemory(Bytes->data(), Bytes->size(), PathToUtf8(File.filename()));
						 for (const std::string& Warning : Import.Warnings)
						 {
							 PP_LOG(Assets, Warning, "%s", Warning.c_str());
						 }
						 if (!Import.Mesh)
						 {
							 PP_LOG(Assets, Warning, "%s", Import.Error.c_str());
							 return InvalidAssetId;
						 }
						 return Renderer.CreateMesh(*Import.Mesh);
					 });

	Assets.Register(EAssetType::Mesh, "builtin:Cube", Renderer.CreateMesh(FMeshPrimitives::CreateBox(glm::vec3(1.0f))));
	Assets.Register(EAssetType::Mesh, "builtin:Sphere", Renderer.CreateMesh(FMeshPrimitives::CreateSphere(0.5f)));
	Assets.Register(EAssetType::Mesh, "builtin:Plane", Renderer.CreateMesh(FMeshPrimitives::CreatePlane(1.0f, 1.0f)));
}
