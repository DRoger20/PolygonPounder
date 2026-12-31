#pragma once

#include "Core/Scene.h"

/**
 * Plays the scene's particle systems while the game does not, for one frame of the editor. The effect that the selected
 * entity is a part of, with the particle systems right above and below it, plays also if it waits for the game to play
 * it, and again whenever it is over, so that one sees what one changes.
 */
void PreviewParticles(FScene& Scene, FEntity Selected, float DeltaSeconds);
