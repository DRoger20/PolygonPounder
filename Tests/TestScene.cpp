#include <doctest/doctest.h>

#include "Core/Scene.h"

#include <cmath>
#include <limits>

namespace
{
bool NearlyEqual(const glm::vec3& A, const glm::vec3& B)
{
	return glm::length(A - B) < 1e-4f;
}
} // namespace

TEST_CASE("Scene entities get the standard components")
{
	FScene Scene;
	const FEntity E = Scene.CreateEntity("Player");

	CHECK(Scene.GetRegistry().GetComponent<FNameComponent>(E).Name == "Player");
	CHECK(Scene.GetRegistry().HasComponent<FTransformComponent>(E));
	CHECK(Scene.GetRegistry().HasComponent<FHierarchyComponent>(E));
	CHECK(Scene.GetParent(E).IsNull());
	CHECK(Scene.GetChildren(E).empty());
}

TEST_CASE("Scene parenting maintains both directions")
{
	FScene Scene;
	const FEntity Parent = Scene.CreateEntity("Parent");
	const FEntity ChildA = Scene.CreateEntity("A");
	const FEntity ChildB = Scene.CreateEntity("B");

	CHECK(Scene.SetParent(ChildA, Parent));
	CHECK(Scene.SetParent(ChildB, Parent));
	CHECK(Scene.GetParent(ChildA) == Parent);
	REQUIRE(Scene.GetChildren(Parent).size() == 2);

	CHECK(Scene.SetParent(ChildA, NullEntity));
	CHECK(Scene.GetParent(ChildA).IsNull());
	REQUIRE(Scene.GetChildren(Parent).size() == 1);
	CHECK(Scene.GetChildren(Parent)[0] == ChildB);

	CHECK(Scene.SetParent(ChildB, Parent)); // Re-parenting to the same parent is a harmless success.
	CHECK(Scene.GetChildren(Parent).size() == 1);
}

TEST_CASE("Scene rejects hierarchy cycles and invalid parents")
{
	FScene Scene;
	const FEntity A = Scene.CreateEntity("A");
	const FEntity B = Scene.CreateEntity("B");
	const FEntity C = Scene.CreateEntity("C");
	Scene.SetParent(B, A);
	Scene.SetParent(C, B);

	CHECK_FALSE(Scene.SetParent(A, A));
	CHECK_FALSE(Scene.SetParent(A, C));
	CHECK(Scene.GetParent(A).IsNull());
	CHECK(Scene.IsAncestorOf(A, C));
	CHECK_FALSE(Scene.IsAncestorOf(C, A));

	const FEntity Dead = Scene.CreateEntity("Dead");
	Scene.DestroyEntity(Dead);
	CHECK_FALSE(Scene.SetParent(A, Dead));
	CHECK_FALSE(Scene.SetParent(Dead, A));
}

TEST_CASE("Scene destroys children recursively and detaches from the parent")
{
	FScene Scene;
	const FEntity Root = Scene.CreateEntity("Root");
	const FEntity Mid = Scene.CreateEntity("Mid");
	const FEntity Leaf = Scene.CreateEntity("Leaf");
	const FEntity Sibling = Scene.CreateEntity("Sibling");
	Scene.SetParent(Mid, Root);
	Scene.SetParent(Leaf, Mid);
	Scene.SetParent(Sibling, Root);

	Scene.DestroyEntity(Mid);

	CHECK_FALSE(Scene.GetRegistry().IsValid(Mid));
	CHECK_FALSE(Scene.GetRegistry().IsValid(Leaf));
	CHECK(Scene.GetRegistry().IsValid(Sibling));
	REQUIRE(Scene.GetChildren(Root).size() == 1);
	CHECK(Scene.GetChildren(Root)[0] == Sibling);
	CHECK(Scene.GetRegistry().Num() == 2);
}

TEST_CASE("World matrix composes parent transforms")
{
	FScene Scene;
	const FEntity Parent = Scene.CreateEntity("Parent");
	const FEntity Child = Scene.CreateEntity("Child");
	Scene.SetParent(Child, Parent);

	FTransformComponent& ParentTransform = Scene.GetRegistry().GetComponent<FTransformComponent>(Parent);
	ParentTransform.Position = glm::vec3(10.0f, 0.0f, 0.0f);
	ParentTransform.Scale = glm::vec3(2.0f);
	Scene.GetRegistry().GetComponent<FTransformComponent>(Child).Position = glm::vec3(1.0f, 0.0f, 0.0f);

	const glm::mat4 World = Scene.GetWorldMatrix(Child);
	CHECK(NearlyEqual(glm::vec3(World[3]), glm::vec3(12.0f, 0.0f, 0.0f)));
	CHECK(NearlyEqual(glm::vec3(World * glm::vec4(0.0f, 1.0f, 0.0f, 0.0f)), glm::vec3(0.0f, 2.0f, 0.0f)));
}

TEST_CASE("Local matrix applies scale, rotation, then translation")
{
	FTransformComponent Transform;
	Transform.Position = glm::vec3(1.0f, 2.0f, 3.0f);
	Transform.Rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 0.0f, 1.0f));
	Transform.Scale = glm::vec3(2.0f, 1.0f, 1.0f);

	const glm::vec4 Result = Transform.GetLocalMatrix() * glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
	CHECK(NearlyEqual(glm::vec3(Result), glm::vec3(1.0f, 4.0f, 3.0f)));
}

TEST_CASE("A transform is recovered from its matrix")
{
	FTransformComponent Transform;
	Transform.Position = glm::vec3(1.0f, -2.0f, 3.0f);
	Transform.Rotation = glm::normalize(glm::angleAxis(0.7f, glm::normalize(glm::vec3(1.0f, 2.0f, -0.5f))));
	Transform.Scale = glm::vec3(2.0f, 0.5f, 3.0f);
	const std::optional<FTransformComponent> Recovered = FTransformComponent::FromMatrix(Transform.GetLocalMatrix());
	REQUIRE(Recovered.has_value());
	CHECK(NearlyEqual(Recovered->Position, Transform.Position));
	CHECK(NearlyEqual(Recovered->Scale, Transform.Scale));
	CHECK(std::abs(glm::dot(Recovered->Rotation, Transform.Rotation)) == doctest::Approx(1.0f));

	// A mirror comes back as negative scales that rebuild the same matrix.
	Transform.Scale = glm::vec3(-1.0f, 1.0f, 1.0f);
	const std::optional<FTransformComponent> Mirrored = FTransformComponent::FromMatrix(Transform.GetLocalMatrix());
	REQUIRE(Mirrored.has_value());
	const glm::mat4 Rebuilt = Mirrored->GetLocalMatrix();
	const glm::mat4 Expected = Transform.GetLocalMatrix();
	for (int32 Column = 0; Column < 4; ++Column)
	{
		CHECK(NearlyEqual(glm::vec3(Rebuilt[Column]), glm::vec3(Expected[Column])));
	}
}

TEST_CASE("Recovering a transform drops shear and refuses unusable matrices")
{
	// A rotated child under a non-uniformly scaled parent is sheared in world space.
	FTransformComponent Parent;
	Parent.Scale = glm::vec3(3.0f, 1.0f, 1.0f);
	FTransformComponent Child;
	Child.Rotation = glm::angleAxis(glm::radians(45.0f), glm::vec3(0.0f, 0.0f, 1.0f));
	const glm::mat4 Sheared = Parent.GetLocalMatrix() * Child.GetLocalMatrix();
	const std::optional<FTransformComponent> Recovered = FTransformComponent::FromMatrix(Sheared);
	REQUIRE(Recovered.has_value());
	// The first axis is kept exactly; the result is a proper rotation.
	CHECK(NearlyEqual(glm::vec3(Recovered->GetLocalMatrix()[0]), glm::vec3(Sheared[0])));
	CHECK(glm::length(
			  glm::vec4(Recovered->Rotation.x, Recovered->Rotation.y, Recovered->Rotation.z, Recovered->Rotation.w)) ==
		  doctest::Approx(1.0f));

	glm::mat4 Flat(1.0f);
	Flat[1] = glm::vec4(0.0f);
	CHECK_FALSE(FTransformComponent::FromMatrix(Flat).has_value());
	glm::mat4 Degenerate(1.0f);
	Degenerate[2] = Degenerate[0];
	CHECK_FALSE(FTransformComponent::FromMatrix(Degenerate).has_value());
	glm::mat4 NotFinite(1.0f);
	NotFinite[3][0] = std::numeric_limits<float>::infinity();
	CHECK_FALSE(FTransformComponent::FromMatrix(NotFinite).has_value());
	glm::mat4 Projective(1.0f);
	Projective[2][3] = -1.0f;
	CHECK_FALSE(FTransformComponent::FromMatrix(Projective).has_value());
}

TEST_CASE("Scene finds entities by name")
{
	FScene Scene;
	Scene.CreateEntity("Alpha");
	const FEntity Beta = Scene.CreateEntity("Beta");

	CHECK(Scene.FindEntityByName("Beta") == Beta);
	CHECK(Scene.FindEntityByName("Missing").IsNull());

	const FScene& ConstScene = Scene;
	CHECK(ConstScene.FindEntityByName("Beta") == Beta);
}

TEST_CASE("The scene is seen through its active camera while it has one, else its first camera")
{
	FScene Scene;
	CHECK(Scene.FindViewCamera().IsNull());
	const FEntity Plain = Scene.CreateEntity("Plain");
	const FEntity First = Scene.CreateEntity("First");
	const FEntity Second = Scene.CreateEntity("Second");
	Scene.GetRegistry().AddComponent<FCameraComponent>(First);
	Scene.GetRegistry().AddComponent<FCameraComponent>(Second);
	CHECK(Scene.GetActiveCamera().IsNull());
	CHECK(Scene.FindViewCamera() == First);

	Scene.SetActiveCamera(Second);
	CHECK(Scene.GetActiveCamera() == Second);
	CHECK(Scene.FindViewCamera() == Second);

	// An active camera that is no camera, or is gone, counts as none.
	Scene.SetActiveCamera(Plain);
	CHECK(Scene.FindViewCamera() == First);
	Scene.SetActiveCamera(Second);
	Scene.GetRegistry().RemoveComponent<FCameraComponent>(Second);
	CHECK(Scene.FindViewCamera() == First);
	Scene.GetRegistry().AddComponent<FCameraComponent>(Second);
	Scene.DestroyEntity(Second);
	CHECK(Scene.FindViewCamera() == First);
	Scene.SetActiveCamera(NullEntity);
	CHECK(Scene.FindViewCamera() == First);
}

TEST_CASE("Of several entities the scene knows the topmost ones and all below them")
{
	FScene Scene;
	const FEntity House = Scene.CreateEntity("House");
	const FEntity Door = Scene.CreateEntity("Door");
	const FEntity Handle = Scene.CreateEntity("Handle");
	const FEntity Window = Scene.CreateEntity("Window");
	const FEntity Tree = Scene.CreateEntity("Tree");
	const FEntity Gone = Scene.CreateEntity("Gone");
	Scene.SetParent(Door, House);
	Scene.SetParent(Handle, Door);
	Scene.SetParent(Window, House);
	Scene.DestroyEntity(Gone);
	using FEntities = std::vector<FEntity>;

	CHECK(Scene.GetRoots() == FEntities{House, Tree});
	CHECK(FScene().GetRoots().empty());

	// In the order they are given, each once, whatever is between them in the hierarchy.
	CHECK(Scene.GetTopmost(FEntities{Tree, Handle, House, Tree}) == FEntities{Tree, House});
	CHECK(Scene.GetTopmost(FEntities{Handle, Window}) == FEntities{Handle, Window});
	CHECK(Scene.GetTopmost(FEntities{Gone, NullEntity, Door}) == FEntities{Door});
	CHECK(Scene.GetTopmost({}).empty());

	CHECK(Scene.GetSubtrees(FEntities{House}) == FEntities{House, Door, Handle, Window});
	CHECK(Scene.GetSubtrees(FEntities{Door, Tree, House}) == FEntities{Door, Handle, Tree, House, Window});
	CHECK(Scene.GetSubtrees(FEntities{Gone, NullEntity}).empty());
}
