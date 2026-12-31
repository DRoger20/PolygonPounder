#include "Core/CoreTypes.h"
#include "Editor/ContentBrowser.h"
#include "HeadlessImGui.h"

#include <doctest/doctest.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace
{
/** A fresh, empty directory under the system temp directory, removed again when the test ends. */
struct FScopedTempDir
{
	explicit FScopedTempDir(const char* Name) : Path(std::filesystem::temp_directory_path() / Name)
	{
		std::filesystem::remove_all(Path);
		std::filesystem::create_directories(Path);
	}

	~FScopedTempDir()
	{
		std::error_code Error;
		std::filesystem::remove_all(Path, Error);
	}

	FScopedTempDir(const FScopedTempDir&) = delete;
	FScopedTempDir& operator=(const FScopedTempDir&) = delete;

	std::filesystem::path Path;
};

void WriteFile(const std::filesystem::path& Path, const char* Text)
{
	std::ofstream(Path, std::ios::binary | std::ios::trunc) << Text;
}

std::vector<std::string> GetNames(const FContentBrowser& Browser)
{
	std::vector<std::string> Names;
	for (const FContentBrowser::FEntry& Entry : Browser.GetEntries())
	{
		Names.push_back(Entry.Name);
	}
	return Names;
}

/** The panel, without pictures, in a window that a few tiles fit into. */
struct FBrowserDriver
{
	explicit FBrowserDriver(const std::filesystem::path& Root) : Browser(Root) { Frames(2); }

	void Frames(int32 Count)
	{
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Ui.Frame(
				[this]
				{
					ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
					ImGui::SetNextWindowSize(ImVec2(400.0f, 300.0f));
					if (std::optional<std::filesystem::path> Scene = Browser.Draw())
					{
						Opened = std::move(Scene);
					}
				});
		}
	}

	/** Moves the mouse over the panel until it is on the tile of a project path; false if there is none in sight. */
	bool PointAt(const char* Path)
	{
		const ImGuiWindow* const Panel = ImGui::FindWindowByName(ContentBrowserPanelName);
		REQUIRE(Panel != nullptr);
		REQUIRE(Panel->DC.ChildWindows.Size == 1);
		const ImGuiWindow* const Files = Panel->DC.ChildWindows[0];
		const ImGuiID Tile = ImHashStr("##Tile", 0, ImHashStr(Path, 0, Files->ID));
		for (float Y = Files->Pos.y + 10.0f; Y < Files->Pos.y + Files->Size.y; Y += 40.0f)
		{
			for (float X = Files->Pos.x + 10.0f; X < Files->Pos.x + Files->Size.x; X += 40.0f)
			{
				ImGui::GetIO().AddMousePosEvent(X, Y);
				Frames(1);
				if (ImGui::GetCurrentContext()->HoveredId == Tile)
				{
					return true;
				}
			}
		}
		return false;
	}

	void Click()
	{
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
		Frames(1);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
		Frames(2);
	}

	FHeadlessImGui Ui;
	FContentBrowser Browser;
	std::optional<std::filesystem::path> Opened;
};
} // namespace

TEST_CASE("The content browser lists folders first, browses folders and stays inside the project")
{
	const FScopedTempDir Dir("pp_editor_content");
	std::filesystem::create_directories(Dir.Path / "Scenes" / "Nested");
	std::filesystem::create_directories(Dir.Path / "Audio");
	WriteFile(Dir.Path / "b.txt", "b");
	WriteFile(Dir.Path / "a.txt", "a");
	WriteFile(Dir.Path / "Scenes" / "Level.scene.json", "{}");

	FContentBrowser Browser(Dir.Path);
	CHECK(Browser.GetFolder().empty());
	const std::vector<FContentBrowser::FEntry>& Root = Browser.GetEntries();
	REQUIRE(Root.size() == 4);
	CHECK((Root[0].Name == "Audio" && Root[0].bFolder));
	CHECK((Root[1].Name == "Scenes" && Root[1].bFolder));
	CHECK((Root[2].Name == "a.txt" && !Root[2].bFolder));
	CHECK(Root[3].Name == "b.txt");

	CHECK(Browser.OpenFolder("Scenes"));
	CHECK(Browser.GetFolder() == "Scenes");
	REQUIRE(Browser.GetEntries().size() == 2);
	CHECK(Browser.GetEntries()[0].Name == "Nested");
	CHECK(Browser.GetEntries()[1].Name == "Level.scene.json");

	CHECK(Browser.OpenFolder("Scenes\\Nested"));
	CHECK(Browser.GetFolder() == "Scenes/Nested");
	CHECK(Browser.GetEntries().empty());

	CHECK_FALSE(Browser.OpenFolder(".."));
	CHECK_FALSE(Browser.OpenFolder("Scenes/../.."));
	CHECK_FALSE(Browser.OpenFolder("a.txt"));
	CHECK_FALSE(Browser.OpenFolder("Missing"));
	CHECK(Browser.GetFolder() == "Scenes/Nested");

	CHECK(Browser.OpenFolder(""));
	CHECK(Browser.GetEntries().size() == 4);
	WriteFile(Dir.Path / "c.txt", "c");
	CHECK(Browser.GetEntries().size() == 4);
	Browser.Refresh();
	CHECK(Browser.GetEntries().size() == 5);
}

TEST_CASE("A content browser on a missing folder is empty")
{
	FContentBrowser Browser(std::filesystem::temp_directory_path() / "pp_editor_no_such_project");
	CHECK(Browser.GetEntries().empty());
	CHECK_FALSE(Browser.OpenFolder("Anything"));
}

TEST_CASE("The content browser sorts names whatever their case, and shows the folder above when its own is deleted")
{
	const FScopedTempDir Dir("pp_editor_content_order");
	for (const char* Name : {"b.txt", "C.txt", "a.txt", "D.txt"})
	{
		WriteFile(Dir.Path / Name, "");
	}
	std::filesystem::create_directories(Dir.Path / "Art" / "Old");
	FContentBrowser Browser(Dir.Path);
	CHECK(GetNames(Browser) == std::vector<std::string>{"Art", "a.txt", "b.txt", "C.txt", "D.txt"});

	REQUIRE(Browser.OpenFolder("Art/Old"));
	std::filesystem::remove(Dir.Path / "Art" / "Old");
	Browser.Refresh();
	CHECK(Browser.GetFolder() == "Art");
	std::filesystem::remove(Dir.Path / "Art");
	Browser.Refresh();
	CHECK(Browser.GetFolder().empty());
	CHECK(Browser.GetEntries().size() == 4);
}

TEST_CASE("Tiles of the content browser open folders with a click and scenes with two")
{
	const FScopedTempDir Dir("pp_editor_content_tiles");
	std::filesystem::create_directories(Dir.Path / "Scenes");
	WriteFile(Dir.Path / "Scenes" / "Level.scene.json", "{}");
	WriteFile(Dir.Path / "Scenes" / "A name that is far too long to be shown on two lines of a tile.txt", "");
	WriteFile(Dir.Path / "Notes.txt", "");

	FBrowserDriver Panel(Dir.Path);
	REQUIRE(Panel.PointAt("Scenes"));
	Panel.Click();
	CHECK(Panel.Browser.GetFolder() == "Scenes");
	CHECK_FALSE(Panel.PointAt("Notes.txt"));

	REQUIRE(Panel.PointAt("Scenes/Level.scene.json"));
	Panel.Click();
	CHECK_FALSE(Panel.Opened.has_value());
	Panel.Click();
	REQUIRE(Panel.Opened.has_value());
	CHECK(*Panel.Opened == Dir.Path / "Scenes" / "Level.scene.json");
}

TEST_CASE("The content browser scrolls through folders that do not fit, and draws only the tiles in sight")
{
	const FScopedTempDir Dir("pp_editor_content_many");
	for (int32 Index = 100; Index < 400; ++Index)
	{
		WriteFile(Dir.Path / (std::to_string(Index) + ".txt"), "");
	}
	FBrowserDriver Panel(Dir.Path);
	CHECK(Panel.PointAt("100.txt"));
	CHECK_FALSE(Panel.PointAt("399.txt"));
	const ImGuiWindow* const Files = ImGui::FindWindowByName(ContentBrowserPanelName)->DC.ChildWindows[0];
	CHECK(Files->ScrollMax.y > 1000.0f);
	// A page of text for each of 300 files would be many more.
	CHECK(Files->DrawList->VtxBuffer.Size < 5000);

	ImGui::GetIO().AddMouseWheelEvent(0.0f, -1000.0f);
	// ImGui spreads a turn of the wheel over some frames.
	Panel.Frames(10);
	CHECK(Files->Scroll.y == Files->ScrollMax.y);
	CHECK(Panel.PointAt("399.txt"));
}

TEST_CASE("Files that come while the content browser is shown appear by themselves")
{
	const FScopedTempDir Dir("pp_editor_content_watch");
	FBrowserDriver Panel(Dir.Path);
	CHECK(Panel.Browser.GetEntries().empty());
	WriteFile(Dir.Path / "New.txt", "");
	Panel.Frames(2);
	CHECK(Panel.Browser.GetEntries().empty());
	// A little more than a second.
	Panel.Frames(65);
	CHECK(GetNames(Panel.Browser) == std::vector<std::string>{"New.txt"});
}
