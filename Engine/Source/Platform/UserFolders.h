#pragma once

#include <filesystem>

/**
 * The folder where the system wants programs to keep a user's files that the user does not open themself, such as saved
 * games, each program in a folder of its own: %LOCALAPPDATA% on Windows, ~/Library/Application Support on macOS, and
 * $XDG_DATA_HOME, or ~/.local/share without it, on Linux. An empty path if the system cannot tell.
 */
std::filesystem::path GetUserDataFolder();
