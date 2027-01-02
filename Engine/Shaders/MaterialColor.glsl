// The colour pass of a material, after the code of its graph, GetLook. See Mesh.frag, which does the same with what a
// mesh renderer says.
#include "NormalMap.glsl"

layout(location = 0) out vec4 OutColor;

void main()
{
	ReadPixel();
	const FMaterialLook Look = GetLook();
	const bool bBlended = (PixelObject.Flags & BlendedFlag) != 0u;
	const float Opacity = clamp(Look.Opacity, 0.0, 1.0);

#ifdef MATERIAL_UNLIT
	const vec4 Fog = GetFog(InWorldPosition);
	const vec3 Color = mix(max(Look.EmissiveColor, vec3(0.0)), Fog.rgb, Fog.a);
#else
	const float Side = gl_FrontFacing ? 1.0 : -1.0;
	FSurface Surface;
	Surface.Position = InWorldPosition;
	Surface.PlaneNormal = PixelNormal;
	Surface.N = BendNormal(PixelNormal * Side, InWorldTangent, Look.Normal) * Side;
	Surface.Albedo = max(Look.BaseColor, vec3(0.0));
	Surface.Metallic = clamp(Look.Metallic, 0.0, 1.0);
	Surface.Roughness = clamp(Look.Roughness, 0.04, 1.0);
	Surface.Occlusion = clamp(Look.AmbientOcclusion, 0.0, 1.0);
	Surface.Emitted = max(Look.EmissiveColor, vec3(0.0));
	Surface.bReceivesShadows = PixelObject.Material.z >= 0.5;
	Surface.bBlended = bBlended;
	const vec3 Color = LightSurface(Surface);
#endif

	OutColor = vec4(Color, bBlended ? Opacity : 1.0);
	gl_SampleMask[0] = bBlended ? 0xFF : GetCoverage(Look.Opacity, PixelObject.AlphaCutoff);
}
