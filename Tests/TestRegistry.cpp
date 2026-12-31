#include <doctest/doctest.h>

#include "Core/Registry.h"

#include <stdexcept>
#include <vector>

namespace
{
struct FHealth
{
	int32 Value = 100;
};

struct FVelocity
{
	float X = 0.0f;
};

struct FTag
{
};
} // namespace

TEST_CASE("Registry creates unique valid entities")
{
	FRegistry Registry;
	const FEntity A = Registry.CreateEntity();
	const FEntity B = Registry.CreateEntity();

	CHECK(Registry.IsValid(A));
	CHECK(Registry.IsValid(B));
	CHECK(A != B);
	CHECK(Registry.Num() == 2);
	CHECK_FALSE(Registry.IsValid(NullEntity));
}

TEST_CASE("Registry recycles indices but invalidates stale handles")
{
	FRegistry Registry;
	const FEntity Old = Registry.CreateEntity();
	Registry.DestroyEntity(Old);
	CHECK_FALSE(Registry.IsValid(Old));
	CHECK(Registry.Num() == 0);

	const FEntity New = Registry.CreateEntity();
	CHECK(New.Index == Old.Index);
	CHECK(New.Generation != Old.Generation);
	CHECK(Registry.IsValid(New));
	CHECK_FALSE(Registry.IsValid(Old));
}

TEST_CASE("A registry can make sure that handles of the one it follows are not valid in it")
{
	FRegistry First;
	std::vector<FEntity> Old;
	for (int32 Round = 0; Round < 3; ++Round)
	{
		const FEntity Again = First.CreateEntity();
		Old.push_back(Again);
		First.DestroyEntity(Again);
	}
	Old.push_back(First.CreateEntity());
	Old.push_back(First.CreateEntity());

	FRegistry Second;
	Second.InvalidateHandlesOf(First);
	std::vector<FEntity> New;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		New.push_back(Second.CreateEntity());
		CHECK(Second.IsValid(New.back()));
	}
	for (const FEntity Entity : Old)
	{
		CHECK_FALSE(Second.IsValid(Entity));
	}

	// Also those of the first, when a third follows.
	FRegistry Third;
	Third.InvalidateHandlesOf(Second);
	Third.CreateEntity();
	Old.insert(Old.end(), New.begin(), New.end());
	for (const FEntity Entity : Old)
	{
		CHECK_FALSE(Third.IsValid(Entity));
	}
	CHECK_THROWS(Third.InvalidateHandlesOf(First));
}

TEST_CASE("Registry component add, get, find, remove")
{
	FRegistry Registry;
	const FEntity E = Registry.CreateEntity();

	CHECK_FALSE(Registry.HasComponent<FHealth>(E));
	CHECK(Registry.FindComponent<FHealth>(E) == nullptr);

	FHealth& Health = Registry.AddComponent<FHealth>(E, FHealth{42});
	CHECK(Health.Value == 42);
	CHECK(Registry.HasComponent<FHealth>(E));
	CHECK(Registry.GetComponent<FHealth>(E).Value == 42);

	Registry.GetComponent<FHealth>(E).Value = 7;
	CHECK(Registry.FindComponent<FHealth>(E)->Value == 7);

	Registry.RemoveComponent<FHealth>(E);
	CHECK_FALSE(Registry.HasComponent<FHealth>(E));
	CHECK(Registry.IsValid(E));
}

TEST_CASE("Registry rejects invalid component operations")
{
	FRegistry Registry;
	const FEntity E = Registry.CreateEntity();
	Registry.AddComponent<FHealth>(E);

	CHECK_THROWS(Registry.AddComponent<FHealth>(E));
	CHECK_THROWS(Registry.GetComponent<FVelocity>(E));
	CHECK_THROWS(Registry.AddComponent<FHealth>(NullEntity));

	Registry.DestroyEntity(E);
	CHECK_THROWS(Registry.DestroyEntity(E));
	CHECK_THROWS(Registry.AddComponent<FHealth>(E));
}

TEST_CASE("Destroying an entity removes all its components and keeps others intact")
{
	FRegistry Registry;
	const FEntity A = Registry.CreateEntity();
	const FEntity B = Registry.CreateEntity();
	const FEntity C = Registry.CreateEntity();
	Registry.AddComponent<FHealth>(A, FHealth{1});
	Registry.AddComponent<FHealth>(B, FHealth{2});
	Registry.AddComponent<FHealth>(C, FHealth{3});
	Registry.AddComponent<FVelocity>(A);

	Registry.DestroyEntity(A);

	CHECK(Registry.GetComponent<FHealth>(B).Value == 2);
	CHECK(Registry.GetComponent<FHealth>(C).Value == 3);

	// A recycled index must not inherit the old components.
	const FEntity Reused = Registry.CreateEntity();
	CHECK_FALSE(Registry.HasComponent<FHealth>(Reused));
	CHECK_FALSE(Registry.HasComponent<FVelocity>(Reused));
}

TEST_CASE("ForEach visits only entities that have every requested component")
{
	FRegistry Registry;
	const FEntity A = Registry.CreateEntity();
	const FEntity B = Registry.CreateEntity();
	const FEntity C = Registry.CreateEntity();
	Registry.AddComponent<FHealth>(A);
	Registry.AddComponent<FVelocity>(A);
	Registry.AddComponent<FHealth>(B);
	Registry.AddComponent<FVelocity>(C);

	std::vector<FEntity> Visited;
	Registry.ForEach<FHealth, FVelocity>([&](FEntity E, FHealth&, FVelocity&) { Visited.push_back(E); });

	REQUIRE(Visited.size() == 1);
	CHECK(Visited[0] == A);

	int32 Count = 0;
	Registry.ForEach<FHealth>([&](FEntity, FHealth&) { ++Count; });
	CHECK(Count == 2);
}

TEST_CASE("ForEach on a never-used component type is a no-op")
{
	FRegistry Registry;
	Registry.CreateEntity();
	int32 Count = 0;
	Registry.ForEach<FTag>([&](FEntity, FTag&) { ++Count; });
	CHECK(Count == 0);
}

TEST_CASE("ForEach allows destroying the visited entity")
{
	FRegistry Registry;
	for (int32 Index = 0; Index < 10; ++Index)
	{
		const FEntity E = Registry.CreateEntity();
		Registry.AddComponent<FHealth>(E, FHealth{Index});
	}

	int32 Visits = 0;
	Registry.ForEach<FHealth>(
		[&](FEntity E, FHealth&)
		{
			++Visits;
			Registry.DestroyEntity(E);
		});

	CHECK(Visits == 10);
	CHECK(Registry.Num() == 0);
}

TEST_CASE("Entity handles hash and compare")
{
	const FEntity A{1, 0};
	const FEntity B{1, 1};
	CHECK(A != B);
	CHECK(std::hash<FEntity>{}(A) != std::hash<FEntity>{}(B));
	CHECK(NullEntity.IsNull());
}

TEST_CASE("Const registries can read components")
{
	FRegistry Registry;
	const FEntity E = Registry.CreateEntity();
	Registry.AddComponent<FHealth>(E, FHealth{5});

	const FRegistry& ConstRegistry = Registry;
	CHECK(ConstRegistry.GetComponent<FHealth>(E).Value == 5);
	CHECK(ConstRegistry.FindComponent<FHealth>(E) != nullptr);
	CHECK_THROWS(ConstRegistry.GetComponent<FVelocity>(E));
}
