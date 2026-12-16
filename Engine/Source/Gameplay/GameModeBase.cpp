#include "Gameplay/GameModeBase.h"

#include "Gameplay/DefaultPawn.h"
#include "Gameplay/PlayerController.h"
#include "Gameplay/PlayerStart.h"
#include "Gameplay/World.h"

AGameModeBase::AGameModeBase()
{
	DefaultPawnClass = ADefaultPawn::StaticClass();
	PlayerControllerClass = APlayerController::StaticClass();
}

APlayerController* AGameModeBase::SpawnPlayerController()
{
	const UClass* ControllerClass = PlayerControllerClass.Get();
	return Cast<APlayerController>(
		GetWorld()->SpawnActor(ControllerClass != nullptr ? ControllerClass : APlayerController::StaticClass()));
}

void AGameModeBase::PostLogin(APlayerController* NewPlayer)
{
	RestartPlayer(NewPlayer);
}

void AGameModeBase::RestartPlayer(AController* NewPlayer)
{
	if (!IsValid(NewPlayer))
	{
		return;
	}
	for (APawn* Pawn : GetWorld()->GetAllActorsOfClass<APawn>())
	{
		if (Pawn->bAutoPossessPlayer && Pawn->GetController() == nullptr)
		{
			NewPlayer->Possess(Pawn);
			return;
		}
	}
	if (APawn* Pawn = SpawnDefaultPawnFor(NewPlayer, FindPlayerStart(NewPlayer)))
	{
		NewPlayer->Possess(Pawn);
	}
}

AActor* AGameModeBase::FindPlayerStart(AController* Player)
{
	(void)Player;
	const std::vector<APlayerStart*> Starts = GetWorld()->GetAllActorsOfClass<APlayerStart>();
	return Starts.empty() ? nullptr : Starts.front();
}

APawn* AGameModeBase::SpawnDefaultPawnFor(AController* NewPlayer, AActor* StartSpot)
{
	(void)NewPlayer;
	const UClass* PawnClass = DefaultPawnClass.Get();
	if (PawnClass == nullptr)
	{
		return nullptr;
	}
	FVector Location(0.0f);
	FRotator Rotation;
	if (StartSpot != nullptr)
	{
		// Upright, facing the start's way.
		Location = StartSpot->GetActorLocation();
		Rotation.Yaw = StartSpot->GetActorRotation().Yaw;
	}
	return Cast<APawn>(GetWorld()->SpawnActor(PawnClass, Location, Rotation.Quaternion()));
}
