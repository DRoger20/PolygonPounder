#include "RenderFixture.h"

// The surface that a line through the scene meets first (FRenderer::Raycast). TestMesh.cpp has the triangles.

namespace
{
constexpr float Far = 100.0f;
const glm::vec4 White(1.0f);
} // namespace

TEST_CASE("A line through the scene meets the closest mesh, wherever and however large it is")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FEntity Table = Fixture.AddBox(glm::vec3(5.0f, 1.0f, 0.0f), glm::vec3(4.0f, 2.0f, 4.0f), White);
	const FEntity Floor = Fixture.AddBox(glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(50.0f, 1.0f, 50.0f), White);
	const glm::vec3 Down(0.0f, -1.0f, 0.0f);
	const FRenderer& Renderer = *Fixture.Renderer;

	const std::optional<FSurfaceHit> OnTable = Renderer.Raycast(Fixture.Scene, {4.0f, 6.0f, 1.0f}, Down, Far);
	REQUIRE(OnTable.has_value());
	CHECK(OnTable->Entity == Table);
	CHECK(glm::distance(OnTable->Position, glm::vec3(4.0f, 2.0f, 1.0f)) < 1e-4f);
	CHECK(glm::distance(OnTable->Normal, glm::vec3(0.0f, 1.0f, 0.0f)) < 1e-5f);
	CHECK(OnTable->Distance == doctest::Approx(4.0f));

	// Distances are in metres, whatever the length of the direction and the size of the mesh.
	const std::optional<FSurfaceHit> OnFloor = Renderer.Raycast(Fixture.Scene, {0.0f, 6.0f, 1.0f}, Down * 7.0f, Far);
	REQUIRE(OnFloor.has_value());
	CHECK(OnFloor->Entity == Floor);
	CHECK(OnFloor->Distance == doctest::Approx(6.0f));
	CHECK_FALSE(Renderer.Raycast(Fixture.Scene, {0.0f, 6.0f, 1.0f}, Down, 5.9f).has_value());

	// Those that are left out are as if they were not there.
	const std::optional<FSurfaceHit> Under =
		Renderer.Raycast(Fixture.Scene, {4.0f, 6.0f, 1.0f}, Down, Far, {&Table, 1});
	REQUIRE(Under.has_value());
	CHECK(Under->Entity == Floor);
	CHECK_FALSE(Renderer.Raycast(Fixture.Scene, {0.0f, 6.0f, 0.0f}, -Down, Far).has_value());
}

TEST_CASE("A line meets turned, mirrored and double sided meshes as they are drawn")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FRenderer& Renderer = *Fixture.Renderer;
	const FEntity Ramp = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(10.0f, 1.0f, 10.0f), White);
	FTransformComponent& Transform = Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Ramp);
	Transform.Rotation = glm::angleAxis(glm::radians(30.0f), glm::vec3(0.0f, 0.0f, 1.0f));
	const glm::vec3 Up = Transform.Rotation * glm::vec3(0.0f, 1.0f, 0.0f);
	const auto Look = [&] { return Renderer.Raycast(Fixture.Scene, Up * 8.0f, -Up, Far); };

	std::optional<FSurfaceHit> Hit = Look();
	REQUIRE(Hit.has_value());
	CHECK(glm::distance(Hit->Position, Up * 0.5f) < 1e-4f);
	CHECK(glm::distance(Hit->Normal, Up) < 1e-5f);

	// Mirrored, its triangles run the other way, but its outside is still its outside.
	Transform.Scale.y = -1.0f;
	Hit = Look();
	REQUIRE(Hit.has_value());
	CHECK(Hit->Distance == doctest::Approx(7.5f));
	CHECK(glm::distance(Hit->Normal, Up) < 1e-5f);

	// From inside, only a double sided one is there.
	CHECK_FALSE(Renderer.Raycast(Fixture.Scene, glm::vec3(0.0f), -Up, Far).has_value());
	Fixture.Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Ramp).bDoubleSided = true;
	Hit = Renderer.Raycast(Fixture.Scene, glm::vec3(0.0f), -Up, Far);
	REQUIRE(Hit.has_value());
	CHECK(Hit->Distance == doctest::Approx(0.5f));
	CHECK(glm::distance(Hit->Normal, Up) < 1e-5f);

	// Without a size, and without a mesh, there is nothing to meet.
	Transform.Scale = glm::vec3(0.0f);
	CHECK_FALSE(Look().has_value());
	Fixture.Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Ramp).MeshId = InvalidMeshId;
	CHECK_FALSE(Look().has_value());
}
