#include "Core/GameExport.h"
#include "Core/Json.h"
#include "Core/PathUtf8.h"
#include "Core/Project.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <vector>

namespace
{
std::string ReadText(const std::filesystem::path& File)
{
	std::ifstream Stream(File, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(Stream), std::istreambuf_iterator<char>());
}

bool Contains(const std::string& Text, const std::string& Part)
{
	return Text.find(Part) != std::string::npos;
}

/** A fake player folder and a project with every kind of file the export rules cover, in a temporary folder. */
struct FExportFixture
{
	std::filesystem::path Folder = std::filesystem::temp_directory_path() / "pp_game_export";
	std::filesystem::path Project = Folder / "Project";
	std::filesystem::path PlayerFolder = Folder / "Player";
	std::filesystem::path Output = Folder / "Out";

	FExportFixture()
	{
		std::filesystem::remove_all(Folder);
		Write(PlayerFolder / "Player.exe", "player");
		// Executable where systems say so, as a built player is: the export keeps that.
		std::filesystem::permissions(
			PlayerFolder / "Player.exe", std::filesystem::perms::owner_exec, std::filesystem::perm_options::add);
		Write(PlayerFolder / "nethost.dll", "library");
		Write(PlayerFolder / "Player.ilk", "linker state");
		Write(PlayerFolder / "Player.pdb", "player symbols");
		Write(PlayerFolder / "Managed/PolygonPounder.Scripting.dll", "engine assembly");

		WriteProject(R"({ "Format": "PolygonPounderProject", "Version": 1, "Name": "Game",
			"StartScene": "Scenes/Main.scene.json", "ScriptProject": "Scripts/Game.Scripts.csproj",
			"ScriptAssemblies": ["Scripts/bin/Game.Scripts.dll"] })");
		Write(Project / "Scenes/Main.scene.json", "scene");
		Write(Project / "Scenes/.Main.scene.json.swp", "an editor's temporary file");
		Write(Project / "Textures/Grass.png", "texture");
		Write(Project / "Sounds/Hit.wav", "sound");
		Write(Project / "Scripts/Game.Scripts.csproj", "project");
		Write(Project / "Scripts/Spin.cs", "source");
		Write(Project / "Scripts/Gameplay/Rules.cs", "source");
		Write(Project / "Scripts/Levels.json", "data next to the scripts");
		Write(Project / "Scripts/bin/Game.Scripts.dll", "game assembly");
		Write(Project / "Scripts/bin/Game.Scripts.pdb", "game symbols");
		Write(Project / "Scripts/bin/Unlisted.dll", "not one of the project's assemblies");
		Write(Project / "Scripts/obj/project.assets.json", "build state");
		Write(Project / ".git/config", "repository");
		Write(Project / ".gitignore", "ignores");
		Write(Project / "Editor.ini", "window layout");
		Write(Project / "Saved/SaveGames/Slot.save.json", "what was played in the editor");
	}

	~FExportFixture()
	{
		std::error_code Error;
		std::filesystem::remove_all(Folder, Error);
	}

	FExportFixture(const FExportFixture&) = delete;
	FExportFixture& operator=(const FExportFixture&) = delete;

	static void Write(const std::filesystem::path& File, const std::string& Text)
	{
		std::filesystem::create_directories(File.parent_path());
		std::ofstream(File, std::ios::binary) << Text;
	}

	void WriteProject(const std::string& Text) const { Write(Project / FProject::FileName, Text); }

	FGameExportResult Export(const std::filesystem::path& To) const
	{
		FGameExportDesc Desc;
		Desc.ProjectRoot = Project;
		Desc.OutputFolder = To;
		Desc.PlayerExecutable = PlayerFolder / "Player.exe";
		return ExportGame(Desc);
	}

	FGameExportResult Export() const { return Export(Output); }
};

const std::vector<std::string> ExportedFiles = {"Game.exe",
												"Managed/PolygonPounder.Scripting.dll",
												"Project.json",
												"Scenes/Main.scene.json",
												"Scripts/Levels.json",
												"Scripts/bin/Game.Scripts.dll",
												"Scripts/bin/Game.Scripts.pdb",
												"Sounds/Hit.wav",
												"Textures/Grass.png",
												"nethost.dll"};
} // namespace

TEST_CASE("A game exports as the player named after the project, the project's content and its built scripts")
{
	FExportFixture Fixture;
	const FGameExportResult Result = Fixture.Export();
	INFO(Result.Error);
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings.empty());
	CHECK(Result.Files == ExportedFiles);
	CHECK(Result.Executable == Fixture.Output / "Game.exe");
	CHECK(ReadText(Fixture.Output / "Game.exe") == "player");
	CHECK(ReadText(Fixture.Output / "Scripts/bin/Game.Scripts.dll") == "game assembly");
	CHECK(ReadText(Fixture.Output / "Textures/Grass.png") == "texture");
	CHECK((std::filesystem::status(Result.Executable).permissions() & std::filesystem::perms::owner_exec) !=
		  std::filesystem::perms::none);

	// The game's project keeps everything but the C# project, whose sources stayed behind.
	const FProjectLoadResult Exported = LoadProjectFile(Fixture.Output / FProject::FileName);
	REQUIRE(Exported.bSuccess);
	CHECK(Exported.Warnings.empty());
	CHECK(Exported.Project.Name == "Game");
	CHECK(Exported.Project.StartScene == "Scenes/Main.scene.json");
	CHECK(Exported.Project.ScriptAssemblies == std::vector<std::string>{"Scripts/bin/Game.Scripts.dll"});
	CHECK(Exported.Project.ScriptProject.empty());

	// The manifest lists what was written, for the next export.
	const std::optional<FJson> Manifest = LoadJsonFile(Fixture.Output / GameExportManifestName);
	REQUIRE(Manifest.has_value());
	CHECK((*Manifest)["Format"] == "PolygonPounderExport");
	CHECK((*Manifest)["Files"] == FJson(ExportedFiles));
}

TEST_CASE("Exporting again replaces the earlier export's files and keeps the rest")
{
	FExportFixture Fixture;
	// Inside the project, the export is left out of the project's content the next time.
	const std::filesystem::path Output = Fixture.Project / "Export";
	REQUIRE(Fixture.Export(Output).bSuccess);
	FExportFixture::Write(Output / "Notes.txt", "the player's own notes");
	std::filesystem::remove(Fixture.Project / "Sounds/Hit.wav");
	FExportFixture::Write(Fixture.Project / "Textures/Grass.png", "new texture");

	const FGameExportResult Result = Fixture.Export(Output);
	INFO(Result.Error);
	REQUIRE(Result.bSuccess);
	CHECK(Result.Files.size() == ExportedFiles.size() - 1);
	CHECK_FALSE(std::filesystem::exists(Output / "Sounds"));
	CHECK_FALSE(std::filesystem::exists(Output / "Export"));
	CHECK(ReadText(Output / "Textures/Grass.png") == "new texture");
	CHECK(ReadText(Output / "Notes.txt") == "the player's own notes");

	// Another export in the project leaves the first one out too.
	const FGameExportResult Second = Fixture.Export(Fixture.Project / "Export2");
	REQUIRE(Second.bSuccess);
	CHECK(Second.Files == Result.Files);
}

TEST_CASE("A game is not exported from a project that is not ready, or into a folder it would spoil")
{
	FExportFixture Fixture;
	const auto ExpectError = [&Fixture](const std::filesystem::path& To, const std::string& Part)
	{
		const FGameExportResult Result = Fixture.Export(To);
		CHECK_FALSE(Result.bSuccess);
		CHECK_MESSAGE(Contains(Result.Error, Part), Result.Error);
		CHECK(Result.Files.empty());
	};

	// Folders the game cannot go into; nothing in them is touched.
	ExpectError(Fixture.Project, "project folder");
	ExpectError(Fixture.Folder, "project folder");
	ExpectError(Fixture.PlayerFolder / "Game", "player's folder");
	FExportFixture::Write(Fixture.Output / "Thesis.docx", "someone's work");
	ExpectError(Fixture.Output, "not empty");
	CHECK(ReadText(Fixture.Output / "Thesis.docx") == "someone's work");
	FExportFixture::Write(Fixture.Folder / "File", "a file");
	ExpectError(Fixture.Folder / "File", "not a folder");

	// A project file where the player has one.
	FExportFixture::Write(Fixture.Project / "nethost.dll", "a project file");
	ExpectError(Fixture.Folder / "New", "nethost.dll");
	std::filesystem::remove(Fixture.Project / "nethost.dll");

	// Scripts not built, a missing start scene, a name that cannot name the game, no project at all.
	std::filesystem::remove(Fixture.Project / "Scripts/bin/Game.Scripts.dll");
	ExpectError(Fixture.Folder / "New", "Scripts/bin/Game.Scripts.dll");
	Fixture.WriteProject(R"({ "Format": "PolygonPounderProject", "Version": 1, "Name": "Game",
		"StartScene": "Scenes/Gone.scene.json" })");
	ExpectError(Fixture.Folder / "New", "Scenes/Gone.scene.json does not exist");
	Fixture.WriteProject(R"({ "Format": "PolygonPounderProject", "Version": 1, "Name": "Game" })");
	ExpectError(Fixture.Folder / "New", "no start scene");
	Fixture.WriteProject(R"({ "Format": "PolygonPounderProject", "Version": 1, "Name": "my game",
		"StartScene": "Scenes/Main.scene.json" })");
	ExpectError(Fixture.Folder / "New", "Name cannot be used");
	std::filesystem::remove(Fixture.Project / FProject::FileName);
	ExpectError(Fixture.Folder / "New", "Cannot read");
	CHECK_FALSE(std::filesystem::exists(Fixture.Folder / "New"));

	// And a player that is not there.
	Fixture.WriteProject(R"({ "Format": "PolygonPounderProject", "Version": 1, "Name": "Game",
		"StartScene": "Scenes/Main.scene.json" })");
	std::filesystem::remove(Fixture.PlayerFolder / "Player.exe");
	ExpectError(Fixture.Folder / "New", "The player");
}

TEST_CASE("A C++ game exports with its compiled code but without its sources and build files")
{
	FExportFixture Fixture;
	Fixture.WriteProject(R"({ "Format": "PolygonPounderProject", "Version": 1, "Name": "Game",
		"StartScene": "Scenes/Main.scene.json", "GameModule": "Game" })");
	for (const char* File : {"Scripts/Game.Scripts.csproj",
							 "Scripts/Spin.cs",
							 "Scripts/Gameplay/Rules.cs",
							 "Scripts/bin/Game.Scripts.dll",
							 "Scripts/bin/Game.Scripts.pdb",
							 "Scripts/bin/Unlisted.dll",
							 "Scripts/obj/project.assets.json"})
	{
		std::filesystem::remove(Fixture.Project / File);
	}
	FExportFixture::Write(Fixture.Project / "CMakeLists.txt", "build");
	FExportFixture::Write(Fixture.Project / "Source/Door.h", "source");
	FExportFixture::Write(Fixture.Project / "Source/Door.cpp", "source");
	FExportFixture::Write(Fixture.Project / "Intermediate/Debug/Game.obj", "build state");
	FExportFixture::Write(Fixture.Project / "Binaries/Game.dll", "game code");
	FExportFixture::Write(Fixture.Project / "Binaries/Game.pdb", "symbols");
	// Only at the project's root are those folders the code's.
	FExportFixture::Write(Fixture.Project / "Textures/Source/Grass.psd", "content");

	FGameExportDesc Desc;
	Desc.ProjectRoot = Fixture.Project;
	Desc.OutputFolder = Fixture.Output;
	Desc.PlayerExecutable = Fixture.PlayerFolder / "Player.exe";
	CHECK(Contains(ExportGame(Desc).Error, "not compiled"));
	Desc.GameModule = "Binaries/Game.dll";
	const FGameExportResult Result = ExportGame(Desc);
	INFO(Result.Error);
	REQUIRE(Result.bSuccess);
	CHECK(Result.Files == std::vector<std::string>{"Binaries/Game.dll",
												   "Game.exe",
												   "Managed/PolygonPounder.Scripting.dll",
												   "Project.json",
												   "Scenes/Main.scene.json",
												   "Scripts/Levels.json",
												   "Sounds/Hit.wav",
												   "Textures/Grass.png",
												   "Textures/Source/Grass.psd",
												   "nethost.dll"});
	CHECK(ReadText(Fixture.Output / "Binaries/Game.dll") == "game code");
	const FProjectLoadResult Exported = LoadProjectFile(Fixture.Output / FProject::FileName);
	REQUIRE(Exported.bSuccess);
	CHECK(Exported.Project.GameModule == "Game");

	// A module that is not there is not compiled.
	Desc.GameModule = "Binaries/Missing.dll";
	const FGameExportResult Missing = ExportGame(Desc);
	CHECK_FALSE(Missing.bSuccess);
	CHECK(Contains(Missing.Error, "Binaries/Missing.dll is missing"));
}
