#include "Counter.h"

#include "Core/Log.h"

void ACounter::BeginPlay()
{
	PP_LOG(Gameplay, Warning, "Counter V2 begins at %s", GetName().c_str());
}

void ACounter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	Count += Step;
}
