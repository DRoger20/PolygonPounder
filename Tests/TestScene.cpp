#include <doctest/doctest.h>

#include "Core/Scene.h"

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
