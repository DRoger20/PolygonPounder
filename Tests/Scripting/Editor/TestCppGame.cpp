#include "AgentGame.h"

#include "Core/BuildConfiguration.h"
#include "Core/ImageIO.h"
#include "Core/PathUtf8.h"
#include "Core/Project.h"
#include "Core/ProjectTemplate.h"
#include "Platform/Process.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

// A game with C++ code from an empty folder to the exported program, compiled by the compiler that built the engine.

namespace
{
std::string ReadText(const std::filesystem::path& File)
{
	std::ifstream Stream(File, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(Stream), std::istreambuf_iterator<char>());
}

/** Replaces a text that the file has once. */
void ReplaceInFile(const std::filesystem::path& File, std::string_view Old, std::string_view New)
{
	std::string Text = ReadText(File);
	const size_t Place = Text.find(Old);
	REQUIRE(Place != std::string::npos);
	Text.replace(Place, Old.size(), New);
	std::ofstream(File, std::ios::binary | std::ios::trunc) << Text;
}

/** How far an entity has turned around the up axis, in degrees. */
float GetYaw(FAgentGame& Game, const char* Entity)
{
	const FJson Rotation = Game.Ok("GetEntity", FJson{{"Entity", Entity}})["Components"]["Transform"]["Rotation"];
	return 2.0f * std::atan2(Rotation[1].get<float>(), Rotation[3].get<float>()) * 57.29578f;
}

/** Compiles code that has a mistake, and returns the lines of the output that are errors. */
std::string CompileMistake(FAgentGame& Game)
{
	const FJson Response = Game.Api->Execute(FJson{{"Command", "Compile"}});
	INFO(WriteJson(Response));
	REQUIRE(Response["Ok"] == false);
	REQUIRE(Response.contains("Result"));
	std::string Errors;
	for (const FJson& Line : Response["Result"]["Output"])
	{
		if (Line["Verbosity"] == "Error")
		{
			Errors += Line["Message"].get<std::string>() + "\n";
		}
	}
	return Errors;
}

#if defined(PP_TEST_WITH_NAVIGATION)
/** Plays with a character that the game's Guard walks around a wall and back, then takes both out of the scene. */
void CheckGuard(FAgentGame& Game)
{
	Game.Ok("CreateEntity", FJson{{"Name", "Bounds"}, {"Components", {{"NavMeshBounds", {{"Size", {20, 6, 20}}}}}}});
	Game.Ok("CreateEntity",
			FJson{{"Name", "Wall"},
				  {"Components",
				   {{"Transform", {{"Position", {0, 1, -6}}, {"Scale", {1, 2, 5}}}}, {"Collider", FJson::object()}}}});
	const FJson Guarded{{"Class", "Character"},
						{"Fields", {{"AIControllerClass", {{"Type", "String"}, {"Value", "Guard"}}}}}};
	Game.Ok("CreateEntity",
			FJson{{"Name", "Sentry"},
				  {"Components",
				   {{"Transform", {{"Position", {3, 1, -6}}}}, {"Actor", {{"Classes", FJson::array({Guarded})}}}}}});
	Game.Ok("Play");
	Game.Ok("Step", FJson{{"Frames", 2}});
	const auto GetNumArrivals = [&Game]
	{
		const FJson Running = Game.Ok("GetEntity", FJson{{"Entity", "Guard"}})["RunningClasses"];
		return Running[0]["Fields"]["NumArrivals"]["Value"].get<int32>();
	};
	const auto GetPlace = [&Game]
	{
		const FJson Position = Game.Ok("GetEntity", FJson{{"Entity", "Sentry"}})["Components"]["Transform"]["Position"];
		return glm::vec2(Position[0].get<float>(), Position[2].get<float>());
	};
	const auto WaitForArrival = [&](int32 Arrival)
	{
		for (int32 Try = 0; Try < 60 && GetNumArrivals() < Arrival; ++Try)
		{
			Game.Ok("Step", FJson{{"Frames", 10}});
		}
		return GetNumArrivals() >= Arrival;
	};
	CHECK(WaitForArrival(1));
	CHECK(glm::distance(GetPlace(), glm::vec2(-3.0f, -6.0f)) < 1.5f);
	CHECK(WaitForArrival(2));
	CHECK(glm::distance(GetPlace(), glm::vec2(3.0f, -6.0f)) < 1.5f);
	Game.Ok("Stop");
	for (const char* Name : {"Sentry", "Wall", "Bounds"})
	{
		Game.Ok("DestroyEntity", FJson{{"Entity", Name}});
	}
}
#endif

const FJson* FindClass(const FJson& Classes, const char* Name)
{
	const auto Found =
		std::find_if(Classes.begin(), Classes.end(), [Name](const FJson& Class) { return Class["Name"] == Name; });
	return Found != Classes.end() ? &*Found : nullptr;
}
} // namespace

TEST_CASE("A C++ game is made, compiled, played, changed while it plays, and exported")
{
	FAgentGame Game("TurnTable");
	const FProjectTemplateResult Created = CreateProjectFromTemplate(Game.Root, "TurnTable");
	REQUIRE_MESSAGE(Created.bSuccess, Created.Error);
	if (!Game.OpenEditor())
	{
		return;
	}
	// Nothing needs .NET in a project without scripts.
	CHECK_FALSE(Game.Instance->HasScripting());
	FEditorGameplay& Gameplay = Game.Instance->Get().GetGameplay();
	CHECK(Gameplay.HasModule());
	CHECK_FALSE(Gameplay.IsModuleLoaded());

	// 1. The template compiles and turns its cube by 45 degrees a second.
	Game.Ok("Compile");
	REQUIRE(Gameplay.IsModuleLoaded());
	CHECK(Game.Ok("DescribeClass", FJson{{"Class", "Spinner"}})["Fields"]["DegreesPerSecond"]["Value"] == 45.0f);
	Game.Ok("Play");
	Game.Ok("Step", FJson{{"Frames", 60}});
	CHECK(GetYaw(Game, "Cube") == doctest::Approx(45.0f).epsilon(0.01));

	// 2. Compiled while it plays, the game goes on with the code it started with, and has the new code afterwards.
	const std::filesystem::path Header = Game.Root / "Source/Spinner.h";
	ReplaceInFile(Header,
				  "DegreesPerSecond = 45.0f;",
				  "DegreesPerSecond = 90.0f;\n\n\tUPROPERTY(VisibleAnywhere)\n\tint32 Ticks = 0;");
	ReplaceInFile(
		Game.Root / "Source/Spinner.cpp", "Super::Tick(DeltaSeconds);", "Super::Tick(DeltaSeconds);\n\t++Ticks;");
	Game.Ok("Compile");
	Game.Ok("Step", FJson{{"Frames", 60}});
	CHECK(GetYaw(Game, "Cube") == doctest::Approx(90.0f).epsilon(0.01));
	Game.Ok("Stop");
	CHECK(GetYaw(Game, "Cube") == doctest::Approx(0.0f));
	Game.Ok("Play");
	Game.Ok("Step", FJson{{"Frames", 30}});
	CHECK(GetYaw(Game, "Cube") == doctest::Approx(45.0f).epsilon(0.01));
	const FJson Running = Game.Ok("GetEntity", FJson{{"Entity", "Cube"}})["RunningClasses"];
	REQUIRE(Running.size() == 1);
	CHECK(Running[0]["Class"] == "Spinner");
	CHECK(Running[0]["Fields"]["Ticks"]["Value"] == 30);
	// The template's game mode gives the player a default pawn at the Player Start, which flies where it faces.
	const auto GetPawnPosition = [&Game]
	{
		const FJson Position =
			Game.Ok("GetEntity", FJson{{"Entity", "DefaultPawn"}})["Components"]["Transform"]["Position"];
		return glm::vec3(Position[0].get<float>(), Position[1].get<float>(), Position[2].get<float>());
	};
	const glm::vec3 Start = GetPawnPosition();
	CHECK(glm::distance(Start, glm::vec3(3.0f, 1.5f, 5.0f)) < 0.001f);
	CHECK(Game.Ok("GetEntity", FJson{{"Entity", "DefaultPawn"}})["Components"].contains("Camera"));
	Game.Ok("SetInput", FJson{{"Keys", FJson::array({"W"})}});
	Game.Ok("Step", FJson{{"Frames", 10}});
	Game.Ok("SetInput", FJson{{"Keys", FJson::array()}});
	const glm::vec3 Moved = GetPawnPosition();
	CHECK(Moved.y == doctest::Approx(Start.y));
	CHECK(glm::length(Moved) < glm::length(Start) - 0.5f);
	Game.Ok("Stop");

	// 3. Mistakes are reported where they are, by the header tool and by the compiler, and the code there is stays.
	const std::string GoodHeader = ReadText(Header);
	ReplaceInFile(Header, "int32 Ticks = 0;", "std::vector<int32> Ticks;");
	std::string Errors = CompileMistake(Game);
	CHECK_MESSAGE(Errors.find("Spinner.h") != std::string::npos, Errors);
	CHECK_MESSAGE(Errors.find("The editor does not show lists") != std::string::npos, Errors);
	std::ofstream(Header, std::ios::binary | std::ios::trunc) << GoodHeader;
	ReplaceInFile(Game.Root / "Source/Spinner.cpp", "++Ticks;", "++Tocks;");
	Errors = CompileMistake(Game);
	CHECK_MESSAGE(Errors.find("Spinner.cpp") != std::string::npos, Errors);
	CHECK_MESSAGE(Errors.find("Tocks") != std::string::npos, Errors);
	CHECK(Gameplay.IsModuleLoaded());
	CHECK(Game.Ok("DescribeClass", FJson{{"Class", "Spinner"}})["Fields"]["DegreesPerSecond"]["Value"] == 90.0f);
	ReplaceInFile(Game.Root / "Source/Spinner.cpp", "++Tocks;", "++Ticks;");

	// 4. New classes: one that derives from the game's own, and a component.
	const FJson Door = Game.Ok("CreateClass", FJson{{"Name", "Door"}, {"Parent", "Spinner"}});
	CHECK(Door["Class"] == "ADoor");
	CHECK(Door["Files"] == FJson::array({"Source/Door.h", "Source/Door.cpp"}));
	CHECK(Game.Ok("CreateClass", FJson{{"Name", "Health"}, {"Parent", "ActorComponent"}})["Class"] == "UHealth");
	ReplaceInFile(Game.Root / "Source/Health.h",
				  "void TickComponent(float DeltaSeconds) override;",
				  "void TickComponent(float DeltaSeconds) override;\n\n\tUPROPERTY(EditAnywhere)\n\tint32 Points = 3;");
	// And one that walks its characters to a place and back.
	Game.Ok("CreateClass", FJson{{"Name", "Guard"}, {"Parent", "AIController"}});
	ReplaceInFile(Game.Root / "Source/Guard.h",
				  "	void BeginPlay() override;",
				  "	void BeginPlay() override;\n\n	void OnPossess(APawn* InPawn) override;\n"
				  "	void OnMoveCompleted(EPathFollowingResult Result) override;\n\n"
				  "	UPROPERTY(VisibleAnywhere)\n	int32 NumArrivals = 0;");
	ReplaceInFile(Game.Root / "Source/Guard.cpp",
				  "	Super::BeginPlay();\n}",
				  "	Super::BeginPlay();\n}\n\n"
				  "void AGuard::OnPossess(APawn* InPawn)\n{\n"
				  "	Super::OnPossess(InPawn);\n"
				  "	MoveToLocation(FVector(-3.0f, 0.0f, -6.0f), 0.2f);\n}\n\n"
				  "void AGuard::OnMoveCompleted(EPathFollowingResult Result)\n{\n"
				  "	NumArrivals += Result == EPathFollowingResult::Success ? 1 : 0;\n"
				  "	MoveToLocation(FVector(NumArrivals % 2 == 0 ? -3.0f : 3.0f, 0.0f, -6.0f), 0.2f);\n}");
	Game.Ok("Compile");
	const FJson Classes = Game.Ok("ListClasses")["Classes"];
	REQUIRE(FindClass(Classes, "Door") != nullptr);
	CHECK((*FindClass(Classes, "Door"))["Parent"] == "Spinner");
	CHECK(FindClass(Classes, "Health") != nullptr);
	Game.Ok("SetComponents",
			FJson{{"Entity", "Cube"},
				  {"Components",
				   {{"Actor",
					 {{"Classes",
					   {{{"Class", "Door"}, {"Fields", {{"DegreesPerSecond", {{"Type", "Float"}, {"Value", 180}}}}}},
						{{"Class", "Health"}, {"Fields", FJson::object()}}}}}}}}});
	Game.Ok("Play");
	Game.Ok("Step", FJson{{"Frames", 30}});
	CHECK(GetYaw(Game, "Cube") == doctest::Approx(90.0f).epsilon(0.01));
	CHECK(Game.Ok("GetEntity", FJson{{"Entity", "Cube"}})["RunningClasses"][1]["Fields"]["Points"]["Value"] == 3);
	Game.Ok("Stop");
#if defined(PP_TEST_WITH_NAVIGATION)
	CheckGuard(Game);
#endif
	Game.Ok("SaveScene");

	// 5. A menu: its class frees the mouse, keeps the pawn still and starts the game once its button is clicked.
	Game.Ok("CreateClass", FJson{{"Name", "MainMenu"}, {"Parent", "Actor"}});
	const std::filesystem::path MenuSource = Game.Root / "Source/MainMenu.cpp";
	ReplaceInFile(Game.Root / "Source/MainMenu.h",
				  "	void BeginPlay() override;",
				  "	void BeginPlay() override;\n\n	void StartGame();\n	void TogglePause();\n	void NextLevel();\n\n"
				  "	UPROPERTY(VisibleAnywhere)\n"
				  "	bool bStarted = false;");
	ReplaceInFile(MenuSource,
				  "#include \"MainMenu.h\"",
				  "#include \"MainMenu.h\"\n\n#include \"Progress.h\"\n#include \"Session.h\"\n\n"
				  "#include \"Gameplay/InputComponent.h\"\n#include \"Gameplay/Pawn.h\"\n"
				  "#include \"Gameplay/PlayerController.h\"\n#include \"Gameplay/World.h\"");
	ReplaceInFile(MenuSource,
				  "	Super::BeginPlay();\n}",
				  "	Super::BeginPlay();\n"
				  "	GetWorld()->FindActor(\"Play\")->OnClicked.AddDynamic(this, &AMainMenu::StartGame);\n"
				  "	GetWorld()->GetFirstPlayerController()->GetInputComponent()->BindKey(\n"
				  "		EKey::P, IE_Pressed, this, &AMainMenu::TogglePause).bExecuteWhenPaused = true;\n"
				  "	GetWorld()->GetFirstPlayerController()->GetInputComponent()->BindKey(\n"
				  "		EKey::N, IE_Pressed, this, &AMainMenu::NextLevel);\n"
				  "	GetWorld()->GetFirstPlayerController()->bShowMouseCursor = true;\n"
				  "	GetWorld()->GetPlayerPawn()->DisableInput(GetWorld()->GetFirstPlayerController());\n}\n\n"
				  "void AMainMenu::StartGame()\n{\n"
				  "	bStarted = true;\n"
				  "	FindComponent<FWidgetComponent>()->bVisible = false;\n"
				  "	GetWorld()->GetFirstPlayerController()->bShowMouseCursor = false;\n"
				  "	GetWorld()->GetPlayerPawn()->EnableInput(GetWorld()->GetFirstPlayerController());\n}\n\n"
				  "void AMainMenu::TogglePause()\n{\n"
				  "	GetWorld()->SetGamePaused(!GetWorld()->IsPaused());\n"
				  "	FindComponent<FWidgetComponent>()->bVisible = GetWorld()->IsPaused();\n}\n\n"
				  "void AMainMenu::NextLevel()\n{\n"
				  "	++GetGameInstance<USession>()->NumLevels;\n"
				  "	TUniquePtr<UProgress> Progress = CreateSaveGameObject<UProgress>();\n"
				  "	Progress->Level = \"Scenes/Level2.scene.json\";\n"
				  "	Progress->Times = {3, 1, 2};\n"
				  "	if (GetWorld()->SaveGameToSlot(*Progress, \"Slot 1\"))\n	{\n"
				  "		GetWorld()->OpenLevel(Progress->Level);\n	}\n}");
	// What lasts between levels, what is saved, and a class of the second level that shows both.
	CHECK(Game.Ok("CreateClass", FJson{{"Name", "Session"}, {"Parent", "GameInstance"}})["Class"] == "USession");
	ReplaceInFile(Game.Root / "Source/Session.h",
				  "	void Shutdown() override;",
				  "	void Shutdown() override;\n\n	int32 NumLevels = 1;\n	FString LastLevel;");
	CHECK(Game.Ok("CreateClass", FJson{{"Name", "Progress"}, {"Parent", "SaveGame"}})["Class"] == "UProgress");
	ReplaceInFile(Game.Root / "Source/Progress.h",
				  "	FString Level;",
				  "	FString Level;\n\n	UPROPERTY()\n	TArray<int32> Times;");
	Game.Ok("CreateClass", FJson{{"Name", "Report"}});
	ReplaceInFile(Game.Root / "Source/Report.h",
				  "	void BeginPlay() override;",
				  "	void BeginPlay() override;\n\n	UPROPERTY(VisibleAnywhere)\n	int32 NumLevels = 0;\n\n"
				  "	UPROPERTY(VisibleAnywhere)\n	int32 NumTimes = 0;\n\n"
				  "	UPROPERTY(VisibleAnywhere)\n	FString Saved;");
	ReplaceInFile(
		Game.Root / "Source/Report.cpp",
		"#include \"Report.h\"",
		"#include \"Report.h\"\n\n#include \"Progress.h\"\n#include \"Session.h\"\n\n#include \"Gameplay/World.h\"");
	ReplaceInFile(
		Game.Root / "Source/Report.cpp",
		"	Super::BeginPlay();",
		"	Super::BeginPlay();\n"
		"	NumLevels = GetGameInstance<USession>()->NumLevels;\n"
		"	if (const TUniquePtr<UProgress> Progress = GetWorld()->LoadGameFromSlot<UProgress>(\"Slot 1\"))\n	{\n"
		"		Saved = Progress->Level;\n		NumTimes = static_cast<int32>(Progress->Times.size());\n	}");
	ReplaceInFile(Game.Root / FProject::FileName, "\"GameMode\":", "\"GameInstance\": \"Session\",\n	\"GameMode\":");
	Game.Ok("Compile");
	Game.Ok("CreateEntity",
			FJson{{"Name", "Menu"},
				  {"Components",
				   {{"Widget", {{"AnchorMax", {1, 1}}, {"Size", {0, 0}}}},
					{"Actor", {{"Classes", FJson::array({FJson{{"Class", "MainMenu"}}})}}}}}});
	Game.Ok("CreateEntity",
			FJson{{"Name", "Play"},
				  {"Parent", "Menu"},
				  {"Components",
				   {{"Widget", {{"Position", {100, 100}}, {"Size", {300, 80}}}},
					{"Image", FJson::object()},
					{"Button", {{"DefaultFocus", true}}}}}});
	Game.Ok("Play");
	Game.Ok("SetInput", FJson{{"Keys", {"W"}}, {"MouseOver", "Menu/Play"}});
	Game.Ok("Step", FJson{{"Frames", 2}});
	const FEditor& Editor = Game.Instance->Get();
	CHECK_FALSE(Editor.WantsMouseCapture());
	CHECK(GetPawnPosition() == Start);
	CHECK(Game.Ok("GetEntity", FJson{{"Entity", "Menu/Play"}})["Components"]["Button"]["State"] == "Hovered");
	Game.Ok("SetInput", FJson{{"Keys", {"W"}}, {"MouseButtons", {"Left"}}});
	Game.Ok("Step");
	CHECK(Game.Ok("GetEntity", FJson{{"Entity", "Menu"}})["RunningClasses"][0]["Fields"]["Started"]["Value"] == false);
	Game.Ok("SetInput", FJson{{"Keys", {"W"}}});
	Game.Ok("Step", FJson{{"Frames", 10}});
	const FJson Menu = Game.Ok("GetEntity", FJson{{"Entity", "Menu"}});
	CHECK(Menu["RunningClasses"][0]["Fields"]["Started"]["Value"] == true);
	CHECK(Menu["Components"]["Widget"]["Visible"] == false);
	CHECK(GetPawnPosition() != Start);

	// P pauses the game and shows the menu again, and P lets it play on: what turns and flies waits meanwhile.
	const auto PressPause = [&]()
	{
		Game.Ok("SetInput", FJson{{"Keys", {"W", "P"}}});
		const bool bPaused = Game.Ok("Step").contains("GamePaused");
		Game.Ok("SetInput", FJson{{"Keys", {"W"}}});
		return bPaused;
	};
	CHECK(PressPause());
	const glm::vec3 Paused = GetPawnPosition();
	const float Yaw = GetYaw(Game, "Cube");
	CHECK(Game.Ok("Step", FJson{{"Frames", 10}})["GamePaused"] == true);
	CHECK(GetPawnPosition() == Paused);
	CHECK(GetYaw(Game, "Cube") == Yaw);
	CHECK(Game.Ok("GetEntity", FJson{{"Entity", "Menu"}})["Components"]["Widget"]["Visible"] == true);
	CHECK_FALSE(PressPause());
	Game.Ok("Step", FJson{{"Frames", 10}});
	CHECK(GetPawnPosition() != Paused);
	CHECK(GetYaw(Game, "Cube") != Yaw);
	CHECK(Game.Ok("GetEntity", FJson{{"Entity", "Menu"}})["Components"]["Widget"]["Visible"] == false);
	Game.Ok("Stop");

	// The same with a gamepad, whose stick flies the pawn once its button has started the game.
	Game.Ok("Play");
	const FJson Stick = {{"LeftY", 1}};
	Game.Ok("SetInput", FJson{{"GamepadAxes", Stick}});
	Game.Ok("Step", FJson{{"Frames", 2}});
	CHECK(GetPawnPosition() == Start);
	CHECK(Game.Ok("GetEntity", FJson{{"Entity", "Menu/Play"}})["Components"]["Button"]["State"] == "Hovered");
	Game.Ok("SetInput", FJson{{"GamepadAxes", Stick}, {"GamepadButtons", {"FaceBottom"}}});
	Game.Ok("Step");
	Game.Ok("SetInput", FJson{{"GamepadAxes", Stick}});
	Game.Ok("Step", FJson{{"Frames", 10}});
	CHECK(Game.Ok("GetEntity", FJson{{"Entity", "Menu"}})["RunningClasses"][0]["Fields"]["Started"]["Value"] == true);
	CHECK(glm::length(GetPawnPosition()) < glm::length(Start) - 0.5f);
	// That button makes the pawn rise too, but not when it was the menu's.
	CHECK(GetPawnPosition().y == doctest::Approx(Start.y));
	Game.Ok("SetInput");
	Game.Ok("Stop");
	Game.Ok("SaveScene");

	// 6. Another level, without a pawn: what is kept and what was saved arrive there, and Stop brings this one back.
	std::ofstream(Game.Root / "Scenes/Level2.scene.json")
		<< R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
			{ "Id": 0, "Name": "Report", "Components": { "Actor": { "Classes": [ { "Class": "Report" } ] } } },
			{ "Id": 1, "Name": "Settings", "Components": { "WorldSettings": { "GameMode": "None" } } } ] })";
	for (int32 Run = 0; Run < 2; ++Run)
	{
		CAPTURE(Run);
		Game.Ok("Play");
		Game.Ok("SetInput", FJson{{"Keys", FJson::array()}});
		Game.Ok("Step");
		Game.Ok("SetInput", FJson{{"Keys", {"N"}}});
		CHECK_FALSE(Game.Ok("Step").contains("PlayingScene"));
		Game.Ok("SetInput", FJson{{"Keys", FJson::array()}});
		CHECK(Game.Ok("Step", FJson{{"Frames", 2}})["PlayingScene"] == "Scenes/Level2.scene.json");
		CHECK(Game.Ok("GetScene")["Entities"].size() == 2);
		const FJson Report = Game.Ok("GetEntity", FJson{{"Entity", "Report"}})["RunningClasses"][0]["Fields"];
		// Every game starts with a game instance of its own.
		CHECK(Report["NumLevels"]["Value"] == 2);
		CHECK(Report["NumTimes"]["Value"] == 3);
		CHECK(Report["Saved"]["Value"] == "Scenes/Level2.scene.json");
		CHECK_FALSE(Editor.WantsMouseCapture());
		Game.Ok("Stop");
		Game.Ok("GetEntity", FJson{{"Entity", "Menu/Play"}});
	}
	CHECK(std::filesystem::exists(Game.Root / "Saved/SaveGames/Slot 1.save.json"));

	// 7. The exported game has the compiled code but not its source, and runs without any part of .NET. On Windows its
	// executable is the player with the project's icon in it.
	REQUIRE(SavePng((Game.Root / "Icon.png").string(), FImageData::CreateSolid(64, 64, FColor8{255, 128, 0, 255})));
	const FJson Response = Game.Api->Execute(FJson{{"Command", "ExportGame"}, {"Args", {{"Path", "Export"}}}});
	REQUIRE_MESSAGE(Response["Ok"] == true, WriteJson(Response));
	// All there is to warn of is that games of a debug build are not for others.
	const FJson Warnings = Response.value("Warnings", FJson::array());
	CHECK_MESSAGE(Warnings.size() == (bIsDebugBuild ? 1u : 0u), WriteJson(Warnings));
	const FJson& Exported = Response["Result"];
	std::vector<std::string> Names;
	for (const FJson& File : Exported["Files"])
	{
		const std::string Name = File.get<std::string>();
		Names.push_back(Name);
		CHECK_MESSAGE(!Name.starts_with("Source/"), Name);
		CHECK_MESSAGE(!Name.starts_with("Intermediate/"), Name);
		CHECK_MESSAGE(!Name.starts_with("Saved/"), Name);
		CHECK_MESSAGE(Name != "CMakeLists.txt", Name);
		CHECK_MESSAGE(Name != "Player.pdb", Name);
	}
#if defined(_MSC_VER) && defined(NDEBUG)
	// It brings the compiler's runtime along, which Windows does not have by itself.
	for (const char* Library : {"msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll"})
	{
		CHECK_MESSAGE(std::find(Names.begin(), Names.end(), Library) != Names.end(), Library);
	}
#endif
	const std::filesystem::path Export = Game.Root / "Export";
#if defined(_WIN32)
	CHECK(std::filesystem::file_size(PathFromUtf8(Exported["Executable"].get<std::string>())) >
		  std::filesystem::file_size(PP_PLAYER_EXECUTABLE));
#endif
	CHECK(std::filesystem::exists(Export / "Icon.png"));
	CHECK_FALSE(std::filesystem::exists(Export / "DotNet"));
	std::filesystem::remove_all(Export / "Managed");
	Game.CloseEditor();
	FProcessDesc Player;
	Player.Program = Exported["Executable"].get<std::string>();
	Player.Arguments = {"--screenshot", PathToUtf8(Game.Root / "Game.png"), "--size", "160x120", "--frames", "10"};
	std::string Error;
	const std::unique_ptr<FProcess> Process = FProcess::Start(Player, &Error);
	REQUIRE_MESSAGE(Process != nullptr, Error);
	const int32 ExitCode = Process->Wait();
	const std::string Output = Process->ReadOutput();
	CHECK_MESSAGE(ExitCode == 0, Output);
	CHECK_MESSAGE(Output.find("Warning") == std::string::npos, Output);
	CHECK_MESSAGE(Output.find("Error") == std::string::npos, Output);
	CHECK(std::filesystem::exists(Game.Root / "Game.png"));
}
