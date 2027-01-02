#include "Core/GameExport.h"
#include "Core/Json.h"
#include "Core/Material.h"
#include "Core/PathUtf8.h"
#include "Core/Project.h"

#include <doctest/doctest.h>

#include <algorithm>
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
	std::filesystem::path DotNet = Folder / "dotnet";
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
		Write(PlayerFolder / "Managed/PolygonPounder.Scripting.runtimeconfig.json",
			  R"({ "runtimeOptions": { "framework": { "name": "Microsoft.NETCore.App", "version": "10.0.0" } } })");
		Write(PlayerFolder / "ThirdPartyLicenses.txt", "licences");

		for (const char* Version : {"8.0.34", "10.0.9", "10.0.16", "11.0.1", "12.0.0-preview.1"})
		{
			Write(DotNet / "shared/Microsoft.NETCore.App" / Version / "System.Runtime.dll", Version);
			Write(DotNet / "host/fxr" / Version / "hostfxr.dll", Version);
		}
		Write(DotNet / "LICENSE.txt", ".NET's licence");
		Write(DotNet / "ThirdPartyNotices.txt", ".NET's notices");
		Write(DotNet / "sdk/10.0.100/dotnet.dll", "what only developers need");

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
		Desc.DotNetRoot = DotNet;
		return ExportGame(Desc);
	}

	FGameExportResult Export() const { return Export(Output); }
};

const std::vector<std::string> ExportedFiles = {"DotNet/LICENSE.txt",
												"DotNet/ThirdPartyNotices.txt",
												"DotNet/host/fxr/11.0.1/hostfxr.dll",
												"DotNet/shared/Microsoft.NETCore.App/10.0.16/System.Runtime.dll",
												"Game.exe",
												"Managed/PolygonPounder.Scripting.dll",
												"Managed/PolygonPounder.Scripting.runtimeconfig.json",
												"Project.json",
												"Scenes/Main.scene.json",
												"Scripts/Levels.json",
												"Scripts/bin/Game.Scripts.dll",
												"Scripts/bin/Game.Scripts.pdb",
												"Sounds/Hit.wav",
												"Textures/Grass.png",
												"ThirdPartyLicenses.txt",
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
	ExpectError(Fixture.Folder / "New", "The start scene Scenes/Gone.scene.json does not exist");
	Fixture.WriteProject(R"({ "Format": "PolygonPounderProject", "Version": 1, "Name": "Game",
		"StartScene": "Scenes/Main.scene.json", "LoadingScene": "Scenes/Wait.scene.json" })");
	ExpectError(Fixture.Folder / "New", "The loading scene Scenes/Wait.scene.json does not exist");
	FExportFixture::Write(Fixture.Project / "Scenes/Wait.scene.json", "{}");
	Fixture.WriteProject(R"({ "Format": "PolygonPounderProject", "Version": 1, "Name": "Game",
		"StartScene": "Scenes/Main.scene.json", "LoadingScene": "Scenes/Wait.scene.json",
		"ExportIgnore": ["Wait.*"] })");
	ExpectError(Fixture.Folder / "New", "leaves out the loading scene Scenes/Wait.scene.json");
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
												   "Managed/PolygonPounder.Scripting.runtimeconfig.json",
												   "Project.json",
												   "Scenes/Main.scene.json",
												   "Scripts/Levels.json",
												   "Sounds/Hit.wav",
												   "Textures/Grass.png",
												   "Textures/Source/Grass.psd",
												   "ThirdPartyLicenses.txt",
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

TEST_CASE("A game gets the compiled form of its materials, and nothing else that the editor made")
{
	FExportFixture Fixture;
	const std::string Graph = R"({ "Format": "PolygonPounderMaterial", "Version": 1 })";
	Fixture.Write(Fixture.Project / "Materials/Brick.material", Graph);
	Fixture.Write(Fixture.Project / "Materials/Wet.material",
				  R"({ "Format": "PolygonPounderMaterial", "Version": 1, "Parent": "Materials/Brick.material" })");
	Fixture.Write(GetCompiledMaterialPath(Fixture.Project, "Materials/Brick.material"), "compiled");
	Fixture.Write(GetCompiledMaterialPath(Fixture.Project, "Materials/Gone.material"), "of a file that is not there");
	Fixture.Write(Fixture.Project / CompiledMaterialsFolder / "Work/1-0.frag", "code");
	FGameExportResult Result = Fixture.Export();
	REQUIRE_MESSAGE(Result.bSuccess, Result.Error);
	CHECK(Result.Warnings.empty());
	CHECK(std::count(Result.Files.begin(), Result.Files.end(), "Materials/Brick.material") == 1);
	CHECK(std::count(Result.Files.begin(), Result.Files.end(), "Materials/Wet.material") == 1);
	CHECK(ReadText(GetCompiledMaterialPath(Fixture.Output, "Materials/Brick.material")) == "compiled");
	CHECK(std::count_if(Result.Files.begin(),
						Result.Files.end(),
						[](const std::string& File) { return File.starts_with("Intermediate/"); }) == 1);

	Fixture.Write(Fixture.Project / "New.material", Graph);
	Result = Fixture.Export();
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings ==
		  std::vector<std::string>{"The material New.material is not compiled, so the game cannot show it"});
}

TEST_CASE("A game with C# scripts says so when there is no .NET to put into it, and one without gets none")
{
	FExportFixture Fixture;
	const auto HasDotNet = [](const FGameExportResult& Result)
	{
		return std::any_of(Result.Files.begin(),
						   Result.Files.end(),
						   [](const std::string& File) { return File.starts_with("DotNet/"); });
	};
	SUBCASE("No scripts")
	{
		Fixture.WriteProject(R"({ "Format": "PolygonPounderProject", "Version": 1, "Name": "Game",
			"StartScene": "Scenes/Main.scene.json" })");
		const FGameExportResult Result = Fixture.Export();
		REQUIRE_MESSAGE(Result.bSuccess, Result.Error);
		CHECK(Result.Warnings.empty());
		CHECK_FALSE(HasDotNet(Result));
	}
	SUBCASE("No .NET of a version that runs them")
	{
		for (const char* Version : {"10.0.9", "10.0.16", "11.0.1"})
		{
			std::filesystem::remove_all(Fixture.DotNet / "shared/Microsoft.NETCore.App" / Version);
		}
	}
	SUBCASE("No .NET at all")
	{
		std::filesystem::remove_all(Fixture.DotNet);
	}
	SUBCASE("A player that does not say which")
	{
		FExportFixture::Write(Fixture.PlayerFolder / "Managed/PolygonPounder.Scripting.runtimeconfig.json",
							  R"({ "runtimeOptions": { "framework": 10 } })");
	}
	SUBCASE("No .NET known")
	{
		Fixture.DotNet.clear();
	}
	if (const FGameExportResult Result = Fixture.Export(); !Result.Warnings.empty())
	{
		REQUIRE_MESSAGE(Result.bSuccess, Result.Error);
		REQUIRE(Result.Warnings.size() == 1);
		CHECK_MESSAGE(Contains(Result.Warnings[0], "players have to install .NET 10"), Result.Warnings[0]);
		CHECK_FALSE(HasDotNet(Result));
	}
	else
	{
		CHECK(LoadProjectFile(Fixture.Project / FProject::FileName).Project.ScriptAssemblies.empty());
	}
}

TEST_CASE("A copy of .NET without its licence is worth a warning")
{
	FExportFixture Fixture;
	std::filesystem::remove(Fixture.DotNet / "LICENSE.txt");
	const FGameExportResult Result = Fixture.Export();
	REQUIRE_MESSAGE(Result.bSuccess, Result.Error);
	REQUIRE(Result.Warnings.size() == 1);
	CHECK(Contains(Result.Warnings[0], "has no LICENSE.txt"));
}

TEST_CASE("The newest patch of the wanted .NET is chosen, else the next release, and never a preview")
{
	CHECK(ChooseDotNetVersion({"8.0.34", "10.0.9", "10.0.16", "11.0.1"}, "10.0.0") == "10.0.16");
	CHECK(ChooseDotNetVersion({"12.0.3", "11.0.1", "11.0.10", "9.0.23"}, "10.0.0") == "11.0.10");
	CHECK(ChooseDotNetVersion({"10.0.4", "10.1.0"}, "10.0.5") == "10.1.0");
	CHECK_FALSE(ChooseDotNetVersion({"9.0.23", "11.0.0-rc.1"}, "10.0.0").has_value());
	CHECK_FALSE(
		ChooseDotNetVersion({"10", "10.0", "10.0.1.2", "10.0.", ".0.1", "ten", "", "-10.0.1"}, "10.0.0").has_value());
	CHECK_FALSE(ChooseDotNetVersion({"10.0.1"}, "").has_value());
	CHECK_FALSE(ChooseDotNetVersion({}, "10.0.0").has_value());
}

TEST_CASE("Names and paths with wildcards say what an export leaves out")
{
	const auto Ignores = [](const char* Pattern, const char* Path) { return IsIgnoredByExport(Path, {Pattern}); };
	// A name, anywhere: of a file, or of a folder with all that is in it.
	CHECK(Ignores("*.psd", "Grass.psd"));
	CHECK(Ignores("*.psd", "Textures/Ground/Grass.PSD"));
	CHECK_FALSE(Ignores("*.psd", "Textures/Grass.psd.png"));
	CHECK(Ignores("Drafts", "Drafts"));
	CHECK(Ignores("drafts", "Textures/Drafts/Old/Grass.png"));
	CHECK_FALSE(Ignores("Drafts", "Textures/DraftsOfGrass.png"));
	CHECK(Ignores("Level?.json", "Scenes/Level1.json"));
	CHECK_FALSE(Ignores("Level?.json", "Scenes/Level12.json"));
	CHECK(Ignores("*a*b*", "xaxxbx"));
	CHECK_FALSE(Ignores("*a*b", "xaxxbx"));
	// A path: only from the project's folder on, and wildcards stay within a name.
	CHECK(Ignores("Textures/Drafts", "Textures/Drafts/Grass.png"));
	CHECK_FALSE(Ignores("Textures/Drafts", "Old/Textures/Drafts/Grass.png"));
	CHECK(Ignores("Models/*.blend", "Models/Ship.blend"));
	CHECK_FALSE(Ignores("Models/*.blend", "Models/Ships/Ship.blend"));
	CHECK(Ignores("Models/*/Drafts", "Models/Ships/Drafts/Ship.fbx"));
	CHECK(Ignores("/Notes.txt", "Notes.txt"));
	CHECK_FALSE(Ignores("/Notes.txt", "Scenes/Notes.txt"));
	// Several, or none.
	CHECK(IsIgnoredByExport("b", {"a", "b"}));
	CHECK_FALSE(IsIgnoredByExport("c", {"a", "b"}));
	CHECK_FALSE(IsIgnoredByExport("c", {}));
}

TEST_CASE("What ExportIgnore names stays behind, but never what the game cannot do without")
{
	FExportFixture Fixture;
	const auto WriteProject = [&Fixture](const std::string& Ignored)
	{
		Fixture.WriteProject(R"({ "Format": "PolygonPounderProject", "Version": 1, "Name": "Game",
			"StartScene": "Scenes/Main.scene.json", "ScriptAssemblies": ["Scripts/bin/Game.Scripts.dll"],
			"ScriptProject": "Scripts/Game.Scripts.csproj", "Icon": "Textures/Grass.png", "ExportIgnore": )" +
							 Ignored + " }");
	};
	FExportFixture::Write(Fixture.Project / "Sounds/Drafts/Hit.wav", "a first try");
	WriteProject(R"(["Drafts", "*.png", "*.dll", "Scripts"])");
	const FGameExportResult Result = Fixture.Export();
	REQUIRE_MESSAGE(Result.bSuccess, Result.Error);
	const auto HasFile = [&Result](const std::string& File)
	{ return std::find(Result.Files.begin(), Result.Files.end(), File) != Result.Files.end(); };
	CHECK(HasFile("Sounds/Hit.wav"));
	CHECK_FALSE(HasFile("Sounds/Drafts/Hit.wav"));
	CHECK_FALSE(HasFile("Textures/Grass.png"));
	CHECK_FALSE(HasFile("Scripts/Levels.json"));
	// The game's code and the player's files are no content that could be ignored.
	CHECK(HasFile("Scripts/bin/Game.Scripts.dll"));
	CHECK(HasFile("nethost.dll"));
	// The game's project names nothing that is not there.
	const FProjectLoadResult Exported = LoadProjectFile(Fixture.Output / FProject::FileName);
	CHECK(Exported.Project.Icon.empty());
	CHECK(Exported.Project.ExportIgnore.empty());

	WriteProject(R"(["Main.*"])");
	const FGameExportResult NoStart = Fixture.Export();
	CHECK_FALSE(NoStart.bSuccess);
	CHECK_MESSAGE(Contains(NoStart.Error, "leaves out the start scene"), NoStart.Error);

	// An icon that comes along is still the game's.
	WriteProject("[]");
	REQUIRE(Fixture.Export().bSuccess);
	CHECK(LoadProjectFile(Fixture.Output / FProject::FileName).Project.Icon == "Textures/Grass.png");
}
