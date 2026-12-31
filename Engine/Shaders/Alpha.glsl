// The alpha of a surface, for the pixel shaders of the passes that need no more of it than where it is.
#include "Object.glsl"

layout(set = 1, binding = 16) uniform texture2D BaseColorTexture;
layout(set = 1, binding = 32) uniform sampler MaterialSampler;

// Mesh.vert and Silhouette.vert both write these. Where a triangle covers only a part of a pixel, the pixel's middle can be
// beside it, and beyond the edge of a texture, where its other side begins: centroid stays on the triangle.
layout(location = 1) centroid in vec2 InUV;
layout(location = 4) flat in uint InObject;

float GetAlpha()
{
	return Objects[InObject].BaseColor.a * texture(sampler2D(BaseColorTexture, MaterialSampler), InUV).a;
}

// The alpha below which a surface cannot be seen. A blended one can wherever it is not as good as invisible.
float GetVisibleCutoff()
{
	return (Objects[InObject].Flags & BlendedFlag) != 0u ? 0.5 / 255.0 : Objects[InObject].AlphaCutoff;
}
