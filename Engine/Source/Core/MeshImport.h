#pragma once

#include "Core/MeshData.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/** What reading a model file gave. */
struct FMeshImportResult
{
	/** The file's meshes as one, when it could be read; empty otherwise. */
	std::optional<FMeshData> Mesh;
	/** Why the file could not be read, when Mesh is empty. */
	std::string Error;
	/** Problems that did not stop the import, such as skipped faces. */
	std::vector<std::string> Warnings;
};

/**
 * Reads a model file, FBX (binary or ASCII) or Wavefront OBJ, into one triangle mesh in engine space: every mesh in
 * the file, placed by its node's transform, converted to metres with +Y up (FBX files say how they are set up; OBJ
 * files are taken to be in metres with +Y up, as most tools write them). Faces are triangulated, missing normals are
 * computed, texture coordinates are flipped to the engine's top row first convention (missing ones are zero), and
 * mirrored parts keep their faces pointing outwards. Points and lines are skipped with a warning.
 *
 * FileName names the data in messages and picks the format by its extension (".fbx" or ".obj", in any case). The
 * import fails for other extensions, unreadable data and files without any triangle. Files the model refers to (an
 * OBJ's .mtl, FBX textures) are never opened: model files may come from anywhere.
 */
FMeshImportResult ImportMeshFromMemory(const uint8* Data, size_t Size, std::string_view FileName);

/** Reads a model file from disk (see ImportMeshFromMemory). */
FMeshImportResult ImportMeshFromFile(const std::filesystem::path& File);
