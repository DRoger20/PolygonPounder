#pragma once

#include "Core/CoreTypes.h"

#include <bit>
#include <cstring>
#include <filesystem>
#include <optional>
#include <span>
#include <vector>

// For the engine's own binary files.

static_assert(std::endian::native == std::endian::little, "Binary files have the numbers of little-endian machines");

template <typename T>
void AppendBytes(std::vector<uint8>& Out, std::span<const T> Values)
{
	const size_t Start = Out.size();
	Out.resize(Start + Values.size_bytes());
	if (!Values.empty())
	{
		std::memcpy(Out.data() + Start, Values.data(), Values.size_bytes());
	}
}

/** Reads numbers one after the other, and none once there are too few. */
struct FByteReader
{
	std::span<const uint8> Bytes;
	bool bOk = true;

	template <typename T>
	void Read(std::span<T> Out)
	{
		if (!bOk || Bytes.size() < Out.size_bytes())
		{
			bOk = false;
			return;
		}
		if (!Out.empty())
		{
			std::memcpy(Out.data(), Bytes.data(), Out.size_bytes());
		}
		Bytes = Bytes.subspan(Out.size_bytes());
	}

	template <typename T>
	T Read()
	{
		T Value{};
		Read(std::span<T>(&Value, 1));
		return Value;
	}
};

/** All of a file, or nothing if it cannot be read. */
std::optional<std::vector<uint8>> ReadFileBytes(const std::filesystem::path& File);

/**
 * Writes a file beside the one that is there, making its folder if there is none, and then puts it in its place, so
 * that nobody ever reads half of one. False if it cannot be written; the old one is as it was then.
 */
bool ReplaceFile(const std::filesystem::path& File, std::span<const uint8> Bytes);
