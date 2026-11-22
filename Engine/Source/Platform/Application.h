#pragma once

#include "Core/Scene.h"
#include "Core/System.h"
#include "Platform/Window.h"

#include <memory>

/**
 * Owns the window, the scene and the engine loop, and runs the main loop.
 * This is the entry point shared by the editor and exported games.
 */
class FApplication
{
public:
	/** Returns nullptr if the window could not be created. */
	static std::unique_ptr<FApplication> Create(const FWindowDesc& Desc);

	/**
	 * Runs until the window is closed or MaxFrames frames have been simulated (0 means unlimited).
	 * Returns the number of frames that ran.
	 */
	uint64 Run(uint64 MaxFrames = 0);

	FWindow& GetWindow() { return *Window; }

	FScene& GetScene() { return Scene; }

	FEngineLoop& GetLoop() { return Loop; }

private:
	FApplication() = default;

	std::unique_ptr<FWindow> Window;
	FScene Scene;
	FEngineLoop Loop;
};
