#include <doctest/doctest.h>

#include "Core/ImageData.h"
#include "Core/ImageIO.h"

#include <cstdio>
#include <filesystem>

namespace
{
const FColor8 Red{255, 0, 0, 255};
const FColor8 Blue{0, 0, 255, 255};
} // namespace

TEST_CASE("Solid images fill every pixel and validate")
{
	const FImageData Image = FImageData::CreateSolid(3, 2, Red);
	CHECK(Image.IsValid());
	CHECK(Image.Pixels.size() == 3 * 2 * 4);
	CHECK(Image.GetPixel(2, 1) == Red);
	CHECK(Image.GetPixel(3, 0) == FColor8{0, 0, 0, 0}); // Out of range reads as transparent black.

	FImageData Broken = Image;
	Broken.Pixels.pop_back();
	CHECK_FALSE(Broken.IsValid());
	CHECK_FALSE(FImageData{}.IsValid());
}

TEST_CASE("Checkerboard alternates cells starting with colour A at the top left")
{
	const FImageData Image = FImageData::CreateCheckerboard(4, 4, 2, Red, Blue);
	CHECK(Image.GetPixel(0, 0) == Red);
	CHECK(Image.GetPixel(1, 1) == Red);
	CHECK(Image.GetPixel(2, 0) == Blue);
	CHECK(Image.GetPixel(0, 2) == Blue);
	CHECK(Image.GetPixel(3, 3) == Red);

	// A zero cell size is clamped to one pixel instead of dividing by zero.
	const FImageData Fine = FImageData::CreateCheckerboard(2, 2, 0, Red, Blue);
	CHECK(Fine.GetPixel(1, 0) == Blue);
}

TEST_CASE("SetPixel ignores out-of-range writes")
{
	FImageData Image = FImageData::CreateSolid(2, 2, Red);
	Image.SetPixel(5, 5, Blue);
	Image.SetPixel(1, 1, Blue);
	CHECK(Image.GetPixel(1, 1) == Blue);
	CHECK(Image.GetPixel(0, 0) == Red);
}

TEST_CASE("Mip counts follow the larger dimension")
{
	CHECK(FImageData::CreateSolid(1, 1, Red).GetFullMipCount() == 1);
	CHECK(FImageData::CreateSolid(8, 8, Red).GetFullMipCount() == 4);
	CHECK(FImageData::CreateSolid(8, 2, Red).GetFullMipCount() == 4);
	CHECK(FImageData::CreateSolid(5, 3, Red).GetFullMipCount() == 3);
	CHECK(FImageData{}.GetFullMipCount() == 0);
}

TEST_CASE("Mip chain halves down to 1x1 and averages colours")
{
	const FImageData Base = FImageData::CreateCheckerboard(8, 8, 1, Red, Blue);
	const std::vector<FImageData> Mips = GenerateMipChain(Base);

	REQUIRE(Mips.size() == Base.GetFullMipCount() - 1);
	CHECK(Mips[0].Width == 4);
	CHECK(Mips[1].Width == 2);
	CHECK(Mips[2].Width == 1);
	CHECK(Mips[2].Height == 1);

	// Every 2x2 block of a 1 pixel checkerboard holds two red and two blue pixels.
	const FColor8 Average = Mips[0].GetPixel(1, 2);
	CHECK(Average.R == 128);
	CHECK(Average.B == 128);
	CHECK(Average.G == 0);
	CHECK(Average.A == 255);
	CHECK(Mips[2].GetPixel(0, 0) == Average);
}

TEST_CASE("Mip chain handles non-square and odd sizes")
{
	const FImageData Base = FImageData::CreateSolid(5, 3, Red);
	const std::vector<FImageData> Mips = GenerateMipChain(Base);
	REQUIRE(Mips.size() == 2);
	CHECK(Mips[0].Width == 2);
	CHECK(Mips[0].Height == 1);
	CHECK(Mips[1].Width == 1);
	CHECK(Mips[1].Height == 1);
	CHECK(Mips[1].GetPixel(0, 0) == Red);

	CHECK(GenerateMipChain(FImageData{}).empty());
	CHECK(GenerateMipChain(FImageData::CreateSolid(1, 1, Red)).empty());
}

TEST_CASE("Any image fits into a square: in the middle, smaller or larger, with nothing beside it")
{
	const FColor8 Nothing{0, 0, 0, 0};
	const FImageData Wide = FImageData::CreateCheckerboard(8, 4, 4, Red, Blue);
	const FImageData Small = MakeSquareImage(Wide, 4);
	REQUIRE(Small.IsValid());
	CHECK((Small.Width == 4 && Small.Height == 4));
	CHECK(Small.GetPixel(0, 0) == Nothing);
	CHECK(Small.GetPixel(0, 1) == Red);
	CHECK(Small.GetPixel(3, 2) == Blue);
	CHECK(Small.GetPixel(3, 3) == Nothing);

	const FImageData Large = MakeSquareImage(FImageData::CreateCheckerboard(2, 2, 1, Red, Blue), 6);
	CHECK(Large.GetPixel(2, 2) == Red);
	CHECK(Large.GetPixel(3, 2) == Blue);
	CHECK(Large.GetPixel(5, 5) == Red);

	CHECK_FALSE(MakeSquareImage(FImageData{}, 4).IsValid());
	CHECK_FALSE(MakeSquareImage(Wide, 0).IsValid());
}

TEST_CASE("PNG encoding round-trips pixel data exactly")
{
	FImageData Image = FImageData::CreateCheckerboard(7, 5, 2, Red, Blue);
	Image.SetPixel(3, 2, FColor8{10, 20, 30, 40});

	const std::vector<uint8> Png = EncodePng(Image);
	REQUIRE(Png.size() > 8);
	CHECK(Png[1] == 'P');
	CHECK(Png[2] == 'N');
	CHECK(Png[3] == 'G');

	const std::optional<FImageData> Decoded = LoadImageFromMemory(Png.data(), Png.size());
	REQUIRE(Decoded.has_value());
	CHECK(Decoded->Width == Image.Width);
	CHECK(Decoded->Height == Image.Height);
	CHECK(Decoded->Pixels == Image.Pixels);
}

TEST_CASE("Image loading rejects empty, corrupt and missing input")
{
	CHECK_FALSE(LoadImageFromMemory(nullptr, 0).has_value());
	const uint8 Garbage[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
	CHECK_FALSE(LoadImageFromMemory(Garbage, sizeof(Garbage)).has_value());
	CHECK_FALSE(LoadImageFromFile("/definitely/not/here.png").has_value());
	CHECK(EncodePng(FImageData{}).empty());
	CHECK_FALSE(SavePng("/tmp/never-written.png", FImageData{}));
}

TEST_CASE("PNG files can be saved and loaded back")
{
	const std::filesystem::path Path = std::filesystem::temp_directory_path() / "pp_test_image.png";
	const FImageData Image = FImageData::CreateCheckerboard(16, 8, 4, Red, Blue);

	REQUIRE(SavePng(Path.string(), Image));
	const std::optional<FImageData> Loaded = LoadImageFromFile(Path.string());
	std::filesystem::remove(Path);

	REQUIRE(Loaded.has_value());
	CHECK(Loaded->Pixels == Image.Pixels);
	CHECK_FALSE(SavePng("/definitely/not/a/dir/x.png", Image));
}
