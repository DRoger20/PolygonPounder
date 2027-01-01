#version 450
#extension GL_GOOGLE_include_directive : require

#include "Quad.glsl"
#include "Sampling.glsl"
#include "View.glsl"
#include "ParticleLight.glsl"
#include "Fog.glsl"

// One instance per particle, drawn as a quad.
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
layout(location = 3) out vec4 OutFog; // see GetFog

void main()
{
	const vec2 Corner = GetQuadCorner(gl_VertexIndex);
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
	OutFog = GetFog(Position);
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
