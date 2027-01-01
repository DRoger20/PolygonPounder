#include "Core/ImageIO.h"

#include <algorithm>
#include <bit>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>

// stb is configured to avoid <stdio.h> file APIs: files are read and written through std::fstream below.
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_ONLY_TGA
#define STBI_ONLY_HDR // Radiance .hdr is decoded in HdrImage.cpp
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

std::optional<FImageData> LoadImageFromMemory(const uint8* Data, size_t Size)
{
	if (Data == nullptr || Size == 0 || Size > static_cast<size_t>(INT_MAX))
	{
		return std::nullopt;
	}
	int Width = 0;
	int Height = 0;
	int Channels = 0;
	stbi_uc* Decoded = stbi_load_from_memory(Data, static_cast<int>(Size), &Width, &Height, &Channels, 4);
	if (Decoded == nullptr || Width <= 0 || Height <= 0)
	{
		stbi_image_free(Decoded);
		return std::nullopt;
	}

	FImageData Image;
	Image.Width = static_cast<uint32>(Width);
	Image.Height = static_cast<uint32>(Height);
	Image.Pixels.assign(Decoded, Decoded + static_cast<size_t>(Width) * static_cast<size_t>(Height) * 4);
	stbi_image_free(Decoded);
	return Image;
}

std::optional<FImageData> LoadImageFromFile(const std::string& Path)
{
	std::ifstream File(Path, std::ios::binary);
	if (!File)
	{
		return std::nullopt;
	}
	const std::vector<uint8> Bytes((std::istreambuf_iterator<char>(File)), std::istreambuf_iterator<char>());
	return LoadImageFromMemory(Bytes.data(), Bytes.size());
}

std::optional<FHeightImage> LoadHeightImageFromMemory(const uint8* Data, size_t Size)
{
	if (Data == nullptr || Size == 0 || Size > static_cast<size_t>(INT_MAX))
	{
		return std::nullopt;
	}
	FHeightImage Image;
	const auto SetValues = [&Image](const uint16* Values)
	{
		const size_t NumValues = static_cast<size_t>(Image.Width) * Image.Height;
		Image.Values.reserve(NumValues);
		std::transform(Values,
					   Values + NumValues,
					   std::back_inserter(Image.Values),
					   [](uint16 Value) { return static_cast<float>(Value) / 65535.0f; });
	};
	int Width = 0;
	int Height = 0;
	int Channels = 0;
	if (stbi_us* Decoded = stbi_load_16_from_memory(Data, static_cast<int>(Size), &Width, &Height, &Channels, 1))
	{
		Image.Width = static_cast<uint32>(Width);
		Image.Height = static_cast<uint32>(Height);
		SetValues(Decoded);
		stbi_image_free(Decoded);
		return Image;
	}
	const size_t NumValues = Size / sizeof(uint16);
	const uint32 Side = static_cast<uint32>(std::lround(std::sqrt(static_cast<double>(NumValues))));
	if (Side < 2 || static_cast<size_t>(Side) * Side * sizeof(uint16) != Size)
	{
		return std::nullopt;
	}
	static_assert(std::endian::native == std::endian::little, "Raw heights are little-endian");
	std::vector<uint16> Values(NumValues);
	std::memcpy(Values.data(), Data, Size);
	Image.Width = Side;
	Image.Height = Side;
	SetValues(Values.data());
	return Image;
}

std::vector<uint8> EncodePng(const FImageData& Image)
{
	if (!Image.IsValid() || Image.Width > INT_MAX / 4 || Image.Height > static_cast<uint32>(INT_MAX))
	{
		return {};
	}
	int EncodedSize = 0;
	unsigned char* Encoded = stbi_write_png_to_mem(Image.Pixels.data(),
												   static_cast<int>(Image.Width) * 4,
												   static_cast<int>(Image.Width),
												   static_cast<int>(Image.Height),
												   4,
												   &EncodedSize);
	if (Encoded == nullptr)
	{
		return {};
	}
	std::vector<uint8> Result(Encoded, Encoded + EncodedSize);
	STBIW_FREE(Encoded);
	return Result;
}

bool SavePng(const std::string& Path, const FImageData& Image)
{
	const std::vector<uint8> Bytes = EncodePng(Image);
	if (Bytes.empty())
	{
		return false;
	}
	std::ofstream File(Path, std::ios::binary | std::ios::trunc);
	if (!File)
	{
		return false;
	}
	File.write(reinterpret_cast<const char*>(Bytes.data()), static_cast<std::streamsize>(Bytes.size()));
	return static_cast<bool>(File);
}
