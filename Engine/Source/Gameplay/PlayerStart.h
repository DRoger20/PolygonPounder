#pragma once

#include "Gameplay/Actor.h"

#include "Gameplay/PlayerStart.generated.h"

/**
 * Where the game mode puts the player's pawn when the game starts, facing the way it faces: give an entity this class.
 * Without one, the pawn starts at the world's origin.
 */
UCLASS()
class APlayerStart : public AActor
{
	GENERATED_BODY()

public:
	APlayerStart();
};
