#include "Core/Json.h"
#include "Core/PathUtf8.h"
#include "Editor/GameBuild.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace
{
/** A folder for the test, removed afterwards. */
struct FBuildFolder
{
	std::filesystem::path Path = std::filesystem::temp_directory_path() / "pp_game_build";

	FBuildFolder()
	{
		std::filesystem::remove_all(Path);
		std::filesystem::create_directories(Path);
	}
	~FBuildFolder()
	{
		std::error_code Error;
		std::filesystem::remove_all(Path, Error);
	}
	FBuildFolder(const FBuildFolder&) = delete;
	FBuildFolder& operator=(const FBuildFolder&) = delete;

	std::filesystem::path Write(const char* Name, const std::string& Text) const
	{
		const std::filesystem::path File = Path / Name;
		std::filesystem::create_directories(File.parent_path());
		std::ofstream(File, std::ios::binary | std::ios::trunc) << Text;
		return File;
	}
};

const char* const GoodSettings = R"({ "Format": "PolygonPounderGameBuild", "Version": 1, "Name": "Debug-1234",
	"CMake": "/tools/cmake", "ShaderCompiler": "/tools/glslangValidator", "Configure": ["-G", "Ninja"], "Build": ["--config", "Debug"],
	"NoServers": ["-nodeReuse:false"] })";
} // namespace

TEST_CASE("Game build settings are read from the file the engine's build writes")
{
	FBuildFolder Folder;
	FGameBuildSettings Settings;
	CHECK_FALSE(Settings.CanBuild());
	std::string Error;
	REQUIRE(LoadGameBuildSettings(Folder.Write("GameBuild.json", GoodSettings), Settings, Error));
	CHECK(Settings.CanBuild());
	CHECK(Settings.CMake == "/tools/cmake");
	CHECK(Settings.ShaderCompiler == "/tools/glslangValidator");
	CHECK(Settings.Name == "Debug-1234");
	CHECK(Settings.EngineFile == Folder.Path / "PolygonPounder.cmake");
	CHECK(Settings.ConfigureArguments == std::vector<std::string>{"-G", "Ninja"});
	CHECK(Settings.BuildArguments == std::vector<std::string>{"--config", "Debug"});
	CHECK(Settings.NoServersArguments == std::vector<std::string>{"-nodeReuse:false"});
	CHECK(Settings.bKeepBuildServers);
}

TEST_CASE("Game build settings that are missing or wrong are refused, with the reason, and change nothing")
{
	FBuildFolder Folder;
	FGameBuildSettings Settings;
	Settings.CMake = "kept";
	std::string Error;
	CHECK_FALSE(LoadGameBuildSettings(Folder.Path / "Missing.json", Settings, Error));
	CHECK_FALSE(Error.empty());

	const auto Refused = [&](const char* Text)
	{
		Error.clear();
		CHECK_FALSE(LoadGameBuildSettings(Folder.Write("GameBuild.json", Text), Settings, Error));
		return Error;
	};
	CHECK_FALSE(Refused("{ not json").empty());
	CHECK(Refused(R"({ "Format": "PolygonPounderProject", "Version": 1 })") ==
		  "it does not describe how to compile games");
	CHECK(Refused(R"({ "Format": "PolygonPounderGameBuild", "Version": 2 })") ==
		  "it does not describe how to compile games");
	CHECK(Refused(R"({ "Format": "PolygonPounderGameBuild", "Version": "1" })") ==
		  "it does not describe how to compile games");
	CHECK(Refused(R"({ "Format": "PolygonPounderGameBuild", "Version": 1, "Name": "X", "CMake": "cmake",
		"Configure": [], "Build": [] })") == "it lacks settings");
	CHECK(Refused(R"({ "Format": "PolygonPounderGameBuild", "Version": 1, "Name": "X", "CMake": "cmake",
		"Configure": [3], "Build": [], "NoServers": [] })") == "it lacks settings");
	CHECK(Refused(R"({ "Format": "PolygonPounderGameBuild", "Version": 1, "Name": "X", "CMake": 5,
		"Configure": [], "Build": [], "NoServers": [] })") == "it lacks settings");
	CHECK(Settings.CMake == "kept");
}

TEST_CASE("A game is compiled by preparing its build folder for this engine, then building it")
{
	FBuildFolder Folder;
	FGameBuildSettings Settings;
	std::string Error;
	REQUIRE(LoadGameBuildSettings(Folder.Write("Engine/GameBuild.json", GoodSettings), Settings, Error));
	const std::filesystem::path Project = Folder.Path / "Project";

	std::vector<FProcessDesc> Commands = MakeGameBuildCommands(Settings, Project);
	REQUIRE(Commands.size() == 2);
	const FProcessDesc& Configure = Commands[0];
	CHECK(Configure.Program == "/tools/cmake");
	CHECK(Configure.WorkingDirectory == Project);
	CHECK(Configure.Arguments ==
		  std::vector<std::string>{"-S",
								   ".",
								   "-B",
								   "Intermediate/Debug-1234",
								   "--log-level=WARNING",
								   "-G",
								   "Ninja",
								   "-DPP_ENGINE=" + PathToUtf8(Folder.Path / "Engine/PolygonPounder.cmake")});
	CHECK(Commands[1].Program == "/tools/cmake");
	CHECK(Commands[1].WorkingDirectory == Project);
	CHECK(Commands[1].Arguments == std::vector<std::string>{"--build", "Intermediate/Debug-1234", "--config", "Debug"});

	// Without servers that outlast the build.
	Settings.bKeepBuildServers = false;
	CHECK(MakeGameBuildCommands(Settings, Project)[1].Arguments ==
		  std::vector<std::string>{"--build", "Intermediate/Debug-1234", "--config", "Debug", "-nodeReuse:false"});

	// A build folder that CMake prepared for the project where it was before is prepared afresh.
	std::filesystem::create_directories(Project);
	Folder.Write("Project/Intermediate/Debug-1234/CMakeCache.txt",
				 "CMAKE_HOME_DIRECTORY:INTERNAL=" + PathToUtf8(Project) + "\n");
	CHECK(MakeGameBuildCommands(Settings, Project)[0].Arguments[5] == "-G");
	Folder.Write("Project/Intermediate/Debug-1234/CMakeCache.txt",
				 "# A comment\nCMAKE_HOME_DIRECTORY:INTERNAL=" + PathToUtf8(Folder.Path / "Elsewhere") + "\n");
	Commands = MakeGameBuildCommands(Settings, Project);
	CHECK(Commands[0].Arguments[5] == "--fresh");
	CHECK(Commands[0].Arguments.back() == "-DPP_ENGINE=" + PathToUtf8(Folder.Path / "Engine/PolygonPounder.cmake"));
}
