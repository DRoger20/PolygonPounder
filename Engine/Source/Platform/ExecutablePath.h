#pragma once

#include <filesystem>

/**
 * The running program's executable file as an absolute path, or an empty path if the system cannot tell. Files a
 * program ships next to itself (such as the engine's managed assembly) are found from its folder.
 */
std::filesystem::path GetExecutablePath();
