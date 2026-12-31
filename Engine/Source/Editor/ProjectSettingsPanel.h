#pragma once

#include "Editor/ProjectSettings.h"

#include <imgui.h>

#include <filesystem>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

class FClassRegistry;

inline constexpr const char* ProjectSettingsPanelName = "Project Settings";

/** The pages of the Project Settings window, which are listed on its left. */
enum class EProjectSettingsPage : uint8
{
	Description,
	MapsAndModes,
	Input,
	Window,
	Rendering,
	Packaging,
	Count,
};

/** A page's name, as the window shows it. */
const char* LexToString(EProjectSettingsPage Page);

/**
 * The Project Settings window, after Unreal's: what a project's Project.json says, page by page, with its scenes,
 * classes, images and keys to choose from. Each change is saved as soon as it is made, a text or a number when the
 * user is done typing, and Ctrl+Z and Ctrl+Y in the window take it back and make it again (FProjectSettings). A value
 * that cannot be saved is not taken, and the window says why. It is closed until Open.
 */
class FProjectSettingsPanel
{
public:
	explicit FProjectSettingsPanel(std::filesystem::path InProjectRoot);

	/** Opens the window, with the settings as the file has them now, or brings it to the front. */
	void Open();
	bool IsOpen() const { return bOpen; }

	void ShowPage(EProjectSettingsPage InPage) { Page = InPage; }

	/**
	 * Draws the window while it is open, and looks about once a second whether the file changed on disk. Classes has
	 * the game's. True in the frames in which the settings changed.
	 */
	bool Draw(const FClassRegistry& Classes, double DeltaSeconds);

	const FProjectSettings& GetSettings() const { return Settings; }

private:
	void DrawPage(const FClassRegistry& Classes, FProject& Project);
	void DrawMapsAndModes(const FClassRegistry& Classes, FProject& Project);
	void DrawPackaging(FProject& Project);
	/** The mappings of a kind of input (FInputActionKey or FInputAxisKey), those of one name together. */
	template <typename TMapping>
	void DrawMappings(const char* AddLabel, const char* NewName, std::vector<TMapping>& Mappings);
	/** A button with the name of a key, which opens a list of all of them. */
	void EditKey(std::string& Key, bool bWithAxes, float Width);
	/** A list of the project's files with one of the endings, and of no file, which NoneLabel stands for. */
	void EditFile(std::string& Path, const char* NoneLabel, std::initializer_list<std::string_view> Endings);

	std::filesystem::path ProjectRoot;
	FProjectSettings Settings;
	bool bOpen = false;
	bool bFocus = false;
	EProjectSettingsPage Page = EProjectSettingsPage::Description;
	double SecondsSinceWatch = 0.0;
	/** Why the last change was not taken; empty since one was. */
	std::string Refusal;
	/** The files of the list that is open, read when it opens. */
	std::vector<std::string> Files;
	ImGuiTextFilter KeyFilter;
	/** What is typed for the next entry of ExportIgnore. */
	std::string NewIgnored;
};
