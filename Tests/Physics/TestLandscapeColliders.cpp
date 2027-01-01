#include "PhysicsFixture.h"

#include "../LogCapture.h"

#include "Core/LandscapeTools.h"

#include <glm/gtc/quaternion.hpp>

#include <functional>
#include <limits>

// The ground of landscapes, which Mesh colliders on them have. Tests/TestLandscape.cpp has their data.

namespace
{
std::shared_ptr<const FLandscape> MakeGround(const FLandscapeSize& Size,
											 const std::function<float(float X, float Z)>& GetHeight)
{
	const std::shared_ptr<const FLandscape> Flat = FLandscape::MakeFlat(Size);
	FLandscapePatch Patch = Flat->Read(glm::ivec2(0), Flat->GetNumSamples());
	for (int32 Z = 0; Z < Patch.Count.y; ++Z)
	{
		for (int32 X = 0; X < Patch.Count.x; ++X)
		{
			const glm::vec2 Place = Flat->GetPlace(X, Z);
			Patch.Heights[Patch.GetIndex(X, Z)] = GetHeight(Place.x, Place.y);
		}
	}
	return Flat->With(Patch);
}

float GetHills(float X, float Z)
{
	return 3.0f * std::sin(X * 0.2f) * std::cos(Z * 0.15f);
}

/** A scene whose ground is a landscape. */
struct FGroundFixture
{
	FLandscapeLibrary Library;
	FScene Scene;
	std::unique_ptr<FPhysicsWorld> World;
	FEntity Ground;

	explicit FGroundFixture(std::shared_ptr<const FLandscape> Landscape)
	{
		FPhysicsWorldDesc Desc;
		Desc.Landscapes = Library.GetSource();
		World = FPhysicsWorld::Create(Desc);
		REQUIRE(World != nullptr);
		Ground = Scene.CreateEntity("Ground");
		Scene.GetRegistry().AddComponent<FLandscapeComponent>(Ground).LandscapeId = Library.Add(std::move(Landscape));
		Scene.GetRegistry().AddComponent<FColliderComponent>(Ground).Shape = EColliderShape::Mesh;
	}

	FTransformComponent& Transform(FEntity Entity)
	{
		return Scene.GetRegistry().GetComponent<FTransformComponent>(Entity);
	}
	FLandscapeId GetId() { return Scene.GetRegistry().GetComponent<FLandscapeComponent>(Ground).LandscapeId; }

	FEntity AddBall(const glm::vec3& Position)
	{
		const FEntity Ball = Scene.CreateEntity("Ball");
		Transform(Ball).Position = Position;
		Scene.GetRegistry().AddComponent<FRigidBodyComponent>(Ball).AngularDamping = 0.9f;
		FColliderComponent& Collider = Scene.GetRegistry().AddComponent<FColliderComponent>(Ball);
		Collider.Shape = EColliderShape::Sphere;
		return Ball;
	}

	void Step(int32 Count = 1)
	{
		for (int32 Index = 0; Index < Count; ++Index)
		{
			World->Step(Scene, FixedStep);
		}
	}

	/** The height where a line from high above meets something. */
	std::optional<float> GetHeight(float X, float Z) const
	{
		FRaycastHit Hit;
		const bool bHit = World->Raycast(glm::vec3(X, 500.0f, Z), glm::vec3(0.0f, -1.0f, 0.0f), 1000.0f, Hit);
		return bHit ? std::optional<float>(Hit.Position.y) : std::nullopt;
	}
};
} // namespace

TEST_CASE("The ground of a landscape collides where it is drawn")
{
	// Longer than wide, with an odd number of samples.
	FGroundFixture Fixture(MakeGround({1, 2, 1.0f}, GetHills));
	Fixture.Step();
	const FLandscape& Landscape = *Fixture.Library.Find(Fixture.GetId());
	for (float Z = -63.9f; Z < 64.0f; Z += 7.3f)
	{
		for (float X = -31.9f; X < 32.0f; X += 4.1f)
		{
			CAPTURE(X);
			CAPTURE(Z);
			const std::optional<float> Height = Fixture.GetHeight(X, Z);
			REQUIRE(Height.has_value());
			CHECK(std::abs(*Height - *Landscape.GetHeight(glm::vec2(X, Z))) < 0.01f);
		}
	}
	// There is nothing beside it, where the shape has room for more.
	CHECK_FALSE(Fixture.GetHeight(32.2f, 0.0f).has_value());
	CHECK_FALSE(Fixture.GetHeight(0.0f, 64.2f).has_value());

	FTransformComponent& Transform = Fixture.Transform(Fixture.Ground);
	Transform.Position = glm::vec3(100.0f, 20.0f, 0.0f);
	Transform.Scale = glm::vec3(2.0f, 3.0f, 2.0f);
	Transform.Rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	Fixture.Step();
	CHECK_FALSE(Fixture.GetHeight(-30.0f, 0.0f).has_value());
	const std::optional<float> There =
		FindLandscapeHeight(Fixture.Scene, Fixture.Library, glm::vec3(120.0f, 0.0f, 9.0f));
	REQUIRE(There.has_value());
	REQUIRE(Fixture.GetHeight(120.0f, 9.0f).has_value());
	CHECK(std::abs(*Fixture.GetHeight(120.0f, 9.0f) - *There) < 0.02f);
}

TEST_CASE("Bodies come to rest in the hollows of the ground and characters walk over it")
{
	FGroundFixture Fixture(MakeGround({2, 2, 0.5f}, [](float X, float Z) { return 0.05f * (X * X + Z * Z); }));
	const FEntity Ball = Fixture.AddBall(glm::vec3(4.0f, 3.0f, 0.0f));
	const FEntity Walker = Fixture.Scene.CreateEntity("Walker");
	Fixture.Transform(Walker).Position = glm::vec3(-6.0f, 4.0f, 3.0f);
	Fixture.Scene.GetRegistry().AddComponent<FCharacterComponent>(Walker).Move = glm::vec3(2.0f, 0.0f, 0.0f);
	FColliderComponent& Capsule = Fixture.Scene.GetRegistry().AddComponent<FColliderComponent>(Walker);
	Capsule.Shape = EColliderShape::Capsule;
	Capsule.HalfExtents = glm::vec3(0.35f, 0.55f, 0.35f);
	Fixture.Step(60);
	for (int32 Index = 0; Index < 120; ++Index)
	{
		Fixture.Step();
		CHECK(Fixture.Scene.GetRegistry().GetComponent<FCharacterComponent>(Walker).bOnGround);
	}
	CHECK(Fixture.Transform(Walker).Position.x > -2.0f);
	Fixture.Step(600);
	CHECK(glm::length(Fixture.Transform(Ball).Position - glm::vec3(0.0f, 0.5f, 0.0f)) < 0.3f);
}

TEST_CASE("A ball rolls over flat ground as over a floor, without bumping into the edges of its triangles")
{
	const auto Roll = [](bool bFloor)
	{
		FGroundFixture Fixture(FLandscape::MakeFlat({2, 2, 0.5f}));
		if (bFloor)
		{
			FColliderComponent& Floor = Fixture.Scene.GetRegistry().GetComponent<FColliderComponent>(Fixture.Ground);
			Floor.Shape = EColliderShape::Box;
			Floor.HalfExtents = glm::vec3(50.0f, 1.0f, 50.0f);
			Floor.Offset = glm::vec3(0.0f, -1.0f, 0.0f);
		}
		const FEntity Ball = Fixture.AddBall(glm::vec3(-10.0f, 0.5f, 0.3f));
		FRigidBodyComponent& Body = Fixture.Scene.GetRegistry().GetComponent<FRigidBodyComponent>(Ball);
		Body.LinearVelocity = glm::vec3(8.0f, 0.0f, 1.0f);
		Body.AngularDamping = 0.0f;
		Body.LinearDamping = 0.0f;
		float Highest = 0.0f;
		for (int32 Index = 0; Index < 120; ++Index)
		{
			Fixture.Step();
			Highest = std::max(Highest, Fixture.Transform(Ball).Position.y);
		}
		CHECK(Highest < 0.502f);
		return Fixture.Transform(Ball).Position;
	};
	CHECK(glm::distance(Roll(false), Roll(true)) < 0.05f);
}

TEST_CASE("Ground that changes takes its collision along, and wakes what lies on it")
{
	FGroundFixture Fixture(FLandscape::MakeFlat({1, 1, 1.0f}));
	const FEntity Ball = Fixture.AddBall(glm::vec3(0.0f, 0.5f, 0.0f));
	Fixture.Step(200);
	CHECK(Fixture.Transform(Ball).Position.y == doctest::Approx(0.5f).epsilon(0.05));
	FLandscapeBrush Tool;
	Tool.Tool = ELandscapeTool::Lower;
	Tool.Radius = 8.0f;
	Tool.Amount = 4.0f;
	Fixture.Library.Replace(Fixture.GetId(),
							ApplyLandscapeBrush(*Fixture.Library.Find(Fixture.GetId()), Tool, glm::vec2(0.0f)));
	Fixture.Step(200);
	CHECK(*Fixture.GetHeight(15.0f, 15.0f) == doctest::Approx(0.0f));
	CHECK(Fixture.Transform(Ball).Position.y < -3.0f);

	// Without the landscape there is no ground, and with a mesh of its own the collider is that.
	Fixture.Scene.GetRegistry().GetComponent<FLandscapeComponent>(Fixture.Ground).LandscapeId = InvalidLandscapeId;
	const FScopedLogCapture Log;
	Fixture.Step(60);
	CHECK(Fixture.Transform(Ball).Position.y < -5.0f);
	CHECK(Log.Count("'Ground' has no physics body") == 1);
}

TEST_CASE("Ground that moves or is mirrored has no collision, and says so once")
{
	FGroundFixture Fixture(FLandscape::MakeFlat({1, 1, 1.0f}));
	FRigidBodyComponent& Body = Fixture.Scene.GetRegistry().AddComponent<FRigidBodyComponent>(Fixture.Ground);
	{
		const FScopedLogCapture Log;
		Fixture.Step(3);
		CHECK(Log.Count("can only be a body that does not move") == 1);
		CHECK_FALSE(Fixture.GetHeight(0.0f, 0.0f).has_value());
	}
	Body.Type = EBodyType::Static;
	Fixture.Step();
	CHECK(Fixture.GetHeight(0.0f, 0.0f).has_value());
	{
		const FScopedLogCapture Log;
		Fixture.Transform(Fixture.Ground).Scale.x = -1.0f;
		Fixture.Step();
		CHECK(Log.Count("mirrored") == 1);
		CHECK_FALSE(Fixture.GetHeight(0.0f, 0.0f).has_value());
	}
}
