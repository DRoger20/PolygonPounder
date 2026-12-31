#pragma once

#include "Core/ImageData.h"

#include <filesystem>
#include <string>
#include <vector>

/**
 * Gives an executable file, which must not be running, its icon: the same picture in several sizes (MakeIconImages).
 * That of an earlier call is replaced. Only Windows has icons in executables; elsewhere this does nothing and succeeds.
 * False, with the reason, if the file cannot be changed.
 */
bool SetExecutableIcon(const std::filesystem::path& Executable,
					   const std::vector<FImageData>& Images,
					   std::string& OutError);
