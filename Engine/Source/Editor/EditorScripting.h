#pragma once

#include "Core/Components.h"
#include "Core/Scene.h"

#include <string>
#include <string_view>
#include <vector>

/**
 * What the editor uses code that entities run for, whatever its language: which classes there are, what their fields
 * are, and loading them again after a build. Entities name the classes and keep field values in entries
 * (FScriptEntry).
 *
 * For C# scripts the application implements it over its FScriptHost when the build has scripting, so the editor library
 * itself does not depend on the scripting module (FEditor::SetScripting). FEditorGameplay is the one for C++ classes
 * and Blueprints.
 */
class IEditorScripting
{
public:
	virtual ~IEditorScripting() = default;

	/**
	 * The public fields of a script class with the values a new instance starts with (FScriptHost::DescribeScript), or
	 * null if the class is unknown. The inspector asks every frame, so implementations cache: the list stays valid
	 * until the code is loaded again.
	 */
	virtual const std::vector<FScriptField>* DescribeScript(std::string_view ClassName) = 0;

	/** The script classes there are (FScriptHost::GetScriptClasses), in order; cached like DescribeScript. */
	virtual const std::vector<std::string>& GetScriptClasses() = 0;

	/** The classes a scene can have for its rules (FWorldSettingsComponent), which only C++ code has. Not cached. */
	virtual std::vector<std::string> GetGameModes() { return {}; }

	/**
	 * Loads the script assemblies again (hot reload). PlayScene is the scene being played, whose running scripts are
	 * replaced by instances of the new classes that keep their field values, or null when nothing plays. False (after
	 * logging why) if an assembly could not be loaded.
	 */
	virtual bool ReloadScripts(FScene* PlayScene) = 0;

	/**
	 * Play starts, not merely another scene of the game that plays: what the last game left in static members, where
	 * games keep what their scenes share, must be gone.
	 */
	virtual void OnPlayStarting() {}

	/**
	 * True once when the script assemblies have changed on disk (a build finished writing them) since they were last
	 * loaded. The editor asks about once a second and reloads when it is true.
	 */
	virtual bool HaveScriptsChanged() = 0;

	/**
	 * What the entity's running scripts hold now, while Scene plays: one entry per live instance, with the current
	 * values of its fields (FScriptHost::GetLiveScripts). Not cached.
	 */
	virtual std::vector<FScriptEntry> GetLiveScripts(FScene& Scene, FEntity Entity) = 0;
};
