// The point and spot lights that shine on what the view sees, and their shadows. Set 0, as View.glsl, after which this
// is included, Sampling.glsl and ShadowMap.glsl. Must match FLocalLightData in LocalLighting.cpp (std430).
struct FLocalLight
{
	vec3 Position;
	float InverseRadius; // 1 / metres to where nothing of the light is left
	vec3 Color;          // colour * intensity
	float SourceRadius;
	vec3 Right; // The light's own space, in which its shadows are: to the right, up, and backwards from where it shines.
	float ConeScale; // A spot light's edge: from the cosine of the angle to 0 at the outer and 1 at the inner one.
	vec3 Up;
	float ConeOffset;
	float ShadowScale;       // how much of the shadow atlas's width a tangent of 1 is, 0 without shadows
	float ShadowLimit;       // the largest tangent in one of the images
	float InverseNear;       // 1 / metres to where the depth is 0
	float InverseDepthRange; // that minus 1 / metres to where it is 1
	float ShadowBias;        // metres
	uint IsSpot;
	vec2 Faces[6]; // the middle of each image in the atlas, from 0 to 1; negative for one that was not drawn
};

// Structured buffer slots 5 to 7 -> bindings 21 to 23.
layout(std430, set = 0, binding = 21) readonly buffer FLocalLights
{
	FLocalLight LocalLights[];
};
// For each cluster of the view (see FLightClusters), where its lights begin in ClusterLights and how many there are.
layout(std430, set = 0, binding = 22) readonly buffer FLightClusters
{
	uvec2 LightClusters[];
};
layout(std430, set = 0, binding = 23) readonly buffer FClusterLights
{
	uint ClusterLights[];
};
// Texture slot 8 -> binding 24: a depth image for each face of each light. Read with the shadow map's sampler.
layout(set = 0, binding = 24) uniform texture2D LightShadowTexture;

// As in FLightClusters.
const uvec3 NumLightClusters = uvec3(16, 9, 24);

// The first of the lights that may shine on what a pixel shows in ClusterLights, and their number. Depth is how many
// metres in front of the camera that is.
uvec2 GetClusterLights(vec2 Pixel, float Depth)
{
	if (View.LocalLightParams.z < 0.5)
	{
		return uvec2(0);
	}
	const float Slice = log2(Depth) * View.LocalLightParams.x + View.LocalLightParams.y;
	const vec3 Cell = vec3(Pixel * View.ScreenParams.xy * vec2(NumLightClusters.xy), Slice);
	const uvec3 Cluster = uvec3(clamp(Cell, vec3(0.0), vec3(NumLightClusters - 1u)));
	return LightClusters[Cluster.x + NumLightClusters.x * (Cluster.y + NumLightClusters.y * Cluster.z)];
}

// How much of a light is left at a distance from it, seen from it in the direction -L.
float GetAttenuation(uint Light, float Distance, vec3 L)
{
	const float Part = Distance * LocalLights[Light].InverseRadius;
	const float Window = clamp(1.0 - Part * Part * Part * Part, 0.0, 1.0);
	// Not brighter than at the surface of what shines.
	const float Nearest = max(Distance, max(LocalLights[Light].SourceRadius, 0.01));
	float Attenuation = Window * Window / (Nearest * Nearest);
	if (LocalLights[Light].IsSpot != 0u)
	{
		const float CosAngle = dot(L, cross(LocalLights[Light].Right, LocalLights[Light].Up));
		const float Cone = clamp(CosAngle * LocalLights[Light].ConeScale + LocalLights[Light].ConeOffset, 0.0, 1.0);
		Attenuation *= Cone * Cone;
	}
	return Attenuation;
}

// Where the images of a light have what is in a direction from it, in its own space. Along is how far the direction
// goes along the axis of its image. False if that was not drawn, since nothing in the view needs it.
bool FindInLightShadow(uint Light, vec3 Direction, out vec2 UV, out float Along)
{
	uint Face = 0u;
	vec2 Tangent = Direction.xy;
	Along = -Direction.z;
	if (LocalLights[Light].IsSpot == 0u)
	{
		// The faces of a cube, in the order and the directions of PointLightFaces in LightShadows.cpp.
		const vec3 Length = abs(Direction);
		if (Length.x >= Length.y && Length.x >= Length.z)
		{
			Along = Length.x;
			Face = Direction.x > 0.0 ? 0u : 1u;
			Tangent = vec2(Direction.x > 0.0 ? Direction.z : -Direction.z, Direction.y);
		}
		else if (Length.y >= Length.z)
		{
			Along = Length.y;
			Face = Direction.y > 0.0 ? 2u : 3u;
			Tangent = vec2(Direction.y > 0.0 ? Direction.x : -Direction.x, Direction.z);
		}
		else
		{
			Along = Length.z;
			Face = Direction.z > 0.0 ? 4u : 5u;
			Tangent = vec2(Direction.z > 0.0 ? -Direction.x : Direction.x, Direction.y);
		}
	}
	Along = max(Along, 1e-4);
	const float Limit = LocalLights[Light].ShadowLimit;
	Tangent = clamp(Tangent / Along, vec2(-Limit), vec2(Limit));
	const vec2 Middle = LocalLights[Light].Faces[Face];
	// NVRHI flips the viewport, so up is towards the top row (v = 0).
	UV = Middle + Tangent * vec2(LocalLights[Light].ShadowScale, -LocalLights[Light].ShadowScale);
	return Middle.x >= 0.0;
}

// 1 where a light reaches a point in the air, 0 in its shadows: without the softness and the biases that surfaces need.
float GetLightVisibility(uint Light, vec3 WorldPosition)
{
	if (LocalLights[Light].ShadowScale <= 0.0)
	{
		return 1.0;
	}
	const vec3 Right = LocalLights[Light].Right;
	const vec3 Up = LocalLights[Light].Up;
	const vec3 Direction = transpose(mat3(Right, Up, cross(Right, Up))) * (WorldPosition - LocalLights[Light].Position);
	vec2 UV;
	float Along;
	if (!FindInLightShadow(Light, Direction, UV, Along))
	{
		return 1.0;
	}
	// The images hold 1 / depth.
	const float Blocker = LocalLights[Light].InverseNear
		- textureLod(sampler2D(LightShadowTexture, ShadowSampler), UV, 0.0).r * LocalLights[Light].InverseDepthRange;
	return Blocker * (Along - LocalLights[Light].ShadowBias) > 1.0 ? 0.0 : 1.0;
}

// The finest angle to a surface, as the tangent of that to its normal, at which its shadows are still exact.
const float MaxLightSlope = 50.0;

// How much of a light reaches a point: percentage closer soft shadows, as the directional light's (see FilterShadow in
// Mesh.frag), but seen in perspective. Its images hold 1 / depth, which has two advantages: it changes linearly across
// the image of a plane, and the difference of two is how large the light source looks between them. The kernels are
// disks across the light's way, in metres, and each of their samples finds its own face, so the edges of a point
// light's cube do not show. DX and DY are how the point changes from pixel to pixel, and Turn, a sine and cosine, is
// where in their circles the kernels start.
float ComputeLightShadow(uint Light, vec3 WorldPosition, vec3 DX, vec3 DY, vec3 SurfaceNormal, vec2 Turn)
{
	const float ShadowScale = LocalLights[Light].ShadowScale;
	if (ShadowScale <= 0.0)
	{
		return 1.0;
	}
	const vec3 Right = LocalLights[Light].Right;
	const vec3 Up = LocalLights[Light].Up;
	const mat3 ToLight = transpose(mat3(Right, Up, cross(Right, Up)));
	vec3 Position = ToLight * (WorldPosition - LocalLights[Light].Position);
	const float Distance = max(length(Position), 1e-4);
	const vec3 Normal = ToLight * SurfaceNormal;
	const float CosTheta = clamp(-dot(Normal, Position) / Distance, 0.0, 1.0);
	const float SinTheta = sqrt(1.0 - CosTheta * CosTheta);

	vec2 UV;
	float Along;
	if (!FindInLightShadow(Light, Position, UV, Along))
	{
		return 1.0;
	}
	// The width of a texel there, in metres. As for the directional light, the point moves off its surface by more the
	// finer the light grazes it, and then nearer to the light.
	const float Texel = Along * View.LocalLightParams.w / ShadowScale;
	Position += Normal * (1.5 * Texel * SinTheta);
	const float Bias = LocalLights[Light].ShadowBias + Texel * min(SinTheta / max(CosTheta, 1e-4), MaxLightSlope);
	const float Nearer = 1.0 - min(Bias / Distance, 0.5);

	// How 1 / distance changes across the light's way on the plane of the surface: what a triangle covers, not the
	// normal that is smooth across several.
	const vec3 Across = cross(DX, DY);
	const vec3 Plane = ToLight * (dot(Across, Across) > 1e-24 ? normalize(Across) : SurfaceNormal);
	const float ToPlane = dot(Plane, Position);
	const vec3 Axis = Position / Distance;
	vec3 Slope = abs(ToPlane) > 1e-6 ? (Plane - Axis * dot(Plane, Axis)) / ToPlane : vec3(0.0);
	Slope *= min(MaxLightSlope / max(length(Slope) * Distance, 1e-6), 1.0);

	const vec3 AnyUp = abs(Axis.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
	const vec3 KernelX = normalize(cross(AnyUp, Axis));
	const vec3 KernelY = cross(Axis, KernelX);

	const float InverseNear = LocalLights[Light].InverseNear;
	const float InverseDepthRange = LocalLights[Light].InverseDepthRange;
	const float SourceRadius = LocalLights[Light].SourceRadius;
	// A source of this size, right in front of the light, would have a penumbra as wide as that. A tenth of an image is
	// the most, as in the directional light's.
	const float SearchRadius = clamp(SourceRadius * max(Distance * InverseNear - 1.0, 0.0),
									 2.0 * Texel,
									 max(0.2 * min(LocalLights[Light].ShadowLimit, 1.0) * Along, 2.0 * Texel));

	// What is in the light's way is nearer to it than the point, and in front of the surface. So where the surface gets
	// farther from the light, it is compared with the point's distance: there may be walls between that and the surface.
	const int NumSearchTaps = 16;
	float PenumbraSum = 0.0;
	float BlockerCount = 0.0;
	vec2 Turned = Turn;
	for (int Index = 0; Index < NumSearchTaps; ++Index)
	{
		const float Part = (float(Index) + 0.5) / float(NumSearchTaps);
		const float Radius = SearchRadius * Part * Part;
		const vec3 Offset = (KernelX * Turned.x + KernelY * Turned.y) * Radius;
		if (FindInLightShadow(Light, Position + Offset, UV, Along))
		{
			const float Receiver = (1.0 + max(dot(Slope, Offset), 0.0)) / (Along * Nearer);
			const float Blocker =
				InverseNear - textureLod(sampler2D(LightShadowTexture, ShadowSampler), UV, 0.0).r * InverseDepthRange;
			// How far the edge of the light source is from its middle, seen past the blocker.
			const float Penumbra = SourceRadius * (Blocker * Along - 1.0);
			if (Blocker > Receiver && Radius <= max(Penumbra, 2.0 * Texel))
			{
				PenumbraSum += Penumbra;
				BlockerCount += 1.0;
			}
		}
		Turned = GoldenTurn * Turned;
	}
	if (BlockerCount < 0.5)
	{
		return 1.0;
	}

	const float FilterRadius = clamp(PenumbraSum / BlockerCount, Texel, SearchRadius);
	const int NumFilterTaps = 24;
	float Lit = 0.0;
	Turned = Turn;
	for (int Index = 0; Index < NumFilterTaps; ++Index)
	{
		const float Radius = FilterRadius * sqrt((float(Index) + 0.5) / float(NumFilterTaps));
		const vec3 Offset = (KernelX * Turned.x + KernelY * Turned.y) * Radius;
		if (FindInLightShadow(Light, Position + Offset, UV, Along))
		{
			const float Receiver = (1.0 + max(dot(Slope, Offset), 0.0)) / (Along * Nearer);
			const float Depth = min((InverseNear - Receiver) / InverseDepthRange, 1.0);
			const vec4 IsLit = step(vec4(Depth), textureGather(sampler2D(LightShadowTexture, ShadowSampler), UV));
			const vec2 Between = fract(UV / View.LocalLightParams.w - 0.5);
			Lit += mix(mix(IsLit.w, IsLit.z, Between.x), mix(IsLit.x, IsLit.y, Between.x), Between.y);
		}
		else
		{
			Lit += 1.0;
		}
		Turned = GoldenTurn * Turned;
	}
	return Lit / float(NumFilterTaps);
}
