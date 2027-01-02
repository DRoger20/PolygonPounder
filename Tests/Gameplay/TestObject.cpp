#include "../LogCapture.h"
#include "Gameplay/Character.h"
#include "Gameplay/CharacterMovementComponent.h"
#include "Gameplay/ClassRegistry.h"
#include "Gameplay/GameModeBase.h"
#include "Gameplay/InputComponent.h"
#include "Gameplay/Object.h"
#include "Gameplay/PlayerController.h"
#include "Gameplay/PlayerStart.h"
#include "TestActors.h"
#include "TestFramework.h"
#include "TestSaves.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <variant>

// Written by the header tool for Tests/Gameplay/Classes.
void GetTestGameplayClasses(std::vector<const UClass*>& OutClasses);

namespace
{
const FScriptField* FindField(const std::vector<FScriptField>& Fields, std::string_view Name)
{
	const auto Found =
		std::find_if(Fields.begin(), Fields.end(), [Name](const FScriptField& Field) { return Field.Name == Name; });
	return Found != Fields.end() ? &*Found : nullptr;
}
} // namespace

TEST_CASE("Classes know their names, bases and descriptions")
{
	const UClass* Class = ATestActor::StaticClass();
	CHECK(Class->GetName() == "TestActor");
	CHECK(Class->GetDescription() == "An actor with a property of every type, and a component of its own.");
	CHECK(Class->GetSuperClass() == AActor::StaticClass());
	CHECK(Class->IsChildOf(Class));
	CHECK(Class->IsChildOf(AActor::StaticClass()));
	CHECK(Class->IsChildOf(UObject::StaticClass()));
	CHECK_FALSE(Class->IsChildOf(UActorComponent::StaticClass()));
	CHECK_FALSE(Class->IsChildOf(ADerivedActor::StaticClass()));
	CHECK_FALSE(Class->IsChildOf(nullptr));
	CHECK_FALSE(Class->IsAbstract());
	CHECK(AAbstractActor::StaticClass()->IsAbstract());
	CHECK(UActorComponent::StaticClass()->IsAbstract());
	CHECK(UObject::StaticClass()->GetSuperClass() == nullptr);
}

TEST_CASE("Classes are placeable unless they or a base class say NotPlaceable, and Placeable undoes that")
{
	CHECK(ATestActor::StaticClass()->IsPlaceable());
	CHECK(AActor::StaticClass()->IsPlaceable());
	CHECK_FALSE(UObject::StaticClass()->IsPlaceable());
	CHECK_FALSE(AAbstractActor::StaticClass()->IsPlaceable());
	CHECK_FALSE(UActorComponent::StaticClass()->IsPlaceable());
	CHECK_FALSE(AUnplacedActor::StaticClass()->IsPlaceable());
	CHECK_FALSE(AStillUnplacedActor::StaticClass()->IsPlaceable());
	CHECK(APlacedAgainActor::StaticClass()->IsPlaceable());
	// The game framework's classes that the game makes itself.
	CHECK_FALSE(AGameModeBase::StaticClass()->IsPlaceable());
	CHECK_FALSE(ATestGameMode::StaticClass()->IsPlaceable());
	CHECK_FALSE(AController::StaticClass()->IsPlaceable());
	CHECK_FALSE(APlayerController::StaticClass()->IsPlaceable());
	CHECK_FALSE(UInputComponent::StaticClass()->IsPlaceable());
	CHECK(APlayerStart::StaticClass()->IsPlaceable());
	CHECK(ACharacter::StaticClass()->IsPlaceable());
	CHECK(UCharacterMovementComponent::StaticClass()->IsPlaceable());
}

TEST_CASE("Classes are compared by name, so that each image can have its own copy of them")
{
	const UClass Copy("Actor", "", "Test.h", UObject::StaticClass(), nullptr, true, EClassPlacement::Inherit, {}, {});
	const UClass Derived("ModuleActor", "", "Test.h", &Copy, nullptr, true, EClassPlacement::Inherit, {}, {});
	CHECK(Derived.IsChildOf(AActor::StaticClass()));
	CHECK(AActor::StaticClass()->IsChildOf(&Copy));
}

TEST_CASE("Properties are found with their base classes'")
{
	const UClass* Class = ADerivedActor::StaticClass();
	const std::vector<const FClassProperty*> Properties = Class->GetProperties();
	REQUIRE(Properties.size() == ATestActor::StaticClass()->GetProperties().size() + 1);
	// The base class's come first, in the order of the header; bools lose their b.
	CHECK(Properties.front()->Name == "Open");
	CHECK(Properties.front()->Description == "Whether it is open.");
	CHECK(Properties.back()->Name == "Extra");
	CHECK(Class->FindProperty("Open") == Properties.front());
	CHECK(Class->FindProperty("bOpen") == nullptr);
	CHECK(ATestActor::StaticClass()->FindProperty("Extra") == nullptr);

	const FClassProperty* Ticks = Class->FindProperty("NumTicks");
	REQUIRE(Ticks != nullptr);
	CHECK(Ticks->HasFlag(EClassPropertyFlags::Visible));
	CHECK_FALSE(Ticks->HasFlag(EClassPropertyFlags::Edit));
	// Pointers to components have no value of their own, but are cleared.
	const FClassProperty* Recorder = Class->FindProperty("Recorder");
	REQUIRE(Recorder != nullptr);
	CHECK(Recorder->Get == nullptr);
	CHECK(Recorder->Set == nullptr);
	CHECK(Recorder->ClearIfDestroyed != nullptr);
}

TEST_CASE("Objects are made by their class, and cast by it")
{
	const std::unique_ptr<UObject> Object = ADerivedActor::StaticClass()->CreateObject();
	REQUIRE(Object != nullptr);
	CHECK(Object->GetClass() == ADerivedActor::StaticClass());
	CHECK(Object->IsA<ATestActor>());
	CHECK_FALSE(Object->IsA<UActorComponent>());
	CHECK(Cast<ATestActor>(Object.get()) != nullptr);
	CHECK(Cast<ATestActor>(Object.get())->Speed == 9.0f);
	CHECK(Cast<AAbstractActor>(Object.get()) == nullptr);
	CHECK(Cast<AActor>(static_cast<UObject*>(nullptr)) == nullptr);
	CHECK(IsValid(Object.get()));
	CHECK_FALSE(IsValid(nullptr));
}

TEST_CASE("A TSubclassOf holds only classes that derive from its own")
{
	TSubclassOf<ATestActor> Class;
	CHECK(Class.Get() == nullptr);
	Class = ADerivedActor::StaticClass();
	CHECK(Class.Get() == ADerivedActor::StaticClass());
	Class = AActor::StaticClass();
	CHECK(Class.Get() == nullptr);
}

TEST_CASE("The registry has the engine's classes, and finds others by name once they are added")
{
	FClassRegistry Registry;
	CHECK(Registry.Find("Actor") == AActor::StaticClass());
	CHECK(Registry.Find("ActorComponent") == UActorComponent::StaticClass());
	CHECK(Registry.Find("TestActor") == nullptr);
	CHECK(Registry.Find("AActor") == nullptr);
	CHECK(Registry.Find("") == nullptr);

	std::vector<const UClass*> Classes;
	GetTestGameplayClasses(Classes);
	CHECK(Classes.size() == 17);
	for (const UClass* Class : Classes)
	{
		CHECK(Registry.Add(Class));
	}
	CHECK(Registry.Find("TestActor") == ATestActor::StaticClass());
	// Sorted by name, without the abstract ones and those the game makes itself (NotPlaceable, and their subclasses).
	CHECK(Registry.GetPlaceableClasses() == std::vector<std::string>{"Actor",
																	 "Character",
																	 "CharacterAnimationComponent",
																	 "CharacterMovementComponent",
																	 "DefaultPawn",
																	 "DerivedActor",
																	 "Pawn",
																	 "PlacedAgainActor",
																	 "PlayerStart",
																	 "RecorderComponent",
																	 "SpringArmComponent",
																	 "TestActor",
																	 "TestCharacter",
																	 "TestPawn",
																	 "TestProjectile"});

	// Those that something can be made of, whether it is an entity's or not.
	CHECK(Registry.GetNamesOf(UGameInstance::StaticClass()) ==
		  std::vector<std::string>{"GameInstance", "TestGameInstance"});
	CHECK(Registry.GetNamesOf(ATestActor::StaticClass()) == std::vector<std::string>{"DerivedActor", "TestActor"});

	// A second class of a name is refused, and the first stays.
	const UClass Impostor(
		"TestActor", "", "Test.h", AActor::StaticClass(), nullptr, true, EClassPlacement::Inherit, {}, {});
	{
		FScopedLogCapture Log;
		CHECK_FALSE(Registry.Add(&Impostor));
		CHECK(Log.Count("a class called TestActor already") == 1);
	}
	CHECK(Registry.Find("TestActor") == ATestActor::StaticClass());

	Registry.Remove(ATestActor::StaticClass());
	CHECK(Registry.Find("TestActor") == nullptr);
	CHECK(Registry.Find("DerivedActor") != nullptr);
}

TEST_CASE("The registry describes a class's editable properties with its own defaults")
{
	FClassRegistry Registry;
	Registry.Add(ADerivedActor::StaticClass());
	Registry.Add(AAbstractActor::StaticClass());
	const std::optional<std::vector<FScriptField>> Fields = Registry.Describe("DerivedActor");
	REQUIRE(Fields.has_value());

	const auto Holds = [&Fields](std::string_view Name, const FDynamicValue& Expected)
	{
		const FScriptField* Field = FindField(*Fields, Name);
		return Field != nullptr && Field->Value == Expected;
	};
	CHECK(Holds("Open", true));
	CHECK(Holds("Count", int32(-3)));
	CHECK(Holds("Mask", uint32(7)));
	CHECK(Holds("Speed", 9.0f));
	CHECK(Holds("Size", FVector2D(1.0f, 2.0f)));
	CHECK(Holds("Offset", FVector(1.0f, 2.0f, 3.0f)));
	CHECK(Holds("Color", FVector4(0.25f, 0.5f, 0.75f, 1.0f)));
	CHECK(Holds("Turn", FQuat(1.0f, 0.0f, 0.0f, 0.0f)));
	CHECK(Holds("Angles", FVector(10.0f, 20.0f, 30.0f)));
	CHECK(Holds("Title", std::string("Untitled")));
	CHECK(Holds("Marker", NullEntity));
	CHECK(Holds("Sound", FAssetRef{EAssetType::Sound, InvalidAssetId}));
	CHECK(Holds("Target", NullEntity));
	CHECK(Holds("Spawned", std::string()));
	CHECK(Holds("Secret", 0.5f));
	CHECK(Holds("Extra", 4.0f));
	// Not editable.
	CHECK(FindField(*Fields, "NumTicks") == nullptr);
	CHECK(FindField(*Fields, "Recorder") == nullptr);

	CHECK_FALSE(Registry.Describe("AbstractActor").has_value());
	CHECK_FALSE(Registry.Describe("Nothing").has_value());
}
