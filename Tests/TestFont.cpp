#include "Core/Font.h"
#include "LogCapture.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
std::vector<uint8> GetRobotoBytes()
{
	const std::span<const uint8> Data = GetDefaultFontData();
	return std::vector<uint8>(Data.begin(), Data.end());
}

std::unique_ptr<FFont> LoadRoboto()
{
	std::string Error;
	std::unique_ptr<FFont> Font = FFont::CreateFromMemory(GetRobotoBytes(), "Roboto", &Error);
	REQUIRE_MESSAGE(Font != nullptr, Error);
	return Font;
}

uint8 GetAtlasPixel(const FFont& Font, const glm::ivec2& Position)
{
	return Font.GetAtlasPixels()[static_cast<size_t>(Position.y * FFont::AtlasSize + Position.x)];
}
} // namespace

TEST_CASE("The engine's font loads, and its metrics scale with the size")
{
	const std::unique_ptr<FFont> Font = LoadRoboto();
	CHECK(Font->GetName() == "Roboto");

	const uint32 Wide = Font->FindGlyph(U'W');
	const uint32 Narrow = Font->FindGlyph(U'i');
	REQUIRE(Wide != 0);
	REQUIRE(Narrow != 0);
	CHECK(Wide != Narrow);
	CHECK(Font->GetAdvance(Wide, 100.0f) > 2.0f * Font->GetAdvance(Narrow, 100.0f));
	CHECK(Font->GetAdvance(Wide, 100.0f) < 100.0f);
	CHECK(Font->GetAdvance(Wide, 50.0f) == doctest::Approx(Font->GetAdvance(Wide, 100.0f) / 2.0f));

	CHECK(Font->GetAscent(100.0f) > 70.0f);
	CHECK(Font->GetDescent(100.0f) > 10.0f);
	CHECK(Font->GetLineHeight(100.0f) >= Font->GetAscent(100.0f) + Font->GetDescent(100.0f));
	CHECK(Font->GetLineHeight(100.0f) < 150.0f);

	// A and V lean into each other; H and I do not.
	CHECK(Font->GetKerning(Font->FindGlyph(U'A'), Font->FindGlyph(U'V'), 100.0f) < -1.0f);
	CHECK(Font->GetKerning(Font->FindGlyph(U'H'), Font->FindGlyph(U'I'), 100.0f) == 0.0f);

	// No font has these; its glyph for missing characters stands in.
	CHECK(Font->FindGlyph(static_cast<char32_t>(0x10FFFD)) == 0);
	CHECK(Font->FindGlyph(static_cast<char32_t>(0xFFFFFFFF)) == 0);
}

TEST_CASE("Glyphs get a distance field in the atlas on first use")
{
	const std::unique_ptr<FFont> Font = LoadRoboto();
	REQUIRE(Font->GetAtlasPixels().size() == static_cast<size_t>(FFont::AtlasSize * FFont::AtlasSize));
	CHECK(std::all_of(
		Font->GetAtlasPixels().begin(), Font->GetAtlasPixels().end(), [](uint8 Pixel) { return Pixel == 0; }));
	const uint32 EmptyVersion = Font->GetAtlasVersion();

	// A capital I is one upright bar.
	const FAtlasGlyph* Bar = Font->GetAtlasGlyph(Font->FindGlyph(U'I'));
	REQUIRE(Bar != nullptr);
	REQUIRE(Bar->Size.x > 2 * FFont::SdfPadding);
	REQUIRE(Bar->Size.y > 2 * FFont::SdfPadding + static_cast<int32>(FFont::SdfEmSize / 2.0f));
	CHECK(GetAtlasPixel(*Font, Bar->AtlasPosition + Bar->Size / 2) > 128);
	CHECK(GetAtlasPixel(*Font, Bar->AtlasPosition) == 0);
	// Half way through the field around the outline it is about half of the outline's value.
	const uint8 Outside = GetAtlasPixel(*Font, Bar->AtlasPosition + glm::ivec2(FFont::SdfPadding / 2, Bar->Size.y / 2));
	CHECK(Outside > 32);
	CHECK(Outside < 96);
	// It stands on the baseline: its image reaches just the padding below it.
	CHECK(Bar->Offset.y + static_cast<float>(Bar->Size.y) ==
		  doctest::Approx(static_cast<float>(FFont::SdfPadding)).epsilon(0.2));
	CHECK(Font->GetAtlasVersion() > EmptyVersion);

	// The same glyph again changes nothing; others never overlap it.
	const uint32 Version = Font->GetAtlasVersion();
	CHECK(Font->GetAtlasGlyph(Font->FindGlyph(U'I')) == Bar);
	CHECK(Font->GetAtlasVersion() == Version);
	const FAtlasGlyph First = *Bar;
	const FAtlasGlyph* Second = Font->GetAtlasGlyph(Font->FindGlyph(U'W'));
	REQUIRE(Second != nullptr);
	CHECK(Font->GetAtlasVersion() > Version);
	const glm::ivec2 FirstEnd = First.AtlasPosition + First.Size;
	CHECK((Second->AtlasPosition.x >= FirstEnd.x || Second->AtlasPosition.y >= FirstEnd.y));

	// A space has a width but no image, and needs no place in the atlas.
	const uint32 Space = Font->FindGlyph(U' ');
	const uint32 BeforeSpace = Font->GetAtlasVersion();
	const FAtlasGlyph* Blank = Font->GetAtlasGlyph(Space);
	REQUIRE(Blank != nullptr);
	CHECK(Blank->Size == glm::ivec2(0));
	CHECK(Font->GetAtlasVersion() == BeforeSpace);
	CHECK(Font->GetAdvance(Space, 100.0f) > 10.0f);
}

TEST_CASE("A full atlas leaves further glyphs out, saying so once, and keeps the ones it has")
{
	const std::unique_ptr<FFont> Font = LoadRoboto();
	const uint32 Letter = Font->FindGlyph(U'A');
	REQUIRE(Font->GetAtlasGlyph(Letter) != nullptr);

	FScopedLogCapture Capture;
	int32 NumLeftOut = 0;
	std::vector<FAtlasGlyph> Placed;
	for (uint32 Glyph = 1; Glyph < 3000; ++Glyph)
	{
		if (const FAtlasGlyph* Found = Font->GetAtlasGlyph(Glyph))
		{
			if (Found->Size.x > 0)
			{
				Placed.push_back(*Found);
			}
		}
		else
		{
			++NumLeftOut;
		}
	}
	// The Latin, Greek and Cyrillic letters most games need fit many times over.
	CHECK(Placed.size() > 300);
	CHECK(NumLeftOut > 1);
	CHECK(Capture.Count("The glyph atlas of Roboto is full") == 1);
	CHECK(Font->GetAtlasGlyph(Letter) != nullptr);
	const auto IsInside = [](const FAtlasGlyph& Glyph)
	{
		const glm::ivec2 End = Glyph.AtlasPosition + Glyph.Size;
		return Glyph.AtlasPosition.x >= 0 && Glyph.AtlasPosition.y >= 0 && End.x <= FFont::AtlasSize &&
			   End.y <= FFont::AtlasSize;
	};
	CHECK(std::all_of(Placed.begin(), Placed.end(), IsInside));
}

TEST_CASE("Bytes that are no font are refused with a reason")
{
	std::string Error;
	CHECK(FFont::CreateFromMemory({}, "Empty.ttf", &Error) == nullptr);
	CHECK(Error == "Empty.ttf is no TrueType or OpenType font: it is too short");
	CHECK(FFont::CreateFromMemory(std::vector<uint8>(1000, uint8{'x'}), "Text.ttf", &Error) == nullptr);
	CHECK(Error == "Text.ttf is no TrueType or OpenType font");
	// The reason is optional.
	CHECK(FFont::CreateFromMemory({}, "Empty.ttf") == nullptr);

	// Files that end early, in the table directory and in the tables.
	for (const size_t Length : {size_t{40}, size_t{5000}, GetRobotoBytes().size() / 2})
	{
		CAPTURE(Length);
		std::vector<uint8> Cut = GetRobotoBytes();
		Cut.resize(Length);
		CHECK(FFont::CreateFromMemory(std::move(Cut), "Cut.ttf", &Error) == nullptr);
		CHECK(Error == "Cut.ttf is cut off: it does not hold all of its tables");
	}

	// A directory without the table of characters: nothing in the file is called "cmap" any more.
	std::vector<uint8> NoCharacters = GetRobotoBytes();
	const std::string Table = "cmap";
	const auto Found = std::search(NoCharacters.begin(), NoCharacters.end(), Table.begin(), Table.end());
	REQUIRE(Found != NoCharacters.end());
	*Found = 'x';
	CHECK(FFont::CreateFromMemory(std::move(NoCharacters), "Odd.ttf", &Error) == nullptr);
	CHECK(Error == "Odd.ttf lacks tables that a font needs");
}
