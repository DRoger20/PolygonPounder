#pragma once

#include "Core/CoreTypes.h"
#include "Core/Json.h"

#include <filesystem>
#include <string>
#include <vector>

/** How the game's window opens (Project.json's "Window"). The editor does not use it. */
struct FProjectWindow
{
	static constexpr int32 MaxSize = 16384;

	/** The window's title; empty for the project's Name. */
	std::string Title;
	/** The window's size in screen coordinates, from 1 to MaxSize; also the size of offscreen screenshots. */
	int32 Width = 1280;
	int32 Height = 720;
	/** Fills the primary monitor at its current resolution instead of opening a window of the size above. */
	bool bFullscreen = false;
	/** Whether the player can resize the window. */
	bool bResizable = true;

	bool operator==(const FProjectWindow&) const = default;
};

/**
 * How much is done for the looks of the image (Project.json's "Rendering"), in the game and in the editor. Less of it
 * is for computers with slow graphics or little graphics memory.
 */
struct FProjectRendering
{
	static constexpr int32 MaxShadowMapSize = 8192;

	/** The samples of each pixel that smooth the edges of meshes: 1 (no anti-aliasing), 2, 4 or 8. */
	int32 AntiAliasing = 4;
	/**
	 * The width in pixels of each of the directional light's shadow maps, from 0 (no shadows) to MaxShadowMapSize.
	 * Twice the size is twice as sharp and takes four times the memory: 64 MB with 2048. All point and spot lights
	 * share one map, twice as wide as these and as large in memory as the four of them together, up to 8192.
	 */
	int32 ShadowMapSize = 2048;

	bool operator==(const FProjectRendering&) const = default;
};

/** A key that sets off an action of the game while pressed, such as Jump on Space. */
struct FInputActionKey
{
	std::string Name;
	/** As gameplay code's FKey names them: "Space", "W", "LeftMouseButton", "Gamepad_FaceButton_Bottom"; or "None". */
	std::string Key;

	bool operator==(const FInputActionKey&) const = default;
};

/**
 * A key that moves an axis of the game while held, such as MoveForward by 1 on W and by -1 on S. Mouse movements
 * ("MouseX", "MouseY", "MouseWheelAxis") move it by how far the mouse moved, times Scale, and a gamepad's sticks and
 * triggers ("Gamepad_LeftX", "Gamepad_RightTriggerAxis") by where they are, from -1 to 1.
 */
struct FInputAxisKey
{
	std::string Name;
	std::string Key;
	float Scale = 1.0f;

	bool operator==(const FInputAxisKey&) const = default;
};

/**
 * The names the game's code binds input to and the keys behind them (Project.json's "Input"), like Unreal's action and
 * axis mappings: the code asks for "Jump", and the project says which keys jump.
 */
struct FProjectInput
{
	std::vector<FInputActionKey> Actions;
	std::vector<FInputAxisKey> Axes;

	bool operator==(const FProjectInput&) const = default;
};

/**
 * A game project's settings, kept in Project.json at the project's root folder:
 *
 *     { "Format": "PolygonPounderProject", "Version": 1, "Name": "Pong",
 *       "StartScene": "Scenes/Main.scene.json", "LoadingScene": "Scenes/Loading.scene.json",
 *       "GameModule": "Pong",
 *       "GameMode": "PongGameMode", "GameInstance": "PongGameInstance",
 *       "Input": { "Actions": [ { "Name": "Serve", "Key": "Space" } ],
 *                  "Axes": [ { "Name": "MoveUp", "Key": "W", "Scale": 1 }, { "Name": "MoveUp", "Key": "S", "Scale": -1
 * } ] }, "ScriptProject": "Scripts/Pong.Scripts.csproj", "ScriptAssemblies": ["Scripts/bin/Pong.Scripts.dll"],
 *       "Window": { "Title": "Pong!", "Width": 1280, "Height": 720, "Fullscreen": false, "Resizable": true },
 *       "Rendering": { "AntiAliasing": 4, "ShadowMapSize": 2048 },
 *       "Icon": "Textures/Ball.png", "ExportIgnore": ["*.psd", "Textures/Drafts"] }
 *
 * Paths are relative to the project folder, with forward slashes, and may not lead out of it (see
 * FAssetManager::NormalizeReference); they are stored normalised. Every setting is optional, and so is each of those in
 * "Window" and "Rendering".
 */
struct FProject
{
	static constexpr const char* FileName = "Project.json";
	static constexpr const char* FormatName = "PolygonPounderProject";
	static constexpr int32 FormatVersion = 1;

	std::string Name;
	/** The scene a game and the editor open first, or empty for none. */
	std::string StartScene;
	/**
	 * The scene that plays while another one is read that the game opens, also the first one: a picture, and a progress
	 * bar that shows how much is there (FProgressBarComponent::bShowsLoading). It should need little itself. It has no
	 * player unless its World Settings name a game mode. Empty for none: the last image stays until the scene is there.
	 */
	std::string LoadingScene;
	/**
	 * The name of the game's C++ code (FGameModule), or empty without any: the library its CMakeLists.txt builds into
	 * Binaries (GetGameModulePath). An identifier.
	 */
	std::string GameModule;
	/**
	 * The C++ class, without its A, that rules the game (AGameModeBase or one deriving from it): it gives the player a
	 * controller and a pawn when a scene starts. Empty for none: the entities' classes and scripts run on their own. A
	 * scene can have another (FWorldSettingsComponent).
	 */
	std::string GameMode;
	/**
	 * The C++ class, without its U, that lasts from the game's first scene to its last (UGameInstance or one deriving
	 * from it), for what is kept between scenes. Empty for a plain one.
	 */
	std::string GameInstance;
	FProjectInput Input;
	/** The C# project that builds the script assemblies (the editor's Compile builds it with dotnet), or empty.
	 */
	std::string ScriptProject;
	/** The game's C# script assemblies, loaded in this order. */
	std::vector<std::string> ScriptAssemblies;
	FProjectWindow Window;
	FProjectRendering Rendering;
	/** The image on the game's window and executable; empty for Icon.png, if the project has one (LoadProjectIcon). */
	std::string Icon;
	/**
	 * What exports leave out of the game, such as the files that its textures are made from. An entry without a slash
	 * is the name of files and folders anywhere in the project, one with a slash a path in it, and a folder stands for
	 * all that is in it. '*' is any number of characters of a name and '?' any one; capitals do not matter.
	 */
	std::vector<std::string> ExportIgnore;

	bool operator==(const FProject&) const = default;
};

struct FProjectLoadResult
{
	/** False only when the document is not a project file at all; Error then says why. */
	bool bSuccess = false;
	std::string Error;
	/** Settings that were skipped (unknown names, values of the wrong type, paths outside the project). */
	std::vector<std::string> Warnings;
	FProject Project;
};

/**
 * Reads a project document. Like scene files, project files are written by hand and by AI agents, so only a wrong
 * format or version fails; anything else that is wrong becomes a warning naming the setting, and the setting keeps
 * its default.
 */
FProjectLoadResult LoadProject(const FJson& Document);

/** LoadJsonFile followed by LoadProject. Unreadable or unparsable files fail with the reason in Error. */
FProjectLoadResult LoadProjectFile(const std::filesystem::path& File);

/** The project as a document LoadProject reads back unchanged. */
FJson SaveProject(const FProject& Project);

/**
 * Changes a project's document as Before was changed into After, and leaves the rest of it alone: the order, settings
 * that LoadProject does not know, and wrong values, which people may have written by hand and still want. A list that
 * changed is written anew as a whole. Before may be older than the document: what else changed in it since then stays.
 */
void ApplyProjectChanges(FJson& Document, const FProject& Before, const FProject& After);
