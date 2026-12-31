#include "Graphics/RendererAssets.h"

#include "Core/HdrImage.h"
#include "Core/ImageIO.h"
#include "Core/Log.h"
#include "Core/MeshData.h"
#include "Core/MeshImport.h"
#include "Core/ParticleImages.h"
#include "Core/PathUtf8.h"

#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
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

/**
 * The model the last part came from, kept for the next part: a model's prefab asks for its meshes and embedded
 * textures in a row.
 */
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

/** The model in a file, read unless it is the last one and has not changed; nullptr, with the reason logged, if not. */
const FModelData* LoadModel(FLastModel& Last, const std::filesystem::path& File)
{
	std::error_code Error;
	const std::filesystem::file_time_type Time = std::filesystem::last_write_time(File, Error);
	if (!Last.Model || Last.File != File || Last.Time != Time)
	{
		Last.Model.reset();
		const std::optional<std::vector<uint8>> Bytes = ReadFile(File);
		if (!Bytes)
		{
			return nullptr;
		}
		FModelImportResult Import = ImportModelFromMemory(Bytes->data(), Bytes->size(), PathToUtf8(File.filename()));
		LogImportWarnings(Import.Warnings);
		if (!Import.Model)
		{
			PP_LOG(Assets, Warning, "%s", Import.Error.c_str());
			return nullptr;
		}
		Last.File = File;
		Last.Time = Time;
		Last.Model = std::move(Import.Model);
	}
	return &*Last.Model;
}

/** The names of a model's parts or textures, for messages: "'Hull', 'Mast'". */
template <typename T>
std::string ListNames(const std::vector<T>& Items)
{
	std::string Names;
	for (const T& Item : Items)
	{
		Names += (Names.empty() ? "'" : ", '") + Item.Name + "'";
	}
	return Names;
}

/** The names of a list in the model in a file, or none. */
template <typename T>
std::vector<std::string>
GetNames(FLastModel& Last, const std::filesystem::path& File, std::vector<T> FModelData::* Items)
{
	std::vector<std::string> Names;
	const FModelData* Model = IsModelFileName(PathToUtf8(File.filename())) ? LoadModel(Last, File) : nullptr;
	if (Model != nullptr)
	{
		for (const T& Item : Model->*Items)
		{
			Names.push_back(Item.Name);
		}
	}
	return Names;
}

uint32 LoadModelMesh(const FMeshAndTextureTarget& Target,
					 FLastModel& Last,
					 const std::filesystem::path& File,
					 std::string_view Part)
{
	const FModelData* Model = LoadModel(Last, File);
	if (Model == nullptr)
	{
		return InvalidAssetId;
	}
	const FModelPart* Found = Model->FindPart(Part);
	if (Found == nullptr)
	{
		PP_LOG(Assets,
			   Warning,
			   "'%s' has no part '%s'; its parts are %s",
			   PathToUtf8(File.filename()).c_str(),
			   std::string(Part).c_str(),
			   ListNames(Model->Parts).c_str());
		return InvalidAssetId;
	}
	return Target.CreateMesh(Found->Mesh);
}

uint32 LoadModelTexture(const FMeshAndTextureTarget& Target,
						FLastModel& Last,
						const std::filesystem::path& File,
						std::string_view Part)
{
	const std::string FileName = PathToUtf8(File.filename());
	if (!IsModelFileName(FileName))
	{
		PP_LOG(Assets, Warning, "'%s' is not a model file: only those have textures inside them", FileName.c_str());
		return InvalidAssetId;
	}
	const FModelData* Model = LoadModel(Last, File);
	if (Model == nullptr)
	{
		return InvalidAssetId;
	}
	const FModelTexture* Found = Model->FindTexture(Part);
	if (Found == nullptr)
	{
		PP_LOG(Assets,
			   Warning,
			   "'%s' has no texture '%s' inside it; %s",
			   FileName.c_str(),
			   std::string(Part).c_str(),
			   Model->Textures.empty() ? "it has none" : ("its textures are " + ListNames(Model->Textures)).c_str());
		return InvalidAssetId;
	}
	const std::optional<FImageData> Image = LoadImageFromMemory(Found->Data.data(), Found->Data.size());
	if (!Image)
	{
		PP_LOG(Assets,
			   Warning,
			   "Cannot read the texture '%s' inside '%s': it is damaged, or not a PNG, JPEG, BMP or TGA image",
			   Found->Name.c_str(),
			   FileName.c_str());
		return InvalidAssetId;
	}
	return Target.CreateTexture(*Image);
}
} // namespace

void RegisterMeshAndTextureAssets(FAssetManager& Assets, const FMeshAndTextureTarget& Target)
{
	// Files are read here (rather than by path in the image loaders) so non-ASCII paths work on every platform.
	Assets.SetLoader(EAssetType::Texture,
					 [Target](const std::filesystem::path& File) -> uint32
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
						 return Target.CreateTexture(*Image);
					 });

	Assets.SetLoader(EAssetType::Mesh,
					 [Target](const std::filesystem::path& File) -> uint32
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
						 return Target.CreateMesh(*Import.Mesh);
					 });
	// One last model for both, so instantiating a model reads its file once.
	const auto Last = std::make_shared<FLastModel>();
	Assets.SetPartLoader(
		EAssetType::Mesh,
		[Target, Last](const std::filesystem::path& File, std::string_view Part)
		{ return LoadModelMesh(Target, *Last, File, Part); },
		[Last](const std::filesystem::path& File) { return GetNames(*Last, File, &FModelData::Parts); });
	Assets.SetPartLoader(
		EAssetType::Texture,
		[Target, Last](const std::filesystem::path& File, std::string_view Part)
		{ return LoadModelTexture(Target, *Last, File, Part); },
		[Last](const std::filesystem::path& File) { return GetNames(*Last, File, &FModelData::Textures); });

	Assets.Register(EAssetType::Mesh, "builtin:Cube", Target.CreateMesh(FMeshPrimitives::CreateBox(glm::vec3(1.0f))));
	Assets.Register(EAssetType::Mesh, "builtin:Sphere", Target.CreateMesh(FMeshPrimitives::CreateSphere(0.5f)));
	Assets.Register(EAssetType::Mesh, "builtin:Plane", Target.CreateMesh(FMeshPrimitives::CreatePlane(1.0f, 1.0f)));
	Assets.Register(EAssetType::Texture, "builtin:Smoke", Target.CreateTexture(MakeSmokePuffs()));
}

void RegisterRendererAssets(FAssetManager& Assets, FRenderer& Renderer)
{
	RegisterMeshAndTextureAssets(Assets,
								 {[&Renderer](const FMeshData& Mesh) { return Renderer.CreateMesh(Mesh); },
								  [&Renderer](const FImageData& Image)
								  { return Renderer.CreateTexture(Image, /*bGenerateMips*/ true, /*bSRGB*/ true); }});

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

	Assets.SetLoader(EAssetType::Font,
					 [&Renderer](const std::filesystem::path& File) -> uint32
					 {
						 std::optional<std::vector<uint8>> Bytes = ReadFile(File);
						 if (!Bytes)
						 {
							 return InvalidAssetId;
						 }
						 return Renderer.LoadFont(std::move(*Bytes), PathToUtf8(File.filename()));
					 });
}
