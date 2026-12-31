// The directional light's shadow map. Set 0, as View.glsl, after which this is included.
// Shadow map slot 2 -> binding 18 (depth, 0..1 along the light, a layer per cascade), sampler slot 2 -> binding 34
// (nearest, clamped).
layout(set = 0, binding = 18) uniform texture2DArray ShadowTexture;
layout(set = 0, binding = 34) uniform sampler ShadowSampler;

// How much of the shadow map around UV is no nearer to the light than Depth: 0 or 1 for each of the four closest texels,
// mixed by how close they are.
float SampleLit(int Cascade, vec2 UV, float Depth)
{
	const vec4 Lit = step(vec4(Depth), textureGather(sampler2DArray(ShadowTexture, ShadowSampler), vec3(UV, Cascade)));
	const vec2 Between = fract(UV / View.ShadowParams2.x - 0.5);
	return mix(mix(Lit.w, Lit.z, Between.x), mix(Lit.x, Lit.y, Between.x), Between.y);
}
