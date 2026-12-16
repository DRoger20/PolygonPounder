#include "Gameplay/Character.h"

#include "Gameplay/CharacterMovementComponent.h"

ACharacter::ACharacter()
{
	CharacterMovement = CreateDefaultSubobject<UCharacterMovementComponent>("CharacterMovement");
}

bool ACharacter::CanJump() const
{
	return IsValid(CharacterMovement) && CharacterMovement->IsMovingOnGround();
}
