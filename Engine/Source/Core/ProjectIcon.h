#pragma once

#include "Core/ImageData.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

struct FProject;

/** The file of a project's folder that is its icon unless Project.json's "Icon" names another. */
inline constexpr const char* DefaultProjectIconName = "Icon.png";

/**
 * The image that stands for a game, on its window and on its executable: the one Project.json's Icon names, or the
 * project's Icon.png if there is one. Nothing if the project has none, or, with the reason in OutProblem, if the one it
 * names cannot be read.
 */
std::optional<FImageData>
LoadProjectIcon(const std::filesystem::path& ProjectRoot, const FProject& Project, std::string& OutProblem);

/**
 * An icon in the sizes that systems show icons at, from 16 to 256 pixels wide, the smallest first: those that the image
 * is large enough for, and always the smallest. All of them are square: an image that is not is in the middle, with
 * nothing beside it. Empty for an invalid image.
 */
std::vector<FImageData> MakeIconImages(const FImageData& Image);
