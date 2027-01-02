#pragma once

#include "Core/PhysicsTypes.h"
#include "Gameplay/ClassRegistry.h"
#include "Gameplay/World.h"
#include "Platform/Input.h"
#include "TestActors.h"
#include "TestBlueprints.h"
#include "TestFramework.h"
#include "TestSaves.h"

#include <doctest/doctest.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

/** A physics world that says what the test tells it to. */
class FFakePhysics final : public IPhysicsWorld
{
public:
	void Follow(FScene&) override {}

	bool Raycast(const glm::vec3& Origin,
				 const glm::vec3& Direction,
				 float MaxDistance,
				 FRaycastHit& OutHit,
				 FEntity IgnoreEntity,
				 uint32 Layers) const override
	{
		RayEnd = Origin + glm::normalize(Direction) * MaxDistance;
		RayIgnored = IgnoreEntity;
		RayLayers = Layers;
		OutHit = Hit;
		return !Hit.Entity.IsNull();
	}

	std::vector<FEntity> OverlapSphere(const glm::vec3&, float, uint32) const override { return Overlapping; }

	bool AddForce(FEntity Entity, const glm::vec3& Force) override
	{
		Pushed = Entity;
		Push = Force;
		return true;
	}

	bool AddImpulse(FEntity Entity, const glm::vec3& Impulse) override { return AddForce(Entity, Impulse); }
	bool AddTorque(FEntity, const glm::vec3&) override { return false; }
	bool AddAngularImpulse(FEntity, const glm::vec3&) override { return false; }
	void SetGravity(const glm::vec3&) override {}
	glm::vec3 GetGravity() const override { return glm::vec3(0.0f); }
	const std::vector<FCollisionEvent>& GetCollisionEvents() const override { return Events; }
	const std::vector<FJointBreakEvent>& GetJointBreakEvents() const override { return JointBreaks; }
	uint64 GetStepCount() const override { return NumSteps; }

	void Step(std::vector<FCollisionEvent> NewEvents, std::vector<FJointBreakEvent> NewJointBreaks = {})
	{
		Events = std::move(NewEvents);
		JointBreaks = std::move(NewJointBreaks);
		++NumSteps;
	}

	std::vector<FCollisionEvent> Events;
	std::vector<FJointBreakEvent> JointBreaks;
	uint64 NumSteps = 0;
	FRaycastHit Hit;
	std::vector<FEntity> Overlapping;
	FEntity Pushed;
	glm::vec3 Push{0.0f};
	mutable glm::vec3 RayEnd{0.0f};
	mutable FEntity RayIgnored;
	mutable uint32 RayLayers = 0;
};

/** A scene, and a world that knows the test classes once it is started. */
struct FWorldFixture
{
	FScene Scene;
	FClassRegistry Classes;
	FFakePhysics Physics;
	FInputState Input;
	FWorldDesc Desc;
	std::unique_ptr<UWorld> World;

	FWorldFixture()
	{
		Classes.Add(ATestActor::StaticClass());
		Classes.Add(ADerivedActor::StaticClass());
		Classes.Add(AAbstractActor::StaticClass());
		Classes.Add(ATestDoor::StaticClass());
		Classes.Add(URecorderComponent::StaticClass());
		Classes.Add(ATestPawn::StaticClass());
		Classes.Add(ATestGameMode::StaticClass());
		Classes.Add(ATestCharacter::StaticClass());
		Classes.Add(ATestProjectile::StaticClass());
		Classes.Add(ATestAIController::StaticClass());
		Classes.Add(UTestGameInstance::StaticClass());
		Classes.Add(UTestSaveGame::StaticClass());
		Classes.Add(UDerivedSaveGame::StaticClass());
		Classes.Add(UOtherSaveGame::StaticClass());
		Desc.Classes = &Classes;
		Desc.Physics = &Physics;
		Desc.Input = &Input;
		TakeGameplayEvents();
	}

	~FWorldFixture()
	{
		ATestActor::OnBeginPlay = nullptr;
		URecorderComponent::bRecordTicks = false;
	}

	FWorldFixture(const FWorldFixture&) = delete;
	FWorldFixture& operator=(const FWorldFixture&) = delete;

	FEntity AddEntity(const char* Name, std::vector<FScriptEntry> Entries)
	{
		const FEntity Entity = Scene.CreateEntity(Name);
		Scene.GetRegistry().AddComponent<FActorClassComponent>(Entity).Classes = std::move(Entries);
		return Entity;
	}

	std::vector<FScriptEntry>& GetEntries(FEntity Entity)
	{
		return Scene.GetRegistry().GetComponent<FActorClassComponent>(Entity).Classes;
	}

	void Start() { World = std::make_unique<UWorld>(Scene, Desc); }

	void Tick(double Seconds = 0.1) { World->Update(Seconds); }
	void TickPaused(double Seconds = 0.1) { World->UpdatePaused(Seconds); }

	ATestActor* Get(FEntity Entity) { return Cast<ATestActor>(World->GetActor(Entity)); }
};

inline void CheckNear(const FVector& Actual, const FVector& Expected)
{
	CHECK(Actual.x == doctest::Approx(Expected.x).epsilon(0.001));
	CHECK(Actual.y == doctest::Approx(Expected.y).epsilon(0.001));
	CHECK(Actual.z == doctest::Approx(Expected.z).epsilon(0.001));
}
