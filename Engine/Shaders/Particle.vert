#version 450
#extension GL_GOOGLE_include_directive : require

#include "Sampling.glsl"
#include "View.glsl"
#include "ShadowMap.glsl"
#include "LocalLights.glsl"

// One instance per particle, drawn as a strip of its four corners.
layout(location = 0) in vec4 InPlace;   // xyz: its middle in the world, w: how large it is across, in metres
layout(location = 1) in vec4 InColor;   // linear
layout(location = 2) in vec4 InStretch; // xyz: from where it came to its middle, for streaks, w: how far it is turned
layout(location = 3) in vec4 InUV;      // the texture coordinates of its image's top left and bottom right

// The same block as in Particle.glsl.
layout(push_constant) uniform FParticles
{
	vec4 Right; // xyz: the camera's right in the world, w: 1 for particles that the scene's lights shine on
	vec4 Up;    // xyz: the camera's up in the world, w: 1 for those that add light rather than hide what is behind them
	int NumSamples;
} Particles;

layout(location = 0) out vec2 OutUV;
layout(location = 1) out vec4 OutColor;
layout(location = 2) flat out float OutRadius;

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

void main()
{
	const vec2 Corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
	const vec2 Side = Corner * 2.0 - 1.0;
	const float Radius = 0.5 * InPlace.w;
	const vec3 ToCamera = View.CameraPosition.xyz - InPlace.xyz;
	const float StretchLength = length(InStretch.xyz);
	vec3 Offset;
	if (StretchLength > 1e-6)
	{
		// From where it was to where it is, with a half of the picture around each end. Both halves face the camera, so
		// that one that comes straight at it is still as large as it is.
		const vec3 Forward = ToCamera / max(length(ToCamera), 1e-6);
		const vec3 Seen = InStretch.xyz - Forward * dot(InStretch.xyz, Forward);
		const float SeenLength = length(Seen);
		const vec3 Along = SeenLength > 1e-3 * StretchLength ? Seen / SeenLength : Particles.Up.xyz;
		Offset = (cross(Along, Forward) * Side.x + Along * Side.y) * Radius - InStretch.xyz * (1.0 - Corner.y);
	}
	else
	{
		const vec2 Turn = vec2(cos(InStretch.w), sin(InStretch.w));
		const vec2 Turned = vec2(Side.x * Turn.x - Side.y * Turn.y, Side.x * Turn.y + Side.y * Turn.x) * Radius;
		Offset = Particles.Right.xyz * Turned.x + Particles.Up.xyz * Turned.y;
	}
	const vec3 Position = InPlace.xyz + Offset;
	gl_Position = View.ViewProjection * vec4(Position, 1.0);
	OutUV = mix(InUV.xy, InUV.zw, vec2(Corner.x, 1.0 - Corner.y));
	OutRadius = max(Radius, 1e-5);

	OutColor = InColor;
	// Gone before the camera is inside of it, or it would fill the image from one frame to the next.
	const float Depth = (View.ViewProjection * vec4(InPlace.xyz, 1.0)).w;
	OutColor.a *= clamp(Depth / OutRadius - 1.0, 0.0, 1.0);
	if (Particles.Right.w > 0.5)
	{
		const vec3 N = normalize(Offset / OutRadius + ToCamera / max(length(ToCamera), 1e-6));
		OutColor.rgb *= GetLight(Position, N, gl_Position);
	}
}
