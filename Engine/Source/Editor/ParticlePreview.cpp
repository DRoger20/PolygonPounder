#include "Editor/ParticlePreview.h"

#include "Core/Components.h"
#include "Core/Particles.h"
#include "Core/Trails.h"

#include <algorithm>
#include <vector>

namespace
{
void AddSystemsBelow(FScene& Scene, FEntity Entity, std::vector<FParticleSystemComponent*>& OutSystems)
{
	if (FParticleSystemComponent* const System = Scene.GetRegistry().FindComponent<FParticleSystemComponent>(Entity))
	{
		OutSystems.push_back(System);
	}
	for (const FEntity Child : Scene.GetChildren(Entity))
	{
		AddSystemsBelow(Scene, Child, OutSystems);
	}
}

/** The particle systems of the effect that an entity is a part of. None if it is of none. */
std::vector<FParticleSystemComponent*> FindEffect(FScene& Scene, FEntity Entity)
{
	std::vector<FParticleSystemComponent*> Systems;
	if (!Scene.GetRegistry().IsValid(Entity))
	{
		return Systems;
	}
	for (FEntity Parent = Scene.GetParent(Entity);
		 !Parent.IsNull() && Scene.GetRegistry().HasComponent<FParticleSystemComponent>(Parent);
		 Parent = Scene.GetParent(Entity))
	{
		Entity = Parent;
	}
	AddSystemsBelow(Scene, Entity, Systems);
	return Systems;
}
} // namespace

void PreviewParticles(FScene& Scene, FEntity Selected, float DeltaSeconds, const IPhysicsWorld* Physics)
{
	const std::vector<FParticleSystemComponent*> Effect = FindEffect(Scene, Selected);
	const bool bOver = std::all_of(
		Effect.begin(), Effect.end(), [](const FParticleSystemComponent* System) { return System->bFinished; });
	std::vector<FParticleSystemComponent*> Waiting;
	for (FParticleSystemComponent* const System : Effect)
	{
		if (!System->bPlaying)
		{
			Waiting.push_back(System);
			System->bPlaying = true;
		}
		if (bOver)
		{
			System->Play();
		}
	}
	UpdateParticles(Scene, DeltaSeconds, Physics);
	UpdateTrails(Scene, DeltaSeconds);
	// That is the scene's, and saved with it.
	for (FParticleSystemComponent* const System : Waiting)
	{
		System->bPlaying = false;
	}
}

bool HasCollidingParticles(const FScene& Scene)
{
	bool bFound = false;
	Scene.GetRegistry().ForEach<FParticleSystemComponent>(
		[&bFound](FEntity, const FParticleSystemComponent& System)
		{ bFound = bFound || (System.Collision != EParticleCollision::None && !System.bLocalSpace); });
	return bFound;
}
