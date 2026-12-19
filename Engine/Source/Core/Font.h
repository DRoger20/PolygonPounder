#pragma once

#include "Core/CoreTypes.h"

#include <glm/vec2.hpp>

#include <memory>
#include <span>
#include <string>
#include <vector>

/** The bytes of the engine's own font, Roboto Medium (Apache License 2.0), embedded at build time. */
std::span<const uint8> GetDefaultFontData();

/** Where a glyph's image is in its font's atlas, and where the image goes, in pixels of the atlas. */
struct FAtlasGlyph
{
	/** The image's top left in the atlas. */
	glm::ivec2 AtlasPosition{0};
	/** 0 x 0 for glyphs with nothing to draw, such as a space. */
	glm::ivec2 Size{0};
	/** From the pen, on the baseline, to the image's top left, with y down. */
	glm::vec2 Offset{0.0f};
};

/**
 * A TrueType or OpenType font, read from a file's bytes: its glyphs' metrics, and an atlas (an R8 image) of the
 * signed distance fields of the glyphs drawn so far, which draws them sharp at any size. A field is FFont::SdfEmSize
 * pixels to the em; 0.5 is the outline, more is inside, and it fades to 0 at SdfPadding pixels outside.
 *
 * Sizes are em sizes, in whatever unit the caller lays text out in (UI units, pixels). Fonts are read as they are
 * given: give it the project's own files, not ones from untrusted places.
 */
class FFont
{
public:
	/** The atlas's width and height in pixels. */
	static constexpr int32 AtlasSize = 1024;
	/** Pixels to the em in the atlas's images. */
	static constexpr float SdfEmSize = 48.0f;
	/** Pixels of field around each image's outline. */
	static constexpr int32 SdfPadding = 6;

	/**
	 * Reads a font file's bytes (its first font, for a collection). Null, with the reason in OutError, when they are no
	 * font. Name is for messages.
	 */
	static std::unique_ptr<FFont>
	CreateFromMemory(std::vector<uint8> Data, std::string Name, std::string* OutError = nullptr);

	~FFont();
	FFont(const FFont&) = delete;
	FFont& operator=(const FFont&) = delete;

	const std::string& GetName() const { return Name; }

	/** The font's glyph for a character, or 0, its glyph for missing characters, when it has none. */
	uint32 FindGlyph(char32_t Codepoint) const;

	/** How far the pen moves past a glyph. */
	float GetAdvance(uint32 Glyph, float Size) const;
	/** What to add to the pen between two glyphs (usually negative, as between A and V; mostly 0). */
	float GetKerning(uint32 Left, uint32 Right, float Size) const;
	/** How far the font's glyphs reach above the baseline, and below it (both positive). */
	float GetAscent(float Size) const;
	float GetDescent(float Size) const;
	/** From one line's baseline to the next one's. */
	float GetLineHeight(float Size) const;

	/**
	 * The glyph's place in the atlas, its field made and added on first use. Null when the atlas has no room left for
	 * it (said once, as a warning).
	 */
	const FAtlasGlyph* GetAtlasGlyph(uint32 Glyph);

	/** The atlas, AtlasSize x AtlasSize bytes, top row first. */
	const std::vector<uint8>& GetAtlasPixels() const { return AtlasPixels; }
	/** Grows whenever the atlas changes, so that whoever copies it knows to copy it again. */
	uint32 GetAtlasVersion() const { return AtlasVersion; }

private:
	struct FImpl;

	FFont(std::unique_ptr<FImpl> InImpl, std::string InName);

	std::unique_ptr<FImpl> Impl;
	std::string Name;
	std::vector<uint8> AtlasPixels;
	uint32 AtlasVersion = 0;
};
