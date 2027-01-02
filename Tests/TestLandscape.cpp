#include "Core/AssetManager.h"
#include "Core/Components.h"
#include "Core/ImageIO.h"
#include "Core/Landscape.h"
#include "Core/LandscapeLibrary.h"
#include "Core/LandscapeTools.h"
#include "Core/Scene.h"

#include "LogCapture.h"

#include <doctest/doctest.h>

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <span>

namespace
{
using FLandscapePtr = std::shared_ptr<const FLandscape>;

/** Ground whose height is a function of the place. */
template <typename TFunction>
FLandscapePtr MakeLandscape(const FLandscapeSize& Size, TFunction&& GetHeight)
{
	const FLandscapePtr Flat = FLandscape::MakeFlat(Size);
	FLandscapePatch Patch = Flat->Read(glm::ivec2(0), Flat->GetNumSamples());
	for (int32 Z = 0; Z < Patch.Count.y; ++Z)
	{
		for (int32 X = 0; X < Patch.Count.x; ++X)
		{
			const glm::vec2 Place = Flat->GetPlace(X, Z);
			Patch.Heights[Patch.GetIndex(X, Z)] = GetHeight(Place.x, Place.y);
		}
	}
	return Flat->With(Patch);
}

/** A folder that is there for as long as a test. */
struct FLandscapeProject
{
	FLandscapeProject()
	{
		std::filesystem::remove_all(Root);
		std::filesystem::create_directories(Root);
	}
	~FLandscapeProject()
	{
		std::error_code Error;
		std::filesystem::remove_all(Root, Error);
	}

	std::filesystem::path Root = std::filesystem::temp_directory_path() / "pp_landscape_project";
};

FLandscapePtr Brush(const FLandscape& Landscape, const FLandscapeBrush& Brush, glm::vec2 Place = glm::vec2(0.0f))
{
	FLandscapePtr Result = ApplyLandscapeBrush(Landscape, Brush, Place);
	REQUIRE(Result != nullptr);
	return Result;
}
} // namespace

TEST_CASE("Flat ground is as large as its tiles, and around the origin")
{
	const FLandscapePtr Ground = FLandscape::MakeFlat({3, 2, 0.5f});
	CHECK(Ground->GetNumSamples() == glm::ivec2(193, 129));
	CHECK(Ground->GetExtent() == glm::vec2(96.0f, 64.0f));
	CHECK(Ground->GetPlace(0, 0) == glm::vec2(-48.0f, -32.0f));
	CHECK(Ground->GetSampleAt(glm::vec2(0.0f)) == glm::vec2(96.0f, 64.0f));
	CHECK(Ground->GetTileOrigin(1, 1) == glm::vec2(-16.0f, 0.0f));
	CHECK(Ground->GetBounds().Min == glm::vec3(-48.0f, 0.0f, -32.0f));
	CHECK(Ground->GetBounds().Max == glm::vec3(48.0f, 0.0f, 32.0f));
	CHECK(Ground->GetLayersAt(64, 64) == glm::u8vec4(255, 0, 0, 0));
	// What is the same is there once.
	CHECK(Ground->GetTile(0, 0) == Ground->GetTile(2, 1));

	CHECK_FALSE(FLandscapeSize{0, 1, 1.0f}.IsValid());
	CHECK_FALSE(FLandscapeSize{1, MaxLandscapeTiles + 1, 1.0f}.IsValid());
	CHECK_FALSE(FLandscapeSize{1, 1, 0.0f}.IsValid());
	CHECK_FALSE(FLandscapeSize{1, 1, std::numeric_limits<float>::quiet_NaN()}.IsValid());
}

TEST_CASE("Changing a landscape makes another one that shares the tiles that are as before")
{
	const FLandscapePtr Before = FLandscape::MakeFlat({4, 4, 1.0f});
	FLandscapePatch Patch = Before->Read(glm::ivec2(70, 70), glm::ivec2(3, 2));
	REQUIRE(Patch.Heights.size() == 6);
	std::fill(Patch.Heights.begin(), Patch.Heights.end(), 5.0f);
	Patch.Layers.front() = glm::u8vec4(0, 255, 0, 0);
	const FLandscapePtr After = Before->With(Patch);
	CHECK(Before->GetHeightAt(71, 71) == 0.0f);
	CHECK(After->GetHeightAt(71, 71) == 5.0f);
	CHECK(After->GetHeightAt(73, 71) == 0.0f);
	CHECK(After->GetLayersAt(70, 70) == glm::u8vec4(0, 255, 0, 0));
	CHECK(After->GetBounds().Max.y == 5.0f);
	for (uint32 Z = 0; Z < 4; ++Z)
	{
		for (uint32 X = 0; X < 4; ++X)
		{
			CAPTURE(X);
			CAPTURE(Z);
			CHECK((After->GetTile(X, Z) == Before->GetTile(X, Z)) == (X != 1 || Z != 1));
		}
	}

	// A sample that four tiles share, whose neighbours' normals change with it.
	FLandscapePatch Corner = Before->Read(glm::ivec2(128, 128), glm::ivec2(1));
	Corner.Heights.front() = 2.0f;
	const FLandscapePtr Peak = Before->With(Corner);
	for (const glm::uvec2 Tile : {glm::uvec2(1, 1), glm::uvec2(2, 1), glm::uvec2(1, 2), glm::uvec2(2, 2)})
	{
		CHECK(Peak->GetTile(Tile.x, Tile.y)->MaxHeight == 2.0f);
	}
	CHECK(Peak->GetTile(1, 1)->Normals[63 + 64 * 65].x < -0.5f);
	CHECK(Peak->GetTile(2, 2)->Normals[1].x > 0.5f);
	CHECK(Peak->GetTile(0, 1) == Before->GetTile(0, 1));

	// One beside an edge changes the normals on it, which the next tile has too.
	FLandscapePatch Beside = Before->Read(glm::ivec2(65, 20), glm::ivec2(1));
	Beside.Heights.front() = 2.0f;
	const FLandscapePtr Hill = Before->With(Beside);
	CHECK(Hill->GetTile(0, 0)->Normals[64 + 20 * 65].x < -0.5f);
	CHECK(Hill->GetTile(0, 0)->Normals[64 + 20 * 65] == Hill->GetTile(1, 0)->Normals[20 * 65]);

	CHECK(Before->Read(glm::ivec2(-5, 300), glm::ivec2(10)).IsEmpty());
	CHECK(Before->Read(glm::ivec2(-5, -5), glm::ivec2(10)).Count == glm::ivec2(5));
	CHECK(Before->With(FLandscapePatch{})->GetTile(0, 0) == Before->GetTile(0, 0));
}

TEST_CASE("The height between samples is the one of the triangles that are drawn")
{
	const FLandscapePtr Flat = FLandscape::MakeFlat({1, 1, 2.0f});
	FLandscapePatch Patch = Flat->Read(glm::ivec2(32), glm::ivec2(2));
	Patch.Heights = {0.0f, 4.0f, 8.0f, 2.0f};
	const FLandscapePtr Ground = Flat->With(Patch);
	// The square from 0, 0 to 2, 2, cut from its first corner to its last.
	CHECK(*Ground->GetHeight(glm::vec2(0.0f)) == 0.0f);
	CHECK(*Ground->GetHeight(glm::vec2(2.0f, 0.0f)) == 4.0f);
	CHECK(*Ground->GetHeight(glm::vec2(0.0f, 2.0f)) == 8.0f);
	CHECK(*Ground->GetHeight(glm::vec2(1.0f)) == 1.0f);
	CHECK(*Ground->GetHeight(glm::vec2(1.5f, 0.5f)) == doctest::Approx(2.5f));
	CHECK(*Ground->GetHeight(glm::vec2(0.5f, 1.5f)) == doctest::Approx(4.5f));

	CHECK(Ground->GetHeight(glm::vec2(64.0f, 64.0f)).has_value());
	CHECK_FALSE(Ground->GetHeight(glm::vec2(64.1f, 0.0f)).has_value());
	CHECK_FALSE(Ground->GetHeight(glm::vec2(0.0f, -64.1f)).has_value());
	CHECK_FALSE(Ground->GetHeight(glm::vec2(std::numeric_limits<float>::quiet_NaN(), 0.0f)).has_value());
}

TEST_CASE("A line meets the ground where its height is the ground's")
{
	const FLandscapePtr Ground =
		MakeLandscape({2, 2, 1.0f}, [](float X, float Z) { return 6.0f * std::sin(X * 0.15f) * std::cos(Z * 0.1f); });
	uint32 NumHits = 0;
	for (int32 Index = 0; Index < 200; ++Index)
	{
		const float Angle = static_cast<float>(Index) * 2.399963f;
		const glm::vec3 Origin(50.0f * std::cos(Angle), 12.0f, 50.0f * std::sin(Angle));
		const glm::vec3 Target(30.0f * std::sin(Angle * 3.0f), -2.0f, 30.0f * std::cos(Angle * 1.7f));
		const glm::vec3 Direction = glm::normalize(Target - Origin);
		const std::optional<FLandscapeHit> Hit = Ground->Raycast(Origin, Direction, 200.0f);
		CAPTURE(Index);
		REQUIRE(Hit.has_value());
		++NumHits;
		const glm::vec2 Place(Hit->Position.x, Hit->Position.z);
		CHECK(Hit->Position.y == doctest::Approx(*Ground->GetHeight(Place)).epsilon(0.001));
		CHECK(glm::distance(Origin, Hit->Position) == doctest::Approx(Hit->Distance));
		CHECK(glm::dot(Hit->Normal, Direction) < 0.0f);
		CHECK(Hit->Normal.y > 0.0f);
		// Nothing is in the way before.
		for (float Part = 0.0f; Part < 0.99f; Part += 0.01f)
		{
			const glm::vec3 Point = Origin + Direction * (Hit->Distance * Part);
			REQUIRE(Point.y > *Ground->GetHeight(glm::vec2(Point.x, Point.z)) - 1e-3f);
		}
		CHECK_FALSE(Ground->Raycast(Origin, Direction, Hit->Distance * 0.99f).has_value());
	}
	CHECK(NumHits == 200);

	const glm::vec3 Down(0.0f, -1.0f, 0.0f);
	const std::optional<FLandscapeHit> Below = Ground->Raycast(glm::vec3(3.3f, 50.0f, -7.7f), Down, 100.0f);
	REQUIRE(Below.has_value());
	CHECK(Below->Position.y == doctest::Approx(*Ground->GetHeight(glm::vec2(3.3f, -7.7f))));
	// On an edge between squares and at a corner too, but not from below, beside it or upwards.
	CHECK(Ground->Raycast(glm::vec3(4.0f, 50.0f, 4.0f), Down, 100.0f).has_value());
	CHECK(Ground->Raycast(glm::vec3(64.0f, 50.0f, 64.0f), Down, 100.0f).has_value());
	CHECK_FALSE(Ground->Raycast(glm::vec3(0.0f, -50.0f, 0.0f), -Down, 100.0f).has_value());
	CHECK_FALSE(Ground->Raycast(glm::vec3(65.0f, 50.0f, 0.0f), Down, 100.0f).has_value());
	CHECK_FALSE(Ground->Raycast(glm::vec3(0.0f, 50.0f, 0.0f), -Down, 100.0f).has_value());
	CHECK(FLandscape::MakeFlat({1, 1, 1.0f})->Raycast(glm::vec3(0.0f, 1.0f, 0.0f), Down, 2.0f)->Distance == 1.0f);
}

TEST_CASE("Tiles drawn with fewer samples know how far they are off, and skirts hide the gaps between them")
{
	const FLandscapePtr Flat = FLandscape::MakeFlat({1, 1, 1.0f});
	CHECK(Flat->GetTile(0, 0)->Errors == std::array<float, NumLandscapeLevels>{});
	const FLandscapePtr Slope = MakeLandscape({1, 1, 1.0f}, [](float X, float) { return 0.5f * X; });
	CHECK(Slope->GetTile(0, 0)->Errors.back() == doctest::Approx(0.0f).epsilon(0.001));
	// A bump between the samples of every second.
	FLandscapePatch Patch = Flat->Read(glm::ivec2(11, 10), glm::ivec2(1));
	Patch.Heights.front() = 1.0f;
	const FLandscapePtr Bump = Flat->With(Patch);
	CHECK(Bump->GetTile(0, 0)->Errors == std::array<float, NumLandscapeLevels>{0.0f, 1.0f, 1.0f, 1.0f, 1.0f});
	CHECK(GetLandscapeSkirtDepth(*Bump->GetTile(0, 0), 1.0f) >= 2.0f);

	const auto& Levels = GetLandscapeTileIndices();
	for (uint32 Level = 0; Level < NumLandscapeLevels; ++Level)
	{
		CAPTURE(Level);
		const size_t Quads = LandscapeTileQuads >> Level;
		CHECK(Levels[Level].size() == (Quads * Quads * 2 + 4 * Quads * 2) * 3);
		const uint32 NumVertices = LandscapeTileSamples * LandscapeTileSamples + 4 * LandscapeTileSamples;
		CHECK(
			std::all_of(Levels[Level].begin(), Levels[Level].end(), [&](uint32 Index) { return Index < NumVertices; }));
		// All of the ground faces up, and the skirt away from the tile.
		const auto GetPoint = [](uint32 Index)
		{
			const uint32 NumSamples = LandscapeTileSamples * LandscapeTileSamples;
			const bool bSkirt = Index >= NumSamples;
			const uint32 Sample = bSkirt ? GetLandscapeSkirtSample(Index - NumSamples) : Index;
			return glm::vec3(static_cast<float>(Sample % LandscapeTileSamples),
							 bSkirt ? -1.0f : 0.0f,
							 static_cast<float>(Sample / LandscapeTileSamples));
		};
		float Area = 0.0f;
		bool bAllFaceOut = true;
		for (size_t Index = 0; Index < Levels[Level].size(); Index += 3)
		{
			const glm::vec3 A = GetPoint(Levels[Level][Index]);
			const glm::vec3 B = GetPoint(Levels[Level][Index + 1]);
			const glm::vec3 C = GetPoint(Levels[Level][Index + 2]);
			const glm::vec3 Normal = glm::cross(B - A, C - A);
			if (Index < Quads * Quads * 6)
			{
				bAllFaceOut = bAllFaceOut && Normal.y > 0.0f;
				Area += 0.5f * Normal.y;
			}
			else
			{
				const glm::vec3 FromMiddle = (A + B + C) / 3.0f - glm::vec3(32.0f, 0.0f, 32.0f);
				bAllFaceOut =
					bAllFaceOut && Normal.y == 0.0f && glm::dot(Normal, FromMiddle * glm::vec3(1, 0, 1)) > 0.0f;
			}
		}
		CHECK(bAllFaceOut);
		CHECK(Area == doctest::Approx(64.0f * 64.0f));
	}
}

TEST_CASE("Brushes raise, lower, smooth and flatten the ground around a place")
{
	const FLandscapePtr Flat = FLandscape::MakeFlat({2, 2, 1.0f});
	FLandscapeBrush Tool;
	Tool.Radius = 10.0f;
	Tool.Amount = 3.0f;
	const FLandscapePtr Hill = Brush(*Flat, Tool);
	CHECK(*Hill->GetHeight(glm::vec2(0.0f)) == 3.0f);
	// Full strength in the inner half, and less and less towards the edge.
	CHECK(*Hill->GetHeight(glm::vec2(4.0f, 0.0f)) == 3.0f);
	CHECK(*Hill->GetHeight(glm::vec2(8.0f, 0.0f)) > 0.0f);
	CHECK(*Hill->GetHeight(glm::vec2(8.0f, 0.0f)) < 2.0f);
	CHECK(*Hill->GetHeight(glm::vec2(10.0f, 0.0f)) == 0.0f);
	CHECK(*Hill->GetHeight(glm::vec2(8.0f, 8.0f)) == 0.0f);
	Tool.Falloff = 0.0f;
	CHECK(*Brush(*Flat, Tool)->GetHeight(glm::vec2(9.0f, 0.0f)) == 3.0f);

	Tool.Falloff = 0.5f;
	Tool.Tool = ELandscapeTool::Lower;
	CHECK(*Brush(*Hill, Tool)->GetHeight(glm::vec2(0.0f)) == 0.0f);

	Tool.Tool = ELandscapeTool::Smooth;
	Tool.Amount = 1.0f;
	FLandscapePtr Smooth = Hill;
	for (int32 Index = 0; Index < 50; ++Index)
	{
		Smooth = Brush(*Smooth, Tool);
	}
	CHECK(*Smooth->GetHeight(glm::vec2(0.0f)) < 2.5f);
	CHECK(*Smooth->GetHeight(glm::vec2(0.0f)) > 0.0f);

	Tool.Tool = ELandscapeTool::Flatten;
	Tool.Height = 7.0f;
	CHECK(*Brush(*Hill, Tool)->GetHeight(glm::vec2(2.0f, 1.0f)) == doctest::Approx(7.0f));
	Tool.Amount = 0.5f;
	CHECK(*Brush(*Hill, Tool)->GetHeight(glm::vec2(2.0f, 1.0f)) == doctest::Approx(5.0f));

	Tool.Tool = ELandscapeTool::Noise;
	Tool.Amount = 10.0f;
	Tool.Radius = 60.0f;
	const FLandscapePtr Hills = Brush(*Flat, Tool);
	CHECK(Hills->GetBounds().Max.y > 1.0f);
	CHECK(Hills->GetBounds().Min.y < -1.0f);
	CHECK(Hills->GetBounds().Max.y <= 10.0f);
	// The same each time, and other ones with another seed.
	CHECK(Brush(*Flat, Tool)->GetTile(0, 0)->Heights == Hills->GetTile(0, 0)->Heights);
	Tool.Seed = 5;
	CHECK(Brush(*Flat, Tool)->GetTile(0, 0)->Heights != Hills->GetTile(0, 0)->Heights);
}

TEST_CASE("Brushes do nothing beside the landscape or with numbers that are none")
{
	const FLandscapePtr Flat = FLandscape::MakeFlat({1, 1, 1.0f});
	FLandscapeBrush Tool;
	constexpr float NotANumber = std::numeric_limits<float>::quiet_NaN();
	constexpr float Infinite = std::numeric_limits<float>::infinity();
	CHECK(ApplyLandscapeBrush(*Flat, Tool, glm::vec2(100.0f, 0.0f)) == nullptr);
	CHECK(ApplyLandscapeBrush(*Flat, Tool, glm::vec2(1e30f, 0.0f)) == nullptr);
	CHECK(ApplyLandscapeBrush(*Flat, Tool, glm::vec2(NotANumber, 0.0f)) == nullptr);
	// At the edge, half of it is on the ground.
	CHECK(*Brush(*Flat, Tool, glm::vec2(32.0f, 32.0f))->GetHeight(glm::vec2(31.0f)) > 0.0f);
	Tool.Amount = 0.0f;
	CHECK(ApplyLandscapeBrush(*Flat, Tool, glm::vec2(0.0f)) == nullptr);
	Tool.Amount = Infinite;
	CHECK(ApplyLandscapeBrush(*Flat, Tool, glm::vec2(0.0f)) == nullptr);
	Tool.Amount = 1e30f;
	CHECK(Brush(*Flat, Tool)->GetBounds().Max.y <= 10000.0f);
	Tool.Amount = 1.0f;
	Tool.Radius = 0.0f;
	CHECK(ApplyLandscapeBrush(*Flat, Tool, glm::vec2(0.0f)) == nullptr);
	Tool.Radius = 1e30f;
	CHECK(*Brush(*Flat, Tool)->GetHeight(glm::vec2(-32.0f)) == doctest::Approx(1.0f));
	Tool.Tool = ELandscapeTool::Paint;
	Tool.Layer = 9;
	CHECK(ApplyLandscapeBrush(*Flat, Tool, glm::vec2(0.0f)) == nullptr);
}

TEST_CASE("Brushes along a way reach all of it once, and roads climb evenly")
{
	const FLandscapePtr Flat = FLandscape::MakeFlat({2, 2, 1.0f});
	FLandscapeBrush Tool;
	Tool.Radius = 4.0f;
	Tool.Falloff = 0.0f;
	// There and back, and the same place twice.
	const std::vector<glm::vec2> Way = {{-30.0f, 0.0f}, {30.0f, 0.0f}, {30.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 40.0f}};
	FLandscapePtr Ground = ApplyLandscapeBrush(*Flat, Tool, Way);
	REQUIRE(Ground != nullptr);
	CHECK(Ground->GetHeight(glm::vec2(-15.0f, 2.0f)) == 1.0f);
	CHECK(Ground->GetHeight(glm::vec2(15.0f, 0.0f)) == 1.0f);
	CHECK(Ground->GetHeight(glm::vec2(0.0f, 30.0f)) == 1.0f);
	CHECK(Ground->GetHeight(glm::vec2(20.0f, 20.0f)) == 0.0f);

	Tool.Tool = ELandscapeTool::Flatten;
	Tool.Height = 2.0f;
	Tool.EndHeight = 12.0f;
	const std::vector<glm::vec2> Road = {{-50.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 50.0f}};
	Ground = ApplyLandscapeBrush(*Flat, Tool, Road);
	REQUIRE(Ground != nullptr);
	CHECK(Ground->GetHeight(glm::vec2(-50.0f, 0.0f)) == doctest::Approx(2.0f));
	CHECK(Ground->GetHeight(glm::vec2(-25.0f, 1.0f)) == doctest::Approx(4.5f));
	CHECK(Ground->GetHeight(glm::vec2(0.0f, 50.0f)) == doctest::Approx(12.0f));
	// A single place has no end.
	CHECK(Brush(*Flat, Tool)->GetHeight(glm::vec2(0.0f)) == doctest::Approx(2.0f));

	CHECK(ApplyLandscapeBrush(*Flat, Tool, std::span<const glm::vec2>()) == nullptr);
	const std::vector<glm::vec2> Broken = {{0.0f, 0.0f}, {std::numeric_limits<float>::infinity(), 0.0f}};
	CHECK(ApplyLandscapeBrush(*Flat, Tool, Broken) == nullptr);
	// From one end of numbers to the other.
	const std::vector<glm::vec2> Far = {{-1e30f, 0.0f}, {1e30f, 0.0f}};
	ApplyLandscapeBrush(*Flat, Tool, Far);
	Tool.EndHeight = std::numeric_limits<float>::quiet_NaN();
	CHECK(ApplyLandscapeBrush(*Flat, Tool, Road) == nullptr);
}

TEST_CASE("Painting a layer takes from the others, where the slope is right")
{
	const FLandscapePtr Flat = FLandscape::MakeFlat({1, 1, 1.0f});
	FLandscapeBrush Tool;
	Tool.Tool = ELandscapeTool::Paint;
	Tool.Layer = 2;
	Tool.Amount = 0.5f;
	FLandscapePtr Ground = Brush(*Flat, Tool);
	CHECK(Ground->GetLayersAt(32, 32) == glm::u8vec4(127, 0, 128, 0));
	Tool.Layer = 1;
	Tool.Amount = 0.1f;
	// Small steps get there too, and nothing is lost on the way.
	for (int32 Index = 0; Index < 60; ++Index)
	{
		if (const FLandscapePtr Next = ApplyLandscapeBrush(*Ground, Tool, glm::vec2(0.0f)))
		{
			Ground = Next;
		}
		const glm::u8vec4 Layers = Ground->GetLayersAt(33, 32);
		REQUIRE(Layers.x + Layers.y + Layers.z + Layers.w == 255);
	}
	CHECK(Ground->GetLayersAt(32, 32) == glm::u8vec4(0, 255, 0, 0));
	CHECK(Ground->GetLayersAt(0, 0) == glm::u8vec4(255, 0, 0, 0));

	// Rock where it is steep: a ramp of 45 degrees beside flat ground.
	const FLandscapePtr Ramp = MakeLandscape({1, 1, 1.0f}, [](float X, float) { return std::max(X, 0.0f); });
	Tool.Amount = 1.0f;
	Tool.Radius = 30.0f;
	Tool.Falloff = 0.0f;
	Tool.MinSlope = 30.0f;
	const FLandscapePtr Rocky = Brush(*Ramp, Tool);
	CHECK(Rocky->GetLayersAt(50, 32) == glm::u8vec4(0, 255, 0, 0));
	CHECK(Rocky->GetLayersAt(20, 32) == glm::u8vec4(255, 0, 0, 0));
}

TEST_CASE("Heights come from pictures, and from the raw numbers that other tools write")
{
	FImageData Picture = FImageData::CreateSolid(3, 2, FColor8{0, 0, 0, 255});
	Picture.SetPixel(2, 0, FColor8{255, 255, 255, 255});
	Picture.SetPixel(2, 1, FColor8{255, 255, 255, 255});
	const std::vector<uint8> Png = EncodePng(Picture);
	const std::optional<FHeightImage> Heights = LoadHeightImageFromMemory(Png.data(), Png.size());
	REQUIRE(Heights.has_value());
	CHECK(Heights->Width == 3);
	CHECK(Heights->Values == std::vector<float>{0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f});

	const FLandscapePtr Flat = FLandscape::MakeFlat({1, 1, 1.0f});
	const FLandscapePtr Ground = ImportLandscapeHeights(*Flat, *Heights, 10.0f, 30.0f);
	CHECK(Ground->GetHeightAt(0, 0) == 10.0f);
	CHECK(Ground->GetHeightAt(32, 5) == 10.0f);
	CHECK(Ground->GetHeightAt(48, 5) == doctest::Approx(20.0f));
	CHECK(Ground->GetHeightAt(64, 64) == 30.0f);

	const uint16 Raw[] = {0, 65535, 32768, 16384};
	std::vector<uint8> Bytes(sizeof(Raw));
	std::memcpy(Bytes.data(), Raw, sizeof(Raw));
	const std::optional<FHeightImage> Numbers = LoadHeightImageFromMemory(Bytes.data(), Bytes.size());
	REQUIRE(Numbers.has_value());
	CHECK(Numbers->Width == 2);
	CHECK(Numbers->Values[1] == 1.0f);
	CHECK(Numbers->Values[2] == doctest::Approx(0.5f).epsilon(0.001));
	CHECK_FALSE(LoadHeightImageFromMemory(Bytes.data(), 6).has_value());
	CHECK_FALSE(LoadHeightImageFromMemory(nullptr, 0).has_value());
}

TEST_CASE("A landscape is the same after it was in a file")
{
	FLandscapePtr Ground = MakeLandscape(
		{2, 1, 0.5f}, [](float X, float Z) { return X <= 0.0f ? 4.0f : std::sin(X) * std::cos(Z * 0.3f); });
	FLandscapeBrush Tool;
	Tool.Tool = ELandscapeTool::Paint;
	Tool.Layer = 3;
	Ground = Brush(*Ground, Tool, glm::vec2(-16.0f, 0.0f));
	const std::vector<uint8> Bytes = WriteLandscape(*Ground);
	// A tile of one height, and one of one layer, are written as one number each.
	CHECK(Bytes.size() < 2 * 65 * 65 * 4 + 200);
	std::string Error;
	const FLandscapePtr Read = ReadLandscape(Bytes, Error);
	REQUIRE(Read != nullptr);
	CHECK(Read->GetSize() == Ground->GetSize());
	for (uint32 X = 0; X < 2; ++X)
	{
		CHECK(Read->GetTile(X, 0)->Heights == Ground->GetTile(X, 0)->Heights);
		CHECK(Read->GetTile(X, 0)->Layers == Ground->GetTile(X, 0)->Layers);
		CHECK(Read->GetTile(X, 0)->Normals == Ground->GetTile(X, 0)->Normals);
		CHECK(Read->GetTile(X, 0)->Errors == Ground->GetTile(X, 0)->Errors);
	}

	const auto CheckFails = [&](std::vector<uint8> Broken, const char* Expected)
	{
		std::string Message;
		CHECK(ReadLandscape(Broken, Message) == nullptr);
		CHECK(Message.find(Expected) != std::string::npos);
	};
	CheckFails({}, "no landscape file");
	CheckFails(std::vector<uint8>(100, 7), "no landscape file");
	CheckFails(std::vector<uint8>(Bytes.begin(), Bytes.end() - 1), "ends too early");
	std::vector<uint8> Newer = Bytes;
	Newer[8] = 200;
	CheckFails(Newer, "version 200");
	std::vector<uint8> Huge = Bytes;
	Huge[15] = 200;
	CheckFails(Huge, "a size that no landscape has");
	std::vector<uint8> NoNumber = Bytes;
	// The one height of the first tile.
	for (size_t Byte = 25; Byte < 29; ++Byte)
	{
		NoNumber.at(Byte) = 0xFF;
	}
	CheckFails(NoNumber, "no numbers");
}

TEST_CASE("Landscape files are assets, and the library knows which are not saved")
{
	const FLandscapeProject Project;
	FLandscapeLibrary Library;
	FAssetManager Assets(Project.Root);
	RegisterLandscapeAssets(Assets, Library);
	const FLandscapeId BuiltIn = Assets.Load(EAssetType::Landscape, "builtin:Landscape");
	REQUIRE(Library.Find(BuiltIn) != nullptr);
	CHECK(Library.Find(BuiltIn)->GetExtent() == glm::vec2(512.0f));

	const FLandscapePtr Flat = FLandscape::MakeFlat({1, 1, 1.0f});
	REQUIRE(SaveLandscapeToFile(*Flat, Project.Root / "Landscapes" / "Island.landscape"));
	const FLandscapeId Island = Assets.Load(EAssetType::Landscape, "Landscapes/Island.landscape");
	REQUIRE(Library.Find(Island) != nullptr);
	CHECK(Assets.GetAssetPath(EAssetType::Landscape, Island) == "Landscapes/Island.landscape");
	CHECK_FALSE(Library.IsModified(Island));

	const FLandscapePtr Hill = Brush(*Flat, FLandscapeBrush{});
	Library.Replace(Island, Hill);
	CHECK(Library.Find(Island) == Hill);
	CHECK(Library.GetModified() == std::vector<FLandscapeId>{Island});
	CHECK(Library.GetSource()(Island) == Hill);
	Library.MarkSaved(Island);
	CHECK(Library.GetModified().empty());
	Library.Replace(Island, Flat);
	Library.RevertModified();
	CHECK(Library.Find(Island) == Hill);
	CHECK(Library.Find(99) == nullptr);
	CHECK(Library.Find(InvalidLandscapeId) == nullptr);

	std::ofstream(Project.Root / "Broken.landscape") << "no ground";
	FScopedLogCapture Log;
	CHECK(Assets.Load(EAssetType::Landscape, "Broken.landscape") == InvalidAssetId);
	CHECK(Log.Count("no landscape file") == 1);
	// Where there is a folder, there cannot be a file.
	CHECK_FALSE(SaveLandscapeToFile(*Flat, Project.Root / "Landscapes"));
}

TEST_CASE("The height of the ground in the world is the one of the landscape that is there")
{
	FScene Scene;
	FLandscapeLibrary Library;
	const FLandscapeId Ramp = Library.Add(MakeLandscape({1, 1, 1.0f}, [](float X, float) { return 0.5f * X; }));
	const FEntity Ground = Scene.CreateEntity("Ground");
	Scene.GetRegistry().AddComponent<FLandscapeComponent>(Ground).LandscapeId = Ramp;
	FTransformComponent& Transform = Scene.GetRegistry().GetComponent<FTransformComponent>(Ground);
	Transform.Position = glm::vec3(100.0f, 7.0f, 0.0f);
	Transform.Scale = glm::vec3(2.0f, 3.0f, 2.0f);
	CHECK(*FindLandscapeHeight(Scene, Library, glm::vec3(120.0f, 500.0f, 3.0f)) ==
		  doctest::Approx(7.0f + 3.0f * 0.5f * 10.0f));
	CHECK_FALSE(FindLandscapeHeight(Scene, Library, glm::vec3(0.0f)).has_value());

	// Turned around the vertical axis it is still ground.
	Transform.Scale = glm::vec3(1.0f);
	Transform.Rotation = glm::angleAxis(glm::radians(180.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	CHECK(*FindLandscapeHeight(Scene, Library, glm::vec3(110.0f, 0.0f, 0.0f)) == doctest::Approx(2.0f));
	Transform.Rotation = glm::angleAxis(glm::radians(20.0f), glm::vec3(1.0f, 0.0f, 0.0f));
	CHECK_FALSE(FindLandscapeHeight(Scene, Library, glm::vec3(110.0f, 0.0f, 0.0f)).has_value());

	// The highest of several.
	Transform.Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
	const FEntity Bridge = Scene.CreateEntity("Bridge");
	Scene.GetRegistry().AddComponent<FLandscapeComponent>(Bridge).LandscapeId =
		Library.Add(FLandscape::MakeFlat({8, 8, 1.0f}));
	Scene.GetRegistry().GetComponent<FTransformComponent>(Bridge).Position.y = 50.0f;
	CHECK(*FindLandscapeHeight(Scene, Library, glm::vec3(100.0f, 0.0f, 0.0f)) == 50.0f);
}
