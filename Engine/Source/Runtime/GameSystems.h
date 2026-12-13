#pragma once

#include "Core/System.h"

class FAudioEngine;
class FRenderer;
class FScriptHost;

/**
 * Adds one play session's systems to Loop, in the order they run: physics (a new world, when the build has the physics
 * module), the audio engine (when Audio is given) and the C# scripts (when Scripts is given), which use both. The
 * editor's play mode and exported games (FGame) both call it, so a game plays the same in each.
 *
 * Renderer (whose meshes give colliders their shapes), Audio and Scripts outlive the session. The audio engine is reset
 * when the session starts, so sources that play on start play again, and when it ends, to silence them. The scripts'
 * system is destroyed first (FEngineLoop destroys systems newest first) and runs every OnDestroy while physics and
 * audio still exist.
 */
void AddGameSessionSystems(
	FScene& Scene, FEngineLoop& Loop, const FRenderer& Renderer, FAudioEngine* Audio, FScriptHost* Scripts);
