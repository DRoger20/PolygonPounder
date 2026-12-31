#include "NavigationFixture.h"

#include "Core/MeshData.h"

#include <doctest/doctest.h>

#include <cmath>
#include <limits>
#include <string>
#include <vector>

namespace
{
/** The shortest distance from a path to a point, seen from above. */
float GetDistance(const FNavigationPath& Path, const glm::vec2& Point)
{
	float Closest = std::numeric_limits<float>::max();
	for (size_t Index = 1; Index < Path.Points.size(); ++Index)
	{
		const glm::vec2 A(Path.Points[Index - 1].x, Path.Points[Index - 1].z);
		const glm::vec2 Along = glm::vec2(Path.Points[Index].x, Path.Points[Index].z) - A;
		const float LengthSquared = glm::dot(Along, Along);
		const float T =
			LengthSquared > 0.0f ? glm::clamp(glm::dot(Point - A, Along) / LengthSquared, 0.0f, 1.0f) : 0.0f;
		Closest = std::min(Closest, glm::distance(Point, A + Along * T));
	}
	return Closest;
}
} // namespace

TEST_CASE("On open ground, the way is a straight line")
{
	FNavigationFixture Fixture;
	CHECK_FALSE(Fixture.Navigation->HasNavMesh());
	FNavigationPath Path;
	CHECK_FALSE(Fixture.Navigation->FindPath(glm::vec3(0.0f), glm::vec3(1.0f), Path));

	Fixture.Build();
	CHECK(Fixture.Navigation->HasNavMesh());
	Path = Fixture.FindPath(glm::vec3(-10.0f, 0.0f, -8.0f), glm::vec3(12.0f, 0.0f, 9.0f));
	CHECK_FALSE(Path.bPartial);
	CHECK(IsNear(Path.Points.front(), glm::vec3(-10.0f, 0.0f, -8.0f), 0.1f));
	CHECK(IsNear(Path.Points.back(), glm::vec3(12.0f, 0.0f, 9.0f), 0.1f));
	CHECK(Path.GetLength() == doctest::Approx(std::hypot(22.0f, 17.0f)).epsilon(0.01));
	for (const glm::vec3& Point : Path.Points)
	{
		CHECK(std::abs(Point.y) < 0.1f);
	}

	// Characters stay on the ground: their middle is a radius away from its edge.
	CHECK(Fixture.IsWalkable(glm::vec3(19.5f, 0.0f, 0.0f)));
	CHECK_FALSE(Fixture.IsWalkable(glm::vec3(19.8f, 0.0f, 0.0f)));
	// Points beside it stand for the nearest place on it, those far away for none.
	Path = Fixture.FindPath(glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(21.0f, 0.0f, 0.0f));
	CHECK(Path.Points.back().x == doctest::Approx(19.65f).epsilon(0.01));
	CHECK_FALSE(Fixture.Navigation->FindPath(glm::vec3(0.0f), glm::vec3(30.0f, 0.0f, 0.0f), Path));
	CHECK(Path.Points.empty());
	CHECK_FALSE(Fixture.Navigation->FindPath(glm::vec3(0.0f), glm::vec3(std::nanf("")), Path));
}

TEST_CASE("Flat ground is flat in the nav mesh too, in all of its tiles")
{
	FNavigationFixture Fixture;
	// Buried boxes, with too little room between them and the ground to stand there: each tile starts at another depth.
	std::vector<FEntity> Buried;
	for (int32 Index = 0; Index < 16; ++Index)
	{
		Buried.push_back(Fixture.AddBox(glm::vec3(-15.0f + 10.0f * static_cast<float>(Index % 4),
												  0.0f,
												  -15.0f + 10.0f * static_cast<float>(Index / 4)),
										glm::vec3(1.0f, 1.0f + 0.13f * static_cast<float>(Index), 1.0f)));
	}
	for (const float Radius : {0.35f, 0.4f, 0.5f})
	{
		Fixture.GetBounds().AgentRadius = Radius;
		for (const float Height : {0.0f, 0.05f, 0.25f, 1.0f, 2.5f, -3.1f})
		{
			CAPTURE(Radius);
			CAPTURE(Height);
			Fixture.Transform(Fixture.Ground).Position.y = Height - 0.5f;
			for (const FEntity Box : Buried)
			{
				Fixture.Transform(Box).Position.y = Height - 1.5f - Fixture.Collider(Box).HalfExtents.y;
			}
			Fixture.Build();
			const std::vector<glm::vec3> Surface = Fixture.Navigation->GetSurface();
			REQUIRE_FALSE(Surface.empty());
			const auto [Lowest, Highest] = std::minmax_element(
				Surface.begin(), Surface.end(), [](const glm::vec3& A, const glm::vec3& B) { return A.y < B.y; });
			CHECK(Highest->y - Lowest->y < 0.001f);
			CHECK(std::abs(Lowest->y - Height) < Radius / 12.0f + 0.001f);
		}
	}
}

TEST_CASE("The way leads around walls, and through doors that are wide enough")
{
	FNavigationFixture Fixture;
	// A wall across the ground with a door of 1 m at x = 12, and one of 0.4 m in the middle, which is too narrow.
	Fixture.AddBox(glm::vec3(-10.2f, 1.5f, 0.0f), glm::vec3(19.6f, 3.0f, 0.4f));
	Fixture.AddBox(glm::vec3(5.75f, 1.5f, 0.0f), glm::vec3(11.5f, 3.0f, 0.4f));
	Fixture.AddBox(glm::vec3(16.25f, 1.5f, 0.0f), glm::vec3(7.5f, 3.0f, 0.4f));
	Fixture.Build();
	const glm::vec3 Start(0.0f, 0.0f, -5.0f);
	const glm::vec3 End(0.0f, 0.0f, 5.0f);
	FNavigationPath Path = Fixture.FindPath(Start, End);
	CHECK_FALSE(Path.bPartial);
	CHECK(Path.GetLength() > 24.0f);
	CHECK(GetDistance(Path, glm::vec2(12.0f, 0.0f)) < 0.3f);
	// Its corners leave room for the character beside the ends of the wall.
	CHECK(GetDistance(Path, glm::vec2(11.5f, 0.2f)) > 0.25f);

	// A larger character does not fit, and gets as near as it can.
	Fixture.GetBounds().AgentRadius = 0.6f;
	Fixture.Build();
	CHECK(Fixture.Navigation->GetAgent().Radius == 0.6f);
	Path = Fixture.FindPath(Start, End);
	CHECK(Path.bPartial);
	CHECK(Path.Points.back().z == doctest::Approx(-0.8f).epsilon(0.2));
	CHECK(Path.Points.back().x == doctest::Approx(0.0f).epsilon(0.2));
}

TEST_CASE("There is no way inside of solid things, whatever their shape")
{
	FNavigationFixture Fixture;
	// Large enough to walk around in, if they were hollow.
	const FEntity Box = Fixture.AddBox(glm::vec3(-10.0f, 2.5f, 0.0f), glm::vec3(5.0f));
	const FEntity Ball = Fixture.AddBox(glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(1.0f));
	Fixture.Collider(Ball).Shape = EColliderShape::Sphere;
	Fixture.Collider(Ball).HalfExtents = glm::vec3(4.0f);
	const FEntity Capsule = Fixture.AddBox(glm::vec3(10.0f, 3.0f, 0.0f), glm::vec3(1.0f));
	Fixture.Collider(Capsule).Shape = EColliderShape::Capsule;
	Fixture.Collider(Capsule).HalfExtents = glm::vec3(3.0f, 2.0f, 0.0f);
	Fixture.Build();
	for (const float X : {-10.0f, 0.0f, 10.0f})
	{
		CAPTURE(X);
		CHECK_FALSE(Fixture.IsWalkable(glm::vec3(X, 0.0f, 0.0f)));
		CHECK(Fixture.IsWalkable(glm::vec3(X, 0.0f, 6.0f)));
	}
	CHECK(Fixture.IsWalkable(glm::vec3(-10.0f, 5.0f, 0.0f)));
	// The top of the ball is flat enough to stand on, its sides are not.
	CHECK(Fixture.IsWalkable(glm::vec3(0.0f, 4.0f, 0.0f)));
	CHECK_FALSE(Fixture.IsWalkable(glm::vec3(3.8f, 1.2f, 0.0f)));

	// Turned by 45 degrees, the box reaches farther along X.
	CHECK(Fixture.IsWalkable(glm::vec3(-6.8f, 0.0f, 0.0f)));
	Fixture.Transform(Box).Rotation = glm::angleAxis(glm::radians(45.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	Fixture.Build();
	CHECK_FALSE(Fixture.IsWalkable(glm::vec3(-6.8f, 0.0f, 0.0f)));
	CHECK(Fixture.IsWalkable(glm::vec3(-7.8f, 0.0f, 2.8f)));
}

TEST_CASE("The way leads over steps and slopes that a character can take, and under what is high enough")
{
	FNavigationFixture Fixture;
	const auto Reaches = [&Fixture](const glm::vec3& End)
	{ return !Fixture.FindPath(glm::vec3(0.0f, 0.0f, 15.0f), End).bPartial; };

	const FEntity Step = Fixture.AddBox(glm::vec3(-12.0f, 0.15f, 0.0f), glm::vec3(4.0f, 0.3f, 4.0f));
	// A platform 2 m high with a ramp up to it.
	Fixture.AddBox(glm::vec3(0.0f, 1.0f, -10.0f), glm::vec3(6.0f, 2.0f, 6.0f));
	const FEntity Ramp = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(3.0f, 0.2f, 1.0f));
	const auto SetSlope = [&](float Degrees)
	{
		const float Length = 2.0f / std::sin(glm::radians(Degrees));
		const float Run = 2.0f / std::tan(glm::radians(Degrees));
		Fixture.Collider(Ramp).HalfExtents.z = Length * 0.5f;
		Fixture.Transform(Ramp).Rotation = glm::angleAxis(glm::radians(Degrees), glm::vec3(1.0f, 0.0f, 0.0f));
		Fixture.Transform(Ramp).Position = glm::vec3(0.0f, 0.95f, -7.0f + Run * 0.5f);
	};
	const FEntity Ceiling = Fixture.AddBox(glm::vec3(12.0f, 2.2f, 0.0f), glm::vec3(6.0f, 0.2f, 6.0f));
	SetSlope(30.0f);
	Fixture.Build();
	CHECK(Reaches(glm::vec3(-12.0f, 0.3f, 0.0f)));
	CHECK(Reaches(glm::vec3(0.0f, 2.0f, -10.0f)));
	CHECK(Fixture.FindPath(glm::vec3(0.0f, 0.0f, 15.0f), glm::vec3(0.0f, 2.0f, -10.0f)).Points.back().y ==
		  doctest::Approx(2.0f).epsilon(0.05));
	CHECK(Fixture.IsWalkable(glm::vec3(12.0f, 0.0f, 0.0f)));

	// Too high, too steep and too low.
	Fixture.Transform(Step).Position.y = 0.25f;
	Fixture.Collider(Step).HalfExtents.y = 0.25f;
	SetSlope(60.0f);
	Fixture.Transform(Ceiling).Position.y = 1.7f;
	Fixture.Build();
	CHECK_FALSE(Reaches(glm::vec3(-12.0f, 0.5f, 0.0f)));
	CHECK_FALSE(Reaches(glm::vec3(0.0f, 2.0f, -10.0f)));
	CHECK_FALSE(Fixture.IsWalkable(glm::vec3(12.0f, 0.0f, 0.0f)));

	// For a character that is up to it.
	Fixture.GetBounds().StepHeight = 0.5f;
	Fixture.GetBounds().MaxSlope = 65.0f;
	Fixture.GetBounds().AgentHeight = 1.5f;
	Fixture.Build();
	CHECK(Reaches(glm::vec3(-12.0f, 0.5f, 0.0f)));
	CHECK(Reaches(glm::vec3(0.0f, 2.0f, -10.0f)));
	CHECK(Fixture.IsWalkable(glm::vec3(12.0f, 0.0f, 0.0f)));
}

TEST_CASE("The nav mesh follows the scene as things come, move and go")
{
	FNavigationFixture Fixture;
	Fixture.Build();
	const glm::vec3 Start(-5.0f, 0.0f, 0.0f);
	const glm::vec3 End(5.0f, 0.0f, 0.0f);
	CHECK(Fixture.FindPath(Start, End).GetLength() < 10.2f);
	uint64 LastBuild = Fixture.Navigation->GetBuildCount();
	Fixture.Build();
	CHECK(Fixture.Navigation->GetBuildCount() == LastBuild);

	const FEntity Wall = Fixture.AddBox(glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.5f, 2.0f, 10.0f));
	// It is noticed at the next look, and only the tiles around it are made again.
	Fixture.Navigation->Update(Fixture.Scene, 0.1);
	CHECK(Fixture.Navigation->GetBuildCount() == LastBuild);
	Fixture.Build();
	CHECK(Fixture.Navigation->GetBuildCount() > LastBuild);
	CHECK(Fixture.FindPath(Start, End).GetLength() > 14.0f);

	Fixture.Transform(Wall).Position.z = 12.0f;
	Fixture.Build();
	CHECK(Fixture.FindPath(Start, End).GetLength() < 10.2f);
	CHECK(Fixture.FindPath(Start + glm::vec3(0.0f, 0.0f, 10.0f), End + glm::vec3(0.0f, 0.0f, 10.0f)).GetLength() >
		  10.5f);

	Fixture.Scene.DestroyEntity(Wall);
	Fixture.Build();
	CHECK(Fixture.FindPath(Start + glm::vec3(0.0f, 0.0f, 10.0f), End + glm::vec3(0.0f, 0.0f, 10.0f)).GetLength() <
		  10.2f);

	// Without a box, there is no nav mesh, and with one there is again.
	Fixture.Scene.GetRegistry().RemoveComponent<FNavMeshBoundsComponent>(Fixture.Bounds);
	Fixture.Build();
	CHECK_FALSE(Fixture.Navigation->HasNavMesh());
	CHECK(Fixture.Navigation->GetSurface().empty());
	Fixture.Scene.GetRegistry().AddComponent<FNavMeshBoundsComponent>(Fixture.Bounds).Size = glm::vec3(10.0f);
	Fixture.Build();
	CHECK(Fixture.IsWalkable(glm::vec3(4.8f, 0.0f, 0.0f)));
	CHECK_FALSE(Fixture.IsWalkable(glm::vec3(5.3f, 0.0f, 0.0f)));
}

TEST_CASE("Only what is solid and stays where it is has a say in the nav mesh")
{
	FNavigationFixture Fixture;
	FRegistry& Registry = Fixture.Scene.GetRegistry();
	const FEntity Trigger = Fixture.AddBox(glm::vec3(-9.0f, 1.0f, 0.0f), glm::vec3(2.0f));
	Fixture.Collider(Trigger).bIsTrigger = true;
	const FEntity Crate = Fixture.AddBox(glm::vec3(-6.0f, 1.0f, 0.0f), glm::vec3(2.0f));
	Registry.AddComponent<FRigidBodyComponent>(Crate).Type = EBodyType::Dynamic;
	const FEntity Lift = Fixture.AddBox(glm::vec3(-3.0f, 1.0f, 0.0f), glm::vec3(2.0f));
	Registry.AddComponent<FRigidBodyComponent>(Lift).Type = EBodyType::Kinematic;
	const FEntity Person = Fixture.AddBox(glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(2.0f));
	Registry.AddComponent<FCharacterComponent>(Person);
	const FEntity Hat = Fixture.AddBox(glm::vec3(3.0f, 0.0f, 0.0f), glm::vec3(2.0f));
	REQUIRE(Fixture.Scene.SetParent(Hat, Person));
	const FEntity CameraWall = Fixture.AddBox(glm::vec3(6.0f, 1.0f, 0.0f), glm::vec3(2.0f));
	Fixture.Collider(CameraWall).bAffectsNavigation = false;
	const FEntity Wall = Fixture.AddBox(glm::vec3(9.0f, 1.0f, 0.0f), glm::vec3(2.0f));
	Registry.AddComponent<FRigidBodyComponent>(Wall).Type = EBodyType::Static;
	Fixture.Build();
	for (const float X : {-9.0f, -6.0f, -3.0f, 0.0f, 3.0f, 6.0f})
	{
		CAPTURE(X);
		CHECK(Fixture.IsWalkable(glm::vec3(X, 0.0f, 0.0f)));
	}
	CHECK_FALSE(Fixture.IsWalkable(glm::vec3(9.0f, 0.0f, 0.0f)));

	Fixture.Collider(CameraWall).bAffectsNavigation = true;
	Fixture.Build();
	CHECK_FALSE(Fixture.IsWalkable(glm::vec3(6.0f, 0.0f, 0.0f)));
}

TEST_CASE("The triangles of a mesh are ground, walls and ceilings, with room inside")
{
	// A house as a level editor makes it: a floor above another, as one mesh, with a hole in the upper one.
	FMeshGeometry House;
	const auto AddQuad = [&House](const glm::vec3& A, const glm::vec3& B, const glm::vec3& C, const glm::vec3& D)
	{
		const uint32 First = static_cast<uint32>(House.Positions.size());
		House.Positions.insert(House.Positions.end(), {A, B, C, D});
		House.Indices.insert(House.Indices.end(), {First, First + 1, First + 2, First, First + 2, First + 3});
	};
	const auto AddFloor = [&AddQuad](float MinX, float MaxX, float MinZ, float MaxZ, float MinY, float MaxY)
	{ AddQuad({MinX, MinY, MaxZ}, {MaxX, MinY, MaxZ}, {MaxX, MaxY, MinZ}, {MinX, MaxY, MinZ}); };
	AddFloor(-6.0f, 6.0f, -6.0f, 6.0f, 0.0f, 0.0f);
	AddFloor(-6.0f, 3.0f, -6.0f, 6.0f, 3.0f, 3.0f);
	// Stairs, along the side where the upper floor is open.
	AddFloor(3.0f, 6.0f, -3.0f, 5.0f, 0.0f, 3.0f);
	AddFloor(3.0f, 6.0f, -6.0f, -3.0f, 3.0f, 3.0f);

	FNavigationFixture Fixture([&House](uint32) { return &House; });
	Fixture.Scene.DestroyEntity(Fixture.Ground);
	const FEntity Entity = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(1.0f));
	Fixture.Collider(Entity).Shape = EColliderShape::Mesh;
	Fixture.Collider(Entity).MeshId = 1;
	Fixture.Build();
	CHECK(Fixture.IsWalkable(glm::vec3(0.0f, 0.0f, 0.0f)));
	CHECK(Fixture.IsWalkable(glm::vec3(0.0f, 3.0f, 0.0f)));
	const FNavigationPath Path = Fixture.FindPath(glm::vec3(-4.0f, 0.0f, 0.0f), glm::vec3(-4.0f, 3.0f, 0.0f));
	CHECK_FALSE(Path.bPartial);
	CHECK(Path.Points.front().y == doctest::Approx(0.0f).epsilon(0.1));
	CHECK(Path.Points.back().y == doctest::Approx(3.0f).epsilon(0.05));
	CHECK(Path.GetLength() > 20.0f);

	// Its hull is a solid block.
	Fixture.Collider(Entity).Shape = EColliderShape::ConvexHull;
	Fixture.Build();
	CHECK_FALSE(Fixture.IsWalkable(glm::vec3(0.0f, 0.0f, 0.0f)));
	// A mesh that is not there is no obstacle.
	Fixture.Scene.GetRegistry().RemoveComponent<FColliderComponent>(Entity);
	Fixture.Build();
	CHECK_FALSE(Fixture.Navigation->HasNavMesh());
}

TEST_CASE("Walking straight ends at walls and edges")
{
	FNavigationFixture Fixture;
	Fixture.AddBox(glm::vec3(5.0f, 1.0f, 0.0f), glm::vec3(1.0f, 2.0f, 10.0f));
	Fixture.Build();
	const INavigationSystem& Navigation = *Fixture.Navigation;
	glm::vec3 Hit;
	CHECK_FALSE(Navigation.NavigationRaycast(glm::vec3(0.0f), glm::vec3(3.0f, 0.0f, 2.0f), Hit));
	CHECK(IsNear(Hit, glm::vec3(3.0f, 0.0f, 2.0f), 0.1f));
	CHECK(Navigation.NavigationRaycast(glm::vec3(0.0f), glm::vec3(10.0f, 0.0f, 0.0f), Hit));
	CHECK(IsNear(Hit, glm::vec3(4.15f, 0.0f, 0.0f), 0.15f));
	CHECK(Navigation.NavigationRaycast(glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, 100.0f), Hit));
	CHECK(IsNear(Hit, glm::vec3(0.0f, 0.0f, 19.65f), 0.15f));
	CHECK(Navigation.NavigationRaycast(glm::vec3(100.0f), glm::vec3(0.0f), Hit));
	CHECK(Hit == glm::vec3(100.0f));
}

TEST_CASE("Random places can be walked to, and are the same for the same seed")
{
	FNavigationFixture Fixture;
	// An island nobody gets to, inside of the circle.
	Fixture.AddBox(glm::vec3(3.0f, 1.0f, 0.0f), glm::vec3(3.0f, 2.0f, 3.0f));
	Fixture.Build();
	std::vector<glm::vec3> Places;
	bool bLeft = false;
	bool bRight = false;
	for (int32 Index = 0; Index < 200; ++Index)
	{
		glm::vec3& Place = Places.emplace_back();
		REQUIRE(Fixture.Navigation->GetRandomReachablePointInRadius(glm::vec3(0.0f), 6.0f, Place));
		CHECK(glm::length(glm::vec2(Place.x, Place.z)) <= 6.01f);
		CHECK(Place.y < 0.2f);
		CHECK(Fixture.IsWalkable(Place));
		bLeft = bLeft || Place.x < -3.0f;
		bRight = bRight || Place.x > 3.0f;
	}
	CHECK(bLeft);
	CHECK(bRight);
	glm::vec3 Place;
	CHECK(Fixture.Navigation->GetRandomReachablePointInRadius(glm::vec3(1.0f, 0.0f, -5.0f), 0.0f, Place));
	CHECK(IsNear(Place, glm::vec3(1.0f, 0.0f, -5.0f), 0.1f));
	CHECK_FALSE(Fixture.Navigation->GetRandomReachablePointInRadius(glm::vec3(0.0f), -1.0f, Place));
	CHECK_FALSE(Fixture.Navigation->GetRandomReachablePointInRadius(glm::vec3(100.0f), 6.0f, Place));

	bool bFar = false;
	for (int32 Index = 0; Index < 50; ++Index)
	{
		REQUIRE(Fixture.Navigation->GetRandomPoint(Place));
		CHECK(Fixture.IsWalkable(Place));
		bFar = bFar || glm::length(Place) > 12.0f;
	}
	CHECK(bFar);

	FNavigationFixture Again;
	CHECK_FALSE(Again.Navigation->GetRandomPoint(Place));
	Again.AddBox(glm::vec3(3.0f, 1.0f, 0.0f), glm::vec3(3.0f, 2.0f, 3.0f));
	Again.Build();
	for (const glm::vec3& Expected : Places)
	{
		REQUIRE(Again.Navigation->GetRandomReachablePointInRadius(glm::vec3(0.0f), 6.0f, Place));
		CHECK(Place == Expected);
	}
}

TEST_CASE("A nav mesh made by several threads is the same")
{
	const auto Fill = [](FNavigationFixture& Fixture)
	{
		for (int32 Index = 0; Index < 40; ++Index)
		{
			const float Angle = static_cast<float>(Index) * 2.4f;
			const float Distance = 2.0f + static_cast<float>(Index) * 0.4f;
			Fixture.AddBox(glm::vec3(std::cos(Angle) * Distance, 0.5f, std::sin(Angle) * Distance), glm::vec3(1.0f));
		}
		Fixture.Build();
	};
	FNavigationFixture Alone;
	Fill(Alone);
	FNavigationFixture Together({}, 4);
	Fill(Together);
	const std::vector<glm::vec3> Surface = Alone.Navigation->GetSurface();
	CHECK(Surface == Together.Navigation->GetSurface());

	// It faces up, and covers the ground but for the boxes and what is too near to them and to the edge.
	REQUIRE_FALSE(Surface.empty());
	REQUIRE(Surface.size() % 3 == 0);
	float Area = 0.0f;
	for (size_t Index = 0; Index < Surface.size(); Index += 3)
	{
		const glm::vec3 Normal =
			glm::cross(Surface[Index + 1] - Surface[Index], Surface[Index + 2] - Surface[Index]) * 0.5f;
		CHECK(Normal.y >= 0.0f);
		Area += Normal.y;
	}
	CHECK(Area > 39.3f * 39.3f - 40.0f * 4.0f);
	CHECK(Area < 39.4f * 39.4f - 40.0f * 1.0f);
}

TEST_CASE("Boxes that make no sense are reported, and the others are used")
{
	FNavigationFixture Fixture;
	FRegistry& Registry = Fixture.Scene.GetRegistry();
	FWarningCapture Log;
	const FEntity Second = Fixture.Scene.CreateEntity("Second");
	FNavMeshBoundsComponent& Box = Registry.AddComponent<FNavMeshBoundsComponent>(Second);
	for (const float Wrong : {0.0f, std::nanf(""), std::numeric_limits<float>::infinity()})
	{
		CAPTURE(Wrong);
		Box.Size.x = Wrong;
		Fixture.Build();
		CHECK(Fixture.Navigation->HasNavMesh());
	}
	CHECK(Log.TakeOnly("The NavMeshBounds of 'Second' is no box with an inside"));

	// Two boxes make one nav mesh. This one is turned, and beside the other.
	Fixture.GetBounds().Size = glm::vec3(10.0f);
	Box.Size = glm::vec3(8.0f, 4.0f, 8.0f);
	Fixture.Transform(Second).Position = glm::vec3(8.0f, 0.0f, 0.0f);
	Fixture.Transform(Second).Rotation = glm::angleAxis(glm::radians(45.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	Fixture.Build();
	CHECK(Log.Messages.empty());
	CHECK_FALSE(Fixture.FindPath(glm::vec3(-4.0f, 0.0f, 0.0f), glm::vec3(13.0f, 0.0f, 0.0f)).bPartial);
	CHECK_FALSE(Fixture.IsWalkable(glm::vec3(12.0f, 0.0f, 3.0f)));
	Box.AgentRadius = 1.0f;
	Fixture.Build();
	CHECK(Log.TakeOnly("The NavMeshBounds of 'Second' is for another character than the scene's first"));
	CHECK(Fixture.Navigation->GetAgent().Radius == 0.35f);

	Box.Size = glm::vec3(1e6f);
	Fixture.Build();
	CHECK(Log.TakeOnly("The scene's NavMeshBounds are too large"));
	CHECK_FALSE(Fixture.Navigation->HasNavMesh());
	Registry.RemoveComponent<FNavMeshBoundsComponent>(Second);
	Fixture.Transform(Fixture.Bounds).Position.y = 50.0f;
	Fixture.Build();
	CHECK(Log.TakeOnly("have no ground in them"));
	CHECK_FALSE(Fixture.Navigation->HasNavMesh());
}
