#include "Core/ProjectIcon.h"

#include "Core/ImageIO.h"
#include "Core/PathUtf8.h"
#include "Core/Project.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <system_error>

namespace
{
constexpr uint32 IconSizes[] = {16, 24, 32, 48, 64, 128, 256};
} // namespace

std::optional<FImageData>
LoadProjectIcon(const std::filesystem::path& ProjectRoot, const FProject& Project, std::string& OutProblem)
{
	const std::string Name = Project.Icon.empty() ? DefaultProjectIconName : Project.Icon;
	const std::filesystem::path File = ProjectRoot / PathFromUtf8(Name);
	std::error_code Error;
	if (!std::filesystem::is_regular_file(File, Error))
	{
		if (!Project.Icon.empty())
		{
			OutProblem = "The icon " + Name + " does not exist";
		}
		return std::nullopt;
	}
	std::ifstream Stream(File, std::ios::binary);
	const std::vector<uint8> Bytes((std::istreambuf_iterator<char>(Stream)), std::istreambuf_iterator<char>());
	std::optional<FImageData> Image = LoadImageFromMemory(Bytes.data(), Bytes.size());
	if (!Image)
	{
		OutProblem = "The icon " + Name + " is no image that can be read (PNG, JPEG, BMP or TGA)";
	}
	return Image;
}

std::vector<FImageData> MakeIconImages(const FImageData& Image)
{
	std::vector<FImageData> Images;
	if (!Image.IsValid())
	{
		return Images;
	}
	const uint32 LongSide = std::max(Image.Width, Image.Height);
	for (const uint32 Size : IconSizes)
	{
		if (Size > LongSide && !Images.empty())
		{
			break;
		}
		Images.push_back(MakeSquareImage(Image, Size));
	}
	return Images;
}
