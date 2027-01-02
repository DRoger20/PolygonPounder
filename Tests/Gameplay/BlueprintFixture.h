#pragma once

#include "Core/EngineTypes.h"
#include "Core/Json.h"
#include "Core/Reflection.h"
#include "Gameplay/Blueprint.h"
#include "Gameplay/BlueprintClass.h"
#include "Gameplay/BlueprintInstance.h"
#include "WorldFixture.h"

#include <doctest/doctest.h>

#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

/** A Blueprint of a text without its Format and Version, which must be well formed. */
inline FBlueprint MakeBlueprint(const std::string& Text)
{
	std::string Error;
	std::optional<FJson> Json = ParseJson(Text, &Error);
	INFO(Text);
	INFO(Error);
	REQUIRE(Json.has_value());
	(*Json)["Format"] = FBlueprint::FormatName;
	(*Json)["Version"] = FBlueprint::FormatVersion;
	std::vector<std::string> Warnings;
	const std::optional<FBlueprint> Blueprint = ReadBlueprint(*Json, Warnings, Error);
	for (const std::string& Warning : Warnings)
	{
		FAIL_CHECK(Warning);
	}
	REQUIRE(Blueprint.has_value());
	return *Blueprint;
}

/** A world whose entities can have the classes of Blueprints. */
struct FBlueprintFixture : FWorldFixture
{
	FTypeRegistry Types;
	/** The later ones can derive from the earlier ones. */
	std::vector<std::unique_ptr<FBlueprintClass>> Blueprints;

	FBlueprintFixture() { RegisterEngineTypes(Types); }

	~FBlueprintFixture()
	{
		// The objects go before their classes do.
		World.reset();
	}

	FBlueprintContext MakeContext(std::string ClassName) { return {&Classes, &Types, nullptr, std::move(ClassName)}; }

	/** Makes a class of a text as MakeBlueprint has it, which must have nothing wrong with it. */
	const FBlueprintClass& Add(const char* Name, const std::string& Text)
	{
		FBlueprint Blueprint = MakeBlueprint(Text);
		const UClass* const Parent = Classes.Find(Blueprint.Parent);
		REQUIRE(Parent != nullptr);
		FBlueprintClass& Class = *Blueprints.emplace_back(std::make_unique<FBlueprintClass>(
			std::move(Blueprint), Name, std::string(Name) + ".blueprint", *Parent, nullptr));
		REQUIRE(Classes.Add(&Class.GetClass()));
		Class.Compile(MakeContext(Name));
		for (const FBlueprintProblem& Problem : Class.GetProblems())
		{
			FAIL_CHECK("Node " << Problem.Node << ": " << Problem.Message);
		}
		return Class;
	}

	/** Makes a class that derives from Actor, of its variables and nodes: "[...]" each. */
	const FBlueprintClass& AddGraph(const char* Name, const std::string& Variables, const std::string& Nodes)
	{
		return Add(Name, R"({ "Parent": "Actor", "Variables": )" + Variables + R"(, "Nodes": )" + Nodes + " }");
	}

	/** An entity with a class and nothing else said about it. */
	FEntity AddActor(const char* Name, const char* Class) { return AddEntity(Name, {{Class, {}}}); }

	/** What a variable of an entity's actor holds. */
	FDynamicValue GetValue(FEntity Entity, std::string_view Variable)
	{
		const AActor* const Actor = World->GetActor(Entity);
		REQUIRE(Actor != nullptr);
		const FClassProperty* const Property = Actor->GetClass()->FindProperty(Variable);
		INFO(std::string(Variable));
		REQUIRE(Property != nullptr);
		return Property->Get(*Actor);
	}

	template <typename T>
	T Get(FEntity Entity, std::string_view Variable)
	{
		const FDynamicValue Value = GetValue(Entity, Variable);
		REQUIRE(std::holds_alternative<T>(Value));
		return std::get<T>(Value);
	}

	using FWorldFixture::Get;
};
