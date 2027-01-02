#pragma once

#include <filesystem>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

/**
 * The files of a project whose names have one of the endings, such as ".scene.json" (in small letters; capitals in
 * names do not matter), as paths in the project, sorted. What is not the project's content is left out: hidden files
 * and folders, those that builds make, saved games and exported games.
 */
std::vector<std::string> ListProjectFiles(const std::filesystem::path& ProjectRoot,
										  std::initializer_list<std::string_view> Endings);
