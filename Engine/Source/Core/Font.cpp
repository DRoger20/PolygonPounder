#include "Core/Font.h"

#include "Core/Log.h"

#include "DefaultFontData.h"

#include <algorithm>
#include <unordered_map>
#include <utility>

#define STB_TRUETYPE_IMPLEMENTATION
#include <stb_truetype.h>

std::span<const uint8> GetDefaultFontData()
{
	return std::span<const uint8>(DefaultFontData, sizeof(DefaultFontData));
}

namespace
{
/** An OpenType file's header, and one table's record in the directory after it. */
constexpr size_t FontHeaderSize = 12;
constexpr size_t TableRecordSize = 16;

uint32 ReadBigEndian(const std::vector<uint8>& Data, size_t At, size_t NumBytes)
{
	uint32 Value = 0;
	for (size_t Index = 0; Index < NumBytes; ++Index)
	{
		Value = (Value << 8) | Data[At + Index];
	}
	return Value;
}

/** Whether the file holds all of the tables its font's directory, at Offset, names. stb_truetype does not check. */
bool HasAllTables(const std::vector<uint8>& Data, size_t Offset)
{
	if (Offset + FontHeaderSize > Data.size())
	{
		return false;
	}
	const size_t NumTables = ReadBigEndian(Data, Offset + 4, 2);
	if (Offset + FontHeaderSize + NumTables * TableRecordSize > Data.size())
	{
		return false;
	}
	for (size_t Table = 0; Table < NumTables; ++Table)
	{
		const size_t Record = Offset + FontHeaderSize + Table * TableRecordSize;
		const uint64 Start = ReadBigEndian(Data, Record + 8, 4);
		if (Start + ReadBigEndian(Data, Record + 12, 4) > Data.size())
		{
			return false;
		}
	}
	return true;
}
} // namespace

struct FFont::FImpl
{
	/** stb_truetype reads the font from here as long as the font lives. */
	std::vector<uint8> Data;
	stbtt_fontinfo Info{};
	/** Font units: ascent above the baseline, descent below it (negative), and the gap between lines. */
	int32 Ascent = 0;
	int32 Descent = 0;
	int32 LineGap = 0;
	std::unordered_map<uint32, FAtlasGlyph> Glyphs;
	/** Shelf packing: images go left to right along a shelf, and a new shelf starts below the tallest of them. */
	int32 ShelfX = 0;
	int32 ShelfY = 0;
	int32 ShelfHeight = 0;
	bool bFullReported = false;

	float Scale(float Size) const { return stbtt_ScaleForMappingEmToPixels(&Info, Size); }
};

std::unique_ptr<FFont> FFont::CreateFromMemory(std::vector<uint8> Data, std::string Name, std::string* OutError)
{
	const auto Fail = [OutError, &Name](const char* Reason)
	{
		if (OutError != nullptr)
		{
			*OutError = Name + " " + Reason;
		}
		return nullptr;
	};
	if (Data.size() < FontHeaderSize + TableRecordSize)
	{
		return Fail("is no TrueType or OpenType font: it is too short");
	}
	auto Impl = std::make_unique<FImpl>();
	Impl->Data = std::move(Data);
	const int Offset = stbtt_GetFontOffsetForIndex(Impl->Data.data(), 0);
	if (Offset < 0)
	{
		return Fail("is no TrueType or OpenType font");
	}
	if (!HasAllTables(Impl->Data, static_cast<size_t>(Offset)))
	{
		return Fail("is cut off: it does not hold all of its tables");
	}
	if (!stbtt_InitFont(&Impl->Info, Impl->Data.data(), Offset))
	{
		return Fail("lacks tables that a font needs");
	}
	stbtt_GetFontVMetrics(&Impl->Info, &Impl->Ascent, &Impl->Descent, &Impl->LineGap);
	if (Impl->Ascent - Impl->Descent <= 0)
	{
		return Fail("has no height: its metrics are damaged");
	}
	return std::unique_ptr<FFont>(new FFont(std::move(Impl), std::move(Name)));
}

FFont::FFont(std::unique_ptr<FImpl> InImpl, std::string InName)
	: Impl(std::move(InImpl)), Name(std::move(InName)),
	  AtlasPixels(static_cast<size_t>(AtlasSize) * static_cast<size_t>(AtlasSize), 0)
{
}

FFont::~FFont() = default;

uint32 FFont::FindGlyph(char32_t Codepoint) const
{
	return static_cast<uint32>(std::max(stbtt_FindGlyphIndex(&Impl->Info, static_cast<int>(Codepoint)), 0));
}

float FFont::GetAdvance(uint32 Glyph, float Size) const
{
	int Advance = 0;
	int LeftSideBearing = 0;
	stbtt_GetGlyphHMetrics(&Impl->Info, static_cast<int>(Glyph), &Advance, &LeftSideBearing);
	return static_cast<float>(Advance) * Impl->Scale(Size);
}

float FFont::GetKerning(uint32 Left, uint32 Right, float Size) const
{
	return static_cast<float>(stbtt_GetGlyphKernAdvance(&Impl->Info, static_cast<int>(Left), static_cast<int>(Right))) *
		   Impl->Scale(Size);
}

float FFont::GetAscent(float Size) const
{
	return static_cast<float>(Impl->Ascent) * Impl->Scale(Size);
}

float FFont::GetDescent(float Size) const
{
	return static_cast<float>(-Impl->Descent) * Impl->Scale(Size);
}

float FFont::GetLineHeight(float Size) const
{
	return static_cast<float>(Impl->Ascent - Impl->Descent + Impl->LineGap) * Impl->Scale(Size);
}

const FAtlasGlyph* FFont::GetAtlasGlyph(uint32 Glyph)
{
	if (const auto Found = Impl->Glyphs.find(Glyph); Found != Impl->Glyphs.end())
	{
		return &Found->second;
	}
	// 0.5 at the outline, falling to 0 SdfPadding pixels outside it.
	constexpr unsigned char OnEdge = 128;
	constexpr float DistanceScale = static_cast<float>(OnEdge) / static_cast<float>(SdfPadding);
	int Width = 0;
	int Height = 0;
	int OffsetX = 0;
	int OffsetY = 0;
	unsigned char* Field = stbtt_GetGlyphSDF(&Impl->Info,
											 Impl->Scale(SdfEmSize),
											 static_cast<int>(Glyph),
											 SdfPadding,
											 OnEdge,
											 DistanceScale,
											 &Width,
											 &Height,
											 &OffsetX,
											 &OffsetY);
	FAtlasGlyph Placed;
	if (Field != nullptr && Width > 0 && Height > 0)
	{
		// A pixel between images, so that filtering never reads a neighbour's.
		constexpr int32 Gap = 1;
		if (Impl->ShelfX + Width > AtlasSize)
		{
			Impl->ShelfX = 0;
			Impl->ShelfY += Impl->ShelfHeight + Gap;
			Impl->ShelfHeight = 0;
		}
		if (Width > AtlasSize || Impl->ShelfY + Height > AtlasSize)
		{
			stbtt_FreeSDF(Field, nullptr);
			if (!Impl->bFullReported)
			{
				Impl->bFullReported = true;
				PP_LOG(Assets,
					   Warning,
					   "The glyph atlas of %s is full: characters it has not drawn before are left out",
					   Name.c_str());
			}
			return nullptr;
		}
		Placed.AtlasPosition = glm::ivec2(Impl->ShelfX, Impl->ShelfY);
		Placed.Size = glm::ivec2(Width, Height);
		Placed.Offset = glm::vec2(static_cast<float>(OffsetX), static_cast<float>(OffsetY));
		for (int32 Row = 0; Row < Height; ++Row)
		{
			std::copy_n(Field + static_cast<size_t>(Row) * static_cast<size_t>(Width),
						Width,
						AtlasPixels.begin() +
							static_cast<std::ptrdiff_t>((Impl->ShelfY + Row) * AtlasSize + Impl->ShelfX));
		}
		Impl->ShelfX += Width + Gap;
		Impl->ShelfHeight = std::max(Impl->ShelfHeight, Height);
		++AtlasVersion;
	}
	if (Field != nullptr)
	{
		stbtt_FreeSDF(Field, nullptr);
	}
	return &Impl->Glyphs.emplace(Glyph, Placed).first->second;
}
