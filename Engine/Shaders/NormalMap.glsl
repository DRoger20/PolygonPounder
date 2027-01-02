// The normal of a surface bent by what a normal map says (tangent space, green up the texture). Tangent points where U
// grows, and its w is the sign that makes cross(SurfaceNormal, Tangent) * w point up the texture.
vec3 BendNormal(vec3 SurfaceNormal, vec4 Tangent, vec3 Mapped)
{
	const vec3 Along = Tangent.xyz - SurfaceNormal * dot(SurfaceNormal, Tangent.xyz);
	if (dot(Along, Along) < 1e-12)
	{
		return SurfaceNormal;
	}
	const vec3 T = normalize(Along);
	const vec3 B = cross(SurfaceNormal, T) * (Tangent.w < 0.0 ? -1.0 : 1.0);
	const vec3 Bent = mat3(T, B, SurfaceNormal) * Mapped;
	return dot(Bent, Bent) > 1e-12 ? normalize(Bent) : SurfaceNormal;
}
