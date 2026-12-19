#include "WorldFixture.h"

#include <cmath>

TEST_CASE("Actors have a place in the world, whatever their parents do")
{
	FWorldFixture Fixture;
	const FEntity ParentEntity = Fixture.Scene.CreateEntity("Parent");
	const FEntity ChildEntity = Fixture.Scene.CreateEntity("Child");
	Fixture.Start();
	AActor* Parent = Fixture.World->GetActor(ParentEntity);
	AActor* Child = Fixture.World->GetActor(ChildEntity);
	Parent->SetActorLocationAndRotation(FVector(10.0f, 0.0f, 0.0f), FRotator(0.0f, 90.0f, 0.0f));
	Parent->SetActorScale3D(FVector(2.0f));
	Child->SetActorLocation(FVector(1.0f, 2.0f, 3.0f));

	REQUIRE(Child->AttachToActor(Parent));
	CHECK(Child->GetAttachParentActor() == Parent);
	CHECK(Parent->GetAttachedActors() == std::vector<AActor*>{Child});
	CHECK(Child->GetAttachedActors().empty());
	CheckNear(Child->GetActorLocation(), FVector(1.0f, 2.0f, 3.0f));
	CheckNear(Child->GetActorScale3D(), FVector(1.0f));
	CHECK(Child->GetActorRotation().Yaw == doctest::Approx(0.0f));
	CHECK_FALSE(Parent->AttachToActor(Child));
	CHECK_FALSE(Parent->AttachToActor(Parent));

	Child->SetActorLocation(FVector(-5.0f, 1.0f, 0.0f));
	CheckNear(Child->GetActorLocation(), FVector(-5.0f, 1.0f, 0.0f));
	Child->SetActorRotation(FRotator(30.0f, 45.0f, 0.0f));
	CHECK(Child->GetActorRotation().Pitch == doctest::Approx(30.0f));
	CHECK(Child->GetActorRotation().Yaw == doctest::Approx(45.0f));
	Child->SetActorRotation(FRotator());
	Child->AddActorWorldOffset(FVector(1.0f, 0.0f, 0.0f));
	CheckNear(Child->GetActorLocation(), FVector(-4.0f, 1.0f, 0.0f));
	CHECK(Child->GetDistanceTo(Parent) == doctest::Approx(std::sqrt(14.0f * 14.0f + 1.0f)));
	CHECK(Child->GetDistanceTo(nullptr) == 0.0f);

	// Moving the parent takes the child along.
	Parent->AddActorWorldOffset(FVector(0.0f, 0.0f, 1.0f));
	CheckNear(Child->GetActorLocation(), FVector(-4.0f, 1.0f, 1.0f));
	REQUIRE(Child->AttachToActor(nullptr));
	CHECK(Child->GetAttachParentActor() == nullptr);
	CHECK(Parent->GetAttachedActors().empty());
	CheckNear(Child->GetActorLocation(), FVector(-4.0f, 1.0f, 1.0f));
}

TEST_CASE("Below a parent that is scaled to nothing an actor has no place to go to")
{
	FWorldFixture Fixture;
	const FEntity ParentEntity = Fixture.Scene.CreateEntity("Parent");
	const FEntity ChildEntity = Fixture.Scene.CreateEntity("Child");
	Fixture.Scene.SetParent(ChildEntity, ParentEntity);
	Fixture.Start();
	Fixture.World->GetActor(ParentEntity)->SetActorScale3D(FVector(0.0f));
	AActor* Child = Fixture.World->GetActor(ChildEntity);
	Child->SetActorLocation(FVector(1.0f, 2.0f, 3.0f));
	CheckNear(Child->GetActorLocation(), FVector(0.0f));
	CHECK(Child->FindComponent<FTransformComponent>()->Position == FVector(0.0f));
}

TEST_CASE("Actors move along their own axes and turn around theirs or the world's")
{
	FWorldFixture Fixture;
	const FEntity Entity = Fixture.Scene.CreateEntity("Plane");
	Fixture.Start();
	AActor* Actor = Fixture.World->GetActor(Entity);
	Actor->SetActorRotation(FRotator(0.0f, 90.0f, 0.0f));
	CheckNear(Actor->GetActorForwardVector(), FVector(-1.0f, 0.0f, 0.0f));
	CheckNear(Actor->GetActorRightVector(), FVector(0.0f, 0.0f, -1.0f));
	CheckNear(Actor->GetActorUpVector(), FVector(0.0f, 1.0f, 0.0f));
	Actor->AddActorLocalOffset(FVector(0.0f, 0.0f, -2.0f));
	CheckNear(Actor->GetActorLocation(), FVector(-2.0f, 0.0f, 0.0f));

	Actor->AddActorLocalRotation(FRotator(90.0f, 0.0f, 0.0f));
	CheckNear(Actor->GetActorForwardVector(), FVector(0.0f, 1.0f, 0.0f));
	Actor->SetActorRotation(FRotator(0.0f, 90.0f, 0.0f));
	Actor->AddActorWorldRotation(FRotator(90.0f, 0.0f, 0.0f));
	// Around the world's X axis, along which it looks, so that only its up axis turns.
	CheckNear(Actor->GetActorForwardVector(), FVector(-1.0f, 0.0f, 0.0f));
	CheckNear(Actor->GetActorUpVector(), FVector(0.0f, 0.0f, 1.0f));
}

TEST_CASE("Actors find, add and remove the scene's components of their entity")
{
	FWorldFixture Fixture;
	const FEntity Entity = Fixture.Scene.CreateEntity("Lamp");
	Fixture.Start();
	AActor* Actor = Fixture.World->GetActor(Entity);
	CHECK_FALSE(static_cast<bool>(Actor->FindComponent<FDirectionalLightComponent>()));
	TComponentRef<FDirectionalLightComponent> Light = Actor->AddComponent<FDirectionalLightComponent>();
	REQUIRE(static_cast<bool>(Light));
	Light->Intensity = 7.0f;
	// Adding it again finds the one there is, and the reference outlives others of the type coming and going.
	CHECK(Actor->AddComponent<FDirectionalLightComponent>()->Intensity == 7.0f);
	for (int32 Index = 0; Index < 50; ++Index)
	{
		Fixture.Scene.GetRegistry().AddComponent<FDirectionalLightComponent>(Fixture.Scene.CreateEntity("Other"));
	}
	CHECK(Light->Intensity == 7.0f);
	Actor->RemoveComponent<FDirectionalLightComponent>();
	CHECK_FALSE(static_cast<bool>(Light));
}

TEST_CASE("Actors are renamed through their entity")
{
	FWorldFixture Fixture;
	const FEntity Entity = Fixture.Scene.CreateEntity("Old");
	Fixture.Start();
	AActor* Actor = Fixture.World->GetActor(Entity);
	Actor->SetName("New");
	CHECK(Actor->GetName() == "New");
	CHECK(Fixture.World->FindActor("New") == Actor);
}
