#include "Editor/Thumbnails.h"

#include "Core/Animation.h"
#include "Core/AnimationAssets.h"
#include "Core/AssetManager.h"
#include "Core/Components.h"
#include "Core/ImageIO.h"
#include "Core/MeshImport.h"
#include "Core/Particles.h"
#include "Core/PathUtf8.h"
#include "Core/Prefab.h"
#include "Core/Scene.h"
#include "Core/SceneSerializer.h"
#include "Core/WidgetLayout.h"
#include "Graphics/Renderer.h"
#include "Graphics/RendererAssets.h"
#include "Ui/ImGuiRenderer.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace
{
constexpr std::string_view ImageSuffixes[] = {".png", ".jpg", ".jpeg", ".bmp", ".tga"};

/** Whether a name ends so, in small or capital letters. Suffix has small ones. */
bool HasSuffix(std::string_view Name, std::string_view Suffix)
{
	const auto ToLower = [](char Letter)
	{ return Letter >= 'A' && Letter <= 'Z' ? static_cast<char>(Letter - 'A' + 'a') : Letter; };
	return Name.size() >= Suffix.size() && std::equal(Suffix.begin(),
													  Suffix.end(),
													  Name.end() - static_cast<std::ptrdiff_t>(Suffix.size()),
													  [&ToLower](char A, char B) { return A == ToLower(B); });
}

/** Says that this thread makes a picture, while it lives. */
class FWorkScope
{
public:
	FWorkScope() { bWorking = true; }
	~FWorkScope() { bWorking = false; }

	FWorkScope(const FWorkScope&) = delete;
	FWorkScope& operator=(const FWorkScope&) = delete;

	static thread_local bool bWorking;
};

thread_local bool FWorkScope::bWorking = false;

std::optional<FImageData> ReadImage(const std::filesystem::path& File)
{
	std::ifstream Stream(File, std::ios::binary);
	const std::vector<uint8> Bytes((std::istreambuf_iterator<char>(Stream)), std::istreambuf_iterator<char>());
	return LoadImageFromMemory(Bytes.data(), Bytes.size());
}

/** A texture as sharp as it can be seen in a picture. */
FImageData ShrinkTexture(const FImageData& Image)
{
	constexpr uint32 LargestSide = FThumbnails::Size * 4;
	const uint32 Side = std::max(Image.Width, Image.Height);
	if (Side <= LargestSide)
	{
		return Image;
	}
	std::vector<FImageData> Smaller = GenerateMipChain(Image);
	size_t Level = 0;
	while (std::max(Smaller[Level].Width, Smaller[Level].Height) > LargestSide)
	{
		++Level;
	}
	return std::move(Smaller[Level]);
}

FBounds Join(const FBounds& A, const FBounds& B)
{
	return FBounds{glm::min(A.Min, B.Min), glm::max(A.Max, B.Max)};
}

/** A ball with a material. */
FJson MakeBallDocument(const std::string& Material)
{
	FJson Mesh = FJson::object();
	Mesh["Mesh"] = "builtin:Sphere";
	Mesh["Material"] = Material;
	FJson Entity = FJson::object();
	Entity["Id"] = 0;
	Entity["Name"] = "Ball";
	Entity["Components"]["MeshRenderer"] = std::move(Mesh);
	FJson Document = FJson::object();
	Document["Format"] = FSceneSerializer::FormatName;
	Document["Version"] = FSceneSerializer::FormatVersion;
	Document["Entities"] = FJson::array();
	Document["Entities"].push_back(std::move(Entity));
	return Document;
}

/** Plays the scene's effects until there is something of them to be seen, and says where that is. */
std::optional<FBounds> PlayParticles(FScene& Scene)
{
	constexpr float Seconds = 1.0f;
	// Also those that wait for a game to play them.
	Scene.GetRegistry().ForEach<FParticleSystemComponent>([](FEntity, FParticleSystemComponent& System)
														  { System.bPlaying = true; });
	UpdateParticles(Scene, Seconds);
	std::optional<FBounds> Bounds;
	Scene.GetRegistry().ForEach<FParticleSystemComponent>(
		[&Scene, &Bounds](FEntity Entity, FParticleSystemComponent& System)
		{
			if (!System.Particles.empty())
			{
				const FBounds Box = GetParticleBounds(System, Scene.GetWorldMatrix(Entity));
				Bounds = Bounds ? Join(*Bounds, Box) : Box;
			}
		});
	return Bounds;
}

/** Looks at a box from its front right and above, from where it just fits into the picture. */
FRenderView MakeView(const FBounds& Bounds)
{
	constexpr float Yaw = 0.6f;
	constexpr float Pitch = -0.45f;
	constexpr float FovYDegrees = 30.0f;
	/** What is left free around it, as a part of the way to it. */
	constexpr float Margin = 1.06f;

	const glm::quat Rotation =
		glm::angleAxis(Yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::angleAxis(Pitch, glm::vec3(1.0f, 0.0f, 0.0f));
	const glm::quat ToCamera = glm::conjugate(Rotation);
	const float Slope = glm::tan(glm::radians(FovYDegrees) * 0.5f);
	const glm::vec3 HalfExtent = Bounds.GetExtent() * 0.5f;
	const float Radius = std::max(glm::length(HalfExtent), 1.0e-3f);
	float Distance = Radius * 0.1f;
	for (int32 Corner = 0; Corner < 8; ++Corner)
	{
		const glm::vec3 Signs(
			(Corner & 1) != 0 ? 1.0f : -1.0f, (Corner & 2) != 0 ? 1.0f : -1.0f, (Corner & 4) != 0 ? 1.0f : -1.0f);
		const glm::vec3 Point = ToCamera * (HalfExtent * Signs);
		Distance = std::max(Distance, std::max(std::abs(Point.x), std::abs(Point.y)) / Slope + Point.z);
	}
	Distance *= Margin;

	FRenderView View;
	View.CameraToWorld =
		glm::translate(glm::mat4(1.0f), Bounds.GetCenter() + Rotation * glm::vec3(0.0f, 0.0f, Distance)) *
		glm::mat4_cast(Rotation);
	View.Camera.FovYDegrees = FovYDegrees;
	View.Camera.NearPlane = std::max(Distance - Radius * 1.1f, Distance * 0.01f);
	View.Camera.FarPlane = Distance + Radius * 1.1f;
	View.Camera.ClearColor = glm::vec4(0.012f, 0.012f, 0.012f, 1.0f);
	View.bDrawWidgets = false;
	return View;
}

/** A sun from the upper left of a view, unless the scene has one. */
void AddSun(FScene& Scene, const FRenderView& View)
{
	FRegistry& Registry = Scene.GetRegistry();
	bool bHasSun = false;
	Registry.ForEach<FDirectionalLightComponent>([&bHasSun](FEntity, FDirectionalLightComponent&) { bHasSun = true; });
	if (bHasSun)
	{
		return;
	}
	const FEntity Sun = Scene.CreateEntity("Sun");
	FDirectionalLightComponent& Light = Registry.AddComponent<FDirectionalLightComponent>(Sun);
	Light.Intensity = 2.0f;
	Light.ShadowDistance = View.Camera.FarPlane;
	Registry.GetComponent<FTransformComponent>(Sun).Rotation = glm::quat_cast(glm::mat3(View.CameraToWorld)) *
															   glm::angleAxis(-0.7f, glm::vec3(0.0f, 1.0f, 0.0f)) *
															   glm::angleAxis(-0.5f, glm::vec3(1.0f, 0.0f, 0.0f));
}
} // namespace

struct FThumbnails::FContent
{
	explicit FContent(const std::filesystem::path& ProjectRoot) : Assets(ProjectRoot) {}

	/** An image's picture. */
	std::optional<FImageData> Picture;

	/** What a model or prefab adds to a scene. */
	std::optional<FJson> Document;
	struct FMaterial
	{
		FMaterialInstance Instance;
		/** Where they are in Textures. */
		std::vector<uint32> TextureIds;
	};
	/** All that the document names. The ids of meshes, textures and materials are where they are in the next three. */
	FAssetManager Assets;
	std::vector<FMeshData> Meshes;
	std::vector<FImageData> Textures;
	std::vector<FMaterial> Materials;
	FAnimationLibrary Animations;
};

/** Gives a scene what was read for it, once a renderer has it: files are not read again. */
class FThumbnails::FContentResolver final : public IAssetResolver
{
public:
	FContentResolver(FContent& InContent, FRenderer& Renderer) : Content(InContent)
	{
		for (const FMeshData& Mesh : Content.Meshes)
		{
			MeshIds.push_back(Renderer.CreateMesh(Mesh));
		}
		for (const FImageData& Texture : Content.Textures)
		{
			TextureIds.push_back(Renderer.CreateTexture(Texture, /*bGenerateMips*/ true, /*bSRGB*/ true));
		}
		for (const FContent::FMaterial& Material : Content.Materials)
		{
			std::vector<uint32> Ids;
			for (const uint32 Id : Material.TextureIds)
			{
				Ids.push_back(Id < TextureIds.size() ? TextureIds[Id] : InvalidTextureId);
			}
			MaterialIds.push_back(Renderer.CreateMaterial(Material.Instance, Ids));
		}
	}

	std::string GetAssetPath(EAssetType, uint32) const override { return std::string(); }
	FPrefabLibrary* GetPrefabs() override { return Content.Assets.GetPrefabs(); }

	uint32 ResolveAssetPath(EAssetType Type, std::string_view Path) override
	{
		const uint32 Id = Content.Assets.Find(Type, Path);
		switch (Type)
		{
			case EAssetType::Mesh:
				return Id < MeshIds.size() ? MeshIds[Id] : InvalidAssetId;
			case EAssetType::Texture:
				return Id < TextureIds.size() ? TextureIds[Id] : InvalidAssetId;
			case EAssetType::Skeleton:
			case EAssetType::Animation:
			case EAssetType::Landscape:
				return Id;
			case EAssetType::Material:
				return Id < MaterialIds.size() ? MaterialIds[Id] : InvalidAssetId;
			case EAssetType::Environment:
			case EAssetType::Sound:
			case EAssetType::Font:
				break;
		}
		return InvalidAssetId;
	}

private:
	FContent& Content;
	std::vector<uint32> MeshIds;
	std::vector<uint32> TextureIds;
	std::vector<uint32> MaterialIds;
};

FThumbnails::FThumbnails(FRenderDevice& InDevice,
						 const FTypeRegistry& InTypes,
						 std::filesystem::path InProjectRoot,
						 nvrhi::Format TargetFormat,
						 FMaterialShaderSource InMaterials)
	: Device(InDevice), Types(InTypes), ProjectRoot(std::move(InProjectRoot)),
	  Format(FImGuiRenderer::GetImageFormat(TargetFormat)), Materials(std::move(InMaterials)),
	  CommandList(Device.GetDevice()->createCommandList())
{
}

FThumbnails::~FThumbnails() = default;

bool FThumbnails::IsImage(std::string_view FileName)
{
	return std::any_of(std::begin(ImageSuffixes),
					   std::end(ImageSuffixes),
					   [FileName](std::string_view Suffix) { return HasSuffix(FileName, Suffix); });
}

bool FThumbnails::HasPicture(std::string_view FileName)
{
	return IsImage(FileName) || IsModelFileName(FileName) || IsPrefabFileName(FileName) || IsMaterialFileName(FileName);
}

bool FThumbnails::IsWorking()
{
	return FWorkScope::bWorking;
}

nvrhi::ITexture* FThumbnails::Get(const std::string& Path, std::filesystem::file_time_type Time)
{
	const auto Found = Pictures.find(Path);
	if ((Found == Pictures.end() || Found->second.Time != Time) && HasPicture(Path))
	{
		Wanted.push_back({Path, Time});
	}
	return Found == Pictures.end() ? nullptr : Found->second.Texture.Get();
}

void FThumbnails::Update(bool bMayDraw)
{
	const FWorkScope Scope;
	for (auto It = Reads.begin(); It != Reads.end();)
	{
		const bool bDraws = !IsImage(It->File.Path);
		if ((bDraws && !bMayDraw) || It->Content.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
		{
			++It;
			continue;
		}
		const std::unique_ptr<FContent> Content = It->Content.get();
		nvrhi::TextureHandle Texture;
		if (Content->Picture)
		{
			Texture = Upload(*Content->Picture);
		}
		else if (Content->Document)
		{
			Texture = Draw(*Content);
			bMayDraw = false;
		}
		Pictures[It->File.Path] = {It->File.Time, Texture};
		It = Reads.erase(It);
	}

	for (const FFileState& File : std::exchange(Wanted, {}))
	{
		const auto Found = Pictures.find(File.Path);
		const bool bMade = Found != Pictures.end() && Found->second.Time == File.Time;
		const bool bReading = std::any_of(
			Reads.begin(), Reads.end(), [&File](const FRead& Other) { return Other.File.Path == File.Path; });
		if (!bMade && !bReading && Reads.size() < MaxReads)
		{
			Reads.push_back({File,
							 std::async(std::launch::async,
										[&Types = Types, Root = ProjectRoot, Source = Materials, Path = File.Path]
										{ return Read(Types, Root, Source, Path); })});
		}
	}
}

std::unique_ptr<FThumbnails::FContent> FThumbnails::Read(const FTypeRegistry& Types,
														 const std::filesystem::path& ProjectRoot,
														 const FMaterialShaderSource& Materials,
														 const std::string& Path)
{
	const FWorkScope Scope;
	const std::filesystem::path File = ProjectRoot / PathFromUtf8(Path);
	auto Content = std::make_unique<FContent>(ProjectRoot);
	if (IsImage(Path))
	{
		const std::optional<FImageData> Image = ReadImage(File);
		if (Image)
		{
			Content->Picture = MakeSquareImage(*Image, Size);
		}
		return Content;
	}
	if (IsMaterialFileName(Path))
	{
		Content->Document = MakeBallDocument(Path);
	}
	else
	{
		Content->Document = LoadPrefabDocument(ProjectRoot, File).Document;
	}
	if (Content->Document)
	{
		RegisterMeshAndTextureAssets(Content->Assets,
									 {[&Meshes = Content->Meshes](FMeshData Mesh) -> FAssetFinisher
									  {
										  return [&Meshes, Mesh = std::move(Mesh)]()
										  {
											  Meshes.push_back(Mesh);
											  return static_cast<uint32>(Meshes.size() - 1);
										  };
									  },
									  [&Textures = Content->Textures](FImageData Image) -> FAssetFinisher
									  {
										  return [&Textures, Small = ShrinkTexture(Image)]()
										  {
											  Textures.push_back(Small);
											  return static_cast<uint32>(Textures.size() - 1);
										  };
									  }});
		RegisterAnimationAssets(Content->Assets, Content->Animations);
		if (Materials)
		{
			RegisterMaterialAssets(
				Content->Assets,
				Materials,
				[&Taken = Content->Materials](const FMaterialInstance& Material, std::span<const FTextureId> Textures)
				{
					Taken.push_back({Material, {Textures.begin(), Textures.end()}});
					return static_cast<uint32>(Taken.size() - 1);
				});
		}
		// Reads all that the document names.
		FScene Scene;
		FSceneSerializer(Types, &Content->Assets).Load(Scene, *Content->Document);
	}
	return Content;
}

nvrhi::TextureHandle FThumbnails::Upload(const FImageData& Image)
{
	nvrhi::TextureHandle Texture = Device.CreateRenderTarget(Image.Width, Image.Height, Format, "Thumbnail");
	if (Texture)
	{
		CommandList->open();
		CommandList->writeTexture(Texture, 0, 0, Image.Pixels.data(), static_cast<size_t>(Image.Width) * 4);
		CommandList->close();
		Device.GetDevice()->executeCommandList(CommandList);
	}
	return Texture;
}

nvrhi::TextureHandle FThumbnails::Draw(FContent& Content)
{
	const std::unique_ptr<FRenderer> Renderer = FRenderer::Create(Device);
	if (!Renderer)
	{
		return nullptr;
	}
	FContentResolver Resolver(Content, *Renderer);
	FScene Scene;
	FSceneSerializer(Types, &Resolver).Load(Scene, *Content.Document);
	Content.Animations.UpdatePoses(Scene);

	std::vector<FEntity> Entities;
	Scene.GetRegistry().ForEach<FTransformComponent>([&Entities](FEntity Entity, FTransformComponent&)
													 { Entities.push_back(Entity); });
	const std::optional<FBounds> Particles = PlayParticles(Scene);
	std::optional<FBounds> Bounds = Renderer->GetWorldBounds(Scene, Entities);
	if (!Bounds)
	{
		Bounds = Particles;
	}
	if (!Bounds && !HasScreenWidgets(Scene))
	{
		return nullptr;
	}
	FRenderView View = MakeView(Bounds.value_or(FBounds{}));
	View.bDrawWidgets = !Bounds;
	AddSun(Scene, View);
	Renderer->SetAmbientColor(glm::vec3(0.15f));
	Renderer->SetShadowMapSize(1024);
	nvrhi::TextureHandle Texture = Device.CreateRenderTarget(Size, Size, Format, "Thumbnail");
	return Texture && Renderer->Render(Scene, Texture, &View) ? Texture : nullptr;
}
