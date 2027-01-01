#include "NavigationFixture.h"

#include "Core/LandscapeTools.h"

#include <algorithm>

// Ways over the ground of landscapes.

namespace
{
/** A box where characters find their way, 40 m on each side, over the middle of a landscape of 256 m. */
struct FGroundNavigation
{
	FLandscapeLibrary Library;
	FScene Scene;
	std::unique_ptr<FNavigationSystem> Navigation;
	FEntity Ground;
	FEntity Bounds;
	FLandscapeId Landscape = Library.Add(FLandscape::MakeFlat({4, 4, 1.0f}));

	FGroundNavigation()
	{
		FNavigationDesc Desc;
		Desc.Surfaces = MakeColliderSurfaceSource({});
		Desc.Landscapes = Library.GetSource();
		Navigation = std::make_unique<FNavigationSystem>(std::move(Desc));
		Ground = Scene.CreateEntity("Ground");
		Scene.GetRegistry().AddComponent<FLandscapeComponent>(Ground).LandscapeId = Landscape;
		Scene.GetRegistry().AddComponent<FColliderComponent>(Ground).Shape = EColliderShape::Mesh;
		Bounds = Scene.CreateEntity("Bounds");
		Scene.GetRegistry().AddComponent<FNavMeshBoundsComponent>(Bounds).Size = glm::vec3(40.0f, 60.0f, 40.0f);
	}

	void Sculpt(ELandscapeTool Tool, const glm::vec2& Place, float Radius, float Amount)
	{
		FLandscapeBrush Brush;
		Brush.Tool = Tool;
		Brush.Radius = Radius;
		Brush.Falloff = 0.2f;
		Brush.Amount = Amount;
		Library.Replace(Landscape, ApplyLandscapeBrush(*Library.Find(Landscape), Brush, Place));
	}

	FNavigationPath FindPath(const glm::vec3& Start, const glm::vec3& End) const
	{
		FNavigationPath Path;
		REQUIRE(Navigation->FindPath(Start, End, Path));
		return Path;
	}
	bool IsOnNavMesh(const glm::vec3& Point) const
	{
		glm::vec3 Location;
		return Navigation->ProjectPointToNavigation(Point, Location, glm::vec3(0.3f, 1.0f, 0.3f));
	}
};
} // namespace

TEST_CASE("There is a nav mesh on the ground of a landscape, in the boxes only")
{
	FGroundNavigation Fixture;
	Fixture.Navigation->UpdateNow(Fixture.Scene);
	REQUIRE(Fixture.Navigation->HasNavMesh());
	CHECK(Fixture.IsOnNavMesh(glm::vec3(0.0f)));
	CHECK(Fixture.IsOnNavMesh(glm::vec3(19.0f, 0.0f, -19.0f)));
	CHECK_FALSE(Fixture.IsOnNavMesh(glm::vec3(21.0f, 0.0f, 0.0f)));
	CHECK(Fixture.FindPath(glm::vec3(-15.0f, 0.0f, 0.0f), glm::vec3(15.0f, 0.0f, 1.0f)).Points.size() == 2);

	// Of more than one landscape tile, moved, turned and scaled.
	FTransformComponent& Transform = Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Fixture.Ground);
	Transform.Position = glm::vec3(50.0f, 5.0f, 0.0f);
	Transform.Scale = glm::vec3(2.0f, 1.0f, 0.5f);
	Fixture.Navigation->UpdateNow(Fixture.Scene);
	CHECK(Fixture.IsOnNavMesh(glm::vec3(0.0f, 5.0f, 0.0f)));
	CHECK_FALSE(Fixture.IsOnNavMesh(glm::vec3(0.0f)));
	// Physics has no mirrored ground, so nobody can walk there.
	Transform.Scale.x = -2.0f;
	Fixture.Navigation->UpdateNow(Fixture.Scene);
	CHECK_FALSE(Fixture.IsOnNavMesh(glm::vec3(0.0f, 5.0f, 0.0f)));
}

TEST_CASE("Ways lead around hills that are too steep, as soon as they are there")
{
	FGroundNavigation Fixture;
	Fixture.Navigation->UpdateNow(Fixture.Scene);
	const uint64 NumBuilds = Fixture.Navigation->GetBuildCount();
	Fixture.Sculpt(ELandscapeTool::Raise, glm::vec2(0.0f, 1.0f), 5.0f, 15.0f);
	Fixture.Navigation->UpdateNow(Fixture.Scene);
	CHECK(Fixture.Navigation->GetBuildCount() > NumBuilds);
	const FNavigationPath Path = Fixture.FindPath(glm::vec3(-15.0f, 0.0f, 0.0f), glm::vec3(15.0f, 0.0f, 0.0f));
	CHECK_FALSE(Path.bPartial);
	CHECK(Path.Points.size() > 2);
	CHECK(std::any_of(Path.Points.begin(),
					  Path.Points.end(),
					  [](const glm::vec3& Point)
					  { return std::abs(Point.x) < 6.0f && std::abs(Point.z - 1.0f) > 4.0f; }));

	// A gentle one is no obstacle.
	Fixture.Library.Replace(Fixture.Landscape, FLandscape::MakeFlat({4, 4, 1.0f}));
	Fixture.Sculpt(ELandscapeTool::Raise, glm::vec2(0.0f), 12.0f, 2.0f);
	Fixture.Navigation->UpdateNow(Fixture.Scene);
	CHECK(Fixture.IsOnNavMesh(glm::vec3(0.0f, 2.0f, 0.0f)));

	// What changes far from the boxes makes nothing anew.
	const uint64 NumBefore = Fixture.Navigation->GetBuildCount();
	Fixture.Sculpt(ELandscapeTool::Raise, glm::vec2(100.0f), 5.0f, 15.0f);
	Fixture.Navigation->UpdateNow(Fixture.Scene);
	CHECK(Fixture.Navigation->GetBuildCount() == NumBefore);

	Fixture.Scene.DestroyEntity(Fixture.Ground);
	Fixture.Navigation->UpdateNow(Fixture.Scene);
	CHECK_FALSE(Fixture.IsOnNavMesh(glm::vec3(0.0f, 2.0f, 0.0f)));
}
