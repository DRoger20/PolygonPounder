#include "Graphics/MaterialInterface.h"

// Made by PP_EmbedFile.
#include "CoverageGlsl.h"
#include "FogGlsl.h"
#include "LightingGlsl.h"
#include "LocalLightsGlsl.h"
#include "MaterialAlphaGlsl.h"
#include "MaterialColorGlsl.h"
#include "MaterialNodesGlsl.h"
#include "NormalMapGlsl.h"
#include "ObjectGlsl.h"
#include "SamplingGlsl.h"
#include "ShadowMapGlsl.h"
#include "ViewGlsl.h"

#include "Core/Hash.h"

#include <algorithm>

namespace
{
template <size_t Size>
std::string_view GetText(const unsigned char (&Bytes)[Size])
{
	return std::string_view(reinterpret_cast<const char*>(Bytes), Size);
}

const FShaderInclude Includes[] = {
	{"Coverage.glsl", GetText(CoverageGlsl)},
	{"Fog.glsl", GetText(FogGlsl)},
	{"Lighting.glsl", GetText(LightingGlsl)},
	{"LocalLights.glsl", GetText(LocalLightsGlsl)},
	{"MaterialAlpha.glsl", GetText(MaterialAlphaGlsl)},
	{"MaterialColor.glsl", GetText(MaterialColorGlsl)},
	{"MaterialNodes.glsl", GetText(MaterialNodesGlsl)},
	{"NormalMap.glsl", GetText(NormalMapGlsl)},
	{"Object.glsl", GetText(ObjectGlsl)},
	{"Sampling.glsl", GetText(SamplingGlsl)},
	{"ShadowMap.glsl", GetText(ShadowMapGlsl)},
	{"View.glsl", GetText(ViewGlsl)},
};
} // namespace

std::span<const FShaderInclude> GetMaterialIncludes()
{
	return Includes;
}

const FShaderInclude* FindMaterialInclude(std::string_view Name)
{
	const auto Found = std::find_if(std::begin(Includes),
									std::end(Includes),
									[Name](const FShaderInclude& Include) { return Include.Name == Name; });
	return Found == std::end(Includes) ? nullptr : &*Found;
}

uint64 GetMaterialInterfaceId()
{
	static const uint64 Id = []()
	{
		FTextHash Hash;
		for (const FShaderInclude& Include : Includes)
		{
			Hash.Add(Include.Name);
			Hash.Add(Include.Text);
		}
		return Hash.Get();
	}();
	return Id;
}
