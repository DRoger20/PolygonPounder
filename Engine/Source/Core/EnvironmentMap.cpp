#include "Core/EnvironmentMap.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace
{
constexpr float Pi = std::numbers::pi_v<float>;

// Real spherical harmonics basis, bands 0..2.
void EvaluateSHBasis(const glm::vec3& D, float Basis[9])
{
	Basis[0] = 0.282095f;
	Basis[1] = 0.488603f * D.y;
	Basis[2] = 0.488603f * D.z;
	Basis[3] = 0.488603f * D.x;
	Basis[4] = 1.092548f * D.x * D.y;
	Basis[5] = 1.092548f * D.y * D.z;
	Basis[6] = 0.315392f * (3.0f * D.z * D.z - 1.0f);
	Basis[7] = 1.092548f * D.x * D.z;
	Basis[8] = 0.546274f * (D.x * D.x - D.y * D.y);
}

float RadicalInverse(uint32 Bits)
{
	Bits = (Bits << 16u) | (Bits >> 16u);
	Bits = ((Bits & 0x55555555u) << 1u) | ((Bits & 0xAAAAAAAAu) >> 1u);
	Bits = ((Bits & 0x33333333u) << 2u) | ((Bits & 0xCCCCCCCCu) >> 2u);
	Bits = ((Bits & 0x0F0F0F0Fu) << 4u) | ((Bits & 0xF0F0F0F0u) >> 4u);
	Bits = ((Bits & 0x00FF00FFu) << 8u) | ((Bits & 0xFF00FF00u) >> 8u);
	return static_cast<float>(Bits) * 2.3283064365386963e-10f;
}

glm::vec2 Hammersley(uint32 Index, uint32 Count)
{
	return glm::vec2(static_cast<float>(Index) / static_cast<float>(Count), RadicalInverse(Index));
}

/** GGX half vector in the tangent frame of N, from a uniform 2D sample. */
glm::vec3 ImportanceSampleGGX(const glm::vec2& Xi, float Roughness, const glm::vec3& N)
{
	const float Alpha = Roughness * Roughness;
	const float Phi = 2.0f * Pi * Xi.x;
	const float CosTheta = std::sqrt((1.0f - Xi.y) / (1.0f + (Alpha * Alpha - 1.0f) * Xi.y));
	const float SinTheta = std::sqrt(std::max(1.0f - CosTheta * CosTheta, 0.0f));
	const glm::vec3 H(SinTheta * std::cos(Phi), SinTheta * std::sin(Phi), CosTheta);

	const glm::vec3 Up = std::abs(N.y) < 0.999f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
	const glm::vec3 TangentX = glm::normalize(glm::cross(Up, N));
	const glm::vec3 TangentY = glm::cross(N, TangentX);
	return glm::normalize(TangentX * H.x + TangentY * H.y + N * H.z);
}

float DistributionGGX(float NdotH, float Roughness)
{
	const float Alpha = Roughness * Roughness;
	const float A2 = Alpha * Alpha;
	const float D = NdotH * NdotH * (A2 - 1.0f) + 1.0f;
	return A2 / (Pi * D * D);
}

glm::vec3 SamplePyramid(const std::vector<FHdrImage>& Pyramid, const glm::vec2& UV, float Level)
{
	const float Clamped = std::clamp(Level, 0.0f, static_cast<float>(Pyramid.size() - 1));
	const uint32 Lower = static_cast<uint32>(std::floor(Clamped));
	const uint32 Upper = std::min(Lower + 1, static_cast<uint32>(Pyramid.size() - 1));
	return glm::mix(
		Pyramid[Lower].SampleEquirect(UV), Pyramid[Upper].SampleEquirect(UV), Clamped - static_cast<float>(Lower));
}
} // namespace

glm::vec2 DirectionToEquirectUV(const glm::vec3& Direction)
{
	const glm::vec3 D = glm::normalize(Direction);
	const float U = std::atan2(D.x, -D.z) / (2.0f * Pi) + 0.5f;
	const float V = std::acos(std::clamp(D.y, -1.0f, 1.0f)) / Pi;
	return glm::vec2(U, V);
}

glm::vec3 EquirectUVToDirection(const glm::vec2& UV)
{
	const float Phi = (UV.x - 0.5f) * 2.0f * Pi;
	const float Theta = UV.y * Pi;
	const float SinTheta = std::sin(Theta);
	return glm::vec3(SinTheta * std::sin(Phi), std::cos(Theta), -SinTheta * std::cos(Phi));
}

FSphericalHarmonics9 ProjectToSH9(const FHdrImage& Environment)
{
	FSphericalHarmonics9 Result;
	if (!Environment.IsValid())
	{
		return Result;
	}
	const float TexelWidth = 2.0f * Pi / static_cast<float>(Environment.Width);
	const float TexelHeight = Pi / static_cast<float>(Environment.Height);
	for (uint32 Y = 0; Y < Environment.Height; ++Y)
	{
		const float V = (static_cast<float>(Y) + 0.5f) / static_cast<float>(Environment.Height);
		const float SolidAngle = TexelWidth * TexelHeight * std::sin(V * Pi);
		for (uint32 X = 0; X < Environment.Width; ++X)
		{
			const float U = (static_cast<float>(X) + 0.5f) / static_cast<float>(Environment.Width);
			float Basis[9];
			EvaluateSHBasis(EquirectUVToDirection(glm::vec2(U, V)), Basis);
			const glm::vec3 Radiance = Environment.GetPixel(X, Y) * SolidAngle;
			for (int Index = 0; Index < 9; ++Index)
			{
				Result.Coefficients[Index] += Radiance * Basis[Index];
			}
		}
	}
	return Result;
}

glm::vec3 EvaluateIrradianceSH9(const FSphericalHarmonics9& SH, const glm::vec3& Normal)
{
	// Cosine lobe convolution factors per band divided by pi: 1, 2/3, 1/4.
	constexpr float BandFactor[9] = {1.0f, 2.0f / 3, 2.0f / 3, 2.0f / 3, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f};
	float Basis[9];
	EvaluateSHBasis(glm::normalize(Normal), Basis);
	glm::vec3 Result(0.0f);
	for (int Index = 0; Index < 9; ++Index)
	{
		Result += SH.Coefficients[Index] * (Basis[Index] * BandFactor[Index]);
	}
	return glm::max(Result, glm::vec3(0.0f));
}

FSphericalHarmonics9 PackSH9ForShader(const FSphericalHarmonics9& SH)
{
	constexpr float BandFactor[9] = {1.0f, 2.0f / 3, 2.0f / 3, 2.0f / 3, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f};
	constexpr float BasisConstant[9] = {
		0.282095f, 0.488603f, 0.488603f, 0.488603f, 1.092548f, 1.092548f, 0.315392f, 1.092548f, 0.546274f};
	FSphericalHarmonics9 Packed;
	for (int Index = 0; Index < 9; ++Index)
	{
		Packed.Coefficients[Index] = SH.Coefficients[Index] * (BandFactor[Index] * BasisConstant[Index]);
	}
	return Packed;
}

std::vector<FHdrImage> BuildPrefilteredEnvironmentChain(const FHdrImage& Source, uint32 NumLevels, uint32 NumSamples)
{
	std::vector<FHdrImage> Chain;
	if (!Source.IsValid() || NumLevels == 0)
	{
		return Chain;
	}
	NumSamples = std::max(NumSamples, 1u);

	// Source pyramid used for filtered importance sampling.
	std::vector<FHdrImage> Pyramid{Source};
	while (Pyramid.back().Width > 1 || Pyramid.back().Height > 1)
	{
		Pyramid.push_back(Pyramid.back().Downsampled());
	}
	NumLevels = std::min(NumLevels, static_cast<uint32>(Pyramid.size()));

	Chain.push_back(Source);
	const float SourceTexelSolidAngle = 4.0f * Pi / static_cast<float>(Source.Width * Source.Height);
	for (uint32 Level = 1; Level < NumLevels; ++Level)
	{
		const float Roughness = static_cast<float>(Level) / static_cast<float>(NumLevels - 1);
		FHdrImage Out;
		Out.Width = Pyramid[Level].Width;
		Out.Height = Pyramid[Level].Height;
		Out.Pixels.resize(static_cast<size_t>(Out.Width) * Out.Height);
		for (uint32 Y = 0; Y < Out.Height; ++Y)
		{
			for (uint32 X = 0; X < Out.Width; ++X)
			{
				const glm::vec2 UV((static_cast<float>(X) + 0.5f) / static_cast<float>(Out.Width),
								   (static_cast<float>(Y) + 0.5f) / static_cast<float>(Out.Height));
				const glm::vec3 N = EquirectUVToDirection(UV);
				const glm::vec3 V = N; // Split sum assumption: N = V = R.

				glm::vec3 Sum(0.0f);
				float Weight = 0.0f;
				for (uint32 Sample = 0; Sample < NumSamples; ++Sample)
				{
					const glm::vec3 H = ImportanceSampleGGX(Hammersley(Sample, NumSamples), Roughness, N);
					const glm::vec3 L = glm::normalize(2.0f * glm::dot(V, H) * H - V);
					const float NdotL = glm::dot(N, L);
					if (NdotL <= 0.0f)
					{
						continue;
					}
					const float NdotH = std::max(glm::dot(N, H), 0.0f);
					const float HdotV = std::max(glm::dot(H, V), 1e-4f);
					const float Pdf = DistributionGGX(NdotH, Roughness) * NdotH / (4.0f * HdotV) + 1e-4f;
					const float SampleSolidAngle = 1.0f / (static_cast<float>(NumSamples) * Pdf);
					const float SampleLevel = 0.5f * std::log2(SampleSolidAngle / SourceTexelSolidAngle) + 1.0f;
					Sum += SamplePyramid(Pyramid, DirectionToEquirectUV(L), SampleLevel) * NdotL;
					Weight += NdotL;
				}
				Out.SetPixel(X, Y, Weight > 0.0f ? Sum / Weight : glm::vec3(0.0f));
			}
		}
		Chain.push_back(std::move(Out));
	}
	return Chain;
}
