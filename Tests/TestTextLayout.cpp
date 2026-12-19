#include "Core/TextLayout.h"

#include <doctest/doctest.h>

#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace
{
struct FTextFixture
{
	FTextFixture()
	{
		const std::span<const uint8> Data = GetDefaultFontData();
		Font = FFont::CreateFromMemory(std::vector<uint8>(Data.begin(), Data.end()), "Roboto");
		REQUIRE(Font != nullptr);
		Settings.Size = 40.0f;
	}

	FTextLayout Layout(std::string_view Text) { return LayoutText(*Font, Text, Settings); }

	/** Where a glyph's outline begins, left of which its image has the field around it. */
	float GetInkLeft(const FGlyphQuad& Quad) const
	{
		return Quad.Position.x + static_cast<float>(FFont::SdfPadding) * Settings.Size / FFont::SdfEmSize;
	}

	std::unique_ptr<FFont> Font;
	FTextLayoutSettings Settings;
};
} // namespace

TEST_CASE("Text is laid out on a baseline, left to right, kerned")
{
	FTextFixture Fixture;
	FFont& Font = *Fixture.Font;

	const FTextLayout Single = Fixture.Layout("H");
	REQUIRE(Single.Glyphs.size() == 1);
	CHECK(Single.NumLines == 1);
	CHECK(Single.Size.x == doctest::Approx(Font.GetAdvance(Font.FindGlyph(U'H'), 40.0f)));
	CHECK(Single.Size.y == doctest::Approx(Font.GetLineHeight(40.0f)));
	// The letter stands on the baseline, the ascent below the top, with the field's padding around it.
	const FGlyphQuad& Letter = Single.Glyphs[0];
	const float Padding = static_cast<float>(FFont::SdfPadding) * 40.0f / FFont::SdfEmSize;
	CHECK(Letter.Position.y + Letter.Size.y == doctest::Approx(Font.GetAscent(40.0f) + Padding).epsilon(0.03));
	CHECK(Letter.Position.y > -Padding);
	CHECK(Letter.Size.x == doctest::Approx(static_cast<float>(Letter.AtlasSize.x) * 40.0f / FFont::SdfEmSize));

	const FTextLayout Word = Fixture.Layout("AVI");
	REQUIRE(Word.Glyphs.size() == 3);
	CHECK(Word.Glyphs[0].Position.x < Word.Glyphs[1].Position.x);
	CHECK(Word.Glyphs[1].Position.x < Word.Glyphs[2].Position.x);
	const uint32 A = Font.FindGlyph(U'A');
	const uint32 V = Font.FindGlyph(U'V');
	const uint32 I = Font.FindGlyph(U'I');
	const float Advances = Font.GetAdvance(A, 40.0f) + Font.GetAdvance(V, 40.0f) + Font.GetAdvance(I, 40.0f);
	CHECK(Word.Size.x == doctest::Approx(Advances + Font.GetKerning(A, V, 40.0f) + Font.GetKerning(V, I, 40.0f)));
	CHECK(Word.Size.x < Advances);

	// Twice the size is twice everything.
	Fixture.Settings.Size = 80.0f;
	const FTextLayout Large = Fixture.Layout("AVI");
	CHECK(Large.Size.x == doctest::Approx(2.0f * Word.Size.x));
	CHECK(Large.Size.y == doctest::Approx(2.0f * Word.Size.y));
	CHECK(Large.Glyphs[2].Position.x == doctest::Approx(2.0f * Word.Glyphs[2].Position.x));
	CHECK(Large.Glyphs[2].AtlasPosition == Word.Glyphs[2].AtlasPosition);
}

TEST_CASE("Text without characters has no size, and line breaks alone have height")
{
	FTextFixture Fixture;
	const FTextLayout Empty = Fixture.Layout("");
	CHECK(Empty.Glyphs.empty());
	CHECK(Empty.NumLines == 0);
	CHECK(Empty.Size == glm::vec2(0.0f));

	const float LineHeight = Fixture.Font->GetLineHeight(40.0f);
	const FTextLayout Breaks = Fixture.Layout("\n\n");
	CHECK(Breaks.Glyphs.empty());
	CHECK(Breaks.NumLines == 3);
	CHECK(Breaks.Size.x == 0.0f);
	CHECK(Breaks.Size.y == doctest::Approx(3.0f * LineHeight));

	// Spaces take up room between characters, not at the end of a line.
	CHECK(Fixture.Layout("   ").Size.x == 0.0f);
	CHECK(Fixture.Layout("a  ").Size.x == doctest::Approx(Fixture.Layout("a").Size.x));
	CHECK(Fixture.Layout("a a").Size.x > 2.0f * Fixture.Layout("a").Size.x);
}

TEST_CASE("Lines break at line ends of every system, one line height apart")
{
	FTextFixture Fixture;
	const float LineHeight = Fixture.Font->GetLineHeight(40.0f);
	const FTextLayout Unix = Fixture.Layout("H\nH\nHH");
	REQUIRE(Unix.Glyphs.size() == 4);
	CHECK(Unix.NumLines == 3);
	CHECK(Unix.Glyphs[1].Position.x == doctest::Approx(Unix.Glyphs[0].Position.x));
	CHECK(Unix.Glyphs[1].Position.y == doctest::Approx(Unix.Glyphs[0].Position.y + LineHeight));
	CHECK(Unix.Glyphs[2].Position.y == doctest::Approx(Unix.Glyphs[0].Position.y + 2.0f * LineHeight));
	CHECK(Unix.Size.x == doctest::Approx(Fixture.Layout("HH").Size.x));

	const FTextLayout Windows = Fixture.Layout("H\r\nH\r\nHH");
	REQUIRE(Windows.Glyphs.size() == 4);
	CHECK(Windows.NumLines == 3);
	CHECK(Windows.Size == Unix.Size);
}

TEST_CASE("Lines are justified in the width given, or the widest line's")
{
	FTextFixture Fixture;
	const float Short = Fixture.Layout("H").Size.x;
	const float Long = Fixture.Layout("HHH").Size.x;
	const float Left = Fixture.Layout("H").Glyphs[0].Position.x;

	Fixture.Settings.Justification = ETextJustify::Center;
	FTextLayout Layout = Fixture.Layout("HHH\nH");
	REQUIRE(Layout.Glyphs.size() == 4);
	CHECK(Layout.Glyphs[0].Position.x == doctest::Approx(Left));
	CHECK(Layout.Glyphs[3].Position.x == doctest::Approx(Left + (Long - Short) / 2.0f));

	Fixture.Settings.Width = 500.0f;
	Layout = Fixture.Layout("HHH\nH");
	CHECK(Layout.Glyphs[0].Position.x == doctest::Approx(Left + (500.0f - Long) / 2.0f));
	CHECK(Layout.Glyphs[3].Position.x == doctest::Approx(Left + (500.0f - Short) / 2.0f));
	CHECK(Layout.Size.x == doctest::Approx(Long));

	// The spaces at the end of a line hang over instead of moving it.
	Fixture.Settings.Justification = ETextJustify::Right;
	Layout = Fixture.Layout("H  ");
	REQUIRE(Layout.Glyphs.size() == 1);
	CHECK(Layout.Glyphs[0].Position.x == doctest::Approx(Left + 500.0f - Short));

	// Lines wider than the width stick out on the side they are not held at.
	Fixture.Settings.Width = Short;
	Layout = Fixture.Layout("HHH");
	CHECK(Layout.Glyphs[0].Position.x == doctest::Approx(Left + Short - Long));
	// No width at all is a point to justify around.
	Fixture.Settings.Width = 0.0f;
	Fixture.Settings.Justification = ETextJustify::Center;
	Layout = Fixture.Layout("HHH");
	CHECK(Layout.Glyphs[0].Position.x == doctest::Approx(Left - Long / 2.0f));
}

TEST_CASE("Wrapped text breaks between words to stay within its width")
{
	FTextFixture Fixture;
	Fixture.Settings.bWrap = true;
	const std::string Text = "the quick brown fox jumps over the lazy dog";
	const float Whole = Fixture.Layout(Text).Size.x;
	CHECK(Fixture.Layout(Text).NumLines == 1);

	Fixture.Settings.Width = Whole / 3.0f;
	const FTextLayout Wrapped = Fixture.Layout(Text);
	CHECK(Wrapped.NumLines >= 4);
	CHECK(Wrapped.NumLines <= 5);
	CHECK(Wrapped.Size.x <= Whole / 3.0f);
	// Nothing is lost, and every line starts at the left with a word, not with the space before it.
	CHECK(Wrapped.Glyphs.size() == 35);
	float Line = -1000.0f;
	int32 NumStarts = 0;
	const float LineHeight = Fixture.Font->GetLineHeight(40.0f);
	for (const FGlyphQuad& Quad : Wrapped.Glyphs)
	{
		const float Row = std::floor((Quad.Position.y + Quad.Size.y / 2.0f) / LineHeight);
		if (Row != Line)
		{
			Line = Row;
			++NumStarts;
			CHECK(Fixture.GetInkLeft(Quad) < 5.0f);
		}
	}
	CHECK(NumStarts == Wrapped.NumLines);

	// A line that just fits stays whole.
	Fixture.Settings.Width = Whole;
	CHECK(Fixture.Layout(Text).NumLines == 1);

	// A word longer than the width keeps a line of its own.
	Fixture.Settings.Width = 60.0f;
	CHECK(Fixture.Layout("a incomprehensibilities b").NumLines == 3);
	CHECK(Fixture.Layout("incomprehensibilities").NumLines == 1);

	// The text's own line breaks stay, empty lines too.
	Fixture.Settings.Width = 2.0f * Whole;
	CHECK(Fixture.Layout("one\n\ntwo three").NumLines == 3);
	// Where there is no room, every word has a line of its own; without a width, nothing wraps.
	Fixture.Settings.Width = 0.0f;
	CHECK(Fixture.Layout(Text).NumLines == 9);
	Fixture.Settings.Width.reset();
	CHECK(Fixture.Layout(Text).NumLines == 1);
}

TEST_CASE("Text is UTF-8, and what is not valid becomes the glyph for missing characters")
{
	FTextFixture Fixture;
	// Two, three and, missing from the font, four byte characters.
	CHECK(Fixture.Layout("\xC3\xA9").Glyphs.size() == 1);
	CHECK(Fixture.Layout("\xC3\xA9").Glyphs[0].AtlasPosition ==
		  Fixture.Font->GetAtlasGlyph(Fixture.Font->FindGlyph(U'\u00E9'))->AtlasPosition);
	CHECK(Fixture.Layout("\xE2\x82\xAC").Glyphs[0].AtlasPosition ==
		  Fixture.Font->GetAtlasGlyph(Fixture.Font->FindGlyph(U'\u20AC'))->AtlasPosition);
	const FTextLayout Emoji = Fixture.Layout("\xF0\x9F\x98\x80");
	CHECK(Emoji.Size.x == doctest::Approx(Fixture.Font->GetAdvance(0, 40.0f)));

	const float Replacement = Fixture.Font->GetAdvance(Fixture.Font->FindGlyph(U'\uFFFD'), 40.0f);
	struct FInvalid
	{
		const char* Bytes;
		float NumReplacements;
	};
	const FInvalid Invalid[] = {
		{"\xFF", 1.0f},				// no lead byte
		{"\xA9", 1.0f},				// a continuation without a lead
		{"\xC3", 1.0f},				// cut off
		{"\xE2\x82", 2.0f},			// cut off later: the second byte is one without a lead
		{"\xC0\xAF", 1.0f},			// '/' in two bytes
		{"\xED\xA0\x80", 1.0f},		// a surrogate
		{"\xF4\x90\x80\x80", 1.0f}, // beyond Unicode
	};
	for (const FInvalid& Case : Invalid)
	{
		CAPTURE(Case.NumReplacements);
		CAPTURE(static_cast<int>(static_cast<uint8>(Case.Bytes[0])));
		CHECK(Fixture.Layout(Case.Bytes).Size.x == doctest::Approx(Case.NumReplacements * Replacement));
	}
	// The text goes on after it.
	const FTextLayout After = Fixture.Layout("\xC3H");
	CHECK(After.Glyphs.back().AtlasPosition ==
		  Fixture.Font->GetAtlasGlyph(Fixture.Font->FindGlyph(U'H'))->AtlasPosition);
}
