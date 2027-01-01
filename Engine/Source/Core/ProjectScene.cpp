#include "Core/ProjectScene.h"

#include "Core/AssetManager.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"
#include "Core/Scene.h"
#include "Core/SceneSerializer.h"
#include "Core/System.h"

#include <filesystem>
#include <optional>
#include <system_error>
#include <utility>

bool RequestProjectScene(FEngineLoop& Loop,
						 const FAssetManager& Assets,
						 std::string_view Reference,
						 const char* LogCategory)
{
	const auto Fail = [Reference, LogCategory](const char* Reason)
	{
		FLog::Logf(ELogVerbosity::Error,
				   LogCategory,
				   "Cannot open the scene '%s': %s",
				   std::string(Reference).c_str(),
				   Reason);
		return false;
	};
	if (Loop.IsChangingScene())
	{
		return Fail("the scene is being changed already");
	}
	std::optional<std::string> Path = FAssetManager::NormalizeReference(Reference);
	if (!Path)
	{
		return Fail("it is not a path inside the project");
	}
	std::error_code Error;
	if (!std::filesystem::is_regular_file(Assets.GetProjectRoot() / PathFromUtf8(*Path), Error))
	{
		return Fail("the project has no such file");
	}
	Loop.RequestScene(std::move(*Path));
	return true;
}

bool RequestSceneRestart(FEngineLoop& Loop, const char* LogCategory)
{
	if (Loop.IsChangingScene())
	{
		FLog::Logf(ELogVerbosity::Error, LogCategory, "Cannot start the scene anew: it is being changed already");
		return false;
	}
	Loop.RequestScene(Loop.GetScenePath());
	return true;
}

bool LoadProjectScene(FScene& Scene,
					  const FLevelChange& Change,
					  const FTypeRegistry& Types,
					  FAssetManager& Assets,
					  const char* LogCategory)
{
	const std::string& Path = Change.Path;
	const FSceneSerializer Serializer(Types, &Assets);
	const FSceneLoadResult Result = Change.Document
										? Serializer.Load(Scene, *Change.Document)
										: Serializer.LoadFromFile(Scene, Assets.GetProjectRoot() / PathFromUtf8(Path));
	for (const std::string& Warning : Result.Warnings)
	{
		FLog::Logf(ELogVerbosity::Warning, LogCategory, "%s: %s", Path.c_str(), Warning.c_str());
	}
	if (!Result.bSuccess)
	{
		FLog::Logf(
			ELogVerbosity::Error, LogCategory, "Cannot load the scene %s: %s", Path.c_str(), Result.Error.c_str());
	}
	return Result.bSuccess;
}
