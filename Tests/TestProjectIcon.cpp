#include "Core/ImageIO.h"
#include "Core/Project.h"
#include "Core/ProjectIcon.h"
#include "Platform/ExecutableIcon.h"
#include "Platform/ExecutablePath.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace
{
const FColor8 Red{255, 0, 0, 255};
const FColor8 Blue{0, 0, 255, 255};
const FColor8 Nothing{0, 0, 0, 0};

struct FIconFolder
{
	std::filesystem::path Folder = std::filesystem::temp_directory_path() / "pp_project_icon";

	FIconFolder()
	{
		std::filesystem::remove_all(Folder);
		std::filesystem::create_directories(Folder);
	}

	~FIconFolder()
	{
		std::error_code Error;
		std::filesystem::remove_all(Folder, Error);
	}

	FIconFolder(const FIconFolder&) = delete;
	FIconFolder& operator=(const FIconFolder&) = delete;

	void WriteImage(const std::string& Name, const FColor8& Color) const
	{
		const std::vector<uint8> Png = EncodePng(FImageData::CreateSolid(4, 4, Color));
		std::ofstream(Folder / Name, std::ios::binary)
			.write(reinterpret_cast<const char*>(Png.data()), static_cast<std::streamsize>(Png.size()));
	}
};
} // namespace

TEST_CASE("A project's icon is the image it names, or Icon.png")
{
	const FIconFolder Files;
	FProject Project;
	std::string Problem;
	// Having none is no problem.
	CHECK_FALSE(LoadProjectIcon(Files.Folder, Project, Problem).has_value());
	CHECK(Problem.empty());

	Files.WriteImage("Icon.png", Red);
	Files.WriteImage("Ball.png", Blue);
	std::optional<FImageData> Icon = LoadProjectIcon(Files.Folder, Project, Problem);
	REQUIRE(Icon.has_value());
	CHECK(Icon->GetPixel(0, 0) == Red);
	Project.Icon = "Ball.png";
	Icon = LoadProjectIcon(Files.Folder, Project, Problem);
	REQUIRE(Icon.has_value());
	CHECK(Icon->GetPixel(0, 0) == Blue);
	CHECK(Problem.empty());

	Project.Icon = "Gone.png";
	CHECK_FALSE(LoadProjectIcon(Files.Folder, Project, Problem).has_value());
	CHECK(Problem == "The icon Gone.png does not exist");
	std::ofstream(Files.Folder / "Text.png") << "no image";
	Project.Icon = "Text.png";
	CHECK_FALSE(LoadProjectIcon(Files.Folder, Project, Problem).has_value());
	CHECK(Problem.find("no image") != std::string::npos);
}

TEST_CASE("Icons come in the sizes that systems show, as far as the image has them")
{
	const auto SizesOf = [](uint32 Width, uint32 Height)
	{
		std::vector<uint32> Sizes;
		for (const FImageData& Icon : MakeIconImages(FImageData::CreateSolid(Width, Height, Red)))
		{
			CHECK(Icon.IsValid());
			CHECK(Icon.Width == Icon.Height);
			CHECK(Icon.GetPixel(Icon.Width / 2, Icon.Height / 2) == Red);
			Sizes.push_back(Icon.Width);
		}
		return Sizes;
	};
	CHECK(SizesOf(512, 512) == std::vector<uint32>{16, 24, 32, 48, 64, 128, 256});
	CHECK(SizesOf(256, 256) == std::vector<uint32>{16, 24, 32, 48, 64, 128, 256});
	CHECK(SizesOf(33, 20) == std::vector<uint32>{16, 24, 32});
	// There is always one, if need be a larger one than the image.
	CHECK(SizesOf(1, 1) == std::vector<uint32>{16});
	CHECK(MakeIconImages(FImageData{}).empty());
}

TEST_CASE("An icon's sizes are means of the image, and an image that is not square is in the middle")
{
	// Each pixel of the smallest is the mean of 2 x 2, where what cannot be seen does not count as a colour.
	FImageData Fine = FImageData::CreateSolid(32, 32, Red);
	for (uint32 Y = 0; Y < 32; ++Y)
	{
		Fine.SetPixel(1, Y, FColor8{0, 0, 255, 255});
		Fine.SetPixel(3, Y, FColor8{0, 255, 0, 0});
	}
	const std::vector<FImageData> Icons = MakeIconImages(Fine);
	REQUIRE(Icons.size() == 3);
	CHECK(Icons[0].GetPixel(0, 0) == FColor8{128, 0, 128, 255});
	CHECK(Icons[0].GetPixel(1, 0) == FColor8{255, 0, 0, 128});
	CHECK(Icons[0].GetPixel(2, 15) == Red);
	// In its own size it is the image itself.
	CHECK(Icons[2].GetPixel(0, 5) == Red);
	CHECK(Icons[2].GetPixel(1, 5) == Blue);
	CHECK(Icons[2].GetPixel(3, 5) == Nothing);

	const std::vector<FImageData> Wide = MakeIconImages(FImageData::CreateSolid(16, 8, Red));
	REQUIRE(Wide.size() == 1);
	CHECK(Wide[0].GetPixel(8, 3) == Nothing);
	CHECK(Wide[0].GetPixel(0, 4) == Red);
	CHECK(Wide[0].GetPixel(15, 11) == Red);
	CHECK(Wide[0].GetPixel(8, 12) == Nothing);
	const std::vector<FImageData> Tall = MakeIconImages(FImageData::CreateSolid(8, 16, Red));
	REQUIRE(Tall.size() == 1);
	CHECK(Tall[0].GetPixel(3, 8) == Nothing);
	CHECK(Tall[0].GetPixel(4, 0) == Red);
	CHECK(Tall[0].GetPixel(12, 15) == Nothing);
}

#if defined(_WIN32)
namespace
{
/** The picture that Windows shows for an executable in a size, drawn over black. */
std::optional<FImageData> DrawExecutableIcon(const std::filesystem::path& Executable, int32 Size)
{
	HICON Icon = nullptr;
	UINT Id = 0;
	if (PrivateExtractIconsW(Executable.c_str(), 0, Size, Size, &Icon, &Id, 1, 0) != 1 || Icon == nullptr)
	{
		return std::nullopt;
	}
	BITMAPINFO Info{};
	Info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
	Info.bmiHeader.biWidth = Size;
	Info.bmiHeader.biHeight = -Size;
	Info.bmiHeader.biPlanes = 1;
	Info.bmiHeader.biBitCount = 32;
	void* Pixels = nullptr;
	const HDC Context = CreateCompatibleDC(nullptr);
	const HBITMAP Bitmap = CreateDIBSection(Context, &Info, DIB_RGB_COLORS, &Pixels, nullptr, 0);
	const HGDIOBJ Previous = SelectObject(Context, Bitmap);
	const bool bDrawn = DrawIconEx(Context, 0, 0, Icon, Size, Size, 0, nullptr, DI_NORMAL) != 0;
	GdiFlush();
	FImageData Image = FImageData::CreateSolid(static_cast<uint32>(Size), static_cast<uint32>(Size), Nothing);
	const uint8* Source = static_cast<const uint8*>(Pixels);
	for (size_t Index = 0; Index < Image.Pixels.size(); Index += 4)
	{
		Image.Pixels[Index] = Source[Index + 2];
		Image.Pixels[Index + 1] = Source[Index + 1];
		Image.Pixels[Index + 2] = Source[Index];
		Image.Pixels[Index + 3] = 255;
	}
	SelectObject(Context, Previous);
	DeleteObject(Bitmap);
	DeleteDC(Context);
	DestroyIcon(Icon);
	return bDrawn ? std::optional<FImageData>(std::move(Image)) : std::nullopt;
}
} // namespace

TEST_CASE("Windows shows the icon that an executable was given, in every size")
{
	const FIconFolder Files;
	const std::filesystem::path Program = Files.Folder / "Game.exe";
	std::filesystem::copy_file(GetExecutablePath(), Program);
	CHECK_FALSE(DrawExecutableIcon(Program, 32).has_value());

	// The top half red, the bottom half blue, with a hole in the top left corner.
	FImageData Image = FImageData::CreateSolid(256, 256, Red);
	for (uint32 Y = 0; Y < 256; ++Y)
	{
		for (uint32 X = 0; X < 256; ++X)
		{
			if (Y >= 128)
			{
				Image.SetPixel(X, Y, Blue);
			}
			else if (X < 64 && Y < 64)
			{
				Image.SetPixel(X, Y, Nothing);
			}
		}
	}
	std::string Error;
	REQUIRE_MESSAGE(SetExecutableIcon(Program, MakeIconImages(Image), Error), Error);
	for (const int32 Size : {16, 24, 32, 48, 64, 128, 256})
	{
		CAPTURE(Size);
		const std::optional<FImageData> Shown = DrawExecutableIcon(Program, Size);
		REQUIRE(Shown.has_value());
		const uint32 Eighth = static_cast<uint32>(Size) / 8;
		CHECK(Shown->GetPixel(Eighth, Eighth) == FColor8{0, 0, 0, 255});
		CHECK(Shown->GetPixel(Eighth * 6, Eighth) == Red);
		CHECK(Shown->GetPixel(Eighth, Eighth * 6) == Blue);
	}

	// Another one takes its place.
	REQUIRE_MESSAGE(SetExecutableIcon(Program, MakeIconImages(FImageData::CreateSolid(16, 16, Blue)), Error), Error);
	const std::optional<FImageData> Replaced = DrawExecutableIcon(Program, 16);
	REQUIRE(Replaced.has_value());
	CHECK(Replaced->GetPixel(8, 2) == Blue);
}

TEST_CASE("Files that are no executables get no icon, and wrong images are refused")
{
	const FIconFolder Files;
	const std::filesystem::path Program = Files.Folder / "Text.exe";
	std::ofstream(Program) << "no program";
	std::string Error;
	const std::vector<FImageData> Images = MakeIconImages(FImageData::CreateSolid(16, 16, Red));
	CHECK_FALSE(SetExecutableIcon(Program, Images, Error));
	CHECK(Error.find("Cannot put the icon into") != std::string::npos);
	CHECK_FALSE(SetExecutableIcon(Files.Folder / "Gone.exe", Images, Error));
	CHECK_FALSE(SetExecutableIcon(Program, {}, Error));
	CHECK(Error == "An icon needs an image");
	CHECK_FALSE(SetExecutableIcon(Program, {FImageData::CreateSolid(16, 8, Red)}, Error));
	CHECK_FALSE(SetExecutableIcon(Program, {FImageData::CreateSolid(512, 512, Red)}, Error));
	CHECK(Error.find("square") != std::string::npos);
}
#endif
