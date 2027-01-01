// What a particle looks like in a pixel. Included by Particle.frag and ParticleMultisampled.frag, which say how to read
// the depth of what is behind it: ReadDepth.

// Set 1 is the particles': the scene's depth in slot 0 (binding 16), their texture in slot 1, with a sampler.
layout(set = 1, binding = 17) uniform texture2D ParticleTexture;
layout(set = 1, binding = 32) uniform sampler ParticleSampler;

// The same block as in Particle.vert.
layout(push_constant) uniform FParticles
{
	vec4 Right;
	vec4 Up; // w: 1 for those that add light rather than hide what is behind them
	int NumSamples;
} Particles;

layout(location = 0) in vec2 InUV;
layout(location = 1) in vec4 InColor;
layout(location = 2) flat in float InRadius;
layout(location = 3) in vec4 InFog;
// Times what is behind it is 1 - alpha: 0 adds to all of that.
layout(location = 0) out vec4 OutColor;

void main()
{
	const vec4 Color = InColor * texture(sampler2D(ParticleTexture, ParticleSampler), InUV);
	const float Depth = 1.0 / gl_FragCoord.w;
	// A particle stands for a ball. So where something is in the ball, the way through it is shorter: without that, one
	// would see where the picture cuts into the ground.
	int Mask = 0;
	float Way = 0.0;
	for (int Sample = 0; Sample < Particles.NumSamples; ++Sample)
	{
		// Metres in front of the camera: what a matrix takes from clip space to the world leaves as w is 1 / that.
		const float SceneDepth =
			1.0 / (View.InverseViewProjection[2].w * ReadDepth(Sample) + View.InverseViewProjection[3].w);
		if (SceneDepth > Depth)
		{
			Mask |= 1 << Sample;
			Way += min((SceneDepth - Depth) / InRadius, 1.0);
		}
	}
	if (Mask == 0)
	{
		discard;
	}
	const float Alpha = clamp(Color.a, 0.0, 1.0) * Way / float(bitCount(Mask));
	// The fog in front of them has a colour where they hide the fog behind them. Those that add light hide nothing.
	const bool bAdditive = Particles.Up.w > 0.5;
	const vec3 Seen = mix(Color.rgb, bAdditive ? vec3(0.0) : InFog.rgb, InFog.a);
	// The image has no room for more than this.
	OutColor = vec4(clamp(Seen * Alpha, 0.0, 65000.0), bAdditive ? 0.0 : Alpha);
	gl_SampleMask[0] = Mask;
}
