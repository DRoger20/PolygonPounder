#version 450

layout(set = 0, binding = 0) uniform FView
{
	mat4 ViewProjection;
	vec4 LightDirection;
	vec4 LightColor;
	vec4 AmbientColor;
	vec4 CameraPosition;
	mat4 InverseViewProjection;
	vec4 EnvironmentParams; // x: intensity, y: highest mip level, z: 1 when an environment is bound
	vec4 SH[9];             // cosine convolved radiance, already divided by pi
} View;

layout(push_constant) uniform FObject
{
	mat4 Model;
	vec4 BaseColor;
	vec4 UVTransform; // xy: UV scale
	vec4 Material;    // x: metallic, y: roughness
} Object;

// Texture slot 0 -> binding 16, sampler slot 0 -> binding 32 (see Graphics/BindingConventions.h).
layout(set = 0, binding = 16) uniform texture2D BaseColorTexture;
layout(set = 0, binding = 32) uniform sampler BaseColorSampler;
// Environment slot 1 -> binding 17, sampler slot 1 -> binding 33. Equirectangular, prefiltered by roughness per mip.
layout(set = 0, binding = 17) uniform texture2D EnvironmentTexture;
layout(set = 0, binding = 33) uniform sampler EnvironmentSampler;

layout(location = 0) in vec3 InWorldNormal;
layout(location = 1) in vec2 InUV;
layout(location = 2) in vec3 InWorldPosition;
layout(location = 0) out vec4 OutColor;

const float PI = 3.14159265359;

// GGX / Trowbridge-Reitz normal distribution.
float DistributionGGX(float NdotH, float Alpha)
{
	const float A2 = Alpha * Alpha;
	const float D = NdotH * NdotH * (A2 - 1.0) + 1.0;
	return A2 / (PI * D * D);
}

// Height-correlated-ish Smith visibility using Schlick-GGX per term.
float GeometrySmith(float NdotV, float NdotL, float Roughness)
{
	const float K = (Roughness + 1.0) * (Roughness + 1.0) / 8.0;
	const float GV = NdotV / (NdotV * (1.0 - K) + K);
	const float GL = NdotL / (NdotL * (1.0 - K) + K);
	return GV * GL;
}

vec3 EvaluateSH(vec3 N)
{
	return View.SH[0].rgb
		+ View.SH[1].rgb * N.y + View.SH[2].rgb * N.z + View.SH[3].rgb * N.x
		+ View.SH[4].rgb * (N.x * N.y) + View.SH[5].rgb * (N.y * N.z)
		+ View.SH[6].rgb * (3.0 * N.z * N.z - 1.0) + View.SH[7].rgb * (N.x * N.z)
		+ View.SH[8].rgb * (N.x * N.x - N.y * N.y);
}

vec2 DirectionToEquirectUV(vec3 D)
{
	return vec2(atan(D.x, -D.z) / (2.0 * PI) + 0.5, acos(clamp(D.y, -1.0, 1.0)) / PI);
}

// Karis' analytic fit of the split sum environment BRDF, avoiding a lookup texture.
vec2 EnvironmentBRDF(float NdotV, float Roughness)
{
	const vec4 C0 = vec4(-1.0, -0.0275, -0.572, 0.022);
	const vec4 C1 = vec4(1.0, 0.0425, 1.04, -0.04);
	const vec4 R = Roughness * C0 + C1;
	const float A004 = min(R.x * R.x, exp2(-9.28 * NdotV)) * R.x + R.y;
	return vec2(-1.04, 1.04) * A004 + R.zw;
}

void main()
{
	const vec3 N = normalize(InWorldNormal);
	const vec3 V = normalize(View.CameraPosition.xyz - InWorldPosition);
	const vec3 L = -normalize(View.LightDirection.xyz);
	const vec3 H = normalize(V + L);

	const float Metallic = clamp(Object.Material.x, 0.0, 1.0);
	const float Roughness = clamp(Object.Material.y, 0.04, 1.0);
	const float Alpha = Roughness * Roughness;

	const float NdotL = max(dot(N, L), 0.0);
	const float NdotV = max(dot(N, V), 1e-4);
	const float NdotH = max(dot(N, H), 0.0);
	const float VdotH = max(dot(V, H), 0.0);

	const vec4 Albedo = Object.BaseColor * texture(sampler2D(BaseColorTexture, BaseColorSampler), InUV);
	const vec3 F0 = mix(vec3(0.04), Albedo.rgb, Metallic);
	const vec3 F = F0 + (1.0 - F0) * pow(1.0 - VdotH, 5.0);

	const float D = DistributionGGX(NdotH, Alpha);
	const float G = GeometrySmith(NdotV, NdotL, Roughness);
	const vec3 Specular = D * G * F / max(4.0 * NdotV * NdotL, 1e-4);

	// Diffuse keeps the legacy (un-divided by pi) radiometric scale so that light intensity 1 means "full albedo".
	const vec3 Diffuse = Albedo.rgb * (1.0 - Metallic) * (1.0 - F);
	const vec3 Direct = (Diffuse + Specular * PI) * View.LightColor.rgb * NdotL;
	vec3 Ambient = Albedo.rgb * (1.0 - Metallic) * View.AmbientColor.rgb;
	if (View.EnvironmentParams.z > 0.5)
	{
		const float Intensity = View.EnvironmentParams.x;
		const vec3 Irradiance = max(EvaluateSH(N), vec3(0.0)) * Intensity;
		const vec3 R = reflect(-V, N);
		const vec3 Prefiltered =
			textureLod(sampler2D(EnvironmentTexture, EnvironmentSampler), DirectionToEquirectUV(R), Roughness * View.EnvironmentParams.y).rgb
			* Intensity;
		const vec2 Brdf = EnvironmentBRDF(NdotV, Roughness);
		Ambient += Albedo.rgb * (1.0 - Metallic) * Irradiance + Prefiltered * (F0 * Brdf.x + Brdf.y);
	}
	OutColor = vec4(Ambient + Direct, Albedo.a);
}
