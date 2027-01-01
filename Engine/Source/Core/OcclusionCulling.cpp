#include "Core/OcclusionCulling.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace
{
constexpr int32 TileSize = 8;
constexpr uint64 FullMask = ~uint64{0};
/** More samples than this would take longer than they are worth. */
constexpr uint32 MaxSamplesAcross = 1024;
/** What is this much nearer, relatively, may be as near: two ways to work out a distance differ a little. */
constexpr float NearnessTolerance = 1e-4f;
} // namespace

void FOcclusionBuffer::Begin(const glm::mat4& InViewProjection, uint32 ImageWidth, uint32 ImageHeight)
{
	ViewProjection = InViewProjection;
	NumTriangles = 0;
	// As many samples as the image has pixels, or every second of them, and so on.
	uint32 Step = 1;
	while (std::max(ImageWidth, ImageHeight) / Step > MaxSamplesAcross)
	{
		++Step;
	}
	TilesX = static_cast<int32>((std::max(ImageWidth, 1u) / Step + TileSize - 1) / TileSize);
	TilesY = static_cast<int32>((std::max(ImageHeight, 1u) / Step + TileSize - 1) / TileSize);
	Tiles.assign(static_cast<size_t>(TilesX) * static_cast<size_t>(TilesY), FTile{});
}

void FOcclusionBuffer::Clear()
{
	TilesX = 0;
	TilesY = 0;
	Tiles.clear();
	NumTriangles = 0;
}

FOcclusionBuffer::FCorner FOcclusionBuffer::Project(const glm::vec4& Clip) const
{
	const double Nearness = 1.0 / static_cast<double>(Clip.w);
	return {(0.5 + 0.5 * static_cast<double>(Clip.x) * Nearness) * TilesX * TileSize,
			(0.5 - 0.5 * static_cast<double>(Clip.y) * Nearness) * TilesY * TileSize,
			static_cast<float>(Nearness)};
}

void FOcclusionBuffer::AddOccluder(std::span<const glm::vec3> Positions,
								   std::span<const uint32> Indices,
								   const glm::mat4& World,
								   bool bBothSides)
{
	if (Tiles.empty())
	{
		return;
	}
	const glm::mat4 ToClip = ViewProjection * World;
	const bool bMirrored = glm::determinant(glm::mat3(World)) < 0.0f;
	for (size_t First = 0; First + 2 < Indices.size(); First += 3)
	{
		std::array<glm::vec4, 3> Clip;
		for (size_t Index = 0; Index < 3; ++Index)
		{
			Clip[Index] = ToClip * glm::vec4(Positions[Indices[First + Index]], 1.0f);
		}
		const auto IsOutside = [&Clip](auto&& Test) { return std::all_of(Clip.begin(), Clip.end(), Test); };
		if (IsOutside([](const glm::vec4& P) { return P.z < 0.0f; }) ||
			IsOutside([](const glm::vec4& P) { return P.z > P.w; }) ||
			IsOutside([](const glm::vec4& P) { return P.x < -P.w; }) ||
			IsOutside([](const glm::vec4& P) { return P.x > P.w; }) ||
			IsOutside([](const glm::vec4& P) { return P.y < -P.w; }) ||
			IsOutside([](const glm::vec4& P) { return P.y > P.w; }))
		{
			continue;
		}

		// What is in front of the near plane is not drawn. Each cut is worked out from the corner that stays, so that
		// two triangles with an edge in common have the same one.
		std::array<FCorner, 4> Corners;
		size_t NumCorners = 0;
		for (size_t Index = 0; Index < 3; ++Index)
		{
			const glm::vec4& From = Clip[Index];
			const glm::vec4& To = Clip[(Index + 1) % 3];
			const bool bFromStays = From.z >= 0.0f && From.w > 0.0f;
			const bool bToStays = To.z >= 0.0f && To.w > 0.0f;
			if (bFromStays)
			{
				Corners[NumCorners++] = Project(From);
			}
			if (bFromStays != bToStays)
			{
				const glm::vec4& Stays = bFromStays ? From : To;
				const glm::vec4& Goes = bFromStays ? To : From;
				const glm::vec4 Cut = Stays + (Goes - Stays) * (Stays.z / (Stays.z - Goes.z));
				if (!(Cut.w > 0.0f))
				{
					NumCorners = 0;
					break;
				}
				Corners[NumCorners++] = Project(Cut);
			}
		}
		if (NumCorners < 3)
		{
			continue;
		}

		// Twice the area, positive if clockwise in the picture, whose y axis points down, as counter-clockwise on
		// screen.
		double Area = 0.0;
		for (size_t Index = 0; Index < NumCorners; ++Index)
		{
			const FCorner& A = Corners[Index];
			const FCorner& B = Corners[(Index + 1) % NumCorners];
			Area += A.Y * B.X - A.X * B.Y;
		}
		const bool bFront = bMirrored ? Area < 0.0 : Area > 0.0;
		if (!(std::abs(Area) > 1e-6) || !std::isfinite(Area) || (!bFront && !bBothSides))
		{
			continue;
		}
		++NumTriangles;
		DrawTriangle(Corners[0], Corners[1], Corners[2]);
		if (NumCorners == 4)
		{
			DrawTriangle(Corners[0], Corners[2], Corners[3]);
		}
	}
}

void FOcclusionBuffer::DrawTriangle(const FCorner& A, const FCorner& B, const FCorner& C)
{
	// From the top down. An edge is then the same for both triangles that have it, and no sample is between them.
	std::array<const FCorner*, 3> Sorted = {&A, &B, &C};
	const auto IsAbove = [](const FCorner* Left, const FCorner* Right)
	{ return Left->Y != Right->Y ? Left->Y < Right->Y : Left->X < Right->X; };
	std::sort(Sorted.begin(), Sorted.end(), IsAbove);
	const FCorner& Top = *Sorted[0];
	const FCorner& Middle = *Sorted[1];
	const FCorner& Bottom = *Sorted[2];
	const int32 NumColumns = TilesX * TileSize;
	const int32 NumRows = TilesY * TileSize;
	// The samples are in the middle of their squares.
	const int32 FirstRow = static_cast<int32>(std::ceil(std::clamp(Top.Y - 0.5, 0.0, static_cast<double>(NumRows))));
	const int32 LastRow =
		static_cast<int32>(std::floor(std::clamp(Bottom.Y - 0.5, -1.0, static_cast<double>(NumRows - 1))));
	if (FirstRow > LastRow)
	{
		return;
	}

	// How the nearness changes across the picture.
	const double Area = (B.X - A.X) * (C.Y - A.Y) - (C.X - A.X) * (B.Y - A.Y);
	if (Area == 0.0)
	{
		return;
	}
	const double DeltaB = static_cast<double>(B.Nearness) - static_cast<double>(A.Nearness);
	const double DeltaC = static_cast<double>(C.Nearness) - static_cast<double>(A.Nearness);
	const double SlopeX = (DeltaB * (C.Y - A.Y) - DeltaC * (B.Y - A.Y)) / Area;
	const double SlopeY = (DeltaC * (B.X - A.X) - DeltaB * (C.X - A.X)) / Area;
	// The farthest place of the triangle's plane in a tile is a corner of it, always the same one.
	const double CornerX = SlopeX > 0.0 ? 0.0 : TileSize;
	const double CornerY = SlopeY > 0.0 ? 0.0 : TileSize;
	const float Farthest = std::min({A.Nearness, B.Nearness, C.Nearness});

	const auto EdgeAt = [](const FCorner& From, const FCorner& To, double Y)
	{ return From.X + (To.X - From.X) * ((Y - From.Y) / (To.Y - From.Y)); };
	const bool bLongEdgeLeft = [&]
	{
		const double Height = Bottom.Y - Top.Y;
		return Height > 0.0 && EdgeAt(Top, Bottom, Middle.Y) < Middle.X;
	}();

	for (int32 TileY = FirstRow / TileSize; TileY <= LastRow / TileSize; ++TileY)
	{
		// Which samples of each row are in the triangle: from Begins to Ends.
		std::array<int32, TileSize> Begins;
		std::array<int32, TileSize> Ends;
		Begins.fill(NumColumns);
		Ends.fill(0);
		int32 LeftMost = NumColumns;
		int32 RightMost = 0;
		for (int32 Row = std::max(FirstRow, TileY * TileSize);
			 Row <= std::min(LastRow, TileY * TileSize + TileSize - 1);
			 ++Row)
		{
			const double Y = Row + 0.5;
			const double LongX = EdgeAt(Top, Bottom, Y);
			const double ShortX = Y < Middle.Y			? EdgeAt(Top, Middle, Y)
								  : Bottom.Y > Middle.Y ? EdgeAt(Middle, Bottom, Y)
														: Middle.X;
			const double Left = bLongEdgeLeft ? LongX : ShortX;
			const double Right = bLongEdgeLeft ? ShortX : LongX;
			const double End = static_cast<double>(NumColumns);
			const int32 Begin = static_cast<int32>(std::ceil(std::clamp(Left - 0.5, 0.0, End)));
			const int32 Last = static_cast<int32>(std::floor(std::clamp(Right - 0.5, -1.0, End - 1.0)));
			if (Begin > Last)
			{
				continue;
			}
			const size_t Line = static_cast<size_t>(Row - TileY * TileSize);
			Begins[Line] = Begin;
			Ends[Line] = Last + 1;
			LeftMost = std::min(LeftMost, Begin);
			RightMost = std::max(RightMost, Last + 1);
		}
		if (LeftMost >= RightMost)
		{
			continue;
		}
		const int32 FullFrom = *std::max_element(Begins.begin(), Begins.end());
		const int32 FullTo = *std::min_element(Ends.begin(), Ends.end());
		const double RowNearness = A.Nearness + SlopeY * (TileY * TileSize + CornerY - A.Y);
		for (int32 TileX = LeftMost / TileSize; TileX <= (RightMost - 1) / TileSize; ++TileX)
		{
			const int32 X = TileX * TileSize;
			uint64 Mask = FullMask;
			if (X < FullFrom || X + TileSize > FullTo)
			{
				Mask = 0;
				for (size_t Line = 0; Line < TileSize; ++Line)
				{
					const int32 From = std::clamp(Begins[Line] - X, 0, TileSize);
					const int32 To = std::clamp(Ends[Line] - X, 0, TileSize);
					if (From < To)
					{
						const uint64 Samples = (uint64{1} << To) - (uint64{1} << From);
						Mask |= Samples << (Line * TileSize);
					}
				}
			}
			const double PlaneNearness = RowNearness + SlopeX * (X + CornerX - A.X);
			const float Nearness = std::max(static_cast<float>(PlaneNearness), Farthest);
			Cover(Tiles[static_cast<size_t>(TileY) * static_cast<size_t>(TilesX) + static_cast<size_t>(TileX)],
				  Mask,
				  Nearness);
		}
	}
}

void FOcclusionBuffer::Cover(FTile& Tile, uint64 Mask, float Nearness)
{
	if (Mask == 0 || Nearness <= Tile.Covered)
	{
		return;
	}
	if (Mask == FullMask)
	{
		Tile.Covered = Nearness;
		if (Tile.Partly <= Nearness)
		{
			Tile.Mask = 0;
		}
		return;
	}
	// Something much nearer than what covers a part of the tile begins anew, rather than that it counts as if it were
	// as far away as that.
	if (Tile.Mask == 0 || Nearness - Tile.Partly > Tile.Partly - Tile.Covered)
	{
		Tile.Partly = Nearness;
		Tile.Mask = Mask;
		return;
	}
	Tile.Partly = std::min(Tile.Partly, Nearness);
	Tile.Mask |= Mask;
	if (Tile.Mask == FullMask)
	{
		Tile.Covered = Tile.Partly;
		Tile.Mask = 0;
	}
}

bool FOcclusionBuffer::IsHidden(const FBounds& Bounds, const glm::mat4& World) const
{
	if (NumTriangles == 0)
	{
		return false;
	}
	const glm::mat4 ToClip = ViewProjection * World;
	double MinX = std::numeric_limits<double>::max();
	double MinY = MinX;
	double MaxX = -MinX;
	double MaxY = -MinX;
	float Nearest = 0.0f;
	for (uint32 Index = 0; Index < 8; ++Index)
	{
		const glm::vec3 Corner((Index & 1u) != 0 ? Bounds.Max.x : Bounds.Min.x,
							   (Index & 2u) != 0 ? Bounds.Max.y : Bounds.Min.y,
							   (Index & 4u) != 0 ? Bounds.Max.z : Bounds.Min.z);
		const glm::vec4 Clip = ToClip * glm::vec4(Corner, 1.0f);
		// Also for what is not a number.
		if (!(Clip.z > 0.0f) || !(Clip.w > 0.0f))
		{
			return false;
		}
		const FCorner Point = Project(Clip);
		MinX = std::min(MinX, Point.X);
		MinY = std::min(MinY, Point.Y);
		MaxX = std::max(MaxX, Point.X);
		MaxY = std::max(MaxY, Point.Y);
		Nearest = std::max(Nearest, Point.Nearness);
	}
	if (!(MaxX >= 0.0) || !(MaxY >= 0.0) || !(MinX < TilesX * TileSize) || !(MinY < TilesY * TileSize))
	{
		return false;
	}
	const auto TileOf = [](double Place, int32 Count)
	{ return static_cast<int32>(std::clamp(Place / TileSize, 0.0, static_cast<double>(Count - 1))); };
	const float Needed = Nearest * (1.0f + NearnessTolerance);
	for (int32 TileY = TileOf(MinY, TilesY); TileY <= TileOf(MaxY, TilesY); ++TileY)
	{
		for (int32 TileX = TileOf(MinX, TilesX); TileX <= TileOf(MaxX, TilesX); ++TileX)
		{
			if (Tiles[static_cast<size_t>(TileY) * static_cast<size_t>(TilesX) + static_cast<size_t>(TileX)].Covered <=
				Needed)
			{
				return false;
			}
		}
	}
	return true;
}
