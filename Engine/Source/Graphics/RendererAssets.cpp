#include "Graphics/RendererAssets.h"

#include "Core/ByteStream.h"
#include "Core/FileCache.h"
#include "Core/HdrImage.h"
#include "Core/ImageIO.h"
#include "Core/LandscapeLibrary.h"
#include "Core/Log.h"
#include "Core/MeshData.h"
#include "Core/MeshImport.h"
#include "Core/MeshSimplifier.h"
#include "Core/ParticleImages.h"
#include "Core/PathUtf8.h"
#include "Graphics/MaterialInterface.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
void LogImportWarnings(const std::vector<std::string>& Warnings)
{
	for (const std::string& Warning : Warnings)
	{
		PP_LOG(Assets, Warning, "%s", Warning.c_str());
	}
}

/** The models that parts come from: a model's prefab asks for its meshes and embedded textures in a row. */
using FModelCache = TFileCache<FModelData>;

/** The model in a file, or nothing, with the reason logged. */
std::optional<FModelData> ReadModel(const std::filesystem::path& File)
{
	const std::optional<std::vector<uint8>> Bytes = ReadFileBytes(File);
	if (!Bytes)
	{
		return std::nullopt;
	}
	FModelImportResult Import = ImportModelFromMemory(Bytes->data(), Bytes->size(), PathToUtf8(File.filename()));
	LogImportWarnings(Import.Warnings);
	if (!Import.Model)
	{
		PP_LOG(Assets, Warning, "%s", Import.Error.c_str());
	}
	return std::move(Import.Model);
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
GetNames(FModelCache& Models, const std::filesystem::path& File, std::vector<T> FModelData::* Items)
{
	std::vector<std::string> Names;
	const std::shared_ptr<const FModelData> Model =
		IsModelFileName(PathToUtf8(File.filename())) ? Models.Find(File) : nullptr;
	if (Model != nullptr)
	{
		for (const T& Item : (*Model).*Items)
		{
			Names.push_back(Item.Name);
		}
	}
	return Names;
}

/**
 * Keeps the model for as long as the part waits, so that whoever reads all its parts before finishing any reads the
 * file once.
 */
FAssetFinisher KeepModel(FAssetFinisher Finisher, std::shared_ptr<const FModelData> Model)
{
	return Finisher ? [Finisher = std::move(Finisher), Model = std::move(Model)]() { return Finisher(); }
					: FAssetFinisher();
}

FAssetFinisher ReadModelMesh(const FMeshAndTextureTarget& Target,
							 FModelCache& Models,
							 const std::filesystem::path& File,
							 std::string_view Part)
{
	std::shared_ptr<const FModelData> Model = Models.Find(File);
	if (Model == nullptr)
	{
		return {};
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
		return {};
	}
	return KeepModel(Target.TakeMesh(Found->Mesh), std::move(Model));
}

FAssetFinisher ReadModelTexture(const FMeshAndTextureTarget& Target,
								FModelCache& Models,
								const std::filesystem::path& File,
								std::string_view Part)
{
	const std::string FileName = PathToUtf8(File.filename());
	if (!IsModelFileName(FileName))
	{
		PP_LOG(Assets, Warning, "'%s' is not a model file: only those have textures inside them", FileName.c_str());
		return {};
	}
	std::shared_ptr<const FModelData> Model = Models.Find(File);
	if (Model == nullptr)
	{
		return {};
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
		return {};
	}
	std::optional<FImageData> Image = LoadImageFromMemory(Found->Data.data(), Found->Data.size());
	if (!Image)
	{
		PP_LOG(Assets,
			   Warning,
			   "Cannot read the texture '%s' inside '%s': it is damaged, or not a PNG, JPEG, BMP or TGA image",
			   Found->Name.c_str(),
			   FileName.c_str());
		return {};
	}
	return KeepModel(Target.TakeTexture(std::move(*Image)), std::move(Model));
}

/** Loads a material, saying what is wrong with it. */
FMaterialLoadResult
ReadMaterial(const std::filesystem::path& ProjectRoot, std::string_view Reference, const FMaterialShaderSource& Source)
{
	FMaterialLoadResult Result = LoadMaterial(ProjectRoot, Reference, Source);
	for (const std::string& Warning : Result.Warnings)
	{
		PP_LOG(Assets, Warning, "Material \"%s\": %s", std::string(Reference).c_str(), Warning.c_str());
	}
	if (Result.Instance.Material == nullptr)
	{
		PP_LOG(Assets,
			   Warning,
			   "The material \"%s\" cannot be used: %s",
			   std::string(Reference).c_str(),
			   Result.Error.c_str());
	}
	return Result;
}

} // namespace

std::vector<FTextureId> LoadMaterialTextures(FAssetManager& Assets, const FMaterialInstance& Material)
{
	std::vector<FTextureId> Ids;
	for (const std::string& Texture : Material.Textures)
	{
		Ids.push_back(Texture.empty() ? InvalidTextureId : Assets.Load(EAssetType::Texture, Texture));
	}
	return Ids;
}

void RegisterMaterialAssets(
	FAssetManager& Assets,
	FMaterialShaderSource Materials,
	std::function<FMaterialId(const FMaterialInstance& Material, std::span<const FTextureId> Textures)> Create)
{
	// The project's folder on its own, since files are read on threads that may outlive the asset manager.
	const std::filesystem::path Root = Assets.GetProjectRoot();
	Assets.SetNeedLister(EAssetType::Material,
						 [Root, Source = Materials](const std::filesystem::path& File)
						 {
							 std::vector<FAssetKey> Needs;
							 const FMaterialLoadResult Result =
								 LoadMaterial(Root, PathToUtf8(File.lexically_relative(Root)), Source);
							 for (const std::string& Texture : Result.Instance.Textures)
							 {
								 if (std::optional<std::string> Reference = FAssetManager::NormalizeReference(Texture))
								 {
									 Needs.push_back({EAssetType::Texture, std::move(*Reference)});
								 }
							 }
							 return Needs;
						 });
	Assets.SetReader(
		EAssetType::Material,
		[&Assets, Root, Source = std::move(Materials), Create = std::move(Create)](
			const std::filesystem::path& File) -> FAssetFinisher
		{
			std::error_code Error;
			if (!std::filesystem::is_regular_file(File, Error))
			{
				return {};
			}
			return [&Assets, Create, Result = ReadMaterial(Root, PathToUtf8(File.lexically_relative(Root)), Source)]()
			{ return Create(Result.Instance, LoadMaterialTextures(Assets, Result.Instance)); };
		});
}

bool ReloadMaterial(FAssetManager& Assets,
					FRenderer& Renderer,
					std::string_view Reference,
					const FMaterialShaderSource& Materials)
{
	const FMaterialId Id = Assets.Find(EAssetType::Material, Reference);
	if (Id == InvalidMaterialId)
	{
		return false;
	}
	const FMaterialLoadResult Result = ReadMaterial(Assets.GetProjectRoot(), Reference, Materials);
	return Renderer.ReplaceMaterial(Id, Result.Instance, LoadMaterialTextures(Assets, Result.Instance));
}

void RegisterMeshAndTextureAssets(FAssetManager& Assets, const FMeshAndTextureTarget& Target)
{
	// Files are read here (rather than by path in the image loaders) so non-ASCII paths work on every platform.
	Assets.SetReader(EAssetType::Texture,
					 [Target](const std::filesystem::path& File) -> FAssetFinisher
					 {
						 const std::optional<std::vector<uint8>> Bytes = ReadFileBytes(File);
						 if (!Bytes)
						 {
							 return {};
						 }
						 std::optional<FImageData> Image = LoadImageFromMemory(Bytes->data(), Bytes->size());
						 return Image ? Target.TakeTexture(std::move(*Image)) : FAssetFinisher();
					 });

	Assets.SetReader(EAssetType::Mesh,
					 [Target](const std::filesystem::path& File) -> FAssetFinisher
					 {
						 const std::optional<std::vector<uint8>> Bytes = ReadFileBytes(File);
						 if (!Bytes)
						 {
							 return {};
						 }
						 FMeshImportResult Import =
							 ImportMeshFromMemory(Bytes->data(), Bytes->size(), PathToUtf8(File.filename()));
						 LogImportWarnings(Import.Warnings);
						 if (!Import.Mesh)
						 {
							 PP_LOG(Assets, Warning, "%s", Import.Error.c_str());
							 return {};
						 }
						 return Target.TakeMesh(std::move(*Import.Mesh));
					 });
	// One for both, so instantiating a model reads its file once.
	const auto Models = std::make_shared<FModelCache>(&ReadModel);
	Assets.SetPartReader(
		EAssetType::Mesh,
		[Target, Models](const std::filesystem::path& File, std::string_view Part)
		{ return ReadModelMesh(Target, *Models, File, Part); },
		[Models](const std::filesystem::path& File) { return GetNames(*Models, File, &FModelData::Parts); });
	Assets.SetPartReader(
		EAssetType::Texture,
		[Target, Models](const std::filesystem::path& File, std::string_view Part)
		{ return ReadModelTexture(Target, *Models, File, Part); },
		[Models](const std::filesystem::path& File) { return GetNames(*Models, File, &FModelData::Textures); });

	Assets.Register(EAssetType::Mesh, "builtin:Cube", Target.TakeMesh(FMeshPrimitives::CreateBox(glm::vec3(1.0f)))());
	Assets.Register(EAssetType::Mesh, "builtin:Sphere", Target.TakeMesh(FMeshPrimitives::CreateSphere(0.5f))());
	Assets.Register(EAssetType::Mesh, "builtin:Plane", Target.TakeMesh(FMeshPrimitives::CreatePlane(1.0f, 1.0f))());
	Assets.Register(EAssetType::Texture, "builtin:Smoke", Target.TakeTexture(MakeSmokePuffs())());
}

void RegisterRendererAssets(FAssetManager& Assets, FRenderer& Renderer, FMaterialShaderSource Materials)
{
	RegisterMaterialAssets(Assets,
						   Materials ? std::move(Materials)
									 : MakeCompiledMaterialSource(Assets.GetProjectRoot(), GetMaterialInterfaceId()),
						   [&Renderer](const FMaterialInstance& Material, std::span<const FTextureId> MaterialTextures)
						   { return Renderer.CreateMaterial(Material, MaterialTextures); });
	RegisterMeshAndTextureAssets(
		Assets,
		{[&Renderer](FMeshData Mesh) -> FAssetFinisher
		 {
			 AddSimplerLevels(Mesh);
			 return [&Renderer, Mesh = std::move(Mesh)]() { return Renderer.CreateMesh(Mesh); };
		 },
		 [&Renderer](FImageData Image) -> FAssetFinisher
		 {
			 return [&Renderer,
					 Texture = FRenderer::PrepareTexture(std::move(Image), /*bGenerateMips*/ true, /*bSRGB*/ true)]()
			 { return Renderer.CreateTexture(Texture); };
		 }});

	RegisterLandscapeAssets(Assets, Renderer.GetLandscapes());

	Assets.SetReader(EAssetType::Environment,
					 [&Renderer](const std::filesystem::path& File) -> FAssetFinisher
					 {
						 const std::optional<std::vector<uint8>> Bytes = ReadFileBytes(File);
						 const std::optional<FHdrImage> Image =
							 Bytes ? LoadHdrImageFromMemory(Bytes->data(), Bytes->size()) : std::nullopt;
						 if (!Image)
						 {
							 return {};
						 }
						 return [&Renderer, Environment = FRenderer::PrepareEnvironment(*Image)]()
						 { return Renderer.CreateEnvironment(Environment); };
					 });

	Assets.SetReader(EAssetType::Font,
					 [&Renderer](const std::filesystem::path& File) -> FAssetFinisher
					 {
						 std::optional<std::vector<uint8>> Bytes = ReadFileBytes(File);
						 if (!Bytes)
						 {
							 return {};
						 }
						 return [&Renderer, Bytes = std::move(*Bytes), Name = PathToUtf8(File.filename())]()
						 { return Renderer.LoadFont(Bytes, Name); };
					 });
}
