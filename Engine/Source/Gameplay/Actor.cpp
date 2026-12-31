#include "Gameplay/Actor.h"

#include "Core/Log.h"
#include "Core/Scene.h"
#include "Gameplay/World.h"

#include <algorithm>
#include <utility>

namespace
{
/**
 * The rotation and scale in the world of the space an entity's Transform is in: those of its ancestors, and of the
 * bones they are attached to, applied one after the other, without shear.
 */
void GetParentRotationAndScale(const FScene& Scene, FEntity Entity, FQuat& OutRotation, FVector& OutScale)
{
	OutRotation = FQuat(1.0f, 0.0f, 0.0f, 0.0f);
	OutScale = FVector(1.0f);
	const auto Apply = [&OutRotation, &OutScale](const FTransformComponent& Transform)
	{
		OutRotation = Transform.Rotation * OutRotation;
		OutScale *= Transform.Scale;
	};
	while (!Entity.IsNull())
	{
		const FTransformSpace Space = Scene.GetTransformSpace(Entity);
		if (Space.Bone != nullptr)
		{
			Apply(FTransformComponent::FromMatrix(*Space.Bone).value_or(FTransformComponent{}));
		}
		if (const FTransformComponent* Transform = Scene.GetRegistry().FindComponent<FTransformComponent>(Space.Entity))
		{
			Apply(*Transform);
		}
		Entity = Space.Entity;
	}
	OutRotation = glm::normalize(OutRotation);
}
} // namespace

AActor::AActor() = default;

AActor::~AActor() = default;

bool AActor::HasEntity() const
{
	return Scene != nullptr && Scene->GetRegistry().IsValid(Entity);
}

FTransformComponent* AActor::FindTransform() const
{
	return HasEntity() ? Scene->GetRegistry().FindComponent<FTransformComponent>(Entity) : nullptr;
}

UGameInstance* AActor::FindGameInstance() const
{
	return World != nullptr ? World->GetGameInstance() : nullptr;
}

FString AActor::GetName() const
{
	const FNameComponent* Name = HasEntity() ? Scene->GetRegistry().FindComponent<FNameComponent>(Entity) : nullptr;
	return Name != nullptr ? Name->Name : FString();
}

void AActor::SetName(FString Name)
{
	if (FNameComponent* Component = HasEntity() ? Scene->GetRegistry().FindComponent<FNameComponent>(Entity) : nullptr)
	{
		Component->Name = std::move(Name);
	}
}

void AActor::Destroy()
{
	PP_CHECKF(World != nullptr, "Constructors cannot destroy their actor");
	World->DestroyActor(*this);
}

void AActor::SetLifeSpan(float InLifespan)
{
	if (World == nullptr)
	{
		InitialLifeSpan = InLifespan;
		return;
	}
	if (InLifespan > 0.0f)
	{
		World->GetTimerManager().SetTimer(LifeSpanTimer, this, &AActor::LifeSpanExpired, InLifespan);
	}
	else
	{
		World->GetTimerManager().ClearTimer(LifeSpanTimer);
	}
}

float AActor::GetLifeSpan() const
{
	return World != nullptr && World->GetTimerManager().TimerExists(LifeSpanTimer)
			   ? World->GetTimerManager().GetTimerRemaining(LifeSpanTimer)
			   : 0.0f;
}

AActor* AActor::GetAttachParentActor() const
{
	return HasEntity() ? World->GetActor(Scene->GetParent(Entity)) : nullptr;
}

std::vector<AActor*> AActor::GetAttachedActors() const
{
	std::vector<AActor*> Actors;
	if (HasEntity())
	{
		for (const FEntity Child : Scene->GetChildren(Entity))
		{
			if (AActor* Actor = World->GetActor(Child))
			{
				Actors.push_back(Actor);
			}
		}
	}
	return Actors;
}

bool AActor::AttachToActor(AActor* Parent)
{
	if (!HasEntity() || (Parent != nullptr && !Parent->HasEntity()))
	{
		return false;
	}
	const FVector Location = GetActorLocation();
	const FQuat Rotation = GetActorQuat();
	const FVector Scale = GetActorScale3D();
	if (!Scene->SetParent(Entity, Parent != nullptr ? Parent->GetEntity() : NullEntity))
	{
		return false;
	}
	SetActorScale3D(Scale);
	SetActorLocationAndRotation(Location, Rotation);
	return true;
}

FVector AActor::GetActorLocation() const
{
	return HasEntity() ? FVector(Scene->GetWorldMatrix(Entity)[3]) : FVector(0.0f);
}

FRotator AActor::GetActorRotation() const
{
	return FRotator(GetActorQuat());
}

FQuat AActor::GetActorQuat() const
{
	const FTransformComponent* Transform = FindTransform();
	if (Transform == nullptr)
	{
		return FQuat(1.0f, 0.0f, 0.0f, 0.0f);
	}
	FQuat ParentRotation;
	FVector ParentScale;
	GetParentRotationAndScale(*Scene, Entity, ParentRotation, ParentScale);
	return glm::normalize(ParentRotation * Transform->Rotation);
}

FVector AActor::GetActorScale3D() const
{
	const FTransformComponent* Transform = FindTransform();
	if (Transform == nullptr)
	{
		return FVector(1.0f);
	}
	FQuat ParentRotation;
	FVector ParentScale;
	GetParentRotationAndScale(*Scene, Entity, ParentRotation, ParentScale);
	return ParentScale * Transform->Scale;
}

void AActor::SetActorLocation(const FVector& Location)
{
	FTransformComponent* Transform = FindTransform();
	if (Transform == nullptr)
	{
		return;
	}
	if (Scene->GetParent(Entity).IsNull())
	{
		Transform->Position = Location;
		return;
	}
	// A parent that is scaled to nothing has no place to put the actor at.
	if (const glm::mat4 ParentMatrix = Scene->GetParentMatrix(Entity); glm::determinant(ParentMatrix) != 0.0f)
	{
		Transform->Position = FVector(glm::inverse(ParentMatrix) * FVector4(Location, 1.0f));
	}
}

void AActor::SetActorRotation(const FRotator& Rotation)
{
	SetActorRotation(Rotation.Quaternion());
}

void AActor::SetActorRotation(const FQuat& Rotation)
{
	if (FTransformComponent* Transform = FindTransform())
	{
		FQuat ParentRotation;
		FVector ParentScale;
		GetParentRotationAndScale(*Scene, Entity, ParentRotation, ParentScale);
		Transform->Rotation = glm::normalize(glm::inverse(ParentRotation) * Rotation);
	}
}

void AActor::SetActorLocationAndRotation(const FVector& Location, const FQuat& Rotation)
{
	SetActorLocation(Location);
	SetActorRotation(Rotation);
}

void AActor::SetActorScale3D(const FVector& Scale)
{
	if (FTransformComponent* Transform = FindTransform())
	{
		FQuat ParentRotation;
		FVector ParentScale;
		GetParentRotationAndScale(*Scene, Entity, ParentRotation, ParentScale);
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			Transform->Scale[Axis] = ParentScale[Axis] != 0.0f ? Scale[Axis] / ParentScale[Axis] : Scale[Axis];
		}
	}
}

void AActor::AddActorWorldOffset(const FVector& Offset)
{
	SetActorLocation(GetActorLocation() + Offset);
}

void AActor::AddActorLocalOffset(const FVector& Offset)
{
	SetActorLocation(GetActorLocation() + GetActorQuat() * Offset);
}

void AActor::AddActorWorldRotation(const FRotator& Rotation)
{
	SetActorRotation(Rotation.Quaternion() * GetActorQuat());
}

void AActor::AddActorLocalRotation(const FRotator& Rotation)
{
	SetActorRotation(GetActorQuat() * Rotation.Quaternion());
}

FVector AActor::GetActorForwardVector() const
{
	return GetActorQuat() * FVector(0.0f, 0.0f, -1.0f);
}

FVector AActor::GetActorRightVector() const
{
	return GetActorQuat() * FVector(1.0f, 0.0f, 0.0f);
}

FVector AActor::GetActorUpVector() const
{
	return GetActorQuat() * FVector(0.0f, 1.0f, 0.0f);
}

float AActor::GetDistanceTo(const AActor* Other) const
{
	return Other != nullptr ? glm::distance(GetActorLocation(), Other->GetActorLocation()) : 0.0f;
}

FVector AActor::GetVelocity() const
{
	if (const FCharacterComponent* Character = FindComponent<FCharacterComponent>().Get())
	{
		return Character->Velocity;
	}
	if (const FRigidBodyComponent* Body = FindComponent<FRigidBodyComponent>().Get())
	{
		return Body->LinearVelocity;
	}
	return FVector(0.0f);
}

float AActor::GetSimpleCollisionRadius() const
{
	const FColliderComponent* const Collider = FindComponent<FColliderComponent>().Get();
	if (Collider == nullptr)
	{
		return 0.0f;
	}
	const FVector Scale = glm::abs(GetActorScale3D());
	const float SideScale = std::max(Scale.x, Scale.z);
	switch (Collider->Shape)
	{
		case EColliderShape::Box:
			return std::max(Collider->HalfExtents.x * Scale.x, Collider->HalfExtents.z * Scale.z);
		case EColliderShape::Sphere:
			return Collider->HalfExtents.x * std::max(SideScale, Scale.y);
		case EColliderShape::Capsule:
			return Collider->HalfExtents.x * SideScale;
		case EColliderShape::ConvexHull:
		case EColliderShape::Mesh:
			break;
	}
	return 0.0f;
}

UActorComponent* AActor::AddNewComponent(const UClass* ComponentClass, std::string_view Name)
{
	PP_CHECKF(ComponentClass != nullptr && ComponentClass->IsChildOf(UActorComponent::StaticClass()),
			  "Only actor components can be part of an actor");
	std::unique_ptr<UObject> Object = ComponentClass->CreateObject();
	UActorComponent* Component = static_cast<UActorComponent*>(Object.release());
	Components.emplace_back(Component);
	Component->Owner = this;
	Component->Name = Name;
	return Component;
}

UActorComponent* AActor::AddComponentByClass(const UClass* ComponentClass)
{
	if (World == nullptr || IsPendingKill() || ComponentClass == nullptr || ComponentClass->IsAbstract() ||
		!ComponentClass->IsChildOf(UActorComponent::StaticClass()))
	{
		PP_LOG(Gameplay,
			   Error,
			   "Cannot add a %s to the actor '%s': %s",
			   ComponentClass != nullptr ? ComponentClass->GetName().c_str() : "component of no class",
			   GetName().c_str(),
			   World == nullptr || IsPendingKill() ? "the actor is not in the world"
												   : "it is not a class of components that can be made");
		return nullptr;
	}
	UActorComponent* Component = AddNewComponent(ComponentClass, ComponentClass->GetName());
	// Before the actor begins to play, its components wait for it.
	if (bHasBegunPlay)
	{
		World->BeginComponent(*Component);
	}
	return Component;
}

UActorComponent* AActor::FindComponentByClass(const UClass* ComponentClass) const
{
	for (const std::unique_ptr<UActorComponent>& Component : Components)
	{
		if (!Component->IsPendingKill() && Component->IsA(ComponentClass))
		{
			return Component.get();
		}
	}
	return nullptr;
}

bool AActor::AddForce(const FVector& Force)
{
	return World != nullptr && World->GetPhysics() != nullptr && World->GetPhysics()->AddForce(Entity, Force);
}

bool AActor::AddImpulse(const FVector& Impulse)
{
	return World != nullptr && World->GetPhysics() != nullptr && World->GetPhysics()->AddImpulse(Entity, Impulse);
}
