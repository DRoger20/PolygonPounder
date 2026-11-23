#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/**
 * The engine's JSON document type (nlohmann/json). Object keys keep their insertion order and numbers with a
 * fraction are 32-bit floats, so saved files list properties in declaration order and print floats in their shortest
 * round-tripping form ("0.1", not "0.10000000149011612").
 *
 * Engine code never lets nlohmann throw: check a value's type (is_number(), is_string(), ...) before get<T>(), use
 * find() or contains() instead of at(), and parse and print only through the functions below.
 */
using FJson =
	nlohmann::basic_json<nlohmann::ordered_map, std::vector, std::string, bool, std::int64_t, std::uint64_t, float>;

/**
 * Parses JSON text. Comments (// and block) are allowed. On failure returns nullopt and, if OutError is given, a
 * message describing the problem (with its line and column for syntax errors). Numbers too large for a float are
 * rejected.
 */
std::optional<FJson> ParseJson(std::string_view Text, std::string* OutError = nullptr);

/** Formats as JSON text: tab indented when bPretty, otherwise on one line. Invalid UTF-8 is replaced, never fatal. */
std::string WriteJson(const FJson& Value, bool bPretty = true);

/** Reads and parses a JSON file. OutError receives the reason on failure. */
std::optional<FJson> LoadJsonFile(const std::filesystem::path& Path, std::string* OutError = nullptr);

/** Writes a JSON file (pretty printed, with a trailing newline). Returns false on I/O errors. */
bool SaveJsonFile(const std::filesystem::path& Path, const FJson& Value);
