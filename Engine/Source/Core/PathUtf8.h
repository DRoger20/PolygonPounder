#pragma once

#include <filesystem>
#include <string>
#include <string_view>

/**
 * A path as UTF-8 text in the generic format (forward slashes), the same on every platform: for log messages, JSON
 * documents and errors. Native APIs that need the system's separators convert with path::u8string themselves.
 */
std::string PathToUtf8(const std::filesystem::path& Path);

/** A path from UTF-8 text, such as a value of a JSON document or a command line argument read as UTF-8. */
std::filesystem::path PathFromUtf8(std::string_view Text);
