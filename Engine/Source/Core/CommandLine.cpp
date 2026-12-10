#include "Core/CommandLine.h"

#include <charconv>
#include <system_error>

bool ParseSize(std::string_view Text, uint32& OutWidth, uint32& OutHeight)
{
	const size_t Separator = Text.find('x');
	if (Separator == std::string_view::npos)
	{
		return false;
	}
	uint32 Width = 0;
	uint32 Height = 0;
	const std::string_view WidthText = Text.substr(0, Separator);
	const std::string_view HeightText = Text.substr(Separator + 1);
	const auto [WidthEnd, WidthError] = std::from_chars(WidthText.data(), WidthText.data() + WidthText.size(), Width);
	const auto [HeightEnd, HeightError] =
		std::from_chars(HeightText.data(), HeightText.data() + HeightText.size(), Height);
	if (WidthError != std::errc() || HeightError != std::errc() || WidthEnd != WidthText.data() + WidthText.size() ||
		HeightEnd != HeightText.data() + HeightText.size() || Width == 0 || Height == 0)
	{
		return false;
	}
	OutWidth = Width;
	OutHeight = Height;
	return true;
}
