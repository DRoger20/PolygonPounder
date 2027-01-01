#pragma once

#include "Core/Animation.h"
#include "Core/Json.h"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

/*
 * The events of a model file's animations (FAnimationClip::Events) are in a JSON file beside it, since the programs
 * that write model files know nothing of them and write the file anew: "Hero.fbx.events.json" for "Hero.fbx".
 *
 *   {
 *     "Format": "PolygonPounder.AnimationEvents",
 *     "Version": 1,
 *     "Animations": { "Walk": [{ "Time": 0.2, "Name": "Footstep" }, { "Time": 0.7, "Name": "Footstep" }] }
 *   }
 */

/** Events by the name of their animation in the model file. */
using FAnimationEvents = std::map<std::string, std::vector<FAnimationEvent>>;

/** Reads one event, in the form above; false with the reason if it is none. */
bool ReadAnimationEvent(const FJson& Json, FAnimationEvent& OutEvent, std::string& OutError);

/** Where the events of a model file's animations are. */
std::filesystem::path GetAnimationEventsFile(const std::filesystem::path& ModelFile);

/**
 * The events of a model file's animations; none without a file. What is wrong in it is logged and left out. nullopt if
 * there is a file with something else in it.
 */
std::optional<FAnimationEvents> LoadAnimationEvents(const std::filesystem::path& ModelFile);

/**
 * Writes the events of a model file's animations, or removes their file if there are none. Returns false with the
 * reason if it cannot.
 */
bool SaveAnimationEvents(const std::filesystem::path& ModelFile, const FAnimationEvents& Events, std::string& OutError);
