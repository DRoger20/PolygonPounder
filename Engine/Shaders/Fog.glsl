// The fog of the scene (FFogComponent) between the camera and a place. Included after View.glsl.

// From something in this direction, Distance metres away: the fog's colour, and in a how much of it there is.
vec4 GetFogAlong(vec3 Direction, float Distance)
{
	if (View.FogColor.a <= 0.0)
	{
		return vec4(0.0);
	}
	// It gets thinner with the height, by e for each 1 / FogParams.y metres, so along the way by Thinning per metre. The
	// exponents stay where exp has numbers for them: what is beyond is as good as no fog or as nothing but fog.
	const float Length = max(Distance - View.FogParams.z, 0.0);
	const float Thinning = View.FogParams.y * Direction.y;
	const float Density = View.FogParams.x * exp(clamp(-Thinning * View.FogParams.z, -60.0, 60.0));
	const float Thinned = Thinning * Length;
	const float Mean = abs(Thinned) > 1e-3 ? (1.0 - exp(clamp(-Thinned, -60.0, 60.0))) / Thinned : 1.0 - 0.5 * Thinned;
	const float Amount = min(1.0 - exp(-Density * Length * Mean), View.FogColor.a);
	// Towards the sun it is brighter.
	const float Towards = max(dot(Direction, -View.LightDirection.xyz), 0.0);
	return vec4(View.FogColor.rgb + View.FogGlow.rgb * pow(Towards, 8.0), Amount);
}

vec4 GetFog(vec3 WorldPosition)
{
	const vec3 ToPlace = WorldPosition - View.CameraPosition.xyz;
	const float Distance = length(ToPlace);
	return GetFogAlong(ToPlace / max(Distance, 1e-6), Distance);
}
