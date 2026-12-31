#include <doctest/doctest.h>

#include "Core/Scene.h"
#include "Core/System.h"

#include <optional>
#include <string>
#include <vector>

namespace
{
class FRecordingSystem : public FSystem
{
public:
	FRecordingSystem(std::string InName, std::vector<std::string>& InLog) : Name(std::move(InName)), Log(InLog) {}

	void OnBeginFrame(FScene&) override { Log.push_back(Name + ":begin"); }

	void OnFixedUpdate(FScene&, double FixedDeltaSeconds) override
	{
		Log.push_back(Name + ":fixed");
		LastFixedDelta = FixedDeltaSeconds;
	}

	void OnUpdate(FScene&, double DeltaSeconds) override
	{
		Log.push_back(Name + ":update");
		LastDelta = DeltaSeconds;
	}

	void OnPausedUpdate(FScene&, double DeltaSeconds) override
	{
		Log.push_back(Name + ":paused");
		LastDelta = DeltaSeconds;
	}

	double LastFixedDelta = 0.0;
	double LastDelta = 0.0;

private:
	std::string Name;
	std::vector<std::string>& Log;
};

class FNoOpSystem : public FSystem
{
};
} // namespace

TEST_CASE("Engine loop begins a frame, runs fixed steps and then a single update, in system order")
{
	std::vector<std::string> Log;
	FEngineLoop Loop(0.01, 8);
	Loop.AddSystem(std::make_unique<FRecordingSystem>("A", Log));
	Loop.AddSystem(std::make_unique<FRecordingSystem>("B", Log));
	FScene Scene;

	Loop.Tick(Scene, 0.025);

	const std::vector<std::string> Expected{
		"A:begin", "B:begin", "A:fixed", "B:fixed", "A:fixed", "B:fixed", "A:update", "B:update"};
	CHECK(Log == Expected);
	CHECK(Loop.GetFrameCount() == 1);
}

TEST_CASE("Engine loop passes deltas to systems and carries the remainder")
{
	std::vector<std::string> Log;
	FEngineLoop Loop(0.01, 8);
	FRecordingSystem* System =
		static_cast<FRecordingSystem*>(Loop.AddSystem(std::make_unique<FRecordingSystem>("A", Log)));
	FScene Scene;

	Loop.Tick(Scene, 0.016);
	CHECK(System->LastFixedDelta == doctest::Approx(0.01));
	CHECK(System->LastDelta == doctest::Approx(0.016));
	CHECK(Loop.GetFixedAlpha() == doctest::Approx(0.6).epsilon(0.001));

	Log.clear();
	Loop.Tick(Scene, 0.004); // 0.006 + 0.004 reaches one full step.
	CHECK(Log.size() == 3);
}

TEST_CASE("Engine loop runs update even when no fixed step is due, and clamps negative deltas")
{
	std::vector<std::string> Log;
	FEngineLoop Loop(0.01, 8);
	FRecordingSystem* System =
		static_cast<FRecordingSystem*>(Loop.AddSystem(std::make_unique<FRecordingSystem>("A", Log)));
	FScene Scene;

	Loop.Tick(Scene, -5.0);
	CHECK(Log == std::vector<std::string>{"A:begin", "A:update"});
	CHECK(System->LastDelta == 0.0);
}

TEST_CASE("A paused engine loop runs frames without fixed updates, from the next frame on")
{
	class FPauseSystem : public FSystem
	{
	public:
		explicit FPauseSystem(FEngineLoop& InLoop) : Loop(InLoop) {}
		void OnUpdate(FScene&, double) override { Loop.SetPaused(true); }
		void OnPausedUpdate(FScene&, double) override { Loop.SetPaused(false); }

	private:
		FEngineLoop& Loop;
	};

	std::vector<std::string> Log;
	FEngineLoop Loop(0.01, 8);
	Loop.AddSystem(std::make_unique<FPauseSystem>(Loop));
	FRecordingSystem* System =
		static_cast<FRecordingSystem*>(Loop.AddSystem(std::make_unique<FRecordingSystem>("A", Log)));
	FScene Scene;
	CHECK_FALSE(Loop.IsPaused());
	Loop.Tick(Scene, 0.016);
	CHECK(Log == std::vector<std::string>{"A:begin", "A:fixed", "A:update"});
	CHECK(Loop.IsPaused());

	Log.clear();
	Loop.Tick(Scene, 5.0);
	CHECK(Log == std::vector<std::string>{"A:begin", "A:paused"});
	CHECK(System->LastDelta == 5.0);
	CHECK_FALSE(Loop.IsPaused());
	CHECK(Loop.GetFrameCount() == 2);

	// The fixed steps go on where they were: the paused time is not caught up on.
	Log.clear();
	Loop.Tick(Scene, 0.005);
	CHECK(Log == std::vector<std::string>{"A:begin", "A:fixed", "A:update"});
	CHECK(Loop.GetFixedAlpha() == doctest::Approx(0.1).epsilon(0.001));
}

TEST_CASE("Engine loop can add and remove systems")
{
	FEngineLoop Loop;
	FSystem* First = Loop.AddSystem(std::make_unique<FNoOpSystem>());
	FSystem* Second = Loop.AddSystem(std::make_unique<FNoOpSystem>());
	CHECK(Loop.GetNumSystems() == 2);

	CHECK(Loop.RemoveSystem(First));
	CHECK(Loop.GetNumSystems() == 1);
	CHECK_FALSE(Loop.RemoveSystem(First));
	CHECK(Loop.RemoveSystem(Second));
	CHECK(Loop.GetNumSystems() == 0);
}

TEST_CASE("Engine loop destroys its systems in reverse order of addition")
{
	class FDestroyLogger : public FSystem
	{
	public:
		FDestroyLogger(std::string InName, std::vector<std::string>& InLog) : Name(std::move(InName)), Log(InLog) {}
		~FDestroyLogger() override { Log.push_back(Name); }

	private:
		std::string Name;
		std::vector<std::string>& Log;
	};

	std::vector<std::string> Destroyed;
	{
		FEngineLoop Loop;
		Loop.AddSystem(std::make_unique<FDestroyLogger>("Physics", Destroyed));
		Loop.AddSystem(std::make_unique<FDestroyLogger>("Scripts", Destroyed));
		Loop.AddSystem(std::make_unique<FDestroyLogger>("Audio", Destroyed));
	}
	CHECK(Destroyed == std::vector<std::string>{"Audio", "Scripts", "Physics"});
}

TEST_CASE("Engine loop remembers the last scene the game asked for until its owner takes it")
{
	FEngineLoop Loop;
	CHECK(Loop.GetScenePath().empty());
	CHECK_FALSE(Loop.TakeRequestedScene().has_value());
	Loop.SetScenePath("Scenes/Menu.scene.json");
	Loop.RequestScene("Scenes/One.scene.json");
	Loop.RequestScene("Scenes/Two.scene.json");
	CHECK(Loop.TakeRequestedScene() == std::optional<std::string>("Scenes/Two.scene.json"));
	CHECK_FALSE(Loop.TakeRequestedScene().has_value());
	// Asking changes nothing by itself.
	CHECK(Loop.GetScenePath() == "Scenes/Menu.scene.json");
}

TEST_CASE("Ending a scene tells the systems that the game goes on, and the next one starts afresh")
{
	/** Says on its way out what it was told, and asks for things that no longer count. */
	class FLastWords : public FSystem
	{
	public:
		FLastWords(std::string InName, FEngineLoop& InLoop, std::vector<std::string>& InLog)
			: Name(std::move(InName)), Loop(InLoop), Log(InLog)
		{
		}
		~FLastWords() override
		{
			Log.push_back(Name + (Loop.IsChangingScene() ? " changes" : " ends"));
			Loop.RequestScene("Scenes/TooLate.scene.json");
			Loop.SetPaused(true);
			Loop.SetWantsMouseCapture(true);
		}

	private:
		std::string Name;
		FEngineLoop& Loop;
		std::vector<std::string>& Log;
	};

	std::vector<std::string> Log;
	std::vector<std::string> Updates;
	FScene Scene;
	{
		FEngineLoop Loop(0.01, 8);
		Loop.AddSystem(std::make_unique<FLastWords>("First", Loop, Log));
		Loop.AddSystem(std::make_unique<FLastWords>("Second", Loop, Log));
		// Half a fixed update is left over.
		Loop.Tick(Scene, 0.015);

		Loop.EndScene();
		CHECK(Log == std::vector<std::string>{"Second changes", "First changes"});
		CHECK(Loop.GetNumSystems() == 0);
		CHECK_FALSE(Loop.IsChangingScene());
		CHECK_FALSE(Loop.TakeRequestedScene().has_value());
		CHECK_FALSE(Loop.IsPaused());
		CHECK_FALSE(Loop.WantsMouseCapture());

		// The time it took to load is in the next two frames, and is not the game's.
		auto* System = static_cast<FRecordingSystem*>(Loop.AddSystem(std::make_unique<FRecordingSystem>("A", Updates)));
		for (const double Delta : {3.0, 5.0})
		{
			Updates.clear();
			Loop.Tick(Scene, Delta);
			CHECK(System->LastDelta == doctest::Approx(0.01));
			CHECK(Updates == std::vector<std::string>{"A:begin", "A:fixed", "A:update"});
		}
		Loop.Tick(Scene, 0.025);
		CHECK(System->LastDelta == doctest::Approx(0.025));

		Log.clear();
		Loop.AddSystem(std::make_unique<FLastWords>("Third", Loop, Log));
	}
	CHECK(Log == std::vector<std::string>{"Third ends"});
}

TEST_CASE("Engine loop rejects null systems")
{
	FEngineLoop Loop;
	CHECK_THROWS([&] { Loop.AddSystem(nullptr); }());
}

TEST_CASE("Systems can modify the scene during updates")
{
	class FSpawnSystem : public FSystem
	{
	public:
		void OnUpdate(FScene& Scene, double) override { Scene.CreateEntity("Spawned"); }
	};

	FEngineLoop Loop;
	Loop.AddSystem(std::make_unique<FSpawnSystem>());
	FScene Scene;
	Loop.Tick(Scene, 0.016);
	Loop.Tick(Scene, 0.016);
	CHECK(Scene.GetRegistry().Num() == 2);
}

TEST_CASE("A mouse capture request is kept for the loop's owner until it changes")
{
	FEngineLoop Loop;
	CHECK_FALSE(Loop.WantsMouseCapture());
	Loop.SetWantsMouseCapture(true);
	FScene Scene;
	Loop.Tick(Scene, 0.016);
	CHECK(Loop.WantsMouseCapture());
	Loop.SetWantsMouseCapture(false);
	CHECK_FALSE(Loop.WantsMouseCapture());
}

TEST_CASE("A quit request is kept for the loop's owner, and the loop still ticks")
{
	FEngineLoop Loop;
	FScene Scene;
	CHECK_FALSE(Loop.IsQuitRequested());
	Loop.RequestQuit();
	CHECK(Loop.IsQuitRequested());
	Loop.Tick(Scene, 0.016);
	CHECK(Loop.GetFrameCount() == 1);
	CHECK(Loop.IsQuitRequested());
}
