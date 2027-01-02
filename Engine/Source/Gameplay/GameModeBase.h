#pragma once

#include "Gameplay/Actor.h"

#include "Gameplay/GameModeBase.generated.h"

class AController;
class APawn;
class APlayerController;

/**
 * The rules of a game, after Unreal's: the project names its class (Project.json's GameMode), and the world makes one
 * when the game starts. It makes the player's controller and gives it a pawn, before anything begins to play; then it
 * plays like any actor, as the place for the game's rules and score. Derive from it to change what the player gets.
 */
UCLASS(NotPlaceable)
class AGameModeBase : public AActor
{
	GENERATED_BODY()

public:
	AGameModeBase();

	/** The class of the player's pawn, made at a PlayerStart, unless a pawn of the scene has bAutoPossessPlayer. */
	UPROPERTY(EditAnywhere)
	TSubclassOf<APawn> DefaultPawnClass;
	/** The class of the player's controller. */
	UPROPERTY(EditAnywhere)
	TSubclassOf<APlayerController> PlayerControllerClass;

	/** Makes the player's controller, of PlayerControllerClass. */
	virtual APlayerController* SpawnPlayerController();
	/** The player joined the game: gives it a pawn (RestartPlayer). */
	virtual void PostLogin(APlayerController* NewPlayer);
	/**
	 * Gives a player a pawn: a pawn of the scene with bAutoPossessPlayer that nothing controls, or else one of
	 * SpawnDefaultPawnFor at FindPlayerStart's place, facing its way.
	 */
	UFUNCTION(BlueprintCallable)
	virtual void RestartPlayer(AController* NewPlayer);
	/** Where a player's new pawn starts: the first PlayerStart, or null for the world's origin. */
	UFUNCTION(BlueprintPure)
	virtual AActor* FindPlayerStart(AController* Player);
	/** Makes a pawn of DefaultPawnClass at a place to start from (null for the origin), or none without a class. */
	virtual APawn* SpawnDefaultPawnFor(AController* NewPlayer, AActor* StartSpot);
};
