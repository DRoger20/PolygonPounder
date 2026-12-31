#include "Core/ProjectIcon.h"

#include "Core/ImageIO.h"
#include "Core/PathUtf8.h"
#include "Core/Project.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <system_error>

namespace
{
constexpr uint32 IconSizes[] = {16, 24, 32, 48, 64, 128, 256};

/** The mean of a square of the image, whose sides may lie within pixels; beside the image there is nothing. */
FColor8 SampleSquare(const FImageData& Image, double Left, double Top, double Side)
{
	double Color[3] = {0.0, 0.0, 0.0};
	double Alpha = 0.0;
	const int64 LastX = std::min<int64>(static_cast<int64>(std::ceil(Left + Side)), Image.Width);
	const int64 LastY = std::min<int64>(static_cast<int64>(std::ceil(Top + Side)), Image.Height);
	for (int64 Y = std::max<int64>(static_cast<int64>(std::floor(Top)), 0); Y < LastY; ++Y)
	{
		const double Rows =
			std::min<double>(static_cast<double>(Y) + 1.0, Top + Side) - std::max<double>(static_cast<double>(Y), Top);
		for (int64 X = std::max<int64>(static_cast<int64>(std::floor(Left)), 0); X < LastX; ++X)
		{
			const double Columns = std::min<double>(static_cast<double>(X) + 1.0, Left + Side) -
								   std::max<double>(static_cast<double>(X), Left);
			const FColor8 Pixel = Image.GetPixel(static_cast<uint32>(X), static_cast<uint32>(Y));
			// What cannot be seen must not colour what can.
			const double Weight = Rows * Columns * Pixel.A;
			Color[0] += Weight * Pixel.R;
			Color[1] += Weight * Pixel.G;
			Color[2] += Weight * Pixel.B;
			Alpha += Weight;
		}
	}
	if (Alpha <= 0.0)
	{
		return FColor8{0, 0, 0, 0};
	}
	const auto ToByte = [](double Value) { return static_cast<uint8>(std::clamp(std::lround(Value), 0l, 255l)); };
	return FColor8{
		ToByte(Color[0] / Alpha), ToByte(Color[1] / Alpha), ToByte(Color[2] / Alpha), ToByte(Alpha / (Side * Side))};
}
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
	const double Left = (static_cast<double>(Image.Width) - LongSide) / 2.0;
	const double Top = (static_cast<double>(Image.Height) - LongSide) / 2.0;
	for (const uint32 Size : IconSizes)
	{
		if (Size > LongSide && !Images.empty())
		{
			break;
		}
		FImageData& Icon = Images.emplace_back(FImageData::CreateSolid(Size, Size, FColor8{0, 0, 0, 0}));
		const double Side = static_cast<double>(LongSide) / Size;
		for (uint32 Y = 0; Y < Size; ++Y)
		{
			for (uint32 X = 0; X < Size; ++X)
			{
				Icon.SetPixel(X, Y, SampleSquare(Image, Left + X * Side, Top + Y * Side, Side));
			}
		}
	}
	return Images;
}
