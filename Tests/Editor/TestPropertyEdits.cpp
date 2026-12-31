#include "Core/EngineTypes.h"
#include "Editor/PropertyEdits.h"
#include "Gameplay/GameTypes.h"

#include <doctest/doctest.h>

#include <cmath>
#include <functional>

// Changing one entity's property in the others that are selected with it.

namespace
{
struct FEditFixture
{
	FTypeRegistry Types;

	FEditFixture() { RegisterEngineTypes(Types); }

	/** Edits a property of Edited and makes the change in Other. */
	template <typename T>
	void Edit(const char* Property, T& Edited, T& Other, const std::function<void(T&)>& Change)
	{
		const FComponentTypeInfo* Type = Types.FindComponentType<T>();
		REQUIRE(Type != nullptr);
		const FPropertyInfo* Info = Type->FindProperty(Property);
		REQUIRE(Info != nullptr);
		const FPropertyValue Before = GetPropertyValue(*Info, &Edited);
		Change(Edited);
		ApplyPropertyChange(*Info, &Other, Before, GetPropertyValue(*Info, &Edited));
	}
};

bool IsRotation(const glm::quat& Rotation, const FRotator& Angles)
{
	return std::abs(glm::dot(Rotation, Angles.Quaternion())) > 1.0f - 1e-5f;
}
} // namespace

TEST_CASE("Of a vector only the numbers that changed are set in the others, and of a colour all")
{
	FEditFixture Fixture;
	FTransformComponent Lamp;
	Lamp.Position = glm::vec3(1.0f, 2.0f, 3.0f);
	FTransformComponent Other;
	Other.Position = glm::vec3(7.0f, 8.0f, 9.0f);
	Fixture.Edit<FTransformComponent>(
		"Position", Lamp, Other, [](FTransformComponent& Transform) { Transform.Position.y = 5.0f; });
	CHECK(Other.Position == glm::vec3(7.0f, 5.0f, 9.0f));

	FPointLightComponent Red;
	Red.Color = glm::vec3(1.0f, 0.0f, 0.0f);
	FPointLightComponent Blue;
	Blue.Color = glm::vec3(0.0f, 0.0f, 1.0f);
	Fixture.Edit<FPointLightComponent>(
		"Color", Red, Blue, [](FPointLightComponent& Light) { Light.Color = glm::vec3(1.0f, 1.0f, 0.0f); });
	CHECK(Blue.Color == glm::vec3(1.0f, 1.0f, 0.0f));

	// Nothing changed, nothing is set.
	Blue.Intensity = 3.0f;
	Fixture.Edit<FPointLightComponent>("Intensity", Red, Blue, [](FPointLightComponent&) {});
	CHECK(Blue.Intensity == 3.0f);
	Fixture.Edit<FPointLightComponent>(
		"Intensity", Red, Blue, [](FPointLightComponent& Light) { Light.Intensity = 9.0f; });
	CHECK(Blue.Intensity == 9.0f);
}

TEST_CASE("Of a rotation only the angles that changed are set in the others")
{
	FEditFixture Fixture;
	FTransformComponent Edited;
	Edited.Rotation = FRotator(0.0f, 30.0f, 0.0f).Quaternion();
	FTransformComponent Other;
	Other.Rotation = FRotator(20.0f, 100.0f, 10.0f).Quaternion();
	Fixture.Edit<FTransformComponent>("Rotation",
									  Edited,
									  Other,
									  [](FTransformComponent& Transform)
									  { Transform.Rotation = FRotator(0.0f, -45.0f, 0.0f).Quaternion(); });
	CHECK(IsRotation(Other.Rotation, FRotator(20.0f, -45.0f, 10.0f)));

	// Pitch past straight up: yaw and roll turn around with it, which is no change of theirs.
	Edited.Rotation = FRotator(80.0f, 30.0f, 0.0f).Quaternion();
	Other.Rotation = FRotator(80.0f, 100.0f, 0.0f).Quaternion();
	Fixture.Edit<FTransformComponent>("Rotation",
									  Edited,
									  Other,
									  [](FTransformComponent& Transform)
									  { Transform.Rotation = FRotator(100.0f, 30.0f, 0.0f).Quaternion(); });
	CHECK(IsRotation(Other.Rotation, FRotator(100.0f, 100.0f, 0.0f)));
}

TEST_CASE("Bits, enums, texts and references are changed in the others")
{
	FEditFixture Fixture;
	FColliderComponent Edited;
	Edited.CollidesWith = 0b0111;
	FColliderComponent Other;
	Other.CollidesWith = 0b1001;
	Fixture.Edit<FColliderComponent>(
		"CollidesWith", Edited, Other, [](FColliderComponent& Collider) { Collider.CollidesWith = 0b1110; });
	// Bit 0 went away and bit 3 came; the others are as they were.
	CHECK(Other.CollidesWith == 0b1000);

	Fixture.Edit<FColliderComponent>(
		"Shape", Edited, Other, [](FColliderComponent& Collider) { Collider.Shape = EColliderShape::Capsule; });
	CHECK(Other.Shape == EColliderShape::Capsule);

	FTextBlockComponent Title;
	FTextBlockComponent Subtitle;
	Subtitle.Text = "Subtitle";
	Fixture.Edit<FTextBlockComponent>("Text", Title, Subtitle, [](FTextBlockComponent& Text) { Text.Text = "Hello"; });
	CHECK(Subtitle.Text == "Hello");

	FJointComponent Joint;
	FJointComponent OtherJoint;
	Fixture.Edit<FJointComponent>(
		"Connected", Joint, OtherJoint, [](FJointComponent& Each) { Each.Connected = FEntity{3, 1}; });
	CHECK(OtherJoint.Connected == FEntity{3, 1});

	FMeshRendererComponent Mesh;
	FMeshRendererComponent OtherMesh;
	Fixture.Edit<FMeshRendererComponent>(
		"Mesh", Mesh, OtherMesh, [](FMeshRendererComponent& Each) { Each.MeshId = 4; });
	CHECK(OtherMesh.MeshId == 4);
}

TEST_CASE("Of scripts the fields and entries that changed are changed in others with the same classes")
{
	FEditFixture Fixture;
	const auto MakeScripts = [](float Speed, const glm::vec3& Goal)
	{
		FScriptComponent Component;
		Component.Scripts = {
			{"Mover", {{"Speed", FDynamicValue(Speed)}, {"Goal", FDynamicValue(Goal)}}},
			{"Door", {}},
		};
		return Component;
	};
	FScriptComponent Edited = MakeScripts(1.0f, glm::vec3(1.0f));
	FScriptComponent Other = MakeScripts(5.0f, glm::vec3(2.0f));
	using FChange = std::function<void(FScriptComponent&)>;
	const auto Edit = [&](const FChange& Change) { Fixture.Edit<FScriptComponent>("Scripts", Edited, Other, Change); };

	// One number of one field; and one that had none.
	Edit([](FScriptComponent& Each) { Each.Scripts[0].Fields[1].Value = FDynamicValue(glm::vec3(1.0f, 7.0f, 1.0f)); });
	CHECK(Other.Scripts[0].Fields[0].Value == FDynamicValue(5.0f));
	CHECK(Other.Scripts[0].Fields[1].Value == FDynamicValue(glm::vec3(2.0f, 7.0f, 2.0f)));
	Edit([](FScriptComponent& Each) { Each.Scripts[1].Fields.push_back({"Open", FDynamicValue(true)}); });
	CHECK(Other.Scripts[1].Fields == Edited.Scripts[1].Fields);

	// Reset to the class's own value.
	Edit([](FScriptComponent& Each) { Each.Scripts[0].Fields.erase(Each.Scripts[0].Fields.begin()); });
	REQUIRE(Other.Scripts[0].Fields.size() == 1);
	CHECK(Other.Scripts[0].Fields[0].Name == "Goal");

	// Entries come and go, and change their class.
	Edit([](FScriptComponent& Each) { Each.Scripts.push_back({"Lamp", {}}); });
	REQUIRE(Other.Scripts.size() == 3);
	CHECK(Other.Scripts[2].ClassName == "Lamp");
	Edit([](FScriptComponent& Each) { Each.Scripts[2].ClassName = "Light"; });
	CHECK(Other.Scripts[2].ClassName == "Light");
	Edit([](FScriptComponent& Each) { Each.Scripts.erase(Each.Scripts.begin() + 1); });
	CHECK(HaveSameClasses(Other.Scripts, Edited.Scripts));
	CHECK(Other.Scripts[0].Fields[0].Value == FDynamicValue(glm::vec3(2.0f, 7.0f, 2.0f)));

	// Others with other classes are left alone.
	Other.Scripts.pop_back();
	const std::vector<FScriptEntry> Before = Other.Scripts;
	Edit([](FScriptComponent& Each) { Each.Scripts.clear(); });
	CHECK(Other.Scripts == Before);
}
