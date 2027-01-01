#include "Core/Prefab.h"

#include "Core/AssetManager.h"
#include "Core/PathUtf8.h"
#include "Core/PrefabLibrary.h"
#include "Core/SceneSerializer.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <system_error>

namespace
{
FJson ToJson(const glm::vec3& Value)
{
	return FJson::array({Value.x, Value.y, Value.z});
}

/** A channel's name in documents (see RegisterEngineTypes). */
const char* ToName(ETextureChannel Channel)
{
	switch (Channel)
	{
		case ETextureChannel::Red:
			return "Red";
		case ETextureChannel::Green:
			return "Green";
		case ETextureChannel::Blue:
			return "Blue";
		case ETextureChannel::Alpha:
			return "Alpha";
	}
	return "Red";
}

/** An alpha mode's name in documents (see RegisterEngineTypes). */
const char* ToName(EAlphaMode Mode)
{
	switch (Mode)
	{
		case EAlphaMode::Opaque:
			return "Opaque";
		case EAlphaMode::Cutout:
			return "Cutout";
		case EAlphaMode::Blend:
			return "Blend";
	}
	return "Opaque";
}

/** The folder part of a project reference ("Models" for "Models/Ship.fbx"), empty at the project root. */
std::string_view GetFolder(std::string_view Reference)
{
	const size_t Slash = Reference.find_last_of('/');
	return Slash == std::string_view::npos ? std::string_view() : Reference.substr(0, Slash);
}

std::optional<std::string> InFolder(std::string_view Folder, std::string_view Path)
{
	return FAssetManager::NormalizeReference(Folder.empty() ? std::string(Path)
															: std::string(Folder) + "/" + std::string(Path));
}

/** The reference of a material's texture (see MakeModelPrefab), or empty when there is none it could have. */
std::string FindTexture(const FModelData& Model,
						std::string_view ModelReference,
						const FModelTextureSource& Source,
						const std::function<bool(std::string_view Reference)>& FileExists)
{
	// References take what follows a "#" as a part of the file, so they cannot name files with one.
	const auto IsFile = [&FileExists](const std::optional<std::string>& Reference)
	{ return Reference && Reference->find('#') == std::string::npos && FileExists(*Reference); };
	const std::string_view Folder = GetFolder(ModelReference);
	const std::optional<std::string> AsNamed = Source.File.empty() ? std::nullopt : InFolder(Folder, Source.File);
	if (IsFile(AsNamed))
	{
		return *AsNamed;
	}
	if (Source.Embedded >= 0)
	{
		return std::string(ModelReference) + "#" + Model.Textures[static_cast<size_t>(Source.Embedded)].Name;
	}
	const std::string_view FileName = std::string_view(Source.File).substr(Source.File.find_last_of('/') + 1);
	const std::optional<std::string> Beside = FileName.empty() ? std::nullopt : InFolder(Folder, FileName);
	if (IsFile(Beside))
	{
		return *Beside;
	}
	return AsNamed ? *AsNamed : Beside.value_or(std::string());
}

std::optional<std::vector<uint8>> ReadBytes(const std::filesystem::path& File)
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

std::filesystem::path ToFile(const std::filesystem::path& ProjectRoot, std::string_view Reference)
{
	return ProjectRoot / std::filesystem::path(std::u8string(Reference.begin(), Reference.end()));
}
} // namespace

FJson MakeModelPrefab(const FModelData& Model,
					  std::string_view ModelReference,
					  const std::function<bool(std::string_view Reference)>& FileExists)
{
	const std::string_view Folder = GetFolder(ModelReference);
	const std::string_view FileName = ModelReference.substr(Folder.empty() ? 0 : Folder.size() + 1);
	const std::string_view Stem = FileName.substr(0, FileName.find_last_of('.'));

	const auto MakeMeshRenderer = [&](const FModelPart& Part)
	{
		FJson MeshRenderer = FJson::object();
		MeshRenderer["Mesh"] = std::string(ModelReference) + "#" + Part.Name;
		if (Part.Material >= 0)
		{
			const FModelMaterial& Material = Model.Materials[static_cast<size_t>(Part.Material)];
			const auto AddTexture = [&](const char* Property, const FModelTextureSource& Source)
			{
				const std::string Texture = FindTexture(Model, ModelReference, Source, FileExists);
				if (!Texture.empty())
				{
					MeshRenderer[Property] = Texture;
				}
			};
			// Maps with a channel of their own. Red is the component's default.
			const auto AddMap = [&](const std::string& Map, const FModelTextureSource& Source, ETextureChannel Channel)
			{
				AddTexture((Map + "Texture").c_str(), Source);
				if (Channel != ETextureChannel::Red)
				{
					MeshRenderer[Map + "Channel"] = ToName(Channel);
				}
			};
			MeshRenderer["BaseColor"] =
				FJson::array({Material.BaseColor.r, Material.BaseColor.g, Material.BaseColor.b, Material.BaseColor.a});
			AddTexture("Texture", Material.BaseColorTexture);
			MeshRenderer["Metallic"] = Material.Metallic;
			AddMap("Metallic", Material.MetallicTexture, Material.MetallicChannel);
			MeshRenderer["Roughness"] = Material.Roughness;
			AddMap("Roughness", Material.RoughnessTexture, Material.RoughnessChannel);
			AddTexture("NormalTexture", Material.NormalTexture);
			AddMap("Occlusion", Material.OcclusionTexture, Material.OcclusionChannel);
			if (Material.EmissiveColor != glm::vec3(0.0f))
			{
				MeshRenderer["EmissiveColor"] = ToJson(Material.EmissiveColor);
				MeshRenderer["EmissiveIntensity"] = Material.EmissiveIntensity;
				AddTexture("EmissiveTexture", Material.EmissiveTexture);
			}
			if (Material.AlphaMode != EAlphaMode::Opaque)
			{
				MeshRenderer["AlphaMode"] = ToName(Material.AlphaMode);
			}
			if (Material.bDoubleSided)
			{
				MeshRenderer["DoubleSided"] = true;
			}
		}
		return MeshRenderer;
	};

	const auto MakeDocument = [](FJson Entities)
	{
		return FJson{{"Format", "PolygonPounderScene"},
					 {"Version", FSceneSerializer::FormatVersion},
					 {"Entities", std::move(Entities)}};
	};
	const auto GetMaterialName = [&Model](const FModelPart& Part)
	{
		const std::string Name =
			Part.Material >= 0 ? Model.Materials[static_cast<size_t>(Part.Material)].Name : std::string();
		return Name.empty() ? Part.Name : Name;
	};
	const auto GetNodeName = [](const FModelNode& Node) { return Node.Name.empty() ? std::string("Node") : Node.Name; };

	FJson Entities = FJson::array();
	if (Model.IsAnimated())
	{
		FJson Player = FJson::object();
		Player["Skeleton"] = std::string(ModelReference);
		if (!Model.Animations.empty())
		{
			Player["Animation"] = std::string(ModelReference) + "#" + Model.Animations.front();
		}
		Entities.push_back(FJson{
			{"Id", 0}, {"Name", std::string(Stem)}, {"Components", FJson{{"AnimationPlayer", std::move(Player)}}}});
		for (const FModelPart& Part : Model.Parts)
		{
			const size_t Node = static_cast<size_t>(Part.Node);
			const bool bOnlyPart =
				std::count_if(Model.Parts.begin(),
							  Model.Parts.end(),
							  [&Part](const FModelPart& Other) { return Other.Node == Part.Node; }) == 1;
			FJson Components = FJson::object();
			if (!Part.Mesh.IsSkinned())
			{
				Components["BoneAttachment"] = FJson{{"Bone", Model.Skeleton.GetBones()[Node].Name}};
			}
			Components["MeshRenderer"] = MakeMeshRenderer(Part);
			Entities.push_back(FJson{{"Id", static_cast<int32>(Entities.size())},
									 {"Name", bOnlyPart ? GetNodeName(Model.Nodes[Node]) : GetMaterialName(Part)},
									 {"Parent", 0},
									 {"Components", std::move(Components)}});
		}
		return MakeDocument(std::move(Entities));
	}

	Entities.push_back(FJson{{"Id", 0}, {"Name", std::string(Stem)}, {"Components", FJson::object()}});
	// Node i is entity i + 1, and entities of their own for parts are numbered after the nodes, but listed right after
	// their node, so they come before its child nodes in the hierarchy.
	int32 NextId = static_cast<int32>(Model.Nodes.size()) + 1;
	for (size_t NodeIndex = 0; NodeIndex < Model.Nodes.size(); ++NodeIndex)
	{
		const FModelNode& Node = Model.Nodes[NodeIndex];
		const int32 NodeId = static_cast<int32>(NodeIndex) + 1;
		std::vector<const FModelPart*> Parts;
		for (const FModelPart& Part : Model.Parts)
		{
			if (Part.Node == static_cast<int32>(NodeIndex))
			{
				Parts.push_back(&Part);
			}
		}

		FJson Components = FJson::object();
		Components["Transform"] =
			FJson{{"Position", ToJson(Node.Position)},
				  {"Rotation", FJson::array({Node.Rotation.x, Node.Rotation.y, Node.Rotation.z, Node.Rotation.w})},
				  {"Scale", ToJson(Node.Scale)}};
		if (Parts.size() == 1)
		{
			Components["MeshRenderer"] = MakeMeshRenderer(*Parts.front());
		}
		Entities.push_back(FJson{{"Id", NodeId},
								 {"Name", GetNodeName(Node)},
								 {"Parent", Node.Parent < 0 ? 0 : Node.Parent + 1},
								 {"Components", std::move(Components)}});
		if (Parts.size() > 1)
		{
			for (const FModelPart* Part : Parts)
			{
				Entities.push_back(FJson{{"Id", NextId++},
										 {"Name", GetMaterialName(*Part)},
										 {"Parent", NodeId},
										 {"Components", FJson{{"MeshRenderer", MakeMeshRenderer(*Part)}}}});
			}
		}
	}
	return MakeDocument(std::move(Entities));
}

FPrefabDocumentResult LoadPrefabDocument(const std::filesystem::path& ProjectRoot, const std::filesystem::path& File)
{
	FPrefabDocumentResult Result;
	if (!IsModelFileName(PathToUtf8(File.filename())))
	{
		Result.Document = LoadJsonFile(File, &Result.Error);
		return Result;
	}

	// Never the throwing overloads: absolute() of an empty path throws on some standard libraries.
	std::error_code FileError;
	std::error_code RootError;
	const std::filesystem::path AbsoluteFile = std::filesystem::absolute(File, FileError);
	const std::filesystem::path AbsoluteRoot =
		ProjectRoot.empty() ? std::filesystem::path() : std::filesystem::absolute(ProjectRoot, RootError);
	const std::filesystem::path Relative =
		AbsoluteRoot.empty() || FileError || RootError
			? std::filesystem::path()
			: AbsoluteFile.lexically_normal().lexically_relative(AbsoluteRoot.lexically_normal());
	const std::optional<std::string> Reference =
		Relative.empty() ? std::nullopt : FAssetManager::NormalizeReference(PathToUtf8(Relative));
	if (!Reference)
	{
		Result.Error = "Models are instantiated from inside the project, and " + PathToUtf8(File) + " is not";
		return Result;
	}
	if (Reference->find('#') != std::string::npos)
	{
		Result.Error =
			"Model file names cannot contain '#', which asset references use for the parts of a file: " + *Reference;
		return Result;
	}
	const std::optional<std::vector<uint8>> Bytes = ReadBytes(File);
	if (!Bytes)
	{
		Result.Error = "Cannot read " + PathToUtf8(File);
		return Result;
	}

	const std::string_view Folder = GetFolder(*Reference);
	const FModelFileReader ReadFile = [&ProjectRoot, Folder](std::string_view Path) -> std::optional<std::vector<uint8>>
	{
		const std::optional<std::string> Beside = InFolder(Folder, Path);
		return Beside && Beside->find('#') == std::string::npos ? ReadBytes(ToFile(ProjectRoot, *Beside))
																: std::nullopt;
	};
	FModelImportResult Import =
		ImportModelFromMemory(Bytes->data(), Bytes->size(), PathToUtf8(File.filename()), ReadFile);
	Result.Warnings = std::move(Import.Warnings);
	if (!Import.Model)
	{
		Result.Error = std::move(Import.Error);
		return Result;
	}
	Result.Document = MakeModelPrefab(*Import.Model,
									  *Reference,
									  [&ProjectRoot](std::string_view Path)
									  {
										  std::error_code Error;
										  return std::filesystem::is_regular_file(ToFile(ProjectRoot, Path), Error);
									  });
	return Result;
}

bool IsPrefabFileName(std::string_view Name)
{
	return Name.ends_with(".prefab.json");
}

std::optional<FJson>
MakeInstanceDocument(const FTypeRegistry& Types, FPrefabLibrary& Prefabs, const std::filesystem::path& File)
{
	const std::optional<std::string> Reference = Prefabs.GetReference(File);
	const FPrefabBaseline* const Baseline =
		Reference && !IsModelFileName(*Reference) ? Prefabs.FindBaseline(*Reference, Types) : nullptr;
	if (Baseline == nullptr)
	{
		return std::nullopt;
	}
	FJson Document = FSceneSerializer::MakeInstanceDocument(*Reference);
	FJson& Entity = Document["Entities"][0];
	const auto NoEntities = [](FEntity) { return FJson(); };
	FJson Transform = FSceneSerializer(Types).SaveComponents(Baseline->Scene, Baseline->Root, NoEntities)["Transform"];
	Transform.erase("Scale");
	Entity["Name"] = Baseline->Scene.GetRegistry().GetComponent<FNameComponent>(Baseline->Root).Name;
	Entity["Components"]["Transform"] = std::move(Transform);
	return Document;
}
