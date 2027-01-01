#version 450
#extension GL_GOOGLE_include_directive : require

#include "Quad.glsl"
#include "View.glsl"
#include "Sampling.glsl"
#include "ParticleLight.glsl"
#include "Fog.glsl"

// One instance per piece of a ribbon between two of its points, drawn as a quad. Pieces that follow on each other have
// the same corners where they meet.
layout(location = 0) in vec4 InPlace0;  // xyz: the newer point in the world, w: how wide it is there, in metres
layout(location = 1) in vec4 InPlace1;  // the same of the older one
layout(location = 2) in vec4 InColor0;  // linear
layout(location = 3) in vec4 InColor1;
layout(location = 4) in vec4 InAcross0; // xyz: the way of the ribbon there, or its side if Flat, w: its place along the texture
layout(location = 5) in vec4 InAcross1;

// The same block as in Particle.glsl.
layout(push_constant) uniform FParticles
{
	vec4 Right; // w: 1 for ribbons that the scene's lights shine on
	vec4 Up;    // w: 1 for those that add light rather than hide what is behind them
	int NumSamples;
	int Flat;   // 1 for ribbons whose sides are given, rather than that they face the camera
	int Soft;   // 1 for those without a texture of their own: a dot's middle row, which is soft at both edges
} Particles;

layout(location = 0) out vec2 OutUV;
layout(location = 1) out vec4 OutColor;
layout(location = 2) flat out float OutRadius;
layout(location = 3) out vec4 OutFog; // see GetFog

void main()
{
	const vec2 Corner = GetQuadCorner(gl_VertexIndex);
	const bool bOlder = Corner.y < 0.5;
	const vec4 Place = bOlder ? InPlace1 : InPlace0;
	const vec4 Across = bOlder ? InAcross1 : InAcross0;
	const vec3 ToCamera = View.CameraPosition.xyz - Place.xyz;
	const vec3 Forward = ToCamera / max(length(ToCamera), 1e-6);
	vec3 Side = Across.xyz;
	if (Particles.Flat == 0)
	{
		// One that goes straight at the camera has no side: it is as good as a dot there, which the next piece covers.
		const vec3 Seen = cross(Forward, Across.xyz);
		Side = Seen / max(length(Seen), 1e-3);
	}
	const vec3 Position = Place.xyz + Side * ((Corner.x - 0.5) * Place.w);
	gl_Position = View.ViewProjection * vec4(Position, 1.0);
	OutFog = GetFog(Position);
	OutUV = vec2(Corner.x, Particles.Soft != 0 ? 0.5 : Across.w);
	OutRadius = max(0.25 * (InPlace0.w + InPlace1.w), 1e-5);

	OutColor = bOlder ? InColor1 : InColor0;
	if (Particles.Right.w > 0.5)
	{
		// As if it were round.
		const vec3 N = normalize(Side * (Corner.x * 2.0 - 1.0) + Forward);
		OutColor.rgb *= GetLight(Position, N, gl_Position);
	}
}
