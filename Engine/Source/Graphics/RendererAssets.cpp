#include "Graphics/RendererAssets.h"

#include "Core/HdrImage.h"
#include "Core/ImageIO.h"
#include "Core/Log.h"
#include "Core/MeshData.h"
#include "Core/MeshImport.h"
#include "Core/PathUtf8.h"

#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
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

/** The model the last part came from, kept for the next part: a model's prefab asks for its parts in a row. */
struct FLastModel
{
	std::filesystem::path File;
	std::filesystem::file_time_type Time;
	std::optional<FModelData> Model;
};

void LogImportWarnings(const std::vector<std::string>& Warnings)
{
	for (const std::string& Warning : Warnings)
	{
		PP_LOG(Assets, Warning, "%s", Warning.c_str());
	}
}

uint32 LoadModelPart(FRenderer& Renderer, FLastModel& Last, const std::filesystem::path& File, std::string_view Part)
{
	std::error_code Error;
	const std::filesystem::file_time_type Time = std::filesystem::last_write_time(File, Error);
	if (!Last.Model || Last.File != File || Last.Time != Time)
	{
		Last.Model.reset();
		const std::optional<std::vector<uint8>> Bytes = ReadFile(File);
		if (!Bytes)
		{
			return InvalidAssetId;
		}
		FModelImportResult Import = ImportModelFromMemory(Bytes->data(), Bytes->size(), PathToUtf8(File.filename()));
		LogImportWarnings(Import.Warnings);
		if (!Import.Model)
		{
			PP_LOG(Assets, Warning, "%s", Import.Error.c_str());
			return InvalidAssetId;
		}
		Last.File = File;
		Last.Time = Time;
		Last.Model = std::move(Import.Model);
	}
	const FModelPart* Found = Last.Model->FindPart(Part);
	if (Found == nullptr)
	{
		std::string Names;
		for (const FModelPart& Each : Last.Model->Parts)
		{
			Names += (Names.empty() ? "'" : ", '") + Each.Name + "'";
		}
		PP_LOG(Assets,
			   Warning,
			   "'%s' has no part '%s'; its parts are %s",
			   PathToUtf8(File.filename()).c_str(),
			   std::string(Part).c_str(),
			   Names.c_str());
		return InvalidAssetId;
	}
	return Renderer.CreateMesh(Found->Mesh);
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
						 LogImportWarnings(Import.Warnings);
						 if (!Import.Mesh)
						 {
							 PP_LOG(Assets, Warning, "%s", Import.Error.c_str());
							 return InvalidAssetId;
						 }
						 return Renderer.CreateMesh(*Import.Mesh);
					 });
	Assets.SetPartLoader(
		EAssetType::Mesh,
		[&Renderer, Last = std::make_shared<FLastModel>()](const std::filesystem::path& File, std::string_view Part)
		{ return LoadModelPart(Renderer, *Last, File, Part); });

	Assets.Register(EAssetType::Mesh, "builtin:Cube", Renderer.CreateMesh(FMeshPrimitives::CreateBox(glm::vec3(1.0f))));
	Assets.Register(EAssetType::Mesh, "builtin:Sphere", Renderer.CreateMesh(FMeshPrimitives::CreateSphere(0.5f)));
	Assets.Register(EAssetType::Mesh, "builtin:Plane", Renderer.CreateMesh(FMeshPrimitives::CreatePlane(1.0f, 1.0f)));
}
