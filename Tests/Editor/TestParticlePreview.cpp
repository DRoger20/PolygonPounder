#include "Core/Components.h"
#include "Core/Scene.h"
#include "Editor/ParticlePreview.h"

#include <doctest/doctest.h>

// How the editor plays particle systems while the game does not. TestEditor.cpp has whole frames of it.

namespace
{
FEntity AddSystem(FScene& Scene, const char* Name, FEntity Parent = NullEntity)
{
	const FEntity Entity = Scene.CreateEntity(Name);
	FParticleSystemComponent& System = Scene.GetRegistry().AddComponent<FParticleSystemComponent>(Entity);
	System.Lifetime = glm::vec2(1.0f);
	System.SpawnRate = 10.0f;
	if (!Parent.IsNull())
	{
		REQUIRE(Scene.SetParent(Entity, Parent));
	}
	return Entity;
}

FParticleSystemComponent& Get(FScene& Scene, FEntity Entity)
{
	return Scene.GetRegistry().GetComponent<FParticleSystemComponent>(Entity);
}

/** 4 frames per second, whose lengths add up without rounding. */
void Preview(FScene& Scene, FEntity Selected, float Seconds)
{
	for (float Time = 0.0f; Time < Seconds; Time += 0.25f)
	{
		PreviewParticles(Scene, Selected, 0.25f, nullptr);
	}
}
} // namespace

TEST_CASE("The editor plays the scene's particle systems, whatever is selected")
{
	FScene Scene;
	const FEntity Fountain = AddSystem(Scene, "Fountain");
	const FEntity Crate = Scene.CreateEntity("Crate");
	Preview(Scene, NullEntity, 2.0f);
	CHECK(Get(Scene, Fountain).NumParticles == 10);
	Preview(Scene, Crate, 2.0f);
	CHECK(Get(Scene, Fountain).NumParticles == 10);
	Scene.DestroyEntity(Crate);
	Preview(Scene, Crate, 1.0f);
	CHECK(Get(Scene, Fountain).NumParticles == 10);
}

TEST_CASE("One that waits for the game to play it plays while it is selected, and the scene keeps its setting")
{
	FScene Scene;
	const FEntity Fountain = AddSystem(Scene, "Fountain");
	Get(Scene, Fountain).bPlaying = false;
	Preview(Scene, NullEntity, 2.0f);
	CHECK(Get(Scene, Fountain).NumParticles == 0);
	Preview(Scene, Fountain, 2.0f);
	CHECK(Get(Scene, Fountain).NumParticles == 10);
	CHECK_FALSE(Get(Scene, Fountain).bPlaying);
	// Its last particles live on.
	Preview(Scene, NullEntity, 0.5f);
	CHECK(Get(Scene, Fountain).NumParticles > 0);
	Preview(Scene, NullEntity, 1.0f);
	CHECK(Get(Scene, Fountain).NumParticles == 0);
	Preview(Scene, Fountain, 0.5f);
	CHECK(Get(Scene, Fountain).NumParticles == 5);
}

TEST_CASE("An effect that plays once plays again while it is selected, with all that belongs to it")
{
	FScene Scene;
	const FEntity Group = Scene.CreateEntity("Group");
	const FEntity Explosion = AddSystem(Scene, "Explosion", Group);
	const FEntity Smoke = AddSystem(Scene, "Smoke", Explosion);
	const FEntity Other = AddSystem(Scene, "Other", Group);
	for (const FEntity Entity : {Explosion, Smoke, Other})
	{
		FParticleSystemComponent& System = Get(Scene, Entity);
		System.bLoop = false;
		System.Duration = 0.25f;
		System.SpawnRate = 0.0f;
		System.BurstCount = 7;
		// For the game only: nothing goes from the scene that is edited.
		System.bDestroyWhenFinished = true;
	}
	Get(Scene, Smoke).Lifetime = glm::vec2(3.0f);
	Preview(Scene, NullEntity, 4.0f);
	for (const FEntity Entity : {Explosion, Smoke, Other})
	{
		REQUIRE(Scene.GetRegistry().IsValid(Entity));
		CHECK(Get(Scene, Entity).bFinished);
	}

	FEntity Selected;
	SUBCASE("The effect is selected")
	{
		Selected = Explosion;
	}
	SUBCASE("A part of it is selected")
	{
		Selected = Smoke;
	}
	Preview(Scene, Selected, 0.25f);
	CHECK(Get(Scene, Explosion).NumParticles == 7);
	CHECK(Get(Scene, Smoke).NumParticles == 7);
	CHECK(Get(Scene, Other).NumParticles == 0);
	// The explosion waits for its smoke, so that they begin together again.
	Preview(Scene, Selected, 2.0f);
	CHECK(Get(Scene, Explosion).NumParticles == 0);
	CHECK(Get(Scene, Smoke).NumParticles == 7);
	Preview(Scene, Selected, 1.0f);
	CHECK(Get(Scene, Explosion).NumParticles == 7);
	CHECK(Get(Scene, Smoke).NumParticles == 7);
}
