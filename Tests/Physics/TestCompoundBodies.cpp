#include "Core/Animation.h"
#include "PhysicsFixture.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

// Bodies of several colliders, what goes along with a body without touching it, and how bodies hit each other.

namespace
{
struct FCompoundFixture : FPhysicsFixture
{
	using FPhysicsFixture::FPhysicsFixture;

	FEntity AddCollider(const char* Name, FEntity Parent, const glm::vec3& Position, const glm::vec3& HalfExtents)
	{
		const FEntity Entity = Scene.CreateEntity(Name);
		if (!Parent.IsNull())
		{
			REQUIRE(Scene.SetParent(Entity, Parent));
		}
		Transform(Entity).Position = Position;
		Scene.GetRegistry().AddComponent<FColliderComponent>(Entity).HalfExtents = HalfExtents;
		return Entity;
	}

	/** A plate of 2 m x 1 m on legs of 1 m at two of its sides, with nothing between them. */
	FEntity MakeTable(const glm::vec3& Position)
	{
		const FEntity Table = Scene.CreateEntity("Table");
		Transform(Table).Position = Position;
		Scene.GetRegistry().AddComponent<FRigidBodyComponent>(Table);
		AddCollider("Plate", Table, glm::vec3(0.0f, 1.05f, 0.0f), glm::vec3(1.0f, 0.05f, 0.5f));
		AddCollider("LeftLeg", Table, glm::vec3(-0.9f, 0.5f, 0.0f), glm::vec3(0.1f, 0.5f, 0.5f));
		AddCollider("RightLeg", Table, glm::vec3(0.9f, 0.5f, 0.0f), glm::vec3(0.1f, 0.5f, 0.5f));
		return Table;
	}

	std::string NameOf(FEntity Entity) const
	{
		return Entity.IsNull() ? "" : Scene.GetRegistry().GetComponent<FNameComponent>(Entity).Name;
	}

	/** Steps until a pair begins to touch and returns the event, or one without entities. */
	FCollisionEvent WaitForHit(FEntity A, FEntity B, int32 MaxSteps = 120)
	{
		for (int32 Index = 0; Index < MaxSteps; ++Index)
		{
			Step();
			for (const FCollisionEvent& Event : World->GetCollisionEvents())
			{
				if (Event.Type == ECollisionEventType::Begin &&
					((Event.EntityA == A && Event.EntityB == B) || (Event.EntityA == B && Event.EntityB == A)))
				{
					return Event;
				}
			}
		}
		return {};
	}
};

/** The normal of an event towards one of its entities. */
glm::vec3 NormalTo(const FCollisionEvent& Event, FEntity Entity)
{
	return Event.EntityA == Entity ? Event.Normal : -Event.Normal;
}

bool IsNear(const glm::vec3& A, const glm::vec3& B, float Tolerance = 0.02f)
{
	return glm::distance(A, B) <= Tolerance;
}
} // namespace

TEST_CASE("Colliders below a body are its parts: one body of several shapes")
{
	FCompoundFixture Fixture;
	const FEntity Table = Fixture.MakeTable(glm::vec3(0.0f, 1.0f, 0.0f));
	Fixture.StepSeconds(2.0);
	CHECK(Fixture.World->GetNumBodies() == 2);
	CHECK(Fixture.World->HasBody(Table));
	// It stands on its legs, upright.
	CHECK(IsNear(Fixture.Transform(Table).Position, glm::vec3(0.0f), 0.03f));
	CHECK(std::abs(Fixture.Transform(Table).Rotation.w) > 0.9999f);

	// Under it there is room, and rays say which part they hit.
	FRaycastHit Hit;
	CHECK_FALSE(Fixture.World->Raycast(glm::vec3(0.0f, 0.5f, 3.0f), glm::vec3(0.0f, 0.0f, -1.0f), 6.0f, Hit));
	REQUIRE(Fixture.World->Raycast(glm::vec3(0.0f, 3.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 6.0f, Hit));
	CHECK(Hit.Entity == Table);
	CHECK(Fixture.NameOf(Hit.Collider) == "Plate");
	CHECK(Hit.Position.y == doctest::Approx(1.1f).epsilon(0.02));
	REQUIRE(Fixture.World->Raycast(glm::vec3(5.0f, 0.5f, 0.0f), glm::vec3(-1.0f, 0.0f, 0.0f), 6.0f, Hit));
	CHECK(Fixture.NameOf(Hit.Collider) == "RightLeg");
	// Overlaps are about bodies, each once.
	const std::vector<FEntity> Near = Fixture.World->OverlapSphere(glm::vec3(0.0f, 1.0f, 0.0f), 3.0f);
	CHECK(Near.size() == 2);
	CHECK(std::count(Near.begin(), Near.end(), Table) == 1);

	// Pushed at its entity, all of it moves.
	Fixture.World->AddImpulse(Table, glm::vec3(0.0f, 0.0f, 3.0f));
	Fixture.Step(5);
	CHECK(Fixture.Transform(Table).Position.z > 0.1f);
}

TEST_CASE("A body's own collider and its parts have their mass in the right place")
{
	FCompoundFixture Fixture(false);
	// A hammer: the head is a metre beside the grip, which is the entity.
	const FEntity Hammer = Fixture.MakeBox(glm::vec3(0.0f, 5.0f, 0.0f), "Hammer");
	Fixture.Collider(Hammer).HalfExtents = glm::vec3(0.1f);
	Fixture.AddCollider("Head", Hammer, glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.1f));
	Fixture.Body(Hammer).GravityScale = 0.0f;
	Fixture.Body(Hammer).AngularVelocity = glm::vec3(0.0f, 0.0f, glm::radians(90.0f));
	Fixture.StepSeconds(1.0);
	// It turns around the point between the two.
	CHECK(IsNear(Fixture.Transform(Hammer).Position, glm::vec3(0.5f, 4.5f, 0.0f), 0.03f));
}

TEST_CASE("Parts are where their entities are: moved, turned, scaled and mirrored, and below others")
{
	FCompoundFixture Fixture(false);
	const FEntity Body = Fixture.MakeStaticBox("Body", glm::vec3(10.0f, 0.0f, 0.0f), glm::vec3(0.1f));
	Fixture.Transform(Body).Rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	Fixture.Transform(Body).Scale = glm::vec3(-2.0f, 2.0f, 2.0f);
	const FEntity Joint = Fixture.Scene.CreateEntity("Joint");
	REQUIRE(Fixture.Scene.SetParent(Joint, Body));
	Fixture.Transform(Joint).Position = glm::vec3(1.0f, 0.0f, 0.0f);
	Fixture.Transform(Joint).Scale = glm::vec3(0.5f);
	const FEntity Part = Fixture.AddCollider("Part", Joint, glm::vec3(0.0f, 0.0f, 2.0f), glm::vec3(0.5f));
	Fixture.Collider(Part).Offset = glm::vec3(0.5f, 0.0f, 0.0f);
	Fixture.Step();
	const glm::vec3 Middle = glm::vec3(Fixture.Scene.GetWorldMatrix(Part) * glm::vec4(0.5f, 0.0f, 0.0f, 1.0f));
	FRaycastHit Hit;
	REQUIRE(Fixture.World->Raycast(Middle + glm::vec3(0.0f, 5.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 9.0f, Hit));
	CHECK(Hit.Collider == Part);
	CHECK(Hit.Entity == Body);
	CHECK(Hit.Position.y == doctest::Approx(0.5f));
	// Just inside and just outside of its sides, which are half a metre from the middle.
	for (const glm::vec3& Side : {glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f)})
	{
		const glm::vec3 Above = Middle + glm::vec3(0.0f, 5.0f, 0.0f);
		const glm::vec3 Down(0.0f, -1.0f, 0.0f);
		CHECK(Fixture.World->Raycast(Above + 0.49f * Side, Down, 9.0f, Hit));
		CHECK(Fixture.World->Raycast(Above - 0.49f * Side, Down, 9.0f, Hit));
		CHECK_FALSE(Fixture.World->Raycast(Above + 0.51f * Side, Down, 9.0f, Hit));
		CHECK_FALSE(Fixture.World->Raycast(Above - 0.51f * Side, Down, 9.0f, Hit));
	}
}

TEST_CASE("Parts can come, go, move and change while the body lives")
{
	FCompoundFixture Fixture;
	const FEntity Table = Fixture.MakeTable(glm::vec3(0.0f));
	Fixture.StepSeconds(0.5);
	const FEntity Leg = Fixture.Scene.FindEntityByName("RightLeg");
	REQUIRE_FALSE(Leg.IsNull());

	// Without the leg, it tips over to that side.
	Fixture.Scene.DestroyEntity(Leg);
	Fixture.StepSeconds(1.0);
	CHECK(Fixture.Scene.GetWorldMatrix(Table)[1].x > 0.2f);

	// Without any collider there is no body, and nothing falls.
	FCompoundFixture Other;
	const FEntity Crate = Other.Scene.CreateEntity("Crate");
	Other.Transform(Crate).Position = glm::vec3(0.0f, 5.0f, 0.0f);
	Other.Scene.GetRegistry().AddComponent<FRigidBodyComponent>(Crate);
	Other.Step(5);
	CHECK(Other.Transform(Crate).Position.y == 5.0f);
	CHECK_FALSE(Other.World->HasBody(Crate));
	const FEntity Part = Other.AddCollider("Part", Crate, glm::vec3(0.0f), glm::vec3(0.5f));
	Other.StepSeconds(2.0);
	CHECK(Other.Transform(Crate).Position.y == doctest::Approx(0.5f).epsilon(0.02));
	// Moved down within the crate, it lifts it.
	Other.Transform(Part).Position.y = -1.0f;
	Other.Transform(Crate).Position.y = 2.0f;
	Other.StepSeconds(2.0);
	CHECK(Other.Transform(Crate).Position.y == doctest::Approx(1.5f).epsilon(0.02));
	CHECK(Other.World->GetNumBodies() == 2);
	// With a RigidBody of its own, it is a body of its own.
	Other.Scene.GetRegistry().AddComponent<FRigidBodyComponent>(Part);
	Other.Step();
	CHECK(Other.World->HasBody(Part));
	CHECK_FALSE(Other.World->HasBody(Crate));
}

TEST_CASE("Each part has its own friction and bounce")
{
	FCompoundFixture Fixture;
	Fixture.Collider(Fixture.Floor).Friction = 1.0f;
	// Sledges: on smooth runners or on rough ones, whatever the rest is like.
	const auto MakeSledge = [&](float X, float SeatFriction, float RunnerFriction)
	{
		const FEntity Sledge = Fixture.MakeBox(glm::vec3(X, 0.7f, 0.0f), "Sledge");
		Fixture.Collider(Sledge).HalfExtents = glm::vec3(0.5f, 0.1f, 0.5f);
		Fixture.Collider(Sledge).Friction = SeatFriction;
		const FEntity Runner =
			Fixture.AddCollider("Runner", Sledge, glm::vec3(0.0f, -0.35f, 0.0f), glm::vec3(0.5f, 0.25f, 0.5f));
		Fixture.Collider(Runner).Friction = RunnerFriction;
		Fixture.Body(Sledge).LinearVelocity = glm::vec3(0.0f, 0.0f, 5.0f);
		return Sledge;
	};
	const FEntity Smooth = MakeSledge(0.0f, 1.0f, 0.0f);
	const FEntity Rough = MakeSledge(3.0f, 0.0f, 1.0f);
	Fixture.StepSeconds(1.0);
	CHECK(Fixture.Transform(Smooth).Position.z == doctest::Approx(5.0f).epsilon(0.02));
	CHECK(Fixture.Transform(Rough).Position.z < 2.0f);
	CHECK(Fixture.World->GetNumBodies() == 3);

	// Changed while it slides, it counts from then on.
	Fixture.Collider(Fixture.Scene.GetChildren(Smooth)[0]).Friction = 1.0f;
	Fixture.StepSeconds(1.5);
	CHECK(glm::length(Fixture.Body(Smooth).LinearVelocity) < 0.1f);

	const FEntity Ball = Fixture.MakeBox(glm::vec3(-3.0f, 2.0f, 0.0f), "Ball");
	Fixture.Collider(Ball).HalfExtents = glm::vec3(0.1f);
	const FEntity Rubber = Fixture.AddCollider("Rubber", Ball, glm::vec3(0.0f, -0.2f, 0.0f), glm::vec3(0.3f));
	Fixture.Collider(Rubber).Shape = EColliderShape::Sphere;
	Fixture.Collider(Rubber).Restitution = 0.9f;
	REQUIRE(Fixture.WaitForHit(Ball, Fixture.Floor).EntityA != NullEntity);
	Fixture.Step(2);
	CHECK(Fixture.Body(Ball).LinearVelocity.y > 3.0f);
}

TEST_CASE("A part without a shape is left out, with the reason, and the rest is a body")
{
	FCompoundFixture Fixture;
	FWarningCapture Warnings;
	const FEntity Table = Fixture.MakeTable(glm::vec3(0.0f));
	const FEntity Vase = Fixture.AddCollider("Vase", Table, glm::vec3(0.0f, 1.3f, 0.0f), glm::vec3(0.2f));
	Fixture.Collider(Vase).Shape = EColliderShape::ConvexHull;
	Fixture.Step(3);
	CHECK(Warnings.TakeOnly("The collider of 'Vase' is left out of the body of 'Table'"));
	CHECK(Fixture.World->HasBody(Table));
	FRaycastHit Hit;
	REQUIRE(Fixture.World->Raycast(glm::vec3(0.0f, 3.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 6.0f, Hit));
	CHECK(Fixture.NameOf(Hit.Collider) == "Plate");
	// Its friction does not go to the wrong part.
	Fixture.Collider(Vase).Friction = 0.1f;
	Fixture.Step(2);
	CHECK(Warnings.Messages.empty());

	const FEntity Ghost = Fixture.Scene.CreateEntity("Ghost");
	Fixture.Scene.GetRegistry().AddComponent<FRigidBodyComponent>(Ghost);
	const FEntity Sheet = Fixture.AddCollider("Sheet", Ghost, glm::vec3(0.0f), glm::vec3(1.0f));
	Fixture.Collider(Sheet).Shape = EColliderShape::Mesh;
	Fixture.Collider(Sheet).HalfExtents = glm::vec3(2.0f);
	Fixture.Step(3);
	CHECK_FALSE(Fixture.World->HasBody(Ghost));
	CHECK(Warnings.Messages.size() == 3);
	CHECK(Warnings.Messages.back().find("'Ghost' has no physics body: none of its colliders") != std::string::npos);
}

TEST_CASE("Static and kinematic bodies and characters have parts too")
{
	FCompoundFixture Fixture;
	const FEntity House = Fixture.Scene.CreateEntity("House");
	Fixture.Scene.GetRegistry().AddComponent<FRigidBodyComponent>(House).Type = EBodyType::Static;
	const FEntity Roof = Fixture.AddCollider("Roof", House, glm::vec3(0.0f, 3.0f, 0.0f), glm::vec3(2.0f, 0.1f, 2.0f));
	CHECK(IsStaticCollider(Fixture.Scene, Roof));
	const FEntity Ball = Fixture.MakeBox(glm::vec3(0.0f, 4.0f, 0.0f), "Ball");
	Fixture.StepSeconds(1.0);
	CHECK(Fixture.Transform(Ball).Position.y == doctest::Approx(3.6f).epsilon(0.02));
	// The house is moved with all that is part of it, and carries what lies on it once it is kinematic.
	Fixture.Body(House).Type = EBodyType::Kinematic;
	CHECK_FALSE(IsStaticCollider(Fixture.Scene, Roof));
	Fixture.Step();
	for (int32 Step = 0; Step < 60; ++Step)
	{
		Fixture.Transform(House).Position.y += 1.0f / 60.0f;
		Fixture.Step();
	}
	CHECK(Fixture.Transform(Ball).Position.y == doctest::Approx(4.6f).epsilon(0.02));

	// A character walks with its own collider, and what is thrown at it hits its pack too.
	const FEntity Player =
		Fixture.AddCollider("Player", NullEntity, glm::vec3(10.0f, 0.9f, 0.0f), glm::vec3(0.3f, 0.6f, 0.3f));
	Fixture.Collider(Player).Shape = EColliderShape::Capsule;
	Fixture.Scene.GetRegistry().AddComponent<FCharacterComponent>(Player);
	const FEntity Pack = Fixture.AddCollider("Pack", Player, glm::vec3(0.0f, 0.3f, 0.5f), glm::vec3(0.2f));
	CHECK_FALSE(IsStaticCollider(Fixture.Scene, Pack));
	Fixture.MakeStaticBox("Wall", glm::vec3(10.0f, 1.0f, 2.5f), glm::vec3(2.0f, 1.0f, 0.5f));
	Fixture.Scene.GetRegistry().GetComponent<FCharacterComponent>(Player).Move = glm::vec3(0.0f, 0.0f, 3.0f);
	Fixture.StepSeconds(2.0);
	CHECK(Fixture.Transform(Player).Position.z == doctest::Approx(2.0f - 0.3f).epsilon(0.05));
	Fixture.Scene.GetRegistry().GetComponent<FCharacterComponent>(Player).Move = glm::vec3(0.0f);
	Fixture.Transform(Player).Position.z = -3.0f;
	Fixture.StepSeconds(0.2);
	FRaycastHit Hit;
	REQUIRE(Fixture.World->Raycast(glm::vec3(10.0f, 5.0f, -2.5f), glm::vec3(0.0f, -1.0f, 0.0f), 9.0f, Hit));
	CHECK(Hit.Entity == Player);
	CHECK(Hit.Collider == Pack);
	const FEntity Stone = Fixture.MakeBox(glm::vec3(10.0f, 3.0f, -2.5f), "Stone");
	Fixture.Collider(Stone).HalfExtents = glm::vec3(0.1f);
	const FCollisionEvent Event = Fixture.WaitForHit(Player, Stone);
	CHECK((Event.EntityA == Player ? Event.ColliderA : Event.ColliderB) == Pack);
	// Taken off and on again while it walks.
	Fixture.Transform(Pack).Position.y = 0.0f;
	Fixture.Step(2);
	REQUIRE(Fixture.World->Raycast(glm::vec3(10.0f, 5.0f, -2.3f), glm::vec3(0.0f, -1.0f, 0.0f), 9.0f, Hit));
	CHECK(Hit.Position.y == doctest::Approx(0.9f + 0.2f).epsilon(0.03));
	Fixture.Scene.DestroyEntity(Pack);
	Fixture.Step(2);
	REQUIRE(Fixture.World->Raycast(glm::vec3(10.0f, 5.0f, -2.3f), glm::vec3(0.0f, -1.0f, 0.0f), 9.0f, Hit));
	CHECK(Hit.Entity != Player);
	CHECK(Fixture.Scene.GetRegistry().GetComponent<FCharacterComponent>(Player).bOnGround);
}

TEST_CASE("A trigger below a body goes along with it, and does not notice it")
{
	FCompoundFixture Fixture;
	const FEntity Guard =
		Fixture.AddCollider("Guard", NullEntity, glm::vec3(0.0f, 0.9f, 0.0f), glm::vec3(0.3f, 0.6f, 0.3f));
	Fixture.Collider(Guard).Shape = EColliderShape::Capsule;
	Fixture.Scene.GetRegistry().AddComponent<FCharacterComponent>(Guard).Move = glm::vec3(2.0f, 0.0f, 0.0f);
	const FEntity Sight = Fixture.AddCollider("Sight", Guard, glm::vec3(0.0f), glm::vec3(3.0f));
	Fixture.Collider(Sight).Shape = EColliderShape::Sphere;
	Fixture.Collider(Sight).bIsTrigger = true;
	const FEntity Thief =
		Fixture.AddCollider("Thief", NullEntity, glm::vec3(8.0f, 0.9f, 0.0f), glm::vec3(0.3f, 0.6f, 0.3f));
	Fixture.Collider(Thief).Shape = EColliderShape::Capsule;
	Fixture.Scene.GetRegistry().AddComponent<FCharacterComponent>(Thief);
	CHECK(GetColliderRole(Fixture.Scene, Sight) == EColliderRole::Follower);
	CHECK(FindBodyAbove(Fixture.Scene, Sight) == Guard);

	float SeenAt = -1.0f;
	for (int32 Step = 0; Step < 180; ++Step)
	{
		Fixture.Step();
		const std::vector<FCollisionEvent>& Events = Fixture.World->GetCollisionEvents();
		CHECK_FALSE(HasEvent(Events, ECollisionEventType::Begin, Sight, Guard));
		CHECK_FALSE(HasEvent(Events, ECollisionEventType::Begin, Guard, Sight));
		if (SeenAt < 0.0f && HasEvent(Events, ECollisionEventType::Begin, Sight, Thief))
		{
			SeenAt = Fixture.Transform(Guard).Position.x;
		}
	}
	// 3 m of sight, and 0.3 m of thief.
	CHECK(SeenAt == doctest::Approx(8.0f - 3.3f).epsilon(0.03));
	CHECK(Fixture.Transform(Guard).Position.x > 5.5f);
	CHECK(Fixture.World->HasBody(Sight));

	// Below a body that nothing moves it stays there too.
	const FEntity Shrine = Fixture.MakeStaticBox("Shrine", glm::vec3(0.0f, 1.0f, 15.0f), glm::vec3(1.0f));
	const FEntity Aura = Fixture.AddCollider("Aura", Shrine, glm::vec3(0.0f), glm::vec3(3.0f));
	Fixture.Collider(Aura).bIsTrigger = true;
	const FEntity Leaf = Fixture.MakeBox(glm::vec3(2.0f, 6.0f, 15.0f), "Leaf");
	CHECK(Fixture.WaitForHit(Aura, Leaf).bTrigger);
}

TEST_CASE("The parts of a trigger are triggers")
{
	FCompoundFixture Fixture;
	const FEntity Zone = Fixture.MakeStaticBox("Zone", glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.5f));
	Fixture.Collider(Zone).bIsTrigger = true;
	const FEntity Wing = Fixture.AddCollider("Wing", Zone, glm::vec3(3.0f, 0.0f, 0.0f), glm::vec3(0.5f));
	CHECK_FALSE(IsStaticCollider(Fixture.Scene, Wing));
	const FEntity Ball = Fixture.MakeBox(glm::vec3(3.0f, 4.0f, 0.0f), "Ball");
	const FCollisionEvent Event = Fixture.WaitForHit(Zone, Ball);
	CHECK(Event.bTrigger);
	CHECK((Event.EntityA == Zone ? Event.ColliderA : Event.ColliderB) == Wing);
	CHECK(Event.Impulse == 0.0f);
	Fixture.StepSeconds(1.5);
	CHECK(Fixture.Transform(Ball).Position.y == doctest::Approx(0.5f).epsilon(0.02));
}

TEST_CASE("What hangs on a character's bones can be hit, and is not in its way")
{
	FCompoundFixture Fixture;
	FScene& Scene = Fixture.Scene;
	std::vector<FSkeletonBone> Bones(1);
	Bones[0].Name = "Head";
	Bones[0].Rest.Position = glm::vec3(0.0f, 0.7f, 0.0f);
	FAnimationLibrary Library;
	const FEntity Player =
		Fixture.AddCollider("Player", NullEntity, glm::vec3(0.0f, 0.9f, 0.0f), glm::vec3(0.3f, 0.6f, 0.3f));
	Fixture.Collider(Player).Shape = EColliderShape::Capsule;
	FCharacterComponent& Character = Scene.GetRegistry().AddComponent<FCharacterComponent>(Player);
	Character.Move = glm::vec3(2.0f, 0.0f, 0.0f);
	Scene.GetRegistry().AddComponent<FAnimationPlayerComponent>(Player).SkeletonId =
		Library.AddSkeleton(FSkeleton(std::move(Bones)));
	const FEntity Head = Fixture.AddCollider("Head", Player, glm::vec3(0.0f), glm::vec3(0.4f));
	Scene.GetRegistry().AddComponent<FBoneAttachmentComponent>(Head).Bone = "Head";
	const FEntity Ears = Fixture.AddCollider("Ears", Head, glm::vec3(0.0f), glm::vec3(0.5f, 0.1f, 0.1f));
	Fixture.Collider(Ears).bIsTrigger = true;
	Library.UpdatePoses(Scene);
	CHECK(GetColliderRole(Scene, Head) == EColliderRole::Follower);
	CHECK_FALSE(IsStaticCollider(Scene, Head));
	for (int32 Step = 0; Step < 60; ++Step)
	{
		Fixture.Step();
		CHECK_FALSE(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::Begin, Player, Head));
		CHECK_FALSE(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::Begin, Ears, Head));
		CHECK_FALSE(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::Begin, Ears, Player));
	}
	const glm::vec3 Place = Fixture.Transform(Player).Position;
	CHECK(Place.x == doctest::Approx(2.0f).epsilon(0.05));
	FRaycastHit Hit;
	const glm::vec3 Side = Place + glm::vec3(0.0f, 0.7f, 5.0f);
	REQUIRE(Fixture.World->Raycast(Side, glm::vec3(0.0f, 0.0f, -1.0f), 9.0f, Hit));
	CHECK(Hit.Entity == Head);
	// A ray that ignores the player passes its head too.
	CHECK_FALSE(Fixture.World->Raycast(Side, glm::vec3(0.0f, 0.0f, -1.0f), 9.0f, Hit, Player));
}

TEST_CASE("A hit says where the bodies met, how fast and how hard")
{
	FCompoundFixture Fixture;
	const FEntity Ball = Fixture.MakeBox(glm::vec3(2.0f, 5.5f, 0.0f), "Ball");
	Fixture.Body(Ball).Mass = 3.0f;
	const FCollisionEvent Landing = Fixture.WaitForHit(Ball, Fixture.Floor);
	REQUIRE_FALSE(Landing.EntityA.IsNull());
	// Five metres down: v = sqrt(2 g h).
	const float Speed = std::sqrt(2.0f * 9.81f * 5.0f);
	CHECK(Landing.Speed == doctest::Approx(Speed).epsilon(0.05));
	CHECK(Landing.Impulse == doctest::Approx(3.0f * Speed).epsilon(0.05));
	CHECK(IsNear(Landing.Position, glm::vec3(2.0f, 0.0f, 0.0f), 0.1f));
	CHECK(IsNear(NormalTo(Landing, Ball), glm::vec3(0.0f, 1.0f, 0.0f)));
	CHECK(IsNear(NormalTo(Landing, Fixture.Floor), glm::vec3(0.0f, -1.0f, 0.0f)));
	CHECK(Landing.ColliderA == Landing.EntityA);
	CHECK(Landing.ColliderB == Landing.EntityB);

	// Two that run into each other: equal masses, so each gets half of what a wall would give.
	const FEntity Left = Fixture.MakeBox(glm::vec3(-2.0f, 5.0f, 5.0f), "Left");
	const FEntity Right = Fixture.MakeBox(glm::vec3(2.0f, 5.0f, 5.0f), "Right");
	for (const FEntity Each : {Left, Right})
	{
		Fixture.Body(Each).GravityScale = 0.0f;
		Fixture.Collider(Each).Shape = EColliderShape::Sphere;
		Fixture.Collider(Each).Friction = 0.0f;
	}
	Fixture.Body(Left).LinearVelocity = glm::vec3(3.0f, 0.0f, 0.0f);
	Fixture.Body(Right).LinearVelocity = glm::vec3(-5.0f, 0.0f, 0.0f);
	const FCollisionEvent Crash = Fixture.WaitForHit(Left, Right);
	CHECK(Crash.Speed == doctest::Approx(8.0f).epsilon(0.02));
	CHECK(Crash.Impulse == doctest::Approx(4.0f).epsilon(0.03));
	CHECK(IsNear(NormalTo(Crash, Left), glm::vec3(-1.0f, 0.0f, 0.0f)));
	CHECK(Crash.Position.x == doctest::Approx(-0.5f).epsilon(0.2));
}

TEST_CASE("A hit names the parts that met, and what a character ran into or fell on")
{
	FCompoundFixture Fixture;
	const FEntity Table = Fixture.MakeTable(glm::vec3(0.0f));
	Fixture.StepSeconds(0.5);
	const FEntity Ball = Fixture.MakeBox(glm::vec3(0.0f, 3.0f, 0.0f), "Ball");
	Fixture.Collider(Ball).HalfExtents = glm::vec3(0.2f);
	const FCollisionEvent OnPlate = Fixture.WaitForHit(Table, Ball);
	CHECK(Fixture.NameOf(OnPlate.EntityA == Table ? OnPlate.ColliderA : OnPlate.ColliderB) == "Plate");

	const FEntity Player =
		Fixture.AddCollider("Player", NullEntity, glm::vec3(10.0f, 5.9f, 0.0f), glm::vec3(0.3f, 0.6f, 0.3f));
	Fixture.Collider(Player).Shape = EColliderShape::Capsule;
	Fixture.Scene.GetRegistry().AddComponent<FCharacterComponent>(Player);
	const FCollisionEvent Landing = Fixture.WaitForHit(Player, Fixture.Floor);
	const float Speed = std::sqrt(2.0f * 9.81f * 5.0f);
	CHECK(Landing.Speed == doctest::Approx(Speed).epsilon(0.05));
	CHECK(Landing.Impulse == doctest::Approx(70.0f * Speed).epsilon(0.05));
	CHECK(IsNear(NormalTo(Landing, Player), glm::vec3(0.0f, 1.0f, 0.0f)));
	CHECK(IsNear(Landing.Position, glm::vec3(10.0f, 0.0f, 0.0f), 0.2f));

	// What is thrown at it hits with the speed it has relative to it.
	Fixture.StepSeconds(0.5);
	Fixture.Scene.GetRegistry().GetComponent<FCharacterComponent>(Player).Move = glm::vec3(-3.0f, 0.0f, 0.0f);
	Fixture.StepSeconds(0.2);
	const FEntity Stone = Fixture.MakeBox(Fixture.Transform(Player).Position - glm::vec3(2.0f, 0.0f, 0.0f), "Stone");
	Fixture.Collider(Stone).HalfExtents = glm::vec3(0.1f);
	Fixture.Body(Stone).GravityScale = 0.0f;
	Fixture.Body(Stone).LinearVelocity = glm::vec3(10.0f, 0.0f, 0.0f);
	const FCollisionEvent Throw = Fixture.WaitForHit(Player, Stone);
	CHECK(Throw.Speed == doctest::Approx(13.0f).epsilon(0.05));
	CHECK(NormalTo(Throw, Player).x == doctest::Approx(1.0f).epsilon(0.02));
	CHECK(Throw.Impulse > 9.0f);
}
