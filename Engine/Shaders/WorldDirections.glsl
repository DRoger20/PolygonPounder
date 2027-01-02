// A vertex's normal and tangent in the world.
void GetWorldDirections(mat4 World, vec3 Normal, vec4 Tangent, out vec3 OutNormal, out vec4 OutTangent)
{
	// The inverse transpose keeps normals perpendicular under non-uniform scale.
	const mat3 Linear = mat3(World);
	OutNormal = transpose(inverse(Linear)) * Normal;
	// Tangents follow the surface, so they take the world matrix itself. A mirroring matrix flips the handedness of
	// the cross product, which the sign undoes.
	OutTangent = vec4(Linear * Tangent.xyz, determinant(Linear) < 0.0 ? -Tangent.w : Tangent.w);
}
