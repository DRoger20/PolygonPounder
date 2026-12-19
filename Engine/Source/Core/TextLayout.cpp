#include "Core/TextLayout.h"

#include <algorithm>

namespace
{
constexpr char32_t ReplacementCharacter = 0xFFFD;

/** The character at Index, moving Index past it; U+FFFD for a byte that starts no valid UTF-8 sequence. */
char32_t DecodeUtf8(std::string_view Text, size_t& Index)
{
	const auto Byte = [&Text](size_t At) { return static_cast<uint8>(Text[At]); };
	const uint8 Lead = Byte(Index);
	if (Lead < 0x80)
	{
		++Index;
		return Lead;
	}
	size_t Length = 0;
	char32_t Codepoint = 0;
	char32_t Smallest = 0;
	if ((Lead & 0xE0) == 0xC0)
	{
		Length = 2;
		Codepoint = Lead & 0x1Fu;
		Smallest = 0x80;
	}
	else if ((Lead & 0xF0) == 0xE0)
	{
		Length = 3;
		Codepoint = Lead & 0x0Fu;
		Smallest = 0x800;
	}
	else if ((Lead & 0xF8) == 0xF0)
	{
		Length = 4;
		Codepoint = Lead & 0x07u;
		Smallest = 0x10000;
	}
	if (Length == 0 || Index + Length > Text.size())
	{
		++Index;
		return ReplacementCharacter;
	}
	for (size_t Next = 1; Next < Length; ++Next)
	{
		const uint8 Continuation = Byte(Index + Next);
		if ((Continuation & 0xC0) != 0x80)
		{
			++Index;
			return ReplacementCharacter;
		}
		Codepoint = (Codepoint << 6) | (Continuation & 0x3Fu);
	}
	Index += Length;
	// Overlong forms, surrogates and what lies beyond Unicode are not characters.
	if (Codepoint < Smallest || Codepoint > 0x10FFFF || (Codepoint >= 0xD800 && Codepoint <= 0xDFFF))
	{
		return ReplacementCharacter;
	}
	return Codepoint;
}

struct FCharacter
{
	char32_t Codepoint = 0;
	uint32 Glyph = 0;
	float Advance = 0.0f;
};

using FLine = std::vector<FCharacter>;

bool IsSpace(const FCharacter& Character)
{
	return Character.Codepoint == U' ';
}

/** The pen's position after a line's last character that is not a space. */
float MeasureLine(const FFont& Font, const FLine& Line, float Size)
{
	float Pen = 0.0f;
	float Width = 0.0f;
	for (size_t Index = 0; Index < Line.size(); ++Index)
	{
		if (Index > 0)
		{
			Pen += Font.GetKerning(Line[Index - 1].Glyph, Line[Index].Glyph, Size);
		}
		Pen += Line[Index].Advance;
		if (!IsSpace(Line[Index]))
		{
			Width = Pen;
		}
	}
	return Width;
}

/** Breaks a line after the last space before the first word that goes past Width. */
void WrapLine(const FFont& Font, const FLine& Line, float Size, float Width, std::vector<FLine>& OutLines)
{
	size_t Start = 0;
	while (Start < Line.size())
	{
		float Pen = 0.0f;
		size_t Break = Line.size();
		size_t Index = Start;
		for (; Index < Line.size(); ++Index)
		{
			if (Index > Start)
			{
				Pen += Font.GetKerning(Line[Index - 1].Glyph, Line[Index].Glyph, Size);
			}
			const float End = Pen + Line[Index].Advance;
			if (!IsSpace(Line[Index]) && End > Width && Break != Line.size())
			{
				break;
			}
			if (IsSpace(Line[Index]))
			{
				Break = Index + 1;
			}
			Pen = End;
		}
		if (Index == Line.size())
		{
			Break = Line.size();
		}
		OutLines.emplace_back(Line.begin() + static_cast<std::ptrdiff_t>(Start),
							  Line.begin() + static_cast<std::ptrdiff_t>(Break));
		Start = Break;
	}
}
} // namespace

FTextLayout LayoutText(FFont& Font, std::string_view Text, const FTextLayoutSettings& Settings)
{
	FTextLayout Layout;
	if (Text.empty())
	{
		return Layout;
	}
	const float Size = Settings.Size;
	std::vector<FLine> Paragraphs(1);
	for (size_t Index = 0; Index < Text.size();)
	{
		const char32_t Codepoint = DecodeUtf8(Text, Index);
		if (Codepoint == U'\n')
		{
			Paragraphs.emplace_back();
			continue;
		}
		// Windows line ends.
		if (Codepoint == U'\r')
		{
			continue;
		}
		const uint32 Glyph = Font.FindGlyph(Codepoint);
		Paragraphs.back().push_back(FCharacter{Codepoint, Glyph, Font.GetAdvance(Glyph, Size)});
	}

	std::vector<FLine> Lines;
	for (const FLine& Paragraph : Paragraphs)
	{
		if (Settings.bWrap && Settings.Width && !Paragraph.empty())
		{
			WrapLine(Font, Paragraph, Size, *Settings.Width, Lines);
		}
		else
		{
			Lines.push_back(Paragraph);
		}
	}

	std::vector<float> Widths;
	for (const FLine& Line : Lines)
	{
		Widths.push_back(MeasureLine(Font, Line, Size));
		Layout.Size.x = std::max(Layout.Size.x, Widths.back());
	}
	const float LineHeight = Font.GetLineHeight(Size);
	const float Ascent = Font.GetAscent(Size);
	const float BoxWidth = Settings.Width.value_or(Layout.Size.x);
	const float Justify = Settings.Justification == ETextJustify::Center  ? 0.5f
						  : Settings.Justification == ETextJustify::Right ? 1.0f
																		  : 0.0f;
	// The atlas's images are SdfEmSize pixels to the em.
	const float ImageScale = Size / FFont::SdfEmSize;
	for (size_t LineIndex = 0; LineIndex < Lines.size(); ++LineIndex)
	{
		const FLine& Line = Lines[LineIndex];
		const float Left = (BoxWidth - Widths[LineIndex]) * Justify;
		const float Baseline = Ascent + static_cast<float>(LineIndex) * LineHeight;
		float Pen = 0.0f;
		for (size_t Index = 0; Index < Line.size(); ++Index)
		{
			if (Index > 0)
			{
				Pen += Font.GetKerning(Line[Index - 1].Glyph, Line[Index].Glyph, Size);
			}
			const FAtlasGlyph* Glyph = Font.GetAtlasGlyph(Line[Index].Glyph);
			if (Glyph != nullptr && Glyph->Size.x > 0 && Glyph->Size.y > 0)
			{
				FGlyphQuad Quad;
				Quad.Position = glm::vec2(Left + Pen, Baseline) + Glyph->Offset * ImageScale;
				Quad.Size = glm::vec2(Glyph->Size) * ImageScale;
				Quad.AtlasPosition = Glyph->AtlasPosition;
				Quad.AtlasSize = Glyph->Size;
				Layout.Glyphs.push_back(Quad);
			}
			Pen += Line[Index].Advance;
		}
	}
	Layout.NumLines = static_cast<int32>(Lines.size());
	Layout.Size.y = static_cast<float>(Lines.size()) * LineHeight;
	return Layout;
}
