#include "Core/PathUtf8.h"

std::string PathToUtf8(const std::filesystem::path& Path)
{
	const std::u8string Text = Path.generic_u8string();
	return std::string(Text.begin(), Text.end());
}

std::filesystem::path PathFromUtf8(std::string_view Text)
{
	return std::filesystem::path(std::u8string(Text.begin(), Text.end()));
}
