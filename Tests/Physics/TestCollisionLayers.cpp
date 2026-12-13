#include "PhysicsFixture.h"

#include <doctest/doctest.h>

#include <functional>
#include <vector>

// Which colliders meet: layers, and bodies at rest that have to notice when what they lie on changes.

namespace
{
constexpr uint32 World = 1u << 0;
constexpr uint32 Player = 1u << 1;
constexpr uint32 Ghost = 1u << 31;

/** The number of events of a type between two entities in the next steps. */
int32 CountEvents(FPhysicsFixture& Fixture, ECollisionEventType Type, FEntity A, FEntity B, int32 NumSteps)
{
	int32 Count = 0;
	for (int32 Index = 0; Index < NumSteps; ++Index)
	{
		Fixture.Step();
		for (const FCollisionEvent& Event : Fixture.World->GetCollisionEvents())
		{
			Count += HasEvent({Event}, Type, A, B) ? 1 : 0;
		}
	}
	return Count;
}
} // namespace

TEST_CASE("Colliders collide when each has a layer that the other collides with")
{
	struct FRule
	{
		uint32 FloorLayers;
		uint32 FloorCollidesWith;
		uint32 BoxLayers;
		uint32 BoxCollidesWith;
		bool bCollide;
	};
	const FRule Rules[] = {
		{World, AllCollisionLayers, World, AllCollisionLayers, true},
		{World, AllCollisionLayers, Ghost, AllCollisionLayers, true},
		// One of several layers is enough.
		{World | Player, Ghost | Player, Player, World, true},
		// Both sides have to agree.
		{World, AllCollisionLayers, Ghost, AllCollisionLayers & ~World, false},
		{World, AllCollisionLayers & ~Ghost, Ghost, AllCollisionLayers, false},
		// In no layer, or colliding with none.
		{World, AllCollisionLayers, 0, AllCollisionLayers, false},
		{World, AllCollisionLayers, World, 0, false},
	};
	for (const FRule& Rule : Rules)
	{
		CAPTURE(Rule.FloorLayers);
		CAPTURE(Rule.FloorCollidesWith);
		CAPTURE(Rule.BoxLayers);
		CAPTURE(Rule.BoxCollidesWith);
		for (const bool bTrigger : {false, true})
		{
			FPhysicsFixture Fixture;
			Fixture.Collider(Fixture.Floor).Layers = Rule.FloorLayers;
			Fixture.Collider(Fixture.Floor).CollidesWith = Rule.FloorCollidesWith;
			Fixture.Collider(Fixture.Floor).bIsTrigger = bTrigger;
			const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 1.0f, 0.0f));
			Fixture.Collider(Box).Layers = Rule.BoxLayers;
			Fixture.Collider(Box).CollidesWith = Rule.BoxCollidesWith;
			const int32 NumBegins = CountEvents(Fixture, ECollisionEventType::Begin, Fixture.Floor, Box, 90);
			CHECK(NumBegins == (Rule.bCollide ? 1 : 0));
			CHECK((Fixture.Transform(Box).Position.y > 0.4f) == (Rule.bCollide && !bTrigger));
		}
	}
}

TEST_CASE("Fast bodies respect layers too")
{
	FPhysicsFixture Fixture;
	const FEntity Sheet = Fixture.MakeStaticBox("Sheet", glm::vec3(0.0f, 5.0f, 0.0f), glm::vec3(5.0f, 0.01f, 5.0f));
	Fixture.Collider(Sheet).CollidesWith = World;
	const FEntity Stopped = Fixture.MakeBox(glm::vec3(-2.0f, 10.0f, 0.0f));
	const FEntity Passing = Fixture.MakeBox(glm::vec3(2.0f, 10.0f, 0.0f));
	Fixture.Collider(Passing).Layers = Player;
	for (const FEntity Entity : {Stopped, Passing})
	{
		Fixture.Collider(Entity).HalfExtents = glm::vec3(0.05f);
		Fixture.Body(Entity).LinearVelocity.y = -90.0f;
	}
	Fixture.StepSeconds(2.0);
	CHECK(Fixture.Transform(Stopped).Position.y == doctest::Approx(5.06f).epsilon(0.01));
	CHECK(Fixture.Transform(Passing).Position.y == doctest::Approx(0.05f).epsilon(0.5));
}

TEST_CASE("Layers can change while bodies touch")
{
	FPhysicsFixture Fixture;
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 0.5f, 0.0f));
	const FEntity Other = Fixture.MakeBox(glm::vec3(3.0f, 0.5f, 0.0f), "Other");
	// Long enough to fall asleep.
	Fixture.StepSeconds(4.0);
	REQUIRE(Fixture.Transform(Box).Position.y == doctest::Approx(0.5f).epsilon(0.02));

	// The floor lets go of players: the box falls, the other one stays.
	Fixture.Collider(Box).Layers = Player;
	Fixture.Step();
	CHECK(CountEvents(Fixture, ECollisionEventType::Begin, Fixture.Floor, Box, 30) == 0);
	CHECK(Fixture.Transform(Box).Position.y == doctest::Approx(0.5f).epsilon(0.02));
	Fixture.Collider(Fixture.Floor).CollidesWith = AllCollisionLayers & ~Player;
	CHECK(CountEvents(Fixture, ECollisionEventType::End, Fixture.Floor, Box, 30) == 1);
	CHECK(Fixture.Transform(Box).Position.y < -0.3f);
	CHECK(Fixture.Transform(Other).Position.y == doctest::Approx(0.5f).epsilon(0.02));

	// The body is the same one all along: it has kept its speed.
	const float Speed = Fixture.Body(Box).LinearVelocity.y;
	CHECK(Speed < -3.0f);
	Fixture.Collider(Box).Layers = Ghost | Player;
	Fixture.Collider(Box).CollidesWith = 0;
	Fixture.Step();
	CHECK(Fixture.Body(Box).LinearVelocity.y < Speed);
}

TEST_CASE("Raycasts and overlaps look in the layers they are asked to")
{
	FPhysicsFixture Fixture;
	const FEntity Shelf = Fixture.MakeStaticBox("Shelf", glm::vec3(0.0f, 4.0f, 0.0f), glm::vec3(1.0f, 0.5f, 1.0f));
	Fixture.Collider(Shelf).Layers = Player | Ghost;
	// What a collider collides with does not matter to them.
	Fixture.Collider(Shelf).CollidesWith = 0;
	Fixture.Step();

	const glm::vec3 From(0.0f, 10.0f, 0.0f);
	const glm::vec3 Down(0.0f, -1.0f, 0.0f);
	const auto HitIn = [&](uint32 Layers, FEntity Ignored = NullEntity)
	{
		FRaycastHit Hit;
		return Fixture.World->Raycast(From, Down, 100.0f, Hit, Ignored, Layers) ? Hit.Entity : NullEntity;
	};
	CHECK(HitIn(AllCollisionLayers) == Shelf);
	CHECK(HitIn(Ghost) == Shelf);
	CHECK(HitIn(World) == Fixture.Floor);
	CHECK(HitIn(World | Player) == Shelf);
	CHECK(HitIn(World | Player, Shelf) == Fixture.Floor);
	CHECK(HitIn(1u << 5) == NullEntity);
	CHECK(HitIn(0) == NullEntity);

	const glm::vec3 Between(0.0f, 2.0f, 0.0f);
	CHECK(Fixture.World->OverlapSphere(Between, 3.0f).size() == 2);
	CHECK(Fixture.World->OverlapSphere(Between, 3.0f, Player) == std::vector<FEntity>{Shelf});
	CHECK(Fixture.World->OverlapSphere(Between, 3.0f, World) == std::vector<FEntity>{Fixture.Floor});
	CHECK(Fixture.World->OverlapSphere(Between, 3.0f, 1u << 5).empty());

	// Changed layers count from the next step.
	Fixture.Collider(Shelf).Layers = World;
	Fixture.Step();
	CHECK(HitIn(World) == Shelf);
	CHECK(HitIn(Ghost) == NullEntity);
}

TEST_CASE("Bodies at rest notice when what holds them changes")
{
	struct FChange
	{
		const char* Name;
		std::function<void(FPhysicsFixture&, FEntity Lower)> Apply;
	};
	const FChange Changes[] = {
		{"the floor is destroyed", [](FPhysicsFixture& F, FEntity) { F.Scene.DestroyEntity(F.Floor); }},
		{"the floor loses its collider",
		 [](FPhysicsFixture& F, FEntity) { F.Scene.GetRegistry().RemoveComponent<FColliderComponent>(F.Floor); }},
		{"the floor moves away", [](FPhysicsFixture& F, FEntity) { F.Transform(F.Floor).Position.y = -10.0f; }},
		{"the floor shrinks", [](FPhysicsFixture& F, FEntity) { F.Transform(F.Floor).Scale.y = 0.1f; }},
		{"the floor becomes a trigger", [](FPhysicsFixture& F, FEntity) { F.Collider(F.Floor).bIsTrigger = true; }},
		{"the lower box is destroyed", [](FPhysicsFixture& F, FEntity Lower) { F.Scene.DestroyEntity(Lower); }},
		{"the lower box moves away", [](FPhysicsFixture& F, FEntity Lower) { F.Transform(Lower).Position.x = 10.0f; }},
		{"gravity gets a little stronger and turns",
		 [](FPhysicsFixture& F, FEntity) { F.World->SetGravity(glm::vec3(0.0f, 10.0f, 0.0f)); }},
		{"the upper box becomes lighter than air",
		 [](FPhysicsFixture& F, FEntity) { F.Body(F.Scene.FindEntityByName("Upper")).GravityScale = -1.0f; }},
		{"a block appears inside the upper box",
		 [](FPhysicsFixture& F, FEntity) { F.MakeStaticBox("Block", glm::vec3(0.0f, 1.2f, 0.0f), glm::vec3(0.5f)); }},
	};
	for (const FChange& Change : Changes)
	{
		CAPTURE(Change.Name);
		FPhysicsFixture Fixture;
		const FEntity Lower = Fixture.MakeBox(glm::vec3(0.0f, 0.5f, 0.0f), "Lower");
		const FEntity Upper = Fixture.MakeBox(glm::vec3(0.0f, 1.5f, 0.0f), "Upper");
		Fixture.StepSeconds(4.0);
		REQUIRE(Fixture.Transform(Upper).Position.y == doctest::Approx(1.5f).epsilon(0.02));
		// Asleep: nothing moves, not even a little.
		const glm::vec3 AtRest = Fixture.Transform(Upper).Position;
		Fixture.StepSeconds(0.5);
		REQUIRE(Fixture.Transform(Upper).Position == AtRest);

		Change.Apply(Fixture, Lower);
		Fixture.StepSeconds(1.0);
		CHECK(std::abs(Fixture.Transform(Upper).Position.y - AtRest.y) > 0.1f);
	}
}

TEST_CASE("Bodies at rest still touch")
{
	FPhysicsFixture Fixture;
	const FEntity Zone = Fixture.MakeStaticBox("Zone", glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(2.0f));
	Fixture.Collider(Zone).bIsTrigger = true;
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 0.5f, 0.0f));
	const auto CountAll = [&](int32 NumSteps)
	{
		int32 Count = 0;
		for (int32 Index = 0; Index < NumSteps; ++Index)
		{
			Fixture.Step();
			Count += static_cast<int32>(Fixture.World->GetCollisionEvents().size());
		}
		return Count;
	};
	// It starts to touch the floor and the zone, and that is all that happens while it falls asleep.
	Fixture.Step();
	CHECK(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::Begin, Fixture.Floor, Box));
	CHECK(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::Begin, Zone, Box));
	CHECK(CountAll(240) == 0);

	// Waking it up where it is, and letting it fall asleep again, is no event either.
	REQUIRE(Fixture.World->AddImpulse(Box, glm::vec3(0.0f, -0.01f, 0.0f)));
	CHECK(CountAll(240) == 0);

	// It leaves the zone, but not the floor, and comes back.
	Fixture.Transform(Box).Position.x = 5.0f;
	Fixture.Step();
	CHECK(Fixture.World->GetCollisionEvents().size() == 1);
	CHECK(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::End, Zone, Box));
	CHECK(CountAll(240) == 0);
	Fixture.Transform(Box).Position.x = 0.0f;
	Fixture.Step();
	CHECK(Fixture.World->GetCollisionEvents().size() == 1);
	CHECK(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::Begin, Zone, Box));
	CHECK(CountAll(240) == 0);

	// The zone goes to a box that sleeps, and from it.
	Fixture.Transform(Zone).Position.x = 20.0f;
	CHECK(CountEvents(Fixture, ECollisionEventType::End, Zone, Box, 2) == 1);
	CHECK(CountAll(240) == 0);
	Fixture.Transform(Zone).Position.x = 0.0f;
	CHECK(CountEvents(Fixture, ECollisionEventType::Begin, Zone, Box, 2) == 1);
	CHECK(CountAll(240) == 0);

	// What is destroyed touches nothing any more.
	Fixture.Scene.DestroyEntity(Box);
	Fixture.Step();
	CHECK(Fixture.World->GetCollisionEvents().size() == 2);
	CHECK(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::End, Fixture.Floor, Box));
	CHECK(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::End, Zone, Box));
	CHECK(CountAll(10) == 0);
}

TEST_CASE("A pile at rest that is hit reports only what changes")
{
	FPhysicsFixture Fixture;
	const FEntity Lower = Fixture.MakeBox(glm::vec3(0.0f, 0.5f, 0.0f), "Lower");
	const FEntity Upper = Fixture.MakeBox(glm::vec3(0.0f, 1.5f, 0.0f), "Upper");
	Fixture.StepSeconds(4.0);

	// A light, fast ball wakes the pile by hitting the upper box, without moving it out of place.
	const FEntity Ball = Fixture.MakeBox(glm::vec3(0.0f, 8.0f, 0.0f), "Ball");
	Fixture.Collider(Ball).Shape = EColliderShape::Sphere;
	Fixture.Collider(Ball).HalfExtents = glm::vec3(0.1f);
	Fixture.Body(Ball).Mass = 0.01f;
	Fixture.Body(Ball).LinearVelocity.y = -60.0f;
	int32 NumHits = 0;
	for (int32 Index = 0; Index < 60; ++Index)
	{
		Fixture.Step();
		const std::vector<FCollisionEvent>& Events = Fixture.World->GetCollisionEvents();
		NumHits += HasEvent(Events, ECollisionEventType::Begin, Ball, Upper) ? 1 : 0;
		for (const FCollisionEvent& Event : Events)
		{
			CHECK((Event.EntityA == Ball || Event.EntityB == Ball));
		}
	}
	CHECK(NumHits >= 1);
	CHECK(Fixture.Transform(Upper).Position.y == doctest::Approx(1.5f).epsilon(0.02));
	CHECK(Fixture.Transform(Lower).Position.y == doctest::Approx(0.5f).epsilon(0.02));
}

TEST_CASE("A body at rest on a kinematic platform notices when it drives away")
{
	FPhysicsFixture Fixture;
	const FEntity Platform =
		Fixture.MakeStaticBox("Platform", glm::vec3(0.0f, 3.0f, 0.0f), glm::vec3(1.0f, 0.25f, 1.0f));
	Fixture.Body(Platform).Type = EBodyType::Kinematic;
	Fixture.Collider(Platform).Friction = 0.0f;
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 3.75f, 0.0f));
	Fixture.Collider(Box).Friction = 0.0f;
	CHECK(CountEvents(Fixture, ECollisionEventType::Begin, Platform, Box, 240) == 1);
	REQUIRE(Fixture.Transform(Box).Position.y == doctest::Approx(3.75f).epsilon(0.02));

	int32 NumEnds = 0;
	for (int32 Index = 0; Index < 90; ++Index)
	{
		Fixture.Transform(Platform).Position.x += 0.1f;
		NumEnds += CountEvents(Fixture, ECollisionEventType::End, Platform, Box, 1);
	}
	CHECK(NumEnds == 1);
	CHECK(Fixture.Transform(Box).Position.y < 2.0f);
}
