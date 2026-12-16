#include "Core/TypeIds.h"

#include "Core/Registry.h"
#include "Core/Scene.h"

#include <doctest/doctest.h>

namespace
{
struct FFirst
{
	int32 Value = 1;
};

struct FSecond
{
	int32 Value = 2;
};

std::unique_ptr<IComponentPool> MakeFirstPool()
{
	return std::make_unique<TComponentPool<FFirst>>();
}
} // namespace

TEST_CASE("A type keeps its id, and reflected types count on their own")
{
	const uint32 First = GetComponentTypeId<FFirst>();
	const uint32 Second = GetComponentTypeId<FSecond>();
	CHECK(First != Second);
	CHECK(GetComponentTypeId<FFirst>() == First);
	ITypeIdTable& Table = FTypeIds::GetTable();
	CHECK(Table.GetComponentTypeId(typeid(FFirst), &MakeFirstPool, FTypeIds::GetImage()) == First);
	CHECK(Table.GetComponentTypeImage(First) == FTypeIds::GetImage());
	CHECK(Table.GetComponentTypeImage(0xFFFFFFFFu) == nullptr);
	const uint32 Reflected = Table.GetReflectedTypeId(typeid(FFirst), FTypeIds::GetImage());
	CHECK(Table.GetReflectedTypeId(typeid(FFirst), FTypeIds::GetImage()) == Reflected);
	CHECK(Table.GetReflectedTypeId(typeid(FSecond), FTypeIds::GetImage()) != Reflected);
}

TEST_CASE("The types of another image go with it, and what scenes keep of them")
{
	struct FForeign
	{
		int32 Value = 3;
	};
	// Stands for a module: this image asks for its types in its name, before asking for itself.
	const int32 Module = 0;
	const FMakeComponentPool MakeForeignPool = []() -> std::unique_ptr<IComponentPool>
	{ return std::make_unique<TComponentPool<FForeign>>(); };
	ITypeIdTable& Table = FTypeIds::GetTable();
	const uint32 TypeId = Table.GetComponentTypeId(typeid(FForeign), MakeForeignPool, &Module);
	CHECK(GetComponentTypeId<FForeign>() == TypeId);
	CHECK(Table.GetComponentTypeImage(TypeId) == &Module);

	FScene Scene;
	const FEntity Entity = Scene.CreateEntity("Thing");
	Scene.GetRegistry().AddComponent<FFirst>(Entity);
	Scene.GetRegistry().AddComponent<FForeign>(Entity);
	Scene.GetRegistry().RemoveForeignComponents();
	CHECK_FALSE(Scene.GetRegistry().HasComponent<FForeign>(Entity));
	CHECK(Scene.GetRegistry().HasComponent<FFirst>(Entity));
	CHECK(Scene.GetRegistry().HasComponent<FNameComponent>(Entity));

	Table.ForgetImage(&Module);
	CHECK(Table.GetComponentTypeImage(TypeId) == nullptr);
	CHECK_THROWS(Table.MakeComponentPool(TypeId));
	// The next module with the type gets another id.
	CHECK(Table.GetComponentTypeId(typeid(FForeign), MakeForeignPool, &Module) != TypeId);
	Table.ForgetImage(&Module);
}

TEST_CASE("The table of ids cannot be replaced once ids were given out")
{
	GetComponentTypeId<FFirst>();
	CHECK_THROWS(FTypeIds::SetTable(FTypeIds::GetTable()));
}
