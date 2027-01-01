#pragma once

#include "Core/Components.h"
#include "Core/MeshData.h"
#include "Core/Scene.h"
#include "Core/System.h"

#include <glm/glm.hpp>

#include <vector>

class IPhysicsWorld;
struct FRibbonPoint;

/**
 * Moves the particles of one system on by DeltaSeconds, lets go of those that have ended and makes those that are due.
 * World is its entity's matrix. What happens within a frame happens at its own time, so that an effect looks the same
 * however long frames are, and a system that moves leaves no gaps. With 0 seconds nothing changes.
 *
 * Physics has what particles with a Collision bump into; without it they go through everything. One that is in the
 * middle of a collider at first, such as that of the gun it is shot from, leaves it.
 */
void UpdateParticles(FParticleSystemComponent& System,
					 const glm::mat4& World,
					 float DeltaSeconds,
					 const IPhysicsWorld* Physics = nullptr);

/** The same for all particle systems of a scene. Each has random numbers of its own, the same ones in each run. */
void UpdateParticles(FScene& Scene, float DeltaSeconds, const IPhysicsWorld* Physics = nullptr);

/** Takes all particles away, and lets the systems begin anew with the next update, as when their scene was loaded. */
void ResetParticles(FScene& Scene);

/** How a particle looks at its age: a picture that faces the camera. */
struct FParticleSprite
{
	/** Its middle, in the world. */
	glm::vec3 Position{0.0f};
	/** Across, in metres. */
	float Size = 0.0f;
	/** Linear, times the texture's. */
	glm::vec4 Color{1.0f};
	/** Where it has come from in the last FParticleSystemComponent::Stretch seconds to Position; 0 without. */
	glm::vec3 Stretch{0.0f};
	/** Radians, counter-clockwise as the camera sees it. */
	float Rotation = 0.0f;
	/** Which of the images in the texture it shows, counted from the top left along the rows. */
	int32 Image = 0;
};

/** World is the matrix of the system's entity. */
FParticleSprite
MakeParticleSprite(const FParticleSystemComponent& System, const FParticle& Particle, const glm::mat4& World);

/** From the space of its mesh to the world, for a particle of a system with one. Its colour is the sprite's. */
glm::mat4 MakeParticleMatrix(const FParticleSystemComponent& System, const FParticle& Particle, const glm::mat4& World);

/** Adds the ribbon behind a particle, by its index, to OutPoints, if the system has a TrailTime. */
void AddParticleTrail(const FParticleSystemComponent& System,
					  size_t Particle,
					  const glm::mat4& World,
					  std::vector<FRibbonPoint>& OutPoints);

/** Into how many columns and rows a system's texture is cut: at least one of each. */
glm::ivec2 GetParticleImageGrid(const FParticleSystemComponent& System);

/**
 * The box in the world that all particles and their trails are in as they are drawn. Zero without any. A mesh is taken
 * as a cube of a metre, times the particle's size.
 */
FBounds GetParticleBounds(const FParticleSystemComponent& System, const glm::mat4& World);

/**
 * Plays the particle systems and trails in a game, from their beginning. Add it last, after the systems that move
 * entities and their bones, so that particles begin where what they come from is shown.
 */
class FParticleUpdateSystem : public FSystem
{
public:
	/**
	 * Scene is the one that is going to play: what its systems have shown before, such as in the editor, is gone.
	 * Physics is what particles collide with, if anything.
	 */
	explicit FParticleUpdateSystem(FScene& Scene, const IPhysicsWorld* Physics = nullptr);

	/** Also destroys the entities of those that are finished and ask for it (bDestroyWhenFinished). */
	void OnUpdate(FScene& Scene, double DeltaSeconds) override;

private:
	const IPhysicsWorld* Physics;
};
