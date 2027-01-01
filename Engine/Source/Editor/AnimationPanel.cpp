#include "Editor/AnimationPanel.h"

#include "Core/AnimationAssets.h"
#include "Editor/EditorPanels.h"
#include "Editor/Timeline.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
/** What an entity plays there, or nullptr. */
FAnimationPlayback* FindPlayback(FScene& Scene, FEntity Entity, bool bLayer)
{
	FRegistry& Registry = Scene.GetRegistry();
	if (!Registry.IsValid(Entity))
	{
		return nullptr;
	}
	if (bLayer)
	{
		return Registry.FindComponent<FAnimationLayerComponent>(Entity);
	}
	return Registry.FindComponent<FAnimationPlayerComponent>(Entity);
}
} // namespace

void FAnimationPanel::Select(FEntity Entity, bool bLayer, FAnimationId Animation, const FAnimationClip* Clip)
{
	if (Entity == Shown && bLayer == bShowsLayer && Animation == ShownAnimation)
	{
		return;
	}
	Shown = Entity;
	bShowsLayer = bLayer;
	ShownAnimation = Animation;
	PreviewTime.reset();
	bPreviewPlays = false;
	Events = Clip != nullptr ? Clip->Events : std::vector<FAnimationEvent>();
	SelectedEvent = -1;
	Error.clear();
}

void FAnimationPanel::Draw(FEditorSession& Session,
						   const FAssetManager& Assets,
						   FAnimationLibrary& Library,
						   bool bGamePlays,
						   double DeltaSeconds)
{
	FScene& Scene = Session.GetScene();
	const FEntity Selection = Session.GetSelection();
	const bool bHasLayer = !Selection.IsNull() && Scene.GetRegistry().HasComponent<FAnimationLayerComponent>(Selection);
	const FEntity Player = Selection.IsNull() ? NullEntity : Scene.FindAnimationPlayer(Selection);
	const bool bLayer = bHasLayer && (bWantsLayer || Player != Selection);
	const FAnimationPlayback* const Playback = FindPlayback(Scene, bLayer ? Selection : Player, bLayer);
	const FAnimationId Animation = Playback != nullptr ? Playback->AnimationId : InvalidAnimationId;
	const FAnimationClip* const Clip = Library.FindAnimation(Animation);
	Select(Playback != nullptr ? (bLayer ? Selection : Player) : NullEntity, bLayer, Animation, Clip);
	if (bGamePlays)
	{
		PreviewTime.reset();
		bPreviewPlays = false;
	}

	if (!ImGui::Begin(AnimationPanelName))
	{
		ImGui::End();
		return;
	}
	if (bHasLayer && Player == Selection)
	{
		if (ImGui::RadioButton("Player", !bWantsLayer))
		{
			bWantsLayer = false;
		}
		ImGui::SameLine();
		if (ImGui::RadioButton("Layer", bWantsLayer))
		{
			bWantsLayer = true;
		}
		ImGui::SameLine();
	}
	if (Clip == nullptr || Clip->Duration <= 0.0f)
	{
		ImGui::TextDisabled("%s",
							Playback == nullptr
								? "Select an entity with an AnimationPlayer or an AnimationLayer to see its animation."
							: Clip == nullptr ? "It plays no animation."
											  : "Its animation is a pose, without a length.");
		ImGui::End();
		return;
	}

	const float Duration = Clip->Duration;
	float Time = PreviewTime.value_or(std::clamp(Playback->Position, 0.0f, Duration));
	if (bPreviewPlays)
	{
		Time = std::fmod(Time + static_cast<float>(DeltaSeconds), Duration);
		PreviewTime = Time;
	}

	ImGui::BeginDisabled(bGamePlays);
	if (ImGui::Button(bPreviewPlays ? "Pause##Preview" : "Play##Preview"))
	{
		bPreviewPlays = !bPreviewPlays;
		PreviewTime = Time;
	}
	ImGui::SetItemTooltip("Shows the animation in the viewport, without changing the scene");
	ImGui::SameLine();
	ImGui::BeginDisabled(!PreviewTime.has_value());
	if (ImGui::Button("Reset##Preview"))
	{
		bPreviewPlays = false;
		PreviewTime.reset();
	}
	ImGui::SetItemTooltip("Shows it where the scene has it again");
	ImGui::EndDisabled();
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::Text("%s   %.2f of %.2f s", Clip->Name.c_str(), static_cast<double>(Time), static_cast<double>(Duration));

	bool bChanged = false;
	ImGui::SameLine();
	if (ImGui::Button("Add Event"))
	{
		// Named as the last one was: footsteps come in pairs.
		const std::string Name =
			Events.empty() ? "Event"
						   : Events[SelectedEvent >= 0 ? static_cast<size_t>(SelectedEvent) : Events.size() - 1].Name;
		Events.push_back({Time, Name});
		SelectedEvent = static_cast<int32>(Events.size()) - 1;
		bChanged = true;
	}
	ImGui::SetItemTooltip("The game's code hears of it each time the animation comes to where the timeline is now");
	if (SelectedEvent >= 0)
	{
		FAnimationEvent& Event = Events[static_cast<size_t>(SelectedEvent)];
		ImGui::SameLine();
		ImGui::SetNextItemWidth(160.0f);
		EditorInputText("##EventName", Event.Name, ImGuiInputTextFlags_None, "Name");
		bChanged |= ImGui::IsItemDeactivatedAfterEdit();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(80.0f);
		ImGui::DragFloat("##EventTime", &Event.Time, 0.01f, 0.0f, Duration, "%.2f s", ImGuiSliderFlags_AlwaysClamp);
		bChanged |= ImGui::IsItemDeactivatedAfterEdit();
		ImGui::SameLine();
		const bool bDelete = ImGui::Button("Delete Event") ||
							 (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
							  !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Delete, false));
		if (bDelete)
		{
			Events.erase(Events.begin() + SelectedEvent);
			SelectedEvent = -1;
			bChanged = true;
		}
	}

	FTimeline Timeline;
	Timeline.Left = ImGui::GetCursorScreenPos().x + 8.0f;
	// Room for the name of an event at the end.
	Timeline.Width = std::max(ImGui::GetContentRegionAvail().x - 90.0f, 50.0f);
	Timeline.End = Duration;
	const float Top = ImGui::GetCursorScreenPos().y;
	ImGui::BeginDisabled(bGamePlays);
	if (DrawTimelineRuler("##Times", Timeline, Time))
	{
		PreviewTime = Time;
		bPreviewPlays = false;
	}
	ImGui::EndDisabled();
	const float EventsTop = ImGui::GetItemRectMax().y + 2.0f;
	const float EventsHeight = ImGui::GetFrameHeight() * 1.25f;
	bChanged |= DrawEvents(Timeline, EventsTop, EventsHeight);
	DrawTimelineHead(Timeline, Time, Top, EventsTop + EventsHeight);
	ImGui::SetCursorScreenPos(ImVec2(Timeline.Left - 8.0f, EventsTop + EventsHeight + 4.0f));
	ImGui::Dummy(ImVec2(1.0f, 1.0f));

	if (bChanged)
	{
		Error.clear();
		std::erase_if(Events, [](const FAnimationEvent& Event) { return Event.Name.empty(); });
		SaveAnimationEventsOf(Assets, Library, ShownAnimation, Events, Error);
		if (SelectedEvent >= static_cast<int32>(Events.size()))
		{
			SelectedEvent = -1;
		}
	}
	if (!Error.empty())
	{
		ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.4f, 1.0f), "%s", Error.c_str());
	}
	ImGui::End();
}

bool FAnimationPanel::DrawEvents(const FTimeline& Timeline, float Top, float Height)
{
	ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(Timeline.Left, Top),
											  ImVec2(Timeline.Left + Timeline.Width, Top + Height),
											  ImGui::GetColorU32(ImGuiCol_FrameBg, 0.5f));
	bool bChanged = false;
	for (size_t Index = 0; Index < Events.size(); ++Index)
	{
		ImGui::PushID(static_cast<int>(Index));
		const FTimelineMark Mark = DrawTimelineMark("##Event",
													Timeline,
													Events[Index].Time,
													Top,
													Height,
													SelectedEvent == static_cast<int32>(Index),
													Events[Index].Name);
		ImGui::PopID();
		if (Mark.bPressed)
		{
			SelectedEvent = static_cast<int32>(Index);
		}
		bChanged |= Mark.bDropped;
	}
	return bChanged;
}

void FAnimationPanel::UpdatePoses(FScene& Scene, FAnimationLibrary& Library) const
{
	FAnimationPlayback* const Playback = PreviewTime ? FindPlayback(Scene, Shown, bShowsLayer) : nullptr;
	if (Playback == nullptr)
	{
		Library.UpdatePoses(Scene);
		return;
	}
	const float Position = std::exchange(Playback->Position, *PreviewTime);
	Library.UpdatePoses(Scene);
	Playback->Position = Position;
}
