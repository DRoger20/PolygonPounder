#pragma once

#include "Core/CoreTypes.h"

#include <functional>

/**
 * Lightweight handle to an entity. The generation makes stale handles (to destroyed entities whose index was
 * recycled) detectable.
 */
struct FEntity
{
	static constexpr uint32 InvalidIndex = 0xFFFFFFFFu;

	uint32 Index = InvalidIndex;
	uint32 Generation = 0;

	constexpr bool IsNull() const { return Index == InvalidIndex; }

	constexpr bool operator==(const FEntity&) const = default;
};

inline constexpr FEntity NullEntity{};

template <>
struct std::hash<FEntity>
{
	size_t operator()(const FEntity& Entity) const noexcept
	{
		return std::hash<uint64>{}((static_cast<uint64>(Entity.Generation) << 32) | Entity.Index);
	}
};
