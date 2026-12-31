#pragma once

#include "Gameplay/GameTypes.h"
#include "Gameplay/Object.h"

#include "Gameplay/GameInstance.generated.h"

/**
 * What lasts while levels come and go, after Unreal's: the place for the score, what the player carries and which
 * levels are open. The project names its class (Project.json's GameInstance), and every game has one, a plain one by
 * default. It is made before the game's first level plays and goes when the game ends; in the editor, when play stops.
 * Everything reaches it with GetGameInstance<UMyGameInstance>().
 *
 * Its UPROPERTY pointers to actors and components become null when those go, at the latest with their level. Timers
 * belong to a level too.
 */
UCLASS(NotPlaceable)
class UGameInstance : public UObject
{
	GENERATED_BODY()

public:
	/** The game starts: before its game mode is made and anything of its first level begins to play. */
	virtual void Init() {}

	/** The game ends, after everything in its last level had its EndPlay. */
	virtual void Shutdown() {}

	/** The world of the level that plays. Null in its constructor. */
	UWorld* GetWorld() const { return World; }

private:
	friend class UWorld;

	UWorld* World = nullptr;
	bool bHasStarted = false;
};
