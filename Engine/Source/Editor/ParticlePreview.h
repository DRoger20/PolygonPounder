#pragma once

#include "Core/Scene.h"

class IPhysicsWorld;

/**
 * Plays the scene's particle systems and trails while the game does not, for one frame of the editor. The effect that
 * the selected entity is a part of, with the particle systems right above and below it, plays also if it waits for the
 * game to play it, and again whenever it is over, so that one sees what one changes. Physics is what particles collide
 * with, or null.
 */
void PreviewParticles(FScene& Scene, FEntity Selected, float DeltaSeconds, const IPhysicsWorld* Physics);

/** True if the scene has particle systems whose particles collide. */
bool HasCollidingParticles(const FScene& Scene);
