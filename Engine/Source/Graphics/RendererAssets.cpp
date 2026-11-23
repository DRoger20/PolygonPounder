#include "Graphics/RendererAssets.h"

#include "Core/HdrImage.h"
#include "Core/ImageIO.h"
#include "Core/MeshData.h"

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

	Assets.Register(EAssetType::Mesh, "builtin:Cube", Renderer.CreateMesh(FMeshPrimitives::CreateBox(glm::vec3(1.0f))));
	Assets.Register(EAssetType::Mesh, "builtin:Sphere", Renderer.CreateMesh(FMeshPrimitives::CreateSphere(0.5f)));
	Assets.Register(EAssetType::Mesh, "builtin:Plane", Renderer.CreateMesh(FMeshPrimitives::CreatePlane(1.0f, 1.0f)));
}
