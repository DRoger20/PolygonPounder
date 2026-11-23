#include "Core/HdrImage.h"

#include "Core/EnvironmentMap.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <fstream>
#include <iterator>

// stb_image / stb_image_write implementations live in ImageIO.cpp; here we only need the declarations.
#define STBI_NO_STDIO
#include <stb_image.h>
#define STBI_WRITE_NO_STDIO
#include <stb_image_write.h>

bool FHdrImage::IsValid() const
{
	return Width > 0 && Height > 0 && Pixels.size() == static_cast<size_t>(Width) * static_cast<size_t>(Height);
}

glm::vec3 FHdrImage::GetPixel(uint32 X, uint32 Y) const
{
	if (X >= Width || Y >= Height || !IsValid())
	{
		return glm::vec3(0.0f);
	}
	return Pixels[static_cast<size_t>(Y) * Width + X];
}

void FHdrImage::SetPixel(uint32 X, uint32 Y, const glm::vec3& Color)
{
	if (X < Width && Y < Height && IsValid())
	{
		Pixels[static_cast<size_t>(Y) * Width + X] = Color;
	}
}

glm::vec3 FHdrImage::SampleEquirect(const glm::vec2& UV) const
{
	if (!IsValid())
	{
		return glm::vec3(0.0f);
	}
	const float X = UV.x * static_cast<float>(Width) - 0.5f;
	const float Y = std::clamp(UV.y * static_cast<float>(Height) - 0.5f, 0.0f, static_cast<float>(Height - 1));
	const float FloorX = std::floor(X);
	const float FloorY = std::floor(Y);
	const float FractX = X - FloorX;
	const float FractY = Y - FloorY;

	const int W = static_cast<int>(Width);
	const auto WrapX = [W](int Value) { return static_cast<uint32>(((Value % W) + W) % W); };
	const uint32 X0 = WrapX(static_cast<int>(FloorX));
	const uint32 X1 = WrapX(static_cast<int>(FloorX) + 1);
	const uint32 Y0 = static_cast<uint32>(FloorY);
	const uint32 Y1 = std::min(Y0 + 1, Height - 1);

	const glm::vec3 Top = glm::mix(GetPixel(X0, Y0), GetPixel(X1, Y0), FractX);
	const glm::vec3 Bottom = glm::mix(GetPixel(X0, Y1), GetPixel(X1, Y1), FractX);
	return glm::mix(Top, Bottom, FractY);
}

FHdrImage FHdrImage::Downsampled() const
{
	FHdrImage Result;
	if (!IsValid())
	{
		return Result;
	}
	Result.Width = std::max(Width / 2, 1u);
	Result.Height = std::max(Height / 2, 1u);
	Result.Pixels.resize(static_cast<size_t>(Result.Width) * Result.Height);
	for (uint32 Y = 0; Y < Result.Height; ++Y)
	{
		for (uint32 X = 0; X < Result.Width; ++X)
		{
			const uint32 SrcX = std::min(X * 2, Width - 1);
			const uint32 SrcY = std::min(Y * 2, Height - 1);
			const uint32 SrcX1 = std::min(SrcX + 1, Width - 1);
			const uint32 SrcY1 = std::min(SrcY + 1, Height - 1);
			Result.SetPixel(
				X,
				Y,
				(GetPixel(SrcX, SrcY) + GetPixel(SrcX1, SrcY) + GetPixel(SrcX, SrcY1) + GetPixel(SrcX1, SrcY1)) *
					0.25f);
		}
	}
	return Result;
}

FHdrImage FHdrImage::CreateSolid(uint32 Width, uint32 Height, const glm::vec3& Color)
{
	FHdrImage Image;
	Image.Width = Width;
	Image.Height = Height;
	Image.Pixels.assign(static_cast<size_t>(Width) * Height, Color);
	return Image;
}

FHdrImage FHdrImage::CreateGradientSky(uint32 Width,
									   uint32 Height,
									   const glm::vec3& Zenith,
									   const glm::vec3& Horizon,
									   const glm::vec3& Ground,
									   const glm::vec3& SunDirection,
									   const glm::vec3& SunColor,
									   float SunRadiusRadians)
{
	FHdrImage Image = CreateSolid(Width, Height, Horizon);
	const float CosSun = std::cos(SunRadiusRadians);
	for (uint32 Y = 0; Y < Height; ++Y)
	{
		for (uint32 X = 0; X < Width; ++X)
		{
			const glm::vec2 UV((static_cast<float>(X) + 0.5f) / static_cast<float>(Width),
							   (static_cast<float>(Y) + 0.5f) / static_cast<float>(Height));
			const float Elevation = UV.y < 0.5f ? 1.0f - 2.0f * UV.y : -(2.0f * UV.y - 1.0f); // +1 up, -1 down
			glm::vec3 Color =
				Elevation >= 0.0f ? glm::mix(Horizon, Zenith, Elevation) : glm::mix(Horizon, Ground, -Elevation);
			if (SunRadiusRadians > 0.0f)
			{
				const glm::vec3 Direction = EquirectUVToDirection(UV);
				if (glm::dot(Direction, SunDirection) >= CosSun)
				{
					Color = SunColor;
				}
			}
			Image.SetPixel(X, Y, Color);
		}
	}
	return Image;
}

std::optional<FHdrImage> LoadHdrImageFromMemory(const uint8* Data, size_t Size)
{
	if (Data == nullptr || Size == 0 || Size > static_cast<size_t>(INT_MAX))
	{
		return std::nullopt;
	}
	int Width = 0;
	int Height = 0;
	int Channels = 0;
	float* Decoded = stbi_loadf_from_memory(Data, static_cast<int>(Size), &Width, &Height, &Channels, 3);
	if (Decoded == nullptr || Width <= 0 || Height <= 0)
	{
		stbi_image_free(Decoded);
		return std::nullopt;
	}
	FHdrImage Image;
	Image.Width = static_cast<uint32>(Width);
	Image.Height = static_cast<uint32>(Height);
	Image.Pixels.resize(static_cast<size_t>(Width) * static_cast<size_t>(Height));
	for (size_t Index = 0; Index < Image.Pixels.size(); ++Index)
	{
		Image.Pixels[Index] = glm::vec3(Decoded[Index * 3], Decoded[Index * 3 + 1], Decoded[Index * 3 + 2]);
	}
	stbi_image_free(Decoded);
	return Image;
}

std::optional<FHdrImage> LoadHdrImageFromFile(const std::string& Path)
{
	std::ifstream File(Path, std::ios::binary);
	if (!File)
	{
		return std::nullopt;
	}
	const std::vector<uint8> Bytes((std::istreambuf_iterator<char>(File)), std::istreambuf_iterator<char>());
	return LoadHdrImageFromMemory(Bytes.data(), Bytes.size());
}

std::vector<uint8> EncodeHdr(const FHdrImage& Image)
{
	if (!Image.IsValid() || Image.Width > static_cast<uint32>(INT_MAX) || Image.Height > static_cast<uint32>(INT_MAX))
	{
		return {};
	}
	std::vector<float> Floats;
	Floats.reserve(Image.Pixels.size() * 3);
	for (const glm::vec3& Pixel : Image.Pixels)
	{
		Floats.push_back(Pixel.r);
		Floats.push_back(Pixel.g);
		Floats.push_back(Pixel.b);
	}

	std::vector<uint8> Result;
	const auto Append = [](void* Context, void* Data, int Size)
	{
		std::vector<uint8>* Out = static_cast<std::vector<uint8>*>(Context);
		const uint8* Bytes = static_cast<const uint8*>(Data);
		Out->insert(Out->end(), Bytes, Bytes + Size);
	};
	if (stbi_write_hdr_to_func(
			Append, &Result, static_cast<int>(Image.Width), static_cast<int>(Image.Height), 3, Floats.data()) == 0)
	{
		return {};
	}
	return Result;
}
