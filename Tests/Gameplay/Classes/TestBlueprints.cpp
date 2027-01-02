#include "TestBlueprints.h"

bool ATestDoor::Open(float Degrees, bool bLoud, const FVector& Push)
{
	if (bLocked)
	{
		return false;
	}
	Angle = Degrees * -Push.z;
	OnOpened(Angle, this, "pushed", bLoud);
	return true;
}

FString ATestDoor::Describe(const AActor* Visitor, const FString& Words) const
{
	return (Visitor != nullptr ? Visitor->GetName() : FString("Nobody")) + " " + Words;
}
