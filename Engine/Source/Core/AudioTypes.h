#pragma once

#include "Core/Components.h"
#include "Core/CoreTypes.h"
#include "Core/Entity.h"

#include <glm/glm.hpp>

class FScene;

/**
 * What gameplay code, such as the script host, may do with an audio engine: play entity sources and one-shots and
 * set the master volume. FAudioEngine (the Audio module) implements it. Code that only needs this interface does not
 * depend on the audio module, which is optional.
 */
class IAudioEngine
{
public:
	virtual ~IAudioEngine() = default;

	/**
	 * Starts the entity's FAudioSourceComponent from the beginning, restarting it if it is already playing. Returns
	 * false if the entity has no source, its sound is not loaded, or every voice is busy.
	 */
	virtual bool Play(FScene& Scene, FEntity Entity) = 0;

	/** Stops the entity's source. Does nothing if it is not playing. */
	virtual void Stop(FEntity Entity) = 0;

	/** Pauses or resumes the entity's source, keeping its position. Does nothing if it is not playing. */
	virtual void SetPaused(FEntity Entity, bool bPaused) = 0;

	/**
	 * True while the entity's source plays: started, not paused with SetPaused, not finished. A source that waits while
	 * the game is paused (FAudioSourceComponent::bPlayWhenPaused) still plays, as far as the game is concerned.
	 */
	virtual bool IsPlaying(FEntity Entity) const = 0;

	virtual bool IsPaused(FEntity Entity) const = 0;

	/** Seconds into the sound the entity's source has played (wrapping when looping), or 0 when stopped. */
	virtual double GetPlaybackPosition(FEntity Entity) const = 0;

	/**
	 * Plays a sound once, unattenuated and unpanned (UI, music stings), also while the game is paused. Returns false if
	 * it cannot play.
	 */
	virtual bool PlayOneShot(FSoundId Sound, float Volume = 1.0f, ESoundGroup Group = ESoundGroup::Effects) = 0;

	/**
	 * Plays a sound once at a fixed world position with the default source distance settings. It waits while the game
	 * is paused.
	 */
	virtual bool PlayOneShotAt(FSoundId Sound,
							   const glm::vec3& Position,
							   float Volume = 1.0f,
							   ESoundGroup Group = ESoundGroup::Effects) = 0;

	virtual bool IsSoundLoaded(FSoundId Sound) const = 0;

	/** Length in seconds at normal pitch, or 0 for an unknown id. */
	virtual double GetSoundDuration(FSoundId Sound) const = 0;

	/** Linear gain applied to the whole mix; negative values count as 0. */
	virtual void SetMasterVolume(float Volume) = 0;
	virtual float GetMasterVolume() const = 0;

	/**
	 * Linear gain applied to every sound of a group, those that play too: the volumes of an options menu. They last
	 * from scene to scene; negative values count as 0.
	 */
	virtual void SetGroupVolume(ESoundGroup Group, float Volume) = 0;
	virtual float GetGroupVolume(ESoundGroup Group) const = 0;
};
