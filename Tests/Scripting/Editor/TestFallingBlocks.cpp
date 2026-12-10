#include "../../Graphics/GraphicsTestUtils.h"

#include "Core/Json.h"
#include "Core/ProjectTemplate.h"
#include "Editor/AgentApi.h"
#include "EditorHost/EditorInstance.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// A whole game made the way an AI agent makes one: a new project, C# scripts written with the agent's own file tools,
// and everything else through the editor's agent API, then played with simulated keys. The game is the FallingBlocks
// sample (Samples/FallingBlocks): its scripts and its agent commands (Build.json).

namespace
{
const std::filesystem::path SampleFolder = std::filesystem::path(PP_SAMPLES_DIR) / "FallingBlocks";

/** The editor as the Editor app runs it, on a project folder, and the agent API over it. */
struct FGameFixture
{
	std::filesystem::path Root = std::filesystem::temp_directory_path() / "pp_falling_blocks";
	std::unique_ptr<FRenderDevice> Device;
	std::unique_ptr<FEditorInstance> Instance;
	std::unique_ptr<FAgentApi> Api;

	bool Init()
	{
		Device = CreateTestDevice();
		if (!Device)
		{
			return false;
		}
		FEditorInstanceDesc Desc;
		Desc.Editor.ProjectRoot = Root;
		Desc.EngineAssemblyDirectory = PP_MANAGED_DIR;
		Desc.DotNet = PP_DOTNET_EXECUTABLE;
		Desc.bKeepBuildServers = false;
		Instance = std::make_unique<FEditorInstance>();
		REQUIRE(Instance->Create(*Device, std::move(Desc)));
		REQUIRE(Instance->HasScripting());
		REQUIRE(Instance->Get().OpenScene(Instance->GetStartScene()));
		Api = std::make_unique<FAgentApi>(Instance->Get());
		return true;
	}

	FGameFixture() = default;
	FGameFixture(const FGameFixture&) = delete;
	FGameFixture& operator=(const FGameFixture&) = delete;

	~FGameFixture()
	{
		Api.reset();
		Instance.reset();
		std::error_code Error;
		std::filesystem::remove_all(Root, Error);
	}

	/** Runs a request that must succeed without warnings, and returns its result. */
	FJson Ok(const FJson& Request)
	{
		const FJson Response = Api->Execute(Request);
		INFO(WriteJson(Response));
		REQUIRE(Response["Ok"] == true);
		CHECK_FALSE(Response.contains("Warnings"));
		return Response["Result"];
	}

	FJson Ok(const char* Command, FJson Args = FJson::object())
	{
		return Ok(FJson{{"Command", Command}, {"Args", std::move(Args)}});
	}

	/** Presses a key for one frame, then lets it go for one more. */
	void Tap(const char* Key)
	{
		Ok("SetInput", FJson{{"Keys", FJson::array({Key})}});
		Ok("Step", FJson{{"Frames", 1}});
		Ok("SetInput", FJson{{"Keys", FJson::array()}});
		Ok("Step", FJson{{"Frames", 1}});
	}

	/** Taps a key Count times. */
	void Tap(const char* Key, int32 Count)
	{
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Tap(Key);
		}
	}

	/** The board script's live fields, as GetEntity reads them while the game plays. */
	FJson Board()
	{
		const FJson Entity = Ok("GetEntity", FJson{{"Entity", "Board"}});
		REQUIRE(Entity.contains("RunningScripts"));
		REQUIRE(Entity["RunningScripts"].size() == 1);
		CHECK(Entity["RunningScripts"][0]["Class"] == "FallingBlocks.Board");
		return Entity["RunningScripts"][0]["Fields"];
	}

	/** A field's value. */
	FJson Field(const char* Name) { return Board()[Name]["Value"]; }

	/** True if the cell at (X, Y) is drawn: its entity has a mesh. */
	bool IsCellDrawn(int32 X, int32 Y)
	{
		const std::string Path = "Board/Cell " + std::to_string(X) + "," + std::to_string(Y);
		return Ok("GetEntity", FJson{{"Entity", Path}})["Components"].contains("MeshRenderer");
	}
};

/** The rows of a board's Grid field, top row first. */
std::vector<std::string> GridRows(const FJson& Grid)
{
	std::vector<std::string> Rows;
	const std::string Text = Grid.get<std::string>();
	size_t Start = 0;
	while (Start <= Text.size())
	{
		const size_t End = std::min(Text.find('/', Start), Text.size());
		Rows.push_back(Text.substr(Start, End - Start));
		Start = End + 1;
	}
	return Rows;
}

std::string EmptyGrid()
{
	std::string Grid;
	for (int32 Row = 0; Row < 20; ++Row)
	{
		Grid += Row == 0 ? "" : "/";
		Grid += "..........";
	}
	return Grid;
}
} // namespace

TEST_CASE("An agent makes the FallingBlocks game through the agent API and plays it")
{
	FGameFixture Game;
	std::filesystem::remove_all(Game.Root);

	// 1. A new project from the template, as "Editor --new-project" makes it.
	const FProjectTemplateResult Created = CreateProjectFromTemplate(Game.Root, "FallingBlocks");
	REQUIRE_MESSAGE(Created.bSuccess, Created.Error);

	// 2. The agent writes the game's scripts with its own file tools, in place of the template's starter script.
	std::filesystem::remove(Game.Root / "Scripts/Spin.cs");
	for (const char* Script : {"Board.cs", "Pieces.cs"})
	{
		std::filesystem::copy_file(SampleFolder / "Scripts" / Script, Game.Root / "Scripts" / Script);
	}

	if (!Game.Init())
	{
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());
		return;
	}

	// 3. Build.json: build the scripts, set up the scene and save it. Every command succeeds without warnings.
	const std::optional<FJson> Commands = LoadJsonFile(SampleFolder / "Build.json");
	REQUIRE(Commands.has_value());
	REQUIRE(Commands->is_array());
	for (const FJson& Command : *Commands)
	{
		const FJson Result = Game.Ok(Command);
		if (Command["Command"] == "BuildScripts")
		{
			INFO(WriteJson(Result));
			REQUIRE(Result["Succeeded"] == true);
		}
	}
	CHECK(Game.Ok("ListScriptClasses")["Classes"] == FJson::array({"FallingBlocks.Board"}));

	// The sample's scene is exactly what the commands make.
	const std::optional<FJson> Saved = LoadJsonFile(Game.Root / Created.Project.StartScene);
	const std::optional<FJson> Sample = LoadJsonFile(SampleFolder / Created.Project.StartScene);
	REQUIRE(Saved.has_value());
	REQUIRE(Sample.has_value());
	CHECK(*Saved == *Sample);

	// 4. Play. Only square pieces, so the moves below are known in advance.
	FJson Scripts = FJson::array();
	Scripts.push_back(FJson{{"Class", "FallingBlocks.Board"},
							{"Fields", FJson{{"Sequence", FJson{{"Type", "String"}, {"Value", "O"}}}}}});
	FJson Components;
	Components["Script"]["Scripts"] = Scripts;
	Game.Ok("SetComponents", FJson{{"Entity", "Board"}, {"Components", Components}});
	Game.Ok("Play");
	Game.Ok("Step", FJson{{"Frames", 1}});
	FJson Board = Game.Board();
	CHECK(Board["Piece"]["Value"] == "O");
	CHECK(Board["PieceX"]["Value"] == 4);
	CHECK(Board["PieceY"]["Value"] == 18);
	CHECK(Board["Score"]["Value"] == 0);
	CHECK(Board["GameOver"]["Value"] == false);
	CHECK(Board["Grid"]["Value"] == EmptyGrid());
	// The falling piece is drawn at the top, nothing else is.
	CHECK(Game.IsCellDrawn(4, 19));
	CHECK(Game.IsCellDrawn(5, 18));
	CHECK_FALSE(Game.IsCellDrawn(4, 0));

	// Five squares side by side fill the bottom two rows: they clear at once, for 400 points.
	Game.Tap("Left", 4);
	Game.Tap("Space");
	CHECK(GridRows(Game.Field("Grid")).back() == "OO........");
	Game.Tap("Left", 2);
	Game.Tap("Space");
	Game.Tap("Space");
	Game.Tap("Right", 2);
	Game.Tap("Space");
	CHECK(GridRows(Game.Field("Grid")).back() == "OOOOOOOO..");
	CHECK(Game.IsCellDrawn(0, 0));
	Game.Tap("Right", 4);
	Game.Tap("Space");
	Board = Game.Board();
	CHECK(Board["Lines"]["Value"] == 2);
	CHECK(Board["Score"]["Value"] == 400);
	CHECK(Board["Grid"]["Value"] == EmptyGrid());
	CHECK_FALSE(Game.IsCellDrawn(0, 0));

	// Left alone, a piece falls by itself, one row per 0.8 seconds at level 1.
	Game.Ok("Step", FJson{{"Frames", 60}});
	CHECK(Game.Field("PieceY") == 17);

	// Squares dropped in the middle stack up: the tenth reaches the top, and the next one has no room.
	Game.Tap("Space", 9);
	CHECK(Game.Field("GameOver") == false);
	Game.Tap("Space");
	Board = Game.Board();
	CHECK(Board["GameOver"]["Value"] == true);
	CHECK(Board["Piece"]["Value"] == "");
	CHECK(Board["Score"]["Value"] == 400);
	CHECK(GridRows(Board["Grid"]["Value"]).front() == "....OO....");
	CHECK(Game.IsCellDrawn(4, 19));

	// The game as the player sees it.
	Game.Ok("Screenshot", FJson{{"Path", "Shots/GameOver.png"}, {"Camera", "Scene"}, {"Width", 240}, {"Height", 320}});
	CHECK(std::filesystem::file_size(Game.Root / "Shots/GameOver.png") > 0);

	// Enter starts a new game.
	Game.Tap("Enter");
	Board = Game.Board();
	CHECK(Board["GameOver"]["Value"] == false);
	CHECK(Board["Score"]["Value"] == 0);
	CHECK(Board["Lines"]["Value"] == 0);
	CHECK(Board["Piece"]["Value"] == "O");
	CHECK_FALSE(Game.IsCellDrawn(4, 0));

	// The game logged nothing worth a warning, and stopping restores the edited scene: the cells were made in play.
	CHECK(Game.Ok("GetLog", FJson{{"MaxVerbosity", "Warning"}})["Lines"].empty());
	Game.Ok("Stop");
	const FJson Stopped = Game.Ok("GetEntity", FJson{{"Entity", "Board"}});
	CHECK(Stopped["Children"].empty());
	CHECK_FALSE(Stopped.contains("RunningScripts"));
}
