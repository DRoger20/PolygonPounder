#pragma once

#include "Gameplay/GameTypes.h"
#include "Gameplay/Object.h"

#include "Gameplay/SaveGame.generated.h"

/**
 * What a game saves of its progress, after Unreal's: derive from it, with a UPROPERTY() for everything to save, fill
 * one in and give it to UWorld::SaveGameToSlot; UWorld::LoadGameFromSlot makes one of what was saved.
 *
 *     UCLASS()
 *     class UProgress : public USaveGame
 *     {
 *         GENERATED_BODY()
 *
 *     public:
 *         UPROPERTY()
 *         int32 Coins = 0;
 *         UPROPERTY()
 *         TArray<FString> OpenDoors;
 *     };
 *
 * Assets are saved as their paths and classes by their names. Entities and pointers to actors cannot be saved, since
 * those are others the next time: save their names. Members can be added and removed later: what a file does not have
 * stays as the constructor leaves it, and what the class does not have any more is skipped.
 */
UCLASS(NotPlaceable)
class USaveGame : public UObject
{
	GENERATED_BODY()
};

/** Makes an empty save game to fill in: CreateSaveGameObject<UProgress>(). */
template <typename T>
TUniquePtr<T> CreateSaveGameObject()
{
	return TUniquePtr<T>(static_cast<T*>(T::StaticClass()->CreateObject().release()));
}
