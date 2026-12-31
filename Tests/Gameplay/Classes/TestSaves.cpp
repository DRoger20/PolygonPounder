#include "TestSaves.h"

#include "Gameplay/World.h"

void UTestGameInstance::Init()
{
	Super::Init();
	RecordGameplayText("GameInstance Init " + GetWorld()->GetCurrentLevelPath());
}

void UTestGameInstance::Shutdown()
{
	RecordGameplayText("GameInstance Shutdown " + GetWorld()->GetCurrentLevelPath());
	Super::Shutdown();
}
