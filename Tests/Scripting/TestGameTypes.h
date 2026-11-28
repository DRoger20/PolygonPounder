#pragma once

#include "Core/Components.h"
#include "Core/Reflection.h"

#include <glm/glm.hpp>

#include <string>

/*
 * Types a game would register next to the engine's: the scripting tests register them in their host's type registry,
 * and the test binding generator (Tests/BindGen) writes their C# classes into the test scripts, in namespace TestGame,
 * as a game's build does for its own components.
 */

enum class ETestTeam : uint8
{
	Red,
	Blue,
};

/** A component of every property kind, including a game enum and an engine enum. */
struct FTestPlayerComponent
{
	std::string Title = "Rookie";
	int32 Score = 0;
	bool bReady = false;
	glm::vec3 Home{0.0f};
	FEntity Buddy = NullEntity;
	uint32 BadgeId = InvalidAssetId;
	ETestTeam Team = ETestTeam::Red;
	EBodyType PreferredBody = EBodyType::Dynamic;
};

/** The C# namespace of the test game's bindings. */
inline constexpr const char* TestGameNamespace = "TestGame";

/** Registers the test game's enum and components. The engine's types must be registered first. */
void RegisterTestGameTypes(FTypeRegistry& Types);
