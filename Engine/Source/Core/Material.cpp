#include "Core/Material.h"

#include "Core/AssetManager.h"
#include "Core/ByteStream.h"
#include "Core/PathUtf8.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace
{
constexpr std::array<char, 8> CompiledMagic = {'P', 'P', 'S', 'H', 'A', 'D', 'E', 'R'};
constexpr uint32 CompiledVersion = 1;
/** No material has a shader of as many words. */
constexpr uint32 MaxShaderWords = 1u << 24;

constexpr const char* AlphaModeNames[] = {"Opaque", "Cutout", "Blend"};
constexpr const char* ShadingNames[] = {"DefaultLit", "Unlit"};
constexpr const char* TextureKindNames[] = {"Color", "Data", "Normal"};

/** The value whose name is in Document[Key], or the first one without one. */
template <typename T, size_t Count>
T ReadName(const FJson& Document, const char* Key, const char* const (&Names)[Count])
{
	const auto Found = Document.find(Key);
	if (Found != Document.end() && Found->is_string())
	{
		const std::string Name = Found->get<std::string>();
		const auto Index = std::find(std::begin(Names), std::end(Names), Name) - std::begin(Names);
		return Index < static_cast<std::ptrdiff_t>(Count) ? static_cast<T>(Index) : T{};
	}
	return T{};
}

std::string ReadText(const FJson& Document, const char* Key)
{
	const auto Found = Document.find(Key);
	return Found != Document.end() && Found->is_string() ? Found->get<std::string>() : std::string();
}

/** Numbers as one (for all four) or a list of two to four; what it does not name is 0, and the last is 1. */
std::optional<glm::vec4> ReadNumbers(const FJson& Value)
{
	if (Value.is_number())
	{
		return glm::vec4(Value.get<float>());
	}
	if (!Value.is_array() || Value.size() < 2 || Value.size() > 4)
	{
		return std::nullopt;
	}
	glm::vec4 Numbers(0.0f, 0.0f, 0.0f, 1.0f);
	for (size_t Index = 0; Index < Value.size(); ++Index)
	{
		if (!Value[Index].is_number())
		{
			return std::nullopt;
		}
		Numbers[static_cast<glm::length_t>(Index)] = Value[Index].get<float>();
	}
	return Numbers;
}

FJson WriteNumbers(const glm::vec4& Numbers)
{
	return FJson::array({Numbers.x, Numbers.y, Numbers.z, Numbers.w});
}

template <typename T>
const T* FindByName(const std::vector<T>& Items, std::string_view Name)
{
	const auto Found = std::find_if(Items.begin(), Items.end(), [Name](const T& Item) { return Item.Name == Name; });
	return Name.empty() || Found == Items.end() ? nullptr : &*Found;
}
} // namespace

bool IsMaterialFileName(std::string_view FileName)
{
	const std::string_view Suffix = MaterialFileSuffix;
	const auto ToLower = [](char Letter)
	{ return Letter >= 'A' && Letter <= 'Z' ? static_cast<char>(Letter - 'A' + 'a') : Letter; };
	return FileName.size() >= Suffix.size() && std::equal(Suffix.begin(),
														  Suffix.end(),
														  FileName.end() - static_cast<std::ptrdiff_t>(Suffix.size()),
														  [&ToLower](char A, char B) { return A == ToLower(B); });
}

const FMaterialValue* FCompiledMaterial::FindValue(std::string_view Name) const
{
	return FindByName(Values, Name);
}

const FMaterialTexture* FCompiledMaterial::FindTexture(std::string_view Name) const
{
	return FindByName(Textures, Name);
}

std::vector<uint8> WriteCompiledMaterial(const FCompiledMaterial& Material)
{
	FJson Header = FJson::object();
	Header["AlphaMode"] = AlphaModeNames[static_cast<size_t>(Material.AlphaMode)];
	Header["Shading"] = ShadingNames[static_cast<size_t>(Material.Shading)];
	Header["AlphaCutoff"] = Material.AlphaCutoff;
	Header["TwoSided"] = Material.bTwoSided;
	FJson& Values = Header["Values"] = FJson::array();
	for (const FMaterialValue& Value : Material.Values)
	{
		FJson Entry = FJson::object();
		Entry["Name"] = Value.Name;
		Entry["Components"] = Value.NumComponents;
		Entry["Default"] = WriteNumbers(Value.Default);
		Values.push_back(std::move(Entry));
	}
	FJson& Textures = Header["Textures"] = FJson::array();
	for (const FMaterialTexture& Texture : Material.Textures)
	{
		FJson Entry = FJson::object();
		Entry["Name"] = Texture.Name;
		Entry["Default"] = Texture.Default;
		Entry["Kind"] = TextureKindNames[static_cast<size_t>(Texture.Kind)];
		Textures.push_back(std::move(Entry));
	}
	const std::string HeaderText = WriteJson(Header, false);

	std::vector<uint8> Bytes;
	AppendBytes<char>(Bytes, CompiledMagic);
	AppendBytes<uint32>(Bytes, std::array{CompiledVersion});
	AppendBytes<uint64>(Bytes, std::array{Material.InterfaceId, Material.SourceId});
	AppendBytes<uint32>(Bytes, std::array{static_cast<uint32>(HeaderText.size())});
	AppendBytes<char>(Bytes, HeaderText);
	for (const std::vector<uint32>& Shader : Material.Shaders)
	{
		AppendBytes<uint32>(Bytes, std::array{static_cast<uint32>(Shader.size())});
		AppendBytes<uint32>(Bytes, Shader);
	}
	return Bytes;
}

std::optional<FCompiledMaterial> ReadCompiledMaterial(std::span<const uint8> Bytes, std::string& OutError)
{
	FByteReader Reader{Bytes};
	std::array<char, CompiledMagic.size()> Magic{};
	Reader.Read(std::span<char>(Magic));
	if (!Reader.bOk || Magic != CompiledMagic)
	{
		OutError = "it is no compiled material";
		return std::nullopt;
	}
	if (Reader.Read<uint32>() != CompiledVersion)
	{
		OutError = "it was compiled by another version of the engine";
		return std::nullopt;
	}
	FCompiledMaterial Material;
	Material.InterfaceId = Reader.Read<uint64>();
	Material.SourceId = Reader.Read<uint64>();
	const uint32 HeaderSize = Reader.Read<uint32>();
	if (!Reader.bOk || HeaderSize > Reader.Bytes.size())
	{
		OutError = "it ends too early";
		return std::nullopt;
	}
	std::string HeaderText(HeaderSize, '\0');
	Reader.Read(std::span<char>(HeaderText));
	const std::optional<FJson> Header = ParseJson(HeaderText);
	if (!Header || !Header->is_object())
	{
		OutError = "it is damaged";
		return std::nullopt;
	}
	Material.AlphaMode = ReadName<EAlphaMode>(*Header, "AlphaMode", AlphaModeNames);
	Material.Shading = ReadName<EMaterialShading>(*Header, "Shading", ShadingNames);
	if (const auto Cutoff = Header->find("AlphaCutoff"); Cutoff != Header->end() && Cutoff->is_number())
	{
		Material.AlphaCutoff = Cutoff->get<float>();
	}
	if (const auto TwoSided = Header->find("TwoSided"); TwoSided != Header->end() && TwoSided->is_boolean())
	{
		Material.bTwoSided = TwoSided->get<bool>();
	}
	if (const auto Values = Header->find("Values"); Values != Header->end() && Values->is_array())
	{
		for (const FJson& Entry : *Values)
		{
			FMaterialValue Value;
			Value.Name = ReadText(Entry, "Name");
			if (const auto Count = Entry.find("Components"); Count != Entry.end() && Count->is_number_unsigned())
			{
				Value.NumComponents = std::clamp(Count->get<uint32>(), 1u, 4u);
			}
			if (const auto Default = Entry.find("Default"); Default != Entry.end())
			{
				Value.Default = ReadNumbers(*Default).value_or(glm::vec4(0.0f));
			}
			Material.Values.push_back(std::move(Value));
		}
	}
	if (const auto Textures = Header->find("Textures"); Textures != Header->end() && Textures->is_array())
	{
		for (const FJson& Entry : *Textures)
		{
			Material.Textures.push_back({ReadText(Entry, "Name"),
										 ReadText(Entry, "Default"),
										 ReadName<EMaterialTextureKind>(Entry, "Kind", TextureKindNames)});
		}
	}
	for (std::vector<uint32>& Shader : Material.Shaders)
	{
		const uint32 NumWords = Reader.Read<uint32>();
		if (!Reader.bOk || NumWords > MaxShaderWords || NumWords > Reader.Bytes.size() / sizeof(uint32))
		{
			OutError = "it ends too early";
			return std::nullopt;
		}
		Shader.resize(NumWords);
		Reader.Read(std::span<uint32>(Shader));
	}
	if (Material.Values.size() > MaxMaterialValues || Material.Textures.size() > MaxMaterialTextures ||
		Material.Shaders[static_cast<size_t>(EMaterialShader::Color)].empty())
	{
		OutError = "it is damaged";
		return std::nullopt;
	}
	return Material;
}

bool SaveCompiledMaterial(const FCompiledMaterial& Material, const std::filesystem::path& File)
{
	return ReplaceFile(File, WriteCompiledMaterial(Material));
}

std::optional<FCompiledMaterial> LoadCompiledMaterial(const std::filesystem::path& File, std::string& OutError)
{
	const std::optional<std::vector<uint8>> Bytes = ReadFileBytes(File);
	if (!Bytes)
	{
		OutError = "there is no compiled material";
		return std::nullopt;
	}
	return ReadCompiledMaterial(*Bytes, OutError);
}

std::filesystem::path GetCompiledMaterialPath(const std::filesystem::path& ProjectRoot, std::string_view Reference)
{
	return ProjectRoot / CompiledMaterialsFolder / PathFromUtf8(std::string(Reference) + ".compiled");
}

bool IsMaterialChild(const FJson& Document)
{
	return Document.is_object() && Document.contains("Parent");
}

bool CheckMaterialDocument(const FJson& Document, std::string& OutError)
{
	if (!Document.is_object() || ReadText(Document, "Format") != MaterialFormat)
	{
		OutError = std::string("it is no material: its Format has to be \"") + MaterialFormat + "\"";
		return false;
	}
	const auto Version = Document.find("Version");
	if (Version == Document.end() || !Version->is_number_integer() || *Version != MaterialVersion)
	{
		OutError = "its Version has to be " + std::to_string(MaterialVersion);
		return false;
	}
	return true;
}

std::optional<FMaterialChild>
ReadMaterialChild(const FJson& Document, std::vector<std::string>& OutWarnings, std::string& OutError)
{
	if (!CheckMaterialDocument(Document, OutError))
	{
		return std::nullopt;
	}
	FMaterialChild Child;
	Child.Parent = ReadText(Document, "Parent");
	if (Child.Parent.empty())
	{
		OutError = "its Parent has to be the path of a material";
		return std::nullopt;
	}
	const auto Parameters = Document.find("Parameters");
	if (Parameters == Document.end())
	{
		return Child;
	}
	if (!Parameters->is_object())
	{
		OutWarnings.push_back("Parameters has to be an object with a value for each name");
		return Child;
	}
	for (const auto& [Name, Value] : Parameters->items())
	{
		if (Value.is_string())
		{
			Child.Parameters.insert_or_assign(Name, Value.get<std::string>());
		}
		else if (const std::optional<glm::vec4> Numbers = ReadNumbers(Value))
		{
			Child.Parameters.insert_or_assign(Name, *Numbers);
		}
		else
		{
			OutWarnings.push_back("The parameter '" + Name +
								  "' has to be a number, a list of 2 to 4 numbers or the path of a texture");
		}
	}
	return Child;
}

FJson WriteMaterialChild(const FMaterialChild& Child)
{
	FJson Document = FJson::object();
	Document["Format"] = MaterialFormat;
	Document["Version"] = MaterialVersion;
	Document["Parent"] = Child.Parent;
	FJson& Parameters = Document["Parameters"] = FJson::object();
	for (const auto& [Name, Value] : Child.Parameters)
	{
		if (const glm::vec4* const Numbers = std::get_if<glm::vec4>(&Value))
		{
			const bool bOne = Numbers->x == Numbers->y && Numbers->y == Numbers->z && Numbers->z == Numbers->w;
			Parameters[Name] = bOne ? FJson(Numbers->x) : WriteNumbers(*Numbers);
		}
		else
		{
			Parameters[Name] = std::get<std::string>(Value);
		}
	}
	return Document;
}

FMaterialInstance::FMaterialInstance(std::shared_ptr<const FCompiledMaterial> InMaterial)
	: Material(std::move(InMaterial))
{
	if (Material != nullptr)
	{
		for (const FMaterialValue& Value : Material->Values)
		{
			Values.push_back(Value.Default);
		}
		for (const FMaterialTexture& Texture : Material->Textures)
		{
			Textures.push_back(Texture.Default);
		}
	}
}

void FMaterialInstance::Apply(const FMaterialParameters& Parameters, std::vector<std::string>& OutWarnings)
{
	for (const auto& [Name, Parameter] : Parameters)
	{
		const FMaterialValue* const Value = Material != nullptr ? Material->FindValue(Name) : nullptr;
		const FMaterialTexture* const Texture = Material != nullptr ? Material->FindTexture(Name) : nullptr;
		const glm::vec4* const Numbers = std::get_if<glm::vec4>(&Parameter);
		if (Value != nullptr && Numbers != nullptr)
		{
			Values[static_cast<size_t>(Value - Material->Values.data())] = *Numbers;
		}
		else if (Texture != nullptr && Numbers == nullptr)
		{
			Textures[static_cast<size_t>(Texture - Material->Textures.data())] = std::get<std::string>(Parameter);
		}
		else if (Value != nullptr || Texture != nullptr)
		{
			OutWarnings.push_back(
				"The parameter '" + Name + "' " +
				(Value != nullptr ? "is made of numbers, not a texture" : "is a texture, not numbers"));
		}
		else
		{
			OutWarnings.push_back("The material has no parameter '" + Name + "'");
		}
	}
}

FMaterialShaderSource MakeCompiledMaterialSource(std::filesystem::path ProjectRoot, uint64 InterfaceId)
{
	return
		[ProjectRoot = std::move(ProjectRoot), InterfaceId](
			std::string_view Reference, const FJson&, std::string& OutError) -> std::shared_ptr<const FCompiledMaterial>
	{
		std::optional<FCompiledMaterial> Material =
			LoadCompiledMaterial(GetCompiledMaterialPath(ProjectRoot, Reference), OutError);
		if (!Material)
		{
			OutError += "; the editor compiles materials";
			return nullptr;
		}
		if (Material->InterfaceId != InterfaceId)
		{
			OutError = "it was compiled for another version of the engine; the editor compiles it again";
			return nullptr;
		}
		return std::make_shared<const FCompiledMaterial>(std::move(*Material));
	};
}

FMaterialLoadResult
LoadMaterial(const std::filesystem::path& ProjectRoot, std::string_view Reference, const FMaterialShaderSource& Source)
{
	FMaterialLoadResult Result;
	std::vector<FMaterialParameters> Changes;
	std::string Current(Reference);
	for (;;)
	{
		const std::optional<std::string> Path = FAssetManager::NormalizeReference(Current);
		if (!Path)
		{
			Result.Error = "'" + Current + "' is not a path inside the project";
			return Result;
		}
		if (std::find(Result.Files.begin(), Result.Files.end(), *Path) != Result.Files.end())
		{
			Result.Error = "it is its own parent, by way of " + Result.Files.back();
			return Result;
		}
		// Said of parents only: everybody knows which file is asked for.
		const std::string Where = Result.Files.empty() ? "" : "its parent " + *Path + ": ";
		Result.Files.push_back(*Path);
		std::string Error;
		const std::optional<FJson> Document = LoadJsonFile(ProjectRoot / PathFromUtf8(*Path), &Error);
		if (!Document || !CheckMaterialDocument(*Document, Error))
		{
			Result.Error = Where + Error;
			return Result;
		}
		if (!IsMaterialChild(*Document))
		{
			std::shared_ptr<const FCompiledMaterial> Material = Source(*Path, *Document, Error);
			if (Material == nullptr)
			{
				Result.Error = Where + Error;
				return Result;
			}
			Result.Instance = FMaterialInstance(std::move(Material));
			break;
		}
		std::optional<FMaterialChild> Child = ReadMaterialChild(*Document, Result.Warnings, Error);
		if (!Child)
		{
			Result.Error = Where + Error;
			return Result;
		}
		Changes.push_back(std::move(Child->Parameters));
		Current = std::move(Child->Parent);
	}
	// From the one below the graph to the one that was asked for, whose say is the last.
	for (auto Parameters = Changes.rbegin(); Parameters != Changes.rend(); ++Parameters)
	{
		Result.Instance.Apply(*Parameters, Result.Warnings);
	}
	return Result;
}
