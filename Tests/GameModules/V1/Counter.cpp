#include "Counter.h"

#include "Core/Log.h"

void ACounter::BeginPlay()
{
	PP_LOG(Gameplay, Warning, "Counter V1 begins at %s", GetName().c_str());
	// Left in the scene: whoever ends the session has to remove it, as its code is the module's.
	AddComponent<FModuleDataComponent>()->Value = 41;
	if (UCounterInstance* Instance = GetGameInstance<UCounterInstance>())
	{
		PP_LOG(Gameplay, Warning, "Level %d", ++Instance->NumLevels);
	}
}

UCounterInstance::~UCounterInstance()
{
	PP_LOG(Gameplay, Warning, "The counter instance goes");
}

void UCounterInstance::Init()
{
	PP_LOG(Gameplay, Warning, "The counter instance starts");
}

void UCounterInstance::Shutdown()
{
	PP_LOG(Gameplay, Warning, "The counter instance ends after %d levels", NumLevels);
}

void ACounter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	Count += Step;
	// The scene's components are the program's, and the same for both.
	FindComponent<FTransformComponent>()->Position.x += 1.0f;
	if (Count == 1000)
	{
		PP_CHECKF(Count < 0, "The module's checks fail in the program");
	}
}
