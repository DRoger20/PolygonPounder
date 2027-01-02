#pragma once

#include <filesystem>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

/** A field that names a file of the project, for windows that are no Details panel. */
class FFileChooser
{
public:
	explicit FFileChooser(std::filesystem::path InProjectRoot) : ProjectRoot(std::move(InProjectRoot)) {}

	/**
	 * Shows the path, with a list of the project's files whose names have one of the endings to choose from. Files can
	 * be dropped on it from the Content Browser. NoneLabel stands for an empty path, and is offered too unless
	 * bCanBeNone is false. A path that there is no file for says so below. Returns true in the frame the path changes.
	 */
	bool Edit(const char* Label,
			  std::string& Path,
			  const char* NoneLabel,
			  std::initializer_list<std::string_view> Endings,
			  bool bCanBeNone = true);

private:
	std::filesystem::path ProjectRoot;
	/** Those that the open list offers. */
	std::vector<std::string> Files;
};

/** The endings of images that are textures. */
inline constexpr std::initializer_list<std::string_view> TextureFileEndings = {".png", ".jpg", ".jpeg", ".bmp", ".tga"};
