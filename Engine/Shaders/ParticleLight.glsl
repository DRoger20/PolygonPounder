// The light on things in the air that it goes through, such as smoke. Included by Particle.vert and Ribbon.vert, after
// View.glsl.

#include "ShadowMap.glsl"
#include "LocalLights.glsl"

// How much of the directional light reaches a point in the air, from the finest cascade that has it.
float GetSunlight(vec3 WorldPosition)
{
	const vec3 Position = (View.WorldToLight * vec4(WorldPosition, 1.0)).xyz;
	const vec2 Margin = vec2(2.0 * View.ShadowParams2.x);
	for (int Index = 0; Index < int(View.ShadowParams.x); ++Index)
	{
		const vec4 Cascade = View.ShadowCascades[Index];
		const vec2 UV = vec2(Position.x - Cascade.x, Cascade.y - Position.y) * Cascade.z + 0.5;
		const float Depth = (Position.z - Cascade.w - View.ShadowParams.y) / View.ShadowRanges[Index];
		if (all(greaterThan(UV, Margin)) && all(lessThan(UV, 1.0 - Margin)) && Depth <= 1.0)
		{
			return SampleLit(Index, UV, Depth);
		}
	}
	return 1.0;
}

// Light goes through smoke, so what looks away from it is not black: it gets less and less, down to none on the very
// other side.
float GetFacing(vec3 N, vec3 L)
{
	return 0.5 + 0.5 * dot(N, L);
}

// The light at a point of a ball of smoke, whose surface faces N there. Worked out at the corners, however many pixels
// are between them.
vec3 GetLight(vec3 Position, vec3 N, vec4 ClipPosition)
{
	vec3 Light = View.AmbientColor.rgb;
	if (View.EnvironmentParams.z > 0.5)
	{
		// From all around.
		Light += max(View.SH[0].rgb, vec3(0.0)) * View.EnvironmentParams.x;
	}
	Light += View.LightColor.rgb * (GetFacing(N, -View.LightDirection.xyz) * GetSunlight(Position));

	// Corners may be beside the image or behind the camera: the lights are those of the closest place in it.
	const float Depth = max(ClipPosition.w, 1e-3);
	const vec2 ScreenUV = vec2(0.5 + 0.5 * ClipPosition.x / Depth, 0.5 - 0.5 * ClipPosition.y / Depth);
	const uvec2 Lights = GetClusterLights(clamp(ScreenUV, 0.0, 1.0) / View.ScreenParams.xy, Depth);
	for (uint Index = 0u; Index < Lights.y; ++Index)
	{
		const uint LocalLight = ClusterLights[Lights.x + Index];
		const vec3 ToLight = LocalLights[LocalLight].Position - Position;
		const float Distance = max(length(ToLight), 1e-4);
		const vec3 L = ToLight / Distance;
		const float Attenuation = GetAttenuation(LocalLight, Distance, L);
		if (Attenuation > 0.0)
		{
			Light += LocalLights[LocalLight].Color
				* (Attenuation * GetFacing(N, L) * GetLightVisibility(LocalLight, Position));
		}
	}
	return Light;
}
