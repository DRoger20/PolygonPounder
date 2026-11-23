#version 450

// Separable depth aware (bilateral) blur of the ambient occlusion buffer.

layout(push_constant) uniform FBlur
{
	vec4 Params; // xy: step in UV units (one texel along the blur axis), z: near plane, w: far plane
} Blur;

layout(set = 0, binding = 16) uniform texture2D OcclusionTexture;
layout(set = 0, binding = 17) uniform texture2D DepthTexture;
layout(set = 0, binding = 32) uniform sampler PointSampler;

layout(location = 0) in vec2 InUV;
layout(location = 0) out vec4 OutColor;

float LinearDepth(float Depth)
{
	// Inverse of a right handed, zero to one depth perspective projection.
	return Blur.Params.z * Blur.Params.w / (Blur.Params.w - Depth * (Blur.Params.w - Blur.Params.z));
}

void main()
{
	const float CenterDepth = LinearDepth(textureLod(sampler2D(DepthTexture, PointSampler), InUV, 0.0).r);
	const float Weights[5] = float[](0.2270270, 0.1945946, 0.1216216, 0.0540541, 0.0162162);

	float Sum = textureLod(sampler2D(OcclusionTexture, PointSampler), InUV, 0.0).r * Weights[0];
	float Total = Weights[0];
	for (int Index = 1; Index < 5; ++Index)
	{
		for (int Side = -1; Side <= 1; Side += 2)
		{
			const vec2 UV = InUV + Blur.Params.xy * float(Index * Side);
			const float Depth = LinearDepth(textureLod(sampler2D(DepthTexture, PointSampler), UV, 0.0).r);
			// Neighbours at a different depth belong to another surface and must not bleed in.
			const float DepthWeight = exp(-abs(Depth - CenterDepth) / max(CenterDepth * 0.02, 1e-4));
			const float Weight = Weights[Index] * DepthWeight;
			Sum += textureLod(sampler2D(OcclusionTexture, PointSampler), UV, 0.0).r * Weight;
			Total += Weight;
		}
	}
	OutColor = vec4(Sum / Total);
}
