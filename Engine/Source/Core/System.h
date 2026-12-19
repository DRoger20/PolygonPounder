#pragma once

#include "Core/CoreTypes.h"
#include "Core/Timer.h"

#include <memory>
#include <vector>

class FScene;

/**
 * Base class for gameplay and engine systems. Systems run in the order they were added.
 * Override only the callbacks you need.
 */
class FSystem
{
public:
	virtual ~FSystem() = default;

	/** Called once per frame, before its fixed updates. Put what those need to know of the frame here, such as input.
	 */
	virtual void OnBeginFrame(FScene& Scene) { (void)Scene; }

	/** Called zero or more times per frame at a fixed rate. Put simulation (physics, gameplay) here. */
	virtual void OnFixedUpdate(FScene& Scene, double FixedDeltaSeconds)
	{
		(void)Scene;
		(void)FixedDeltaSeconds;
	}

	/** Called exactly once per frame with the real frame time. Put input, animation and camera work here. */
	virtual void OnUpdate(FScene& Scene, double DeltaSeconds)
	{
		(void)Scene;
		(void)DeltaSeconds;
	}

	/**
	 * Called in place of OnUpdate, with the real frame time, while the game is paused (FEngineLoop::SetPaused). Put
	 * what goes on then here, such as the menu that lets it play on.
	 */
	virtual void OnPausedUpdate(FScene& Scene, double DeltaSeconds)
	{
		(void)Scene;
		(void)DeltaSeconds;
	}
};

/**
 * Drives systems with a fixed timestep simulation and a variable rate update.
 * Systems must not be added or removed from inside their own callbacks.
 */
class FEngineLoop
{
public:
	explicit FEngineLoop(double InFixedDeltaSeconds = 1.0 / 60.0, int32 InMaxStepsPerFrame = 8);

	/** Destroys the systems in reverse order of addition, so a system can rely on the ones added before it. */
	~FEngineLoop();

	FEngineLoop(const FEngineLoop&) = delete;
	FEngineLoop& operator=(const FEngineLoop&) = delete;

	/** Takes ownership and returns a non-owning pointer for later removal or inspection. */
	FSystem* AddSystem(std::unique_ptr<FSystem> System);

	/** Removes and destroys the system. Returns false if it is not registered. */
	bool RemoveSystem(const FSystem* System);

	/**
	 * Runs one frame: every system's begin, N fixed updates, then one variable update. A paused frame has no fixed
	 * updates and the systems' paused update.
	 */
	void Tick(FScene& Scene, double FrameDeltaSeconds);

	uint64 GetFrameCount() const { return FrameCount; }

	/**
	 * Pauses the game from the next frame on, or lets it play on, as a game's own code asks for while its pause menu is
	 * open: time stops for everything that does not ask for more (OnPausedUpdate). The frames go on.
	 */
	void SetPaused(bool bInPaused) { bPaused = bInPaused; }
	bool IsPaused() const { return bPaused; }

	/**
	 * Asks whoever drives the loop to end the session, as a game's Application.Quit does: a game then exits and the
	 * editor stops playing. The loop itself keeps ticking; its owner checks IsQuitRequested after each Tick.
	 */
	void RequestQuit() { bQuitRequested = true; }
	bool IsQuitRequested() const { return bQuitRequested; }

	/**
	 * Asks whoever drives the loop to capture the mouse for the game, or to let it go: the cursor hidden and held in
	 * the window, so the mouse turns the view without end (FWindow::SetCursorCaptured). A game's world asks every
	 * frame, as its player controller's bShowMouseCursor says. The owner captures the mouse only while the game has the
	 * keyboard and mouse; nobody asks for it at first.
	 */
	void SetWantsMouseCapture(bool bWants) { bWantsMouseCapture = bWants; }
	bool WantsMouseCapture() const { return bWantsMouseCapture; }

	uint32 GetNumSystems() const { return static_cast<uint32>(Systems.size()); }

	double GetFixedAlpha() const { return Clock.GetAlpha(); }

private:
	FFixedTimestepClock Clock;
	std::vector<std::unique_ptr<FSystem>> Systems;
	uint64 FrameCount = 0;
	bool bPaused = false;
	bool bQuitRequested = false;
	bool bWantsMouseCapture = false;
};
