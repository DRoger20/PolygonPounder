#include "Editor/ProjectSettingsPanel.h"

#include "Core/PathUtf8.h"
#include "Core/ProjectIcon.h"
#include "Core/ProjectTemplate.h"
#include "Editor/EditorPanels.h"
#include "Gameplay/ClassRegistry.h"
#include "Gameplay/GameInstance.h"
#include "Gameplay/GameModeBase.h"
#include "Gameplay/PlayerInput.h"

#include <algorithm>
#include <cfloat>
#include <optional>
#include <system_error>
#include <type_traits>
#include <utility>

namespace
{
/** How often the window looks whether Project.json changed on disk. */
constexpr double WatchSeconds = 1.0;

const ImVec4 WarningColor(1.0f, 0.75f, 0.3f, 1.0f);
const ImVec4 ErrorColor(1.0f, 0.45f, 0.4f, 1.0f);

/** What a page is for, under its name. */
const char* GetPageDescription(EProjectSettingsPage Page)
{
	switch (Page)
	{
		case EProjectSettingsPage::Description:
			return "What the game is called.";
		case EProjectSettingsPage::MapsAndModes:
			return "The scene the game starts with, and the C++ classes that run it.";
		case EProjectSettingsPage::Input:
			return "Which keys do what: the game's code asks for a name, such as Jump, and the keys behind it are set "
				   "here.";
		case EProjectSettingsPage::Window:
			return "How the game's window opens. The editor does not use it.";
		case EProjectSettingsPage::Rendering:
			return "How much is done for the looks of the image, in the game and in the editor. Less is faster.";
		case EProjectSettingsPage::Packaging:
			return "What goes into exported games (File > Export Game...).";
		case EProjectSettingsPage::Count:
			break;
	}
	return "";
}

/** Text that is wrapped at the right edge. */
void TextInColor(const ImVec4& Color, const std::string& Text)
{
	ImGui::PushStyleColor(ImGuiCol_Text, Color);
	ImGui::TextWrapped("%s", Text.c_str());
	ImGui::PopStyleColor();
}

/** Text whose changes count once the user is done with it (Enter, Tab, or a click elsewhere). */
bool EditText(const char* Label, std::string& Value, const char* Hint = nullptr)
{
	std::string Text = Value;
	EditorInputText(Label, Text, ImGuiInputTextFlags_None, Hint);
	if (!ImGui::IsItemDeactivatedAfterEdit() || Text == Value)
	{
		return false;
	}
	Value = std::move(Text);
	return true;
}

/** A whole number within limits, whose changes count as those of EditText. */
void EditNumber(const char* Label, int32& Value, int32 Min, int32 Max)
{
	int32 Number = Value;
	ImGui::InputInt(Label, &Number, 0, 0);
	if (ImGui::IsItemDeactivatedAfterEdit())
	{
		Value = std::clamp(Number, Min, Max);
	}
}

/** One of the numbers that a setting can be, with what each means. */
struct FNumberChoice
{
	int32 Value;
	const char* Label;
};

template <size_t NumChoices>
void ChooseNumber(const char* Label, int32& Value, const FNumberChoice (&Choices)[NumChoices])
{
	const auto Current = std::find_if(
		std::begin(Choices), std::end(Choices), [Value](const FNumberChoice& Choice) { return Choice.Value == Value; });
	const std::string Preview = Current != std::end(Choices) ? Current->Label : std::to_string(Value);
	if (ImGui::BeginCombo(Label, Preview.c_str()))
	{
		for (const FNumberChoice& Choice : Choices)
		{
			if (ImGui::Selectable(Choice.Label, Choice.Value == Value))
			{
				Value = Choice.Value;
			}
		}
		ImGui::EndCombo();
	}
}

/** One of Choices, or, as NoneLabel, no text at all. */
void ChooseFrom(const std::vector<std::string>& Choices, const char* NoneLabel, std::string& Value)
{
	std::optional<std::string> Chosen;
	if (ImGui::Selectable(NoneLabel, Value.empty()))
	{
		Chosen.emplace();
	}
	for (const std::string& Choice : Choices)
	{
		ImGui::PushID(Choice.c_str());
		if (ImGui::Selectable(Choice.c_str(), Choice == Value))
		{
			Chosen = Choice;
		}
		ImGui::PopID();
	}
	if (Chosen)
	{
		Value = std::move(*Chosen);
	}
}

/** A class that is Base or derives from it, or none. A name that is no such class says so below. */
void EditClass(const FClassRegistry& Classes, const UClass* Base, const char* NoneLabel, std::string& Name)
{
	if (ImGui::BeginCombo("##Value", Name.empty() ? NoneLabel : Name.c_str()))
	{
		ChooseFrom(Classes.GetNamesOf(Base), NoneLabel, Name);
		ImGui::EndCombo();
	}
	const UClass* Class = Classes.Find(Name);
	if (!Name.empty() && (Class == nullptr || Class->IsAbstract() || !Class->IsChildOf(Base)))
	{
		TextInColor(WarningColor,
					"There is no " + Base->GetName() + " class of this name. If it is new, compile the code (Ctrl+B).");
	}
}

/** A button as wide as every other one that removes something from a list. */
bool RemoveButton(const char* Tooltip)
{
	const bool bClicked = ImGui::Button("X##Remove", ImVec2(ImGui::GetFrameHeight(), 0.0f));
	ImGui::SetItemTooltip("%s", Tooltip);
	return bClicked;
}

bool BeginSettings()
{
	if (!ImGui::BeginTable("##Settings", 2, ImGuiTableFlags_SizingStretchProp))
	{
		return false;
	}
	ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthFixed, 150.0f);
	ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
	return true;
}

void DrawDescription(FProject& Project)
{
	ImGui::PushID("Name");
	BeginPropertyRow("Project Name",
					 "Names the game's window, the exported program, and the folder where players have their saved "
					 "games: after a game is out, another name loses those");
	EditText("##Value", Project.Name);
	if (const std::string Problem = CheckProjectName(Project.Name); !Problem.empty())
	{
		TextInColor(WarningColor, "The game cannot be exported under this name: " + Problem);
	}
	ImGui::PopID();
}

void DrawWindow(FProject& Project)
{
	FProjectWindow& Window = Project.Window;
	ImGui::PushID("Title");
	BeginPropertyRow("Title", "The window's title, if it is not the project's name");
	EditText("##Value", Window.Title, Project.Name.c_str());
	ImGui::PopID();
	ImGui::PushID("Width");
	BeginPropertyRow("Width", "In screen coordinates");
	EditNumber("##Value", Window.Width, 1, FProjectWindow::MaxSize);
	ImGui::PopID();
	ImGui::PushID("Height");
	BeginPropertyRow("Height", "In screen coordinates");
	EditNumber("##Value", Window.Height, 1, FProjectWindow::MaxSize);
	ImGui::PopID();
	ImGui::PushID("Fullscreen");
	BeginPropertyRow("Fullscreen", "Fills the primary monitor instead of opening a window of the size above");
	ImGui::Checkbox("##Value", &Window.bFullscreen);
	ImGui::PopID();
	ImGui::PushID("Resizable");
	BeginPropertyRow("Resizable", "Whether players can change the window's size");
	ImGui::Checkbox("##Value", &Window.bResizable);
	ImGui::PopID();
}

void DrawRendering(FProjectRendering& Rendering)
{
	constexpr FNumberChoice Samples[] = {{1, "Off"}, {2, "2 samples"}, {4, "4 samples"}, {8, "8 samples"}};
	constexpr FNumberChoice Sizes[] = {{0, "Off"},
									   {512, "512"},
									   {1024, "1024"},
									   {2048, "2048"},
									   {4096, "4096"},
									   {FProjectRendering::MaxShadowMapSize, "8192"}};
	ImGui::PushID("AntiAliasing");
	BeginPropertyRow("Anti-Aliasing", "The samples of each pixel, which smooth the edges of meshes");
	ChooseNumber("##Value", Rendering.AntiAliasing, Samples);
	ImGui::PopID();
	ImGui::PushID("ShadowMapSize");
	BeginPropertyRow("Shadow Map Size",
					 "The width in pixels of each shadow map. Twice the size is twice as sharp, and takes four times "
					 "the graphics memory: 64 MB with 2048");
	ChooseNumber("##Value", Rendering.ShadowMapSize, Sizes);
	ImGui::PopID();
}
} // namespace

const char* LexToString(EProjectSettingsPage Page)
{
	switch (Page)
	{
		case EProjectSettingsPage::Description:
			return "Description";
		case EProjectSettingsPage::MapsAndModes:
			return "Maps & Modes";
		case EProjectSettingsPage::Input:
			return "Input";
		case EProjectSettingsPage::Window:
			return "Window";
		case EProjectSettingsPage::Rendering:
			return "Rendering";
		case EProjectSettingsPage::Packaging:
			return "Packaging";
		case EProjectSettingsPage::Count:
			break;
	}
	return "Unknown";
}

FProjectSettingsPanel::FProjectSettingsPanel(std::filesystem::path InProjectRoot)
	: ProjectRoot(std::move(InProjectRoot)), Settings(ProjectRoot)
{
}

void FProjectSettingsPanel::Open()
{
	if (!bOpen)
	{
		Settings.Reload();
		Refusal.clear();
	}
	bOpen = true;
	bFocus = true;
}

bool FProjectSettingsPanel::Draw(const FClassRegistry& Classes, double DeltaSeconds)
{
	if (!bOpen)
	{
		return false;
	}
	bool bChanged = false;
	SecondsSinceWatch += DeltaSeconds;
	if (SecondsSinceWatch >= WatchSeconds)
	{
		SecondsSinceWatch = 0.0;
		bChanged = Settings.ReloadIfChanged();
	}

	const ImGuiViewport* Viewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowSize(ImVec2(820.0f, 520.0f), ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowPos(Viewport->GetWorkCenter(), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
	if (std::exchange(bFocus, false))
	{
		ImGui::SetNextWindowFocus();
	}
	if (!ImGui::Begin(ProjectSettingsPanelName, &bOpen))
	{
		ImGui::End();
		return bChanged;
	}

	constexpr ImGuiInputFlags HistoryFlags = ImGuiInputFlags_RouteFocused | ImGuiInputFlags_Repeat;
	const bool bUndo = ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Z, HistoryFlags);
	const bool bRedo = ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Y, HistoryFlags) ||
					   ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z, HistoryFlags);
	if ((bUndo && Settings.CanUndo()) || (bRedo && Settings.CanRedo()))
	{
		Refusal.clear();
		bChanged |= bUndo ? Settings.Undo(Refusal) : Settings.Redo(Refusal);
	}

	ImGui::BeginChild("##Pages", ImVec2(150.0f, 0.0f), ImGuiChildFlags_Borders);
	for (uint8 Index = 0; Index < static_cast<uint8>(EProjectSettingsPage::Count); ++Index)
	{
		const EProjectSettingsPage Candidate = static_cast<EProjectSettingsPage>(Index);
		if (ImGui::Selectable(LexToString(Candidate), Candidate == Page))
		{
			Page = Candidate;
		}
	}
	ImGui::EndChild();
	ImGui::SameLine();

	ImGui::BeginChild("##Page");
	FProject Edited = Settings.Get();
	if (!Settings.GetProblem().empty())
	{
		TextInColor(ErrorColor,
					std::string(FProject::FileName) + " cannot be read: " + Settings.GetProblem() +
						". Its settings show here once it is corrected.");
	}
	else
	{
		DrawPage(Classes, Edited);
	}
	ImGui::EndChild();
	ImGui::End();

	if (Edited != Settings.Get())
	{
		Refusal.clear();
		bChanged |= Settings.Change(Edited, Refusal);
	}
	return bChanged;
}

void FProjectSettingsPanel::DrawPage(const FClassRegistry& Classes, FProject& Project)
{
	ImGui::SeparatorText(LexToString(Page));
	ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
	ImGui::TextWrapped("%s", GetPageDescription(Page));
	ImGui::PopStyleColor();
	if (!Refusal.empty())
	{
		TextInColor(ErrorColor, "Not changed: " + Refusal);
	}
	for (const std::string& Warning : Settings.GetWarnings())
	{
		TextInColor(WarningColor, std::string(FProject::FileName) + ": " + Warning);
	}
	ImGui::Spacing();

	ImGui::PushID(LexToString(Page));
	if (Page == EProjectSettingsPage::Input)
	{
		ImGui::SeparatorText("Action Mappings");
		ImGui::PushID("Actions");
		DrawMappings("Add Action", "NewAction", Project.Input.Actions);
		ImGui::PopID();
		ImGui::SeparatorText("Axis Mappings");
		ImGui::PushID("Axes");
		DrawMappings("Add Axis", "NewAxis", Project.Input.Axes);
		ImGui::PopID();
	}
	else if (BeginSettings())
	{
		switch (Page)
		{
			case EProjectSettingsPage::Description:
				DrawDescription(Project);
				break;
			case EProjectSettingsPage::MapsAndModes:
				DrawMapsAndModes(Classes, Project);
				break;
			case EProjectSettingsPage::Window:
				DrawWindow(Project);
				break;
			case EProjectSettingsPage::Rendering:
				DrawRendering(Project.Rendering);
				break;
			case EProjectSettingsPage::Packaging:
				DrawPackaging(Project);
				break;
			case EProjectSettingsPage::Input:
			case EProjectSettingsPage::Count:
				break;
		}
		ImGui::EndTable();
	}
	ImGui::PopID();
}

void FProjectSettingsPanel::DrawMapsAndModes(const FClassRegistry& Classes, FProject& Project)
{
	ImGui::PushID("StartScene");
	BeginPropertyRow("Start Scene", "What the game opens first, and the editor too");
	EditFile(Project.StartScene, "None", {".scene.json"});
	ImGui::PopID();
	ImGui::PushID("LoadingScene");
	BeginPropertyRow("Loading Scene",
					 "What plays while another scene is read that the game opens: a picture with a ProgressBar that "
					 "has ShowsLoading, for example. Without one, the last image stays meanwhile");
	EditFile(Project.LoadingScene, "None", {".scene.json"});
	ImGui::PopID();
	ImGui::PushID("GameMode");
	BeginPropertyRow("Game Mode",
					 "The rules of the game: gives the player a controller and a pawn when a scene starts. A scene can "
					 "have another one in its World Settings");
	EditClass(Classes, AGameModeBase::StaticClass(), "None", Project.GameMode);
	ImGui::PopID();
	ImGui::PushID("GameInstance");
	BeginPropertyRow("Game Instance", "What lasts from the game's first scene to its last, such as the score");
	EditClass(Classes, UGameInstance::StaticClass(), "The engine's", Project.GameInstance);
	ImGui::PopID();
}

void FProjectSettingsPanel::DrawPackaging(FProject& Project)
{
	ImGui::PushID("Icon");
	BeginPropertyRow("Icon", "The image on the game's window and, on Windows, on its program");
	const std::string DefaultIcon = std::string(DefaultProjectIconName) + ", if there is one";
	EditFile(Project.Icon, DefaultIcon.c_str(), {".png", ".jpg", ".jpeg", ".bmp", ".tga"});
	ImGui::PopID();

	ImGui::PushID("ExportIgnore");
	BeginPropertyRow("Leave Out",
					 "Files and folders that the game does not need. A name, such as *.psd, means all of that name, "
					 "and a path, such as Textures/Drafts, that one");
	const float RemoveWidth = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x;
	std::optional<size_t> Removed;
	for (size_t Index = 0; Index < Project.ExportIgnore.size(); ++Index)
	{
		ImGui::PushID(static_cast<int>(Index));
		ImGui::SetNextItemWidth(-RemoveWidth);
		EditText("##Value", Project.ExportIgnore[Index]);
		ImGui::SameLine();
		if (RemoveButton("Do not leave this out"))
		{
			Removed = Index;
		}
		ImGui::PopID();
	}
	if (Removed)
	{
		Project.ExportIgnore.erase(Project.ExportIgnore.begin() + static_cast<std::ptrdiff_t>(*Removed));
	}
	ImGui::SetNextItemWidth(-RemoveWidth);
	EditorInputText("##New", NewIgnored, ImGuiInputTextFlags_None, "Add a name or a path");
	if (ImGui::IsItemDeactivatedAfterEdit() && !NewIgnored.empty())
	{
		Project.ExportIgnore.push_back(std::exchange(NewIgnored, {}));
	}
	ImGui::PopID();
}

template <typename TMapping>
void FProjectSettingsPanel::DrawMappings(const char* AddLabel, const char* NewName, std::vector<TMapping>& Mappings)
{
	constexpr bool bAxes = std::is_same_v<TMapping, FInputAxisKey>;
	constexpr float NameWidth = 220.0f;
	constexpr float ScaleWidth = 70.0f;
	const char* const NoKey = "None";

	std::vector<std::string> Names;
	for (const TMapping& Mapping : Mappings)
	{
		if (std::find(Names.begin(), Names.end(), Mapping.Name) == Names.end())
		{
			Names.push_back(Mapping.Name);
		}
	}

	// Entries are added and removed after all are drawn.
	std::optional<TMapping> Added;
	std::optional<size_t> Removed;
	std::optional<std::string> RemovedName;
	for (size_t NameIndex = 0; NameIndex < Names.size(); ++NameIndex)
	{
		const std::string& Name = Names[NameIndex];
		ImGui::PushID(static_cast<int>(NameIndex));
		std::string Renamed = Name;
		ImGui::SetNextItemWidth(NameWidth);
		const bool bRenamed = EditText("##Name", Renamed);
		ImGui::SameLine();
		if (ImGui::Button("+", ImVec2(ImGui::GetFrameHeight(), 0.0f)))
		{
			Added.emplace();
			Added->Name = Name;
			Added->Key = NoKey;
		}
		ImGui::SetItemTooltip("Add another key");
		ImGui::SameLine();
		if (RemoveButton("Remove it with all its keys"))
		{
			RemovedName = Name;
		}
		ImGui::Indent();
		for (size_t Index = 0; Index < Mappings.size(); ++Index)
		{
			TMapping& Mapping = Mappings[Index];
			if (Mapping.Name != Name)
			{
				continue;
			}
			ImGui::PushID(static_cast<int>(Index));
			EditKey(Mapping.Key, bAxes, NameWidth);
			if constexpr (bAxes)
			{
				ImGui::SameLine();
				ImGui::SetNextItemWidth(ScaleWidth);
				float Scale = Mapping.Scale;
				ImGui::InputFloat("##Scale", &Scale, 0.0f, 0.0f, "%g");
				if (ImGui::IsItemDeactivatedAfterEdit())
				{
					Mapping.Scale = Scale;
				}
				ImGui::SetItemTooltip("How much the key moves the axis: -1 is the other way");
			}
			ImGui::SameLine();
			if (RemoveButton("Remove this key"))
			{
				Removed = Index;
			}
			ImGui::PopID();
		}
		ImGui::Unindent();
		ImGui::PopID();
		if (bRenamed)
		{
			for (TMapping& Mapping : Mappings)
			{
				if (Mapping.Name == Name)
				{
					Mapping.Name = Renamed;
				}
			}
		}
	}
	if (ImGui::Button(AddLabel))
	{
		Added.emplace();
		Added->Name = NewName;
		for (int32 Number = 2; std::find(Names.begin(), Names.end(), Added->Name) != Names.end(); ++Number)
		{
			Added->Name = NewName + std::to_string(Number);
		}
		Added->Key = NoKey;
	}

	if (Removed)
	{
		Mappings.erase(Mappings.begin() + static_cast<std::ptrdiff_t>(*Removed));
	}
	if (RemovedName)
	{
		std::erase_if(Mappings, [&RemovedName](const TMapping& Mapping) { return Mapping.Name == *RemovedName; });
	}
	if (Added)
	{
		// After the others of its name, so that the file has them together too.
		const auto Last = std::find_if(Mappings.rbegin(),
									   Mappings.rend(),
									   [&Added](const TMapping& Mapping) { return Mapping.Name == Added->Name; });
		Mappings.insert(Last != Mappings.rend() ? Last.base() : Mappings.end(), std::move(*Added));
	}
}

void FProjectSettingsPanel::EditKey(std::string& Key, bool bWithAxes, float Width)
{
	const std::string None = FKey().GetName();
	const FKey Current = FKey::FromName(Key);
	// An action is set off by what can be pressed.
	const bool bWrong = Key != None && (!Current.IsValid() || (Current.IsAxis() && !bWithAxes));
	if (bWrong)
	{
		ImGui::PushStyleColor(ImGuiCol_Text, WarningColor);
	}
	const bool bOpenKeys = ImGui::Button((Key + "###Key").c_str(), ImVec2(Width, 0.0f));
	if (bWrong)
	{
		ImGui::PopStyleColor();
		ImGui::SetItemTooltip("%s",
							  Current.IsValid() ? "This moves, rather than being pressed: it can only move an axis"
												: "There is no key of this name");
	}
	if (bOpenKeys)
	{
		ImGui::OpenPopup("##Keys");
	}
	if (ImGui::BeginPopup("##Keys"))
	{
		if (ImGui::IsWindowAppearing())
		{
			KeyFilter.Clear();
			ImGui::SetKeyboardFocusHere();
		}
		constexpr float ListWidth = 260.0f;
		ImGui::SetNextItemWidth(ListWidth);
		if (ImGui::InputTextWithHint("##Filter", "Search", KeyFilter.InputBuf, sizeof(KeyFilter.InputBuf)))
		{
			KeyFilter.Build();
		}
		ImGui::BeginChild("##List", ImVec2(ListWidth, 280.0f));
		std::vector<std::string> Names = {None};
		for (const FKey& Candidate : FKey::GetAll())
		{
			if (bWithAxes || !Candidate.IsAxis())
			{
				Names.push_back(Candidate.GetName());
			}
		}
		for (const std::string& Name : Names)
		{
			if (KeyFilter.PassFilter(Name.c_str()) && ImGui::Selectable(Name.c_str(), Name == Key))
			{
				Key = Name;
				ImGui::CloseCurrentPopup();
			}
		}
		ImGui::EndChild();
		ImGui::EndPopup();
	}
}

void FProjectSettingsPanel::EditFile(std::string& Path,
									 const char* NoneLabel,
									 std::initializer_list<std::string_view> Endings)
{
	if (ImGui::BeginCombo("##Value", Path.empty() ? NoneLabel : Path.c_str()))
	{
		if (ImGui::IsWindowAppearing())
		{
			Files = ListProjectFiles(ProjectRoot, Endings);
		}
		ChooseFrom(Files, NoneLabel, Path);
		ImGui::EndCombo();
	}
	std::error_code Error;
	if (!Path.empty() && !std::filesystem::exists(ProjectRoot / PathFromUtf8(Path), Error))
	{
		TextInColor(WarningColor, "There is no such file.");
	}
}
