#include <doctest/doctest.h>

#include "Core/EnvironmentMap.h"
#include "Core/HdrImage.h"
#include "Core/ImageData.h"
#include "Core/ImageIO.h"

#include <algorithm>
#include <cmath>

namespace
{
bool Near(const glm::vec3& A, const glm::vec3& B, float Tolerance)
{
	return glm::all(glm::lessThanEqual(glm::abs(A - B), glm::vec3(Tolerance)));
}

FHdrImage CreateHemisphereImage(const glm::vec3& Upper, const glm::vec3& Lower)
{
	FHdrImage Image = FHdrImage::CreateSolid(128, 64, Upper);
	for (uint32 Y = 32; Y < 64; ++Y)
	{
		for (uint32 X = 0; X < 128; ++X)
		{
			Image.SetPixel(X, Y, Lower);
		}
	}
	return Image;
}
} // namespace

TEST_CASE("Equirect mapping has the documented orientation")
{
	CHECK(Near(glm::vec3(DirectionToEquirectUV(glm::vec3(0, 0, -1)), 0.0f), glm::vec3(0.5f, 0.5f, 0.0f), 1e-5f));
	CHECK(Near(glm::vec3(DirectionToEquirectUV(glm::vec3(1, 0, 0)), 0.0f), glm::vec3(0.75f, 0.5f, 0.0f), 1e-5f));
	CHECK(Near(glm::vec3(DirectionToEquirectUV(glm::vec3(0, 0, 1)), 0.0f), glm::vec3(1.0f, 0.5f, 0.0f), 1e-4f));
	CHECK(DirectionToEquirectUV(glm::vec3(0, 1, 0)).y == doctest::Approx(0.0f).epsilon(1e-5));
	CHECK(DirectionToEquirectUV(glm::vec3(0, -1, 0)).y == doctest::Approx(1.0f));
}

TEST_CASE("Equirect mapping round trips")
{
	for (float V = 0.05f; V < 1.0f; V += 0.1f)
	{
		for (float U = 0.02f; U < 0.99f; U += 0.07f)
		{
			const glm::vec3 Direction = EquirectUVToDirection(glm::vec2(U, V));
			CHECK(glm::length(Direction) == doctest::Approx(1.0f));
			const glm::vec2 Back = DirectionToEquirectUV(Direction);
			CHECK(Back.x == doctest::Approx(U).epsilon(1e-3));
			CHECK(Back.y == doctest::Approx(V).epsilon(1e-3));
		}
	}
}

TEST_CASE("FHdrImage basics")
{
	FHdrImage Image;
	CHECK_FALSE(Image.IsValid());
	CHECK(Image.GetPixel(0, 0) == glm::vec3(0.0f));
	CHECK(Image.SampleEquirect(glm::vec2(0.5f)) == glm::vec3(0.0f));

	Image = FHdrImage::CreateSolid(4, 2, glm::vec3(1, 2, 3));
	CHECK(Image.IsValid());
	CHECK(Image.GetPixel(3, 1) == glm::vec3(1, 2, 3));
	CHECK(Image.GetPixel(4, 0) == glm::vec3(0.0f));
	Image.SetPixel(1, 1, glm::vec3(9.0f));
	CHECK(Image.GetPixel(1, 1) == glm::vec3(9.0f));
	Image.SetPixel(100, 100, glm::vec3(5.0f)); // ignored
	CHECK(Image.Pixels.size() == 8);

	const FHdrImage Half = Image.Downsampled();
	CHECK(Half.Width == 2);
	CHECK(Half.Height == 1);
	CHECK(Half.IsValid());
	FHdrImage Tiny = FHdrImage::CreateSolid(1, 1, glm::vec3(1.0f));
	CHECK(Tiny.Downsampled().Width == 1);
}

TEST_CASE("Equirect sampling wraps horizontally and clamps vertically")
{
	FHdrImage Image = FHdrImage::CreateSolid(4, 2, glm::vec3(0.0f));
	Image.SetPixel(0, 0, glm::vec3(1.0f));
	Image.SetPixel(3, 0, glm::vec3(3.0f));
	// u = 0 sits halfway between the last and first column (3 and 0) on row 0.
	CHECK(Near(Image.SampleEquirect(glm::vec2(0.0f, 0.25f)), glm::vec3(2.0f), 1e-5f));
	CHECK(Near(Image.SampleEquirect(glm::vec2(1.0f, 0.25f)), glm::vec3(2.0f), 1e-5f));
	// Above the first row centre it clamps instead of blending in black.
	CHECK(Near(Image.SampleEquirect(glm::vec2(0.125f, 0.0f)), glm::vec3(1.0f), 1e-5f));
}

TEST_CASE("Gradient sky colours follow elevation")
{
	const glm::vec3 Zenith(0, 0, 1), Horizon(1, 1, 1), Ground(0.2f, 0.1f, 0.0f);
	const FHdrImage Sky = FHdrImage::CreateGradientSky(64, 32, Zenith, Horizon, Ground);
	REQUIRE(Sky.IsValid());
	CHECK(Near(Sky.GetPixel(10, 0), Zenith, 0.1f));
	CHECK(Near(Sky.GetPixel(10, 15), Horizon, 0.1f));
	CHECK(Near(Sky.GetPixel(10, 31), Ground, 0.1f));

	const glm::vec3 SunDirection = glm::normalize(glm::vec3(0.3f, 0.5f, -0.8f));
	const FHdrImage WithSun = FHdrImage::CreateGradientSky(
		256, 128, Zenith, Horizon, Ground, SunDirection, glm::vec3(50.0f), glm::radians(4.0f));
	const glm::vec2 SunUV = DirectionToEquirectUV(SunDirection);
	CHECK(WithSun.GetPixel(static_cast<uint32>(SunUV.x * 256.0f), static_cast<uint32>(SunUV.y * 128.0f)).r == 50.0f);
}

TEST_CASE("SH9 of a uniform environment returns the radiance everywhere")
{
	const FSphericalHarmonics9 SH = ProjectToSH9(FHdrImage::CreateSolid(64, 32, glm::vec3(0.5f, 1.0f, 2.0f)));
	for (const glm::vec3& Normal : {glm::vec3(0, 1, 0), glm::vec3(0, -1, 0), glm::normalize(glm::vec3(1, 1, 1))})
	{
		CHECK(Near(EvaluateIrradianceSH9(SH, Normal), glm::vec3(0.5f, 1.0f, 2.0f), 0.02f));
	}
}

TEST_CASE("SH9 of a two tone environment is bright towards the light and dark away from it")
{
	const FSphericalHarmonics9 SH = ProjectToSH9(CreateHemisphereImage(glm::vec3(1.0f), glm::vec3(0.0f)));
	CHECK(EvaluateIrradianceSH9(SH, glm::vec3(0, 1, 0)).r > 0.9f);
	CHECK(EvaluateIrradianceSH9(SH, glm::vec3(0, -1, 0)).r < 0.1f);
	CHECK(EvaluateIrradianceSH9(SH, glm::vec3(1, 0, 0)).r == doctest::Approx(0.5f).epsilon(0.05));
	CHECK(EvaluateIrradianceSH9(SH, glm::vec3(0, 0, -1)).r == doctest::Approx(0.5f).epsilon(0.05));
}

TEST_CASE("Prefiltered chain keeps uniform environments uniform")
{
	const std::vector<FHdrImage> Chain =
		BuildPrefilteredEnvironmentChain(FHdrImage::CreateSolid(64, 32, glm::vec3(0.7f)), 6);
	REQUIRE(Chain.size() == 6);
	for (const FHdrImage& Level : Chain)
	{
		REQUIRE(Level.IsValid());
		for (const glm::vec3& Pixel : Level.Pixels)
		{
			CHECK(Near(Pixel, glm::vec3(0.7f), 0.02f));
		}
	}
}

TEST_CASE("Prefiltered chain has halving sizes and level 0 is the source")
{
	const FHdrImage Source = FHdrImage::CreateGradientSky(64, 32, glm::vec3(0, 0, 1), glm::vec3(1), glm::vec3(0.1f));
	const std::vector<FHdrImage> Chain = BuildPrefilteredEnvironmentChain(Source, 4);
	REQUIRE(Chain.size() == 4);
	CHECK(Chain[0].Pixels == Source.Pixels);
	CHECK(Chain[1].Width == 32);
	CHECK(Chain[2].Width == 16);
	CHECK(Chain[3].Height == 4);

	CHECK(BuildPrefilteredEnvironmentChain(Source, 0).empty());
	CHECK(BuildPrefilteredEnvironmentChain(FHdrImage{}, 4).empty());
	// Requests beyond a full chain are clamped (64x32 -> 7 levels down to 1x1).
	CHECK(BuildPrefilteredEnvironmentChain(Source, 50).size() == 7);
}

TEST_CASE("Rougher prefilter levels spread a bright sun and conserve energy")
{
	const glm::vec3 SunDirection = glm::normalize(glm::vec3(0.2f, 0.3f, -1.0f));
	const FHdrImage Source = FHdrImage::CreateGradientSky(128,
														  64,
														  glm::vec3(0.2f),
														  glm::vec3(0.2f),
														  glm::vec3(0.2f),
														  SunDirection,
														  glm::vec3(200.0f),
														  glm::radians(3.0f));
	const std::vector<FHdrImage> Chain = BuildPrefilteredEnvironmentChain(Source, 5, 96);
	REQUIRE(Chain.size() == 5);

	const glm::vec2 SunUV = DirectionToEquirectUV(SunDirection);
	float Previous = 1e9f;
	for (const FHdrImage& Level : Chain)
	{
		const float Peak = Level.SampleEquirect(SunUV).r;
		CHECK(Peak < Previous);
		Previous = Peak;
	}
	CHECK(Chain[0].SampleEquirect(SunUV).r > 100.0f);

	// A point in the sky away from the sun gets brighter as the sun's energy is smeared outward at high roughness.
	const glm::vec2 NearSunUV = DirectionToEquirectUV(glm::normalize(glm::vec3(0.5f, 0.4f, -1.0f)));
	CHECK(Chain[4].SampleEquirect(NearSunUV).r > Chain[0].SampleEquirect(NearSunUV).r);

	// The SH9 irradiance (total energy) stays within 25% across the smoother levels.
	const glm::vec3 BaseIrradiance = EvaluateIrradianceSH9(ProjectToSH9(Source), glm::vec3(0, 0, -1));
	const glm::vec3 BlurIrradiance = EvaluateIrradianceSH9(ProjectToSH9(Chain[2]), glm::vec3(0, 0, -1));
	CHECK(BlurIrradiance.r == doctest::Approx(BaseIrradiance.r).epsilon(0.25));
}

TEST_CASE("Radiance HDR files round trip")
{
	FHdrImage Image = FHdrImage::CreateSolid(16, 8, glm::vec3(0.25f, 1.0f, 4.0f));
	Image.SetPixel(3, 2, glm::vec3(100.0f, 0.5f, 0.01f));
	const std::vector<uint8> Bytes = EncodeHdr(Image);
	REQUIRE_FALSE(Bytes.empty());

	const std::optional<FHdrImage> Decoded = LoadHdrImageFromMemory(Bytes.data(), Bytes.size());
	REQUIRE(Decoded.has_value());
	REQUIRE(Decoded->Width == 16);
	REQUIRE(Decoded->Height == 8);
	for (size_t Index = 0; Index < Image.Pixels.size(); ++Index)
	{
		const glm::vec3 Expected = Image.Pixels[Index];
		const glm::vec3 Actual = Decoded->Pixels[Index];
		// RGBE stores a shared exponent, so the smallest channel loses precision relative to the largest.
		CHECK(Near(Actual, Expected, 0.02f * std::max({Expected.r, Expected.g, Expected.b})));
	}
}

TEST_CASE("Invalid HDR input is rejected")
{
	CHECK_FALSE(LoadHdrImageFromMemory(nullptr, 0).has_value());
	const uint8 Garbage[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
	CHECK_FALSE(LoadHdrImageFromMemory(Garbage, sizeof(Garbage)).has_value());
	CHECK_FALSE(LoadHdrImageFromFile("/definitely/not/here.hdr").has_value());
	CHECK(EncodeHdr(FHdrImage{}).empty());
}

TEST_CASE("LDR images decode as HDR images converted to linear light")
{
	const std::vector<uint8> Png = EncodePng(FImageData::CreateSolid(4, 2, FColor8{255, 128, 0, 255}));
	const std::optional<FHdrImage> Decoded = LoadHdrImageFromMemory(Png.data(), Png.size());
	REQUIRE(Decoded.has_value());
	CHECK(Decoded->Width == 4);
	CHECK(Decoded->Height == 2);
	const glm::vec3 Pixel = Decoded->Pixels[0];
	CHECK(Pixel.r == doctest::Approx(1.0f));
	CHECK(Pixel.g == doctest::Approx(std::pow(128.0f / 255.0f, 2.2f)).epsilon(0.001));
	CHECK(Pixel.b == 0.0f);
}

TEST_CASE("Packed SH9 evaluates like the reference through the shader polynomial")
{
	const FSphericalHarmonics9 SH = ProjectToSH9(FHdrImage::CreateGradientSky(
		64, 32, glm::vec3(0.2f, 0.4f, 1.0f), glm::vec3(1.0f, 0.9f, 0.7f), glm::vec3(0.1f, 0.08f, 0.05f)));
	const FSphericalHarmonics9 Packed = PackSH9ForShader(SH);
	for (const glm::vec3& Raw :
		 {glm::vec3(0, 1, 0), glm::vec3(1, 0, 0), glm::vec3(0, 0, -1), glm::vec3(1, 2, -3), glm::vec3(-1, -1, 1)})
	{
		const glm::vec3 N = glm::normalize(Raw);
		const glm::vec3* C = Packed.Coefficients;
		const glm::vec3 Polynomial = C[0] + C[1] * N.y + C[2] * N.z + C[3] * N.x + C[4] * (N.x * N.y) +
									 C[5] * (N.y * N.z) + C[6] * (3.0f * N.z * N.z - 1.0f) + C[7] * (N.x * N.z) +
									 C[8] * (N.x * N.x - N.y * N.y);
		CHECK(Near(glm::max(Polynomial, glm::vec3(0.0f)), EvaluateIrradianceSH9(SH, N), 1e-4f));
	}
}
