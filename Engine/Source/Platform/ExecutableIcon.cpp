#include "Platform/ExecutableIcon.h"

#if defined(_WIN32)
#include "Core/ImageIO.h"
#include "Core/PathUtf8.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <system_error>

namespace
{
/** The name by which GLFW finds the icon that its windows have until they are given another. */
constexpr const wchar_t* IconGroupName = L"GLFW_ICON";
/** RT_ICON and RT_GROUP_ICON, whose own type depends on whether the program is compiled for Unicode. */
constexpr WORD IconType = 3;
constexpr WORD IconGroupType = 14;
constexpr uint32 PngSize = 256;
constexpr WORD NeutralLanguage = MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL);

/** Bytes as files and resources of Windows have them: the lowest byte of a number first, and nothing in between. */
struct FByteWriter
{
	std::vector<uint8> Bytes;

	void Add8(uint32 Value) { Bytes.push_back(static_cast<uint8>(Value & 0xff)); }

	void Add16(uint32 Value)
	{
		Add8(Value);
		Add8(Value >> 8);
	}

	void Add32(uint32 Value)
	{
		Add16(Value);
		Add16(Value >> 16);
	}
};

/**
 * One image of an icon. The largest is a PNG, as everywhere on Windows; the others are bitmaps, which programs that
 * know no PNGs in icons can show too: a header, the pixels from the bottom row up, and a mask of one bit for each
 * pixel, whose rows are multiples of 4 bytes, for what does not know alpha.
 */
std::vector<uint8> EncodeIconImage(const FImageData& Image)
{
	if (Image.Width >= PngSize)
	{
		return EncodePng(Image);
	}
	FByteWriter Writer;
	Writer.Add32(40);
	Writer.Add32(Image.Width);
	// Of the pixels and the mask together.
	Writer.Add32(Image.Height * 2);
	Writer.Add16(1);
	Writer.Add16(32);
	for (int32 Unused = 0; Unused < 6; ++Unused)
	{
		Writer.Add32(0);
	}
	for (uint32 Row = Image.Height; Row-- > 0;)
	{
		for (uint32 X = 0; X < Image.Width; ++X)
		{
			const FColor8 Pixel = Image.GetPixel(X, Row);
			Writer.Add8(Pixel.B);
			Writer.Add8(Pixel.G);
			Writer.Add8(Pixel.R);
			Writer.Add8(Pixel.A);
		}
	}
	const uint32 MaskRowBytes = (Image.Width + 31) / 32 * 4;
	for (uint32 Row = Image.Height; Row-- > 0;)
	{
		std::vector<uint8> Mask(MaskRowBytes, 0);
		for (uint32 X = 0; X < Image.Width; ++X)
		{
			if (Image.GetPixel(X, Row).A == 0)
			{
				Mask[X / 8] = static_cast<uint8>(Mask[X / 8] | (0x80u >> (X % 8)));
			}
		}
		Writer.Bytes.insert(Writer.Bytes.end(), Mask.begin(), Mask.end());
	}
	return Writer.Bytes;
}

bool AddResource(HANDLE Update, WORD Type, const wchar_t* Name, std::vector<uint8>& Bytes)
{
	return UpdateResourceW(
			   Update, MAKEINTRESOURCEW(Type), Name, NeutralLanguage, Bytes.data(), static_cast<DWORD>(Bytes.size())) !=
		   0;
}

/** The images, numbered from 1, and the group that lists them. */
bool AddIcon(HANDLE Update, const std::vector<FImageData>& Images)
{
	FByteWriter Group;
	Group.Add16(0);
	Group.Add16(1);
	Group.Add16(static_cast<uint32>(Images.size()));
	uint32 Number = 0;
	for (const FImageData& Image : Images)
	{
		++Number;
		std::vector<uint8> Bytes = EncodeIconImage(Image);
		if (Bytes.empty() || !AddResource(Update, IconType, MAKEINTRESOURCEW(Number), Bytes))
		{
			return false;
		}
		// 256 does not fit into a byte and is written as 0.
		Group.Add8(Image.Width);
		Group.Add8(Image.Height);
		Group.Add16(0);
		Group.Add16(1);
		Group.Add16(32);
		Group.Add32(static_cast<uint32>(Bytes.size()));
		Group.Add16(Number);
	}
	return AddResource(Update, IconGroupType, IconGroupName, Group.Bytes);
}
} // namespace

bool SetExecutableIcon(const std::filesystem::path& Executable,
					   const std::vector<FImageData>& Images,
					   std::string& OutError)
{
	for (const FImageData& Image : Images)
	{
		if (!Image.IsValid() || Image.Width != Image.Height || Image.Width > PngSize)
		{
			OutError = "An icon's images must be square, and at most 256 pixels wide";
			return false;
		}
	}
	if (Images.empty())
	{
		OutError = "An icon needs an image";
		return false;
	}
	const HANDLE Update = BeginUpdateResourceW(Executable.c_str(), FALSE);
	const bool bAdded = Update != nullptr && AddIcon(Update, Images);
	DWORD Code = bAdded ? ERROR_SUCCESS : GetLastError();
	if (Update != nullptr && !EndUpdateResourceW(Update, bAdded ? FALSE : TRUE) && bAdded)
	{
		Code = GetLastError();
	}
	else if (bAdded)
	{
		return true;
	}
	OutError = "Cannot put the icon into " + PathToUtf8(Executable) + ": " +
			   std::system_category().message(static_cast<int>(Code));
	return false;
}
#else
bool SetExecutableIcon(const std::filesystem::path&, const std::vector<FImageData>&, std::string&)
{
	return true;
}
#endif
