#pragma once

#include "Core/Animation.h"
#include "Core/AssetManager.h"
#include "Editor/EditorSession.h"

#include <optional>
#include <string>
#include <vector>

inline constexpr const char* AnimationPanelName = "Animation";

/**
 * The Animation panel: the animation of the selected entity's AnimationPlayer (or the closest one above it) or
 * AnimationLayer along a timeline, with its events (FAnimationClip::Events), after Unreal's notifies. Events are added
 * where the timeline is, dragged along it, renamed and deleted, and saved beside the model file at once
 * (SaveAnimationEventsOf).
 *
 * The mouse on the times, and Play, show the animation in the viewport without changing the scene. While a game plays
 * the panel follows what its player plays.
 */
class FAnimationPanel
{
public:
	/** bGamePlays is true while the scene plays. */
	void Draw(FEditorSession& Session,
			  const FAssetManager& Assets,
			  FAnimationLibrary& Library,
			  bool bGamePlays,
			  double DeltaSeconds);

	/**
	 * FAnimationLibrary::UpdatePoses, with what the panel shows at the time that it shows. The scene is the same after
	 * it.
	 */
	void UpdatePoses(FScene& Scene, FAnimationLibrary& Library) const;

	/** True while it shows its animation at a time of its own, rather than where the scene has it. */
	bool IsPreviewing() const { return PreviewTime.has_value(); }

private:
	/** Draws the events and lets the mouse move them. True if they changed for good. */
	bool DrawEvents(const struct FTimeline& Timeline, float Top, float Height);

	void Select(FEntity Entity, bool bLayer, FAnimationId Animation, const FAnimationClip* Clip);

	/** What is shown: an entity with an AnimationPlayer, or with bShowsLayer an AnimationLayer, and what it plays. */
	FEntity Shown;
	bool bShowsLayer = false;
	FAnimationId ShownAnimation = InvalidAnimationId;
	/** With both on one entity, which one the user wants to see. */
	bool bWantsLayer = false;

	std::optional<float> PreviewTime;
	bool bPreviewPlays = false;

	/** The events as they are being edited. */
	std::vector<FAnimationEvent> Events;
	/** The index of the selected one, or -1. */
	int32 SelectedEvent = -1;
	std::string Error;
};
