#pragma once

#include "Core/Components.h"
#include "Core/Font.h"

#include <optional>
#include <string_view>
#include <vector>

/** How to lay a text out. Lengths are in the unit of Size (pixels, widget units). */
struct FTextLayoutSettings
{
	/** The em size. */
	float Size = 24.0f;
	/** The width lines are justified in, and wrapped at with bWrap; none for the widest line's. */
	std::optional<float> Width;
	ETextJustify Justification = ETextJustify::Left;
	/** Breaks lines between words to keep them within Width. A word longer than the width keeps a line to itself. */
	bool bWrap = false;
};

/** A glyph's image in a laid out text, and where it is in the font's atlas. */
struct FGlyphQuad
{
	/** Its top left, from the text's top left, with y down. */
	glm::vec2 Position{0.0f};
	glm::vec2 Size{0.0f};
	/** Its image, in pixels of the font's atlas. */
	glm::ivec2 AtlasPosition{0};
	glm::ivec2 AtlasSize{0};
};

struct FTextLayout
{
	/** The glyphs with something to draw, in the order of the text. */
	std::vector<FGlyphQuad> Glyphs;
	/** The widest line's width (spaces at the ends of lines left out), and the height of all lines. */
	glm::vec2 Size{0.0f};
	/** 0 for an empty text; lines break at "\n", and with bWrap between words. */
	int32 NumLines = 0;
};

/**
 * Lays out UTF-8 text in a font: lines one line height apart, the first one's baseline the font's ascent below the
 * top, glyphs kerned. Invalid UTF-8 and characters the font lacks become its missing glyph. Glyphs make their way into
 * the font's atlas, so a full atlas leaves the ones that do not fit out.
 */
FTextLayout LayoutText(FFont& Font, std::string_view Text, const FTextLayoutSettings& Settings);
