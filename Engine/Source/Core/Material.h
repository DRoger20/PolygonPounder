#pragma once

#include "Core/Components.h"
#include "Core/CoreTypes.h"
#include "Core/Json.h"

#include <glm/glm.hpp>

#include <array>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

/**
 * What a game needs of its materials.
 *
 * A material is a file, .material, a JSON document that is one of two things: a graph of nodes, which says how the
 * surface of a mesh comes about (Editor/MaterialGraph.h), or a child of another material, which has the same graph with
 * other values for its parameters:
 *
 *   { "Format": "PolygonPounderMaterial", "Version": 1, "Parent": "Materials/Brick.material",
 *     "Parameters": { "Tint": [1, 0.5, 0.4, 1], "Roughness": 0.3, "Bricks": "Textures/OldBricks.png" } }
 *
 * The editor compiles graphs to shaders. What comes of that is an FCompiledMaterial, in a file of its own in the
 * project's Intermediate folder, which exported games have too: games know nothing of graphs.
 */
inline constexpr const char* MaterialFormat = "PolygonPounderMaterial";
inline constexpr int32 MaterialVersion = 1;
inline constexpr const char* MaterialFileSuffix = ".material";

/** Whether a file's name ends with MaterialFileSuffix, in small or capital letters. */
bool IsMaterialFileName(std::string_view FileName);

/** The most numbers and textures that a material has: shaders have room for so many. */
inline constexpr size_t MaxMaterialValues = 64;
inline constexpr size_t MaxMaterialTextures = 12;

/** How a material's surface is lit. */
enum class EMaterialShading : uint8
{
	/** By the scene's lights, as everything in the world. */
	DefaultLit,
	/** Not at all: it has the colour that it gives off, such as a screen or a hologram. */
	Unlit,
};

/** How the numbers in a texture are read. */
enum class EMaterialTextureKind : uint8
{
	/** As colours that people see, which files have in sRGB. */
	Color,
	/** As they are: roughness, height, masks. */
	Data,
	/** As the directions of a normal map. */
	Normal,
};

/** A number, or several, that children of a material can change. */
struct FMaterialValue
{
	/** Empty for one that no child can change. */
	std::string Name;
	/** How many numbers it has, 1 to 4: the others mean nothing. */
	uint32 NumComponents = 1;
	glm::vec4 Default{0.0f};
};

struct FMaterialTexture
{
	/** Empty for one that no child can change. */
	std::string Name;
	/** The file, as the asset manager knows it; empty for white, or a flat normal map. */
	std::string Default;
	EMaterialTextureKind Kind = EMaterialTextureKind::Color;

	bool operator==(const FMaterialTexture&) const = default;
};

/** The shaders of a material, SPIR-V each. */
enum class EMaterialShader : uint8
{
	/** What the surface looks like. */
	Color,
	/** Where it is, for materials that are not solid everywhere; the others need none of these. */
	AlphaTest,
	Pick,
	OutlineMask,
};
inline constexpr size_t NumMaterialShaders = 4;

/** A material that is ready to be drawn. */
struct FCompiledMaterial
{
	/** Of the engine's shaders that it was compiled with (GetMaterialInterfaceId, Graphics/MaterialInterface.h). */
	uint64 InterfaceId = 0;
	/** Of the graph that it was made of, to find out whether that has changed since. */
	uint64 SourceId = 0;
	EAlphaMode AlphaMode = EAlphaMode::Opaque;
	EMaterialShading Shading = EMaterialShading::DefaultLit;
	float AlphaCutoff = 0.5f;
	bool bTwoSided = false;
	/** In the order that the shaders have them in. */
	std::vector<FMaterialValue> Values;
	std::vector<FMaterialTexture> Textures;
	std::array<std::vector<uint32>, NumMaterialShaders> Shaders;

	const FMaterialValue* FindValue(std::string_view Name) const;
	const FMaterialTexture* FindTexture(std::string_view Name) const;
};

std::vector<uint8> WriteCompiledMaterial(const FCompiledMaterial& Material);
/** Returns nothing, with the reason in OutError, if the bytes are none. */
std::optional<FCompiledMaterial> ReadCompiledMaterial(std::span<const uint8> Bytes, std::string& OutError);

/** Writes the file beside the old one and puts it in its place, so that nobody reads half of one. */
bool SaveCompiledMaterial(const FCompiledMaterial& Material, const std::filesystem::path& File);
std::optional<FCompiledMaterial> LoadCompiledMaterial(const std::filesystem::path& File, std::string& OutError);

/** The folder of a project for what compilers make, which can be deleted at any time. */
inline constexpr const char* IntermediateFolderName = "Intermediate";

/** The folder of a project with its compiled materials, which exported games have under the same name. */
inline constexpr const char* CompiledMaterialsFolder = "Intermediate/Materials";

/** Where the compiled form of a material is that the project knows as Reference, such as "Materials/Brick.material". */
std::filesystem::path GetCompiledMaterialPath(const std::filesystem::path& ProjectRoot, std::string_view Reference);

/** What a child puts in the place of a parameter's default: numbers, or the path of a texture. */
using FMaterialParameter = std::variant<glm::vec4, std::string>;
using FMaterialParameters = std::map<std::string, FMaterialParameter, std::less<>>;

/** A material that has the graph of another one. */
struct FMaterialChild
{
	/** A path in the project: of a graph, or of another child. */
	std::string Parent;
	FMaterialParameters Parameters;

	bool operator==(const FMaterialChild&) const = default;
};

/** Whether a document is that of a child rather than a graph. */
bool IsMaterialChild(const FJson& Document);

/**
 * Whether a document is of a version that this engine reads; if not, OutError says why.
 */
bool CheckMaterialDocument(const FJson& Document, std::string& OutError);

/**
 * Reads the document of a child. A parameter that is neither numbers nor a text is left out, with a warning. Nothing,
 * with the reason, if it names no parent.
 */
std::optional<FMaterialChild>
ReadMaterialChild(const FJson& Document, std::vector<std::string>& OutWarnings, std::string& OutError);

FJson WriteMaterialChild(const FMaterialChild& Child);

/** A material as the scene uses it: compiled, with the values of its parameters. */
struct FMaterialInstance
{
	std::shared_ptr<const FCompiledMaterial> Material;
	/** As many as the material has. */
	std::vector<glm::vec4> Values;
	/** Paths of the textures, as many as the material has. */
	std::vector<std::string> Textures;

	FMaterialInstance() = default;
	/** With the material's defaults. */
	explicit FMaterialInstance(std::shared_ptr<const FCompiledMaterial> InMaterial);

	/**
	 * Gives parameters other values. Warnings name those that the material does not have, or that are a texture in one
	 * and numbers in the other.
	 */
	void Apply(const FMaterialParameters& Parameters, std::vector<std::string>& OutWarnings);
};

/**
 * Gives the compiled form of a graph of the project, of which it gets the document; null, with the reason in OutError,
 * if it cannot. Called from any thread.
 */
using FMaterialShaderSource = std::function<std::shared_ptr<const FCompiledMaterial>(
	std::string_view Reference, const FJson& Document, std::string& OutError)>;

/**
 * Takes what the editor has compiled from the project's Intermediate folder, as games do. InterfaceId is the one that
 * it has to have been compiled with.
 */
FMaterialShaderSource MakeCompiledMaterialSource(std::filesystem::path ProjectRoot, uint64 InterfaceId);

struct FMaterialLoadResult
{
	/** Without a material if that cannot be used, for the reason in Error. */
	FMaterialInstance Instance;
	std::string Error;
	/** What could not be used of a child's document. */
	std::vector<std::string> Warnings;
	/** The files of the project that it was made of: its own, then its parent's and so on up to the graph. */
	std::vector<std::string> Files;
};

/** Reads a material of a project, with all that it has from its parents. Can be called from any thread. */
FMaterialLoadResult
LoadMaterial(const std::filesystem::path& ProjectRoot, std::string_view Reference, const FMaterialShaderSource& Source);
