#pragma once

#include "Core/CoreTypes.h"

#include <string_view>

/** Parses a size given as "WIDTHxHEIGHT" (such as "1280x720"), both positive; false, leaving the outputs, otherwise. */
bool ParseSize(std::string_view Text, uint32& OutWidth, uint32& OutHeight);
