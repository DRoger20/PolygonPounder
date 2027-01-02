#pragma once

#include "Core/CoreTypes.h"

#include <string_view>

/**
 * A number that stands for some texts, in their order: the same on every machine and in every run, so that files can
 * have it (64-bit FNV-1a). Line ends count alike on all systems. It is no protection against somebody who wants two
 * texts to have the same number.
 */
class FTextHash
{
public:
	void Add(std::string_view Text)
	{
		for (const char Letter : Text)
		{
			if (Letter != '\r')
			{
				AddByte(static_cast<uint8>(Letter));
			}
		}
		// So that "ab" and "c" differ from "a" and "bc".
		AddByte(0);
	}

	uint64 Get() const { return Value; }

private:
	void AddByte(uint8 Byte) { Value = (Value ^ Byte) * 1099511628211ull; }

	uint64 Value = 14695981039346656037ull;
};
