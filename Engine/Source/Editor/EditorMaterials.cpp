#include "Editor/EditorMaterials.h"

#include "Core/AssetManager.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"
#include "Graphics/Renderer.h"
#include "Graphics/RendererAssets.h"

#include <algorithm>
#include <system_error>

FEditorMaterials::FEditorMaterials(std::filesystem::path InProjectRoot, std::string ShaderCompiler)
	: ProjectRoot(std::move(InProjectRoot)), Compiler(ProjectRoot, std::move(ShaderCompiler))
{
}

FMaterialShaderSource FEditorMaterials::GetSource()
{
	return [this](std::string_view Reference, const FJson& Document, std::string& OutError)
	{ return Compiler.Load(Reference, Document, OutError); };
}

size_t FEditorMaterials::Refresh(FAssetManager& Assets, FRenderer& Renderer, std::string_view Written)
{
	size_t NumChanged = 0;
	for (const auto& [Reference, Id] : Assets.GetAssets(EAssetType::Material))
	{
		const auto [Files, bNew] = Watched.try_emplace(Reference);
		if (bNew)
		{
			Files->second = ReadTimes(Reference);
		}
		if (!HasChanged(Files->second, Written))
		{
			continue;
		}
		// Before it is read, so that what is written meanwhile is seen the next time.
		Files->second = ReadTimes(Reference);
		ReloadMaterial(Assets, Renderer, Reference, GetSource());
		PP_LOG(Editor, Log, "The material %s changed: its meshes follow", Reference.c_str());
		++NumChanged;
	}
	return NumChanged;
}

FEditorMaterials::FFileTimes FEditorMaterials::ReadTimes(const std::string& Reference) const
{
	FFileTimes Times;
	// Only which files there are.
	const FMaterialLoadResult Result =
		LoadMaterial(ProjectRoot,
					 Reference,
					 [](std::string_view, const FJson&, std::string&) -> std::shared_ptr<const FCompiledMaterial>
					 { return nullptr; });
	for (const std::string& File : Result.Files)
	{
		Times.emplace_back(File, GetTime(File));
	}
	return Times;
}

bool FEditorMaterials::HasChanged(const FFileTimes& Files, std::string_view Written) const
{
	return std::any_of(Files.begin(),
					   Files.end(),
					   [this, Written](const auto& File)
					   { return File.first == Written || GetTime(File.first) != File.second; });
}

std::filesystem::file_time_type FEditorMaterials::GetTime(const std::string& Reference) const
{
	std::error_code Error;
	const std::filesystem::file_time_type Time =
		std::filesystem::last_write_time(ProjectRoot / PathFromUtf8(Reference), Error);
	return Error ? std::filesystem::file_time_type::min() : Time;
}
