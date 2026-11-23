#pragma once

#include "Core/Reflection.h"

/**
 * Registers every enum and component type that ships with the engine (everything in Core/Components.h except the
 * name and hierarchy components, which scenes store structurally). Call once per registry, before any game types.
 *
 * Reflected names drop the C++ prefixes: FRigidBodyComponent is "RigidBody", bCastShadows is "CastShadows" and an
 * asset id member such as SoundId is "Sound". Names are also C# identifiers in the generated scripting API, so a
 * property may not share its component's name.
 */
void RegisterEngineTypes(FTypeRegistry& Types);
