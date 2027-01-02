#pragma once

#include "Core/Material.h"
#include "Editor/MaterialCompiler.h"

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class FAssetManager;
class FRenderer;

/**
 * A project's materials as the editor has them: compiled from their graphs when they are loaded, and made anew for all
 * meshes that have them when their files change, whoever writes them. It has to live longer than the asset manager that
 * has its source, and than the threads that load with it.
 */
class FEditorMaterials
{
public:
	/** ShaderCompiler is FGameBuildSettings::ShaderCompiler. */
	FEditorMaterials(std::filesystem::path InProjectRoot, std::string ShaderCompiler);

	FMaterialCompiler& GetCompiler() { return Compiler; }

	/** What RegisterRendererAssets takes. */
	FMaterialShaderSource GetSource();

	/**
	 * Makes those of the loaded materials anew of which a file has changed since the last call, their own or that of a
	 * parent. Returns how many. Written is a file that was written just now, which has changed whatever its time says.
	 */
	size_t Refresh(FAssetManager& Assets, FRenderer& Renderer, std::string_view Written = {});

private:
	/** The files that a material is made of, and when each was written. */
	using FFileTimes = std::vector<std::pair<std::string, std::filesystem::file_time_type>>;

	FFileTimes ReadTimes(const std::string& Reference) const;
	bool HasChanged(const FFileTimes& Files, std::string_view Written) const;
	/** The earliest time there is for a file that is not there. */
	std::filesystem::file_time_type GetTime(const std::string& Reference) const;

	std::filesystem::path ProjectRoot;
	FMaterialCompiler Compiler;
	/** By reference, for the loaded ones. */
	std::map<std::string, FFileTimes, std::less<>> Watched;
};
