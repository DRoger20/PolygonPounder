#pragma once

#include "Core/ImageData.h"

/** A soft round dot, white: the texture of particles without one. */
FImageData MakeParticleDot();

/**
 * Puffs of smoke, nearly white, for particle systems with 2 ImageColumns and 2 ImageRows: four different ones, so that
 * a cloud of them does not repeat itself. Many of them make smoke, steam, dust or, additive, fire.
 */
FImageData MakeSmokePuffs();
