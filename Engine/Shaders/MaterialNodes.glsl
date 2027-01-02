// What the code that the editor makes of a material's graph (Editor/MaterialShader.cpp) is made with. Included after
// Object.glsl and View.glsl, in every shader of a material.

// Set 1 is the material: its numbers, and its textures from binding 16 on, which that code declares.
layout(std140, set = 1, binding = 0) uniform FMaterialValues
{
	vec4 MaterialValues[64];
};
layout(set = 1, binding = 32) uniform sampler MaterialSampler;

// As Mesh.vert and Surface.vert write them.
layout(location = 0) in vec3 InWorldNormal;
layout(location = 1) centroid in vec2 InUV; // see Alpha.glsl
layout(location = 2) centroid in vec3 InWorldPosition;
layout(location = 3) in vec4 InWorldTangent;
layout(location = 4) flat in uint InObject;

// What nodes know of the pixel, once ReadPixel was called.
vec2 PixelUV;
float PixelTime;
vec3 PixelPosition;
vec3 PixelNormal; // on the side that is seen
vec3 PixelToCamera;
#define PixelObject Objects[InObject]

void ReadPixel()
{
	PixelUV = InUV;
	PixelTime = View.ScreenParams.w;
	PixelPosition = InWorldPosition;
	PixelNormal = normalize(InWorldNormal) * (gl_FrontFacing ? 1.0 : -1.0);
	const vec3 ToCamera = View.CameraPosition.xyz - InWorldPosition;
	PixelToCamera = ToCamera / max(length(ToCamera), 1e-6);
}

// What a graph says about the surface.
struct FMaterialLook
{
	vec3 BaseColor;
	float Metallic;
	float Roughness;
	vec3 EmissiveColor;
	float Opacity;
	vec3 Normal; // in tangent space
	float AmbientOcclusion;
};

float NotZero(float Value)
{
	return abs(Value) < 1e-6 ? 1e-6 : Value;
}

float DivideSafely(float A, float B) { return B == 0.0 ? 0.0 : A / B; }
vec2 DivideSafely(vec2 A, vec2 B) { return vec2(DivideSafely(A.x, B.x), DivideSafely(A.y, B.y)); }
vec3 DivideSafely(vec3 A, vec3 B) { return vec3(DivideSafely(A.xy, B.xy), DivideSafely(A.z, B.z)); }
vec4 DivideSafely(vec4 A, vec4 B) { return vec4(DivideSafely(A.xyz, B.xyz), DivideSafely(A.w, B.w)); }
vec2 DivideSafely(vec2 A, float B) { return DivideSafely(A, vec2(B)); }
vec3 DivideSafely(vec3 A, float B) { return DivideSafely(A, vec3(B)); }
vec4 DivideSafely(vec4 A, float B) { return DivideSafely(A, vec4(B)); }

// pow has no value for 0 to the power of 0 or less.
float PowerSafely(float Base, float Exponent) { return Base <= 0.0 ? (Exponent == 0.0 ? 1.0 : 0.0) : pow(Base, Exponent); }
vec2 PowerSafely(vec2 Base, float Exponent) { return vec2(PowerSafely(Base.x, Exponent), PowerSafely(Base.y, Exponent)); }
vec3 PowerSafely(vec3 Base, float Exponent) { return vec3(PowerSafely(Base.xy, Exponent), PowerSafely(Base.z, Exponent)); }
vec4 PowerSafely(vec4 Base, float Exponent) { return vec4(PowerSafely(Base.xyz, Exponent), PowerSafely(Base.w, Exponent)); }

// smoothstep has no value if its edges are the same.
float GetSmooth(float Part) { return Part * Part * (3.0 - 2.0 * Part); }
float SmoothStepSafely(float Min, float Max, float Value) { return GetSmooth(clamp((Value - Min) / NotZero(Max - Min), 0.0, 1.0)); }
vec2 SmoothStepSafely(float Min, float Max, vec2 Value) { return vec2(SmoothStepSafely(Min, Max, Value.x), SmoothStepSafely(Min, Max, Value.y)); }
vec3 SmoothStepSafely(float Min, float Max, vec3 Value) { return vec3(SmoothStepSafely(Min, Max, Value.xy), SmoothStepSafely(Min, Max, Value.z)); }
vec4 SmoothStepSafely(float Min, float Max, vec4 Value) { return vec4(SmoothStepSafely(Min, Max, Value.xyz), SmoothStepSafely(Min, Max, Value.w)); }

float GetComponent(float Value, int Index) { return Index == 0 ? Value : 0.0; }
float GetComponent(vec2 Value, int Index) { return Index < 2 ? Value[min(Index, 1)] : 0.0; }
float GetComponent(vec3 Value, int Index) { return Index < 3 ? Value[min(Index, 2)] : 0.0; }
float GetComponent(vec4 Value, int Index) { return Value[Index]; }

vec2 RotateCoordinate(vec2 Coordinate, vec2 Center, float Turns)
{
	const float Angle = fract(Turns) * 6.28318531;
	const vec2 Place = Coordinate - Center;
	return Center + vec2(Place.x * cos(Angle) - Place.y * sin(Angle), Place.x * sin(Angle) + Place.y * cos(Angle));
}

// What the numbers of a texture mean, by its kind.
vec4 ReadColor(vec4 Texel) { return Texel; }
vec4 ReadData(vec4 Texel) { return Texel; }
vec4 ReadNormal(vec4 Texel) { return vec4(Texel.xyz * 2.0 - 1.0, 1.0); }

// An image seen from the three axes of the world, mixed by where the surface faces. Size is how wide it is, in metres.
vec4 SampleWorldAligned(texture2D Image, float Size)
{
	const vec3 Place = PixelPosition / NotZero(Size);
	vec3 Share = PixelNormal * PixelNormal;
	Share *= Share;
	Share /= max(Share.x + Share.y + Share.z, 1e-6);
	return Share.x * texture(sampler2D(Image, MaterialSampler), vec2(Place.z, -Place.y))
		+ Share.y * texture(sampler2D(Image, MaterialSampler), Place.xz)
		+ Share.z * texture(sampler2D(Image, MaterialSampler), vec2(Place.x, -Place.y));
}

float GetFresnel(float Exponent, float Base)
{
	const float Edge = 1.0 - clamp(dot(PixelNormal, PixelToCamera), 0.0, 1.0);
	return Base + (1.0 - Base) * PowerSafely(Edge, Exponent);
}

// Three numbers from 0 to 1 that belong to a place on a grid, the same on every GPU (Jarzynski and Olano, pcg3d).
vec3 GetRandom(ivec3 Cell)
{
	uvec3 V = uvec3(Cell) * 1664525u + 1013904223u;
	V.x += V.y * V.z;
	V.y += V.z * V.x;
	V.z += V.x * V.y;
	V ^= V >> 16u;
	V.x += V.y * V.z;
	V.y += V.z * V.x;
	V.z += V.x * V.y;
	return vec3(V >> 8u) / 16777215.0;
}

// Random numbers a metre apart with smooth ways between them, and finer ones over them, from 0 to 1.
float GetNoise(vec3 Place, int Levels)
{
	float Sum = 0.0;
	float Weight = 1.0;
	float Weights = 0.0;
	for (int Level = 0; Level < Levels; ++Level)
	{
		const vec3 Cell = floor(Place);
		const vec3 Part = Place - Cell;
		const vec3 Smooth = Part * Part * Part * (Part * (Part * 6.0 - 15.0) + 10.0);
		const ivec3 Corner = ivec3(Cell);
		float Value = 0.0;
		for (int Index = 0; Index < 8; ++Index)
		{
			const ivec3 Step = ivec3(Index & 1, (Index >> 1) & 1, (Index >> 2) & 1);
			const vec3 Near = mix(1.0 - Smooth, Smooth, vec3(Step));
			Value += GetRandom(Corner + Step).x * Near.x * Near.y * Near.z;
		}
		Sum += Value * Weight;
		Weights += Weight;
		Weight *= 0.5;
		// Not at the corners of the coarser ones.
		Place = Place * 2.0 + 17.3;
	}
	return Sum / Weights;
}

// How far it is to the nearest of points that are strewn about, one in each metre of a grid.
float GetCells(vec3 Place)
{
	const ivec3 Cell = ivec3(floor(Place));
	float Nearest = 8.0;
	for (int Index = 0; Index < 27; ++Index)
	{
		const ivec3 Other = Cell + ivec3(Index % 3, (Index / 3) % 3, Index / 9) - 1;
		const vec3 ToPoint = vec3(Other) + GetRandom(Other) - Place;
		Nearest = min(Nearest, dot(ToPoint, ToPoint));
	}
	return sqrt(Nearest);
}

float GetChecker(vec2 Coordinate)
{
	const vec2 Square = floor(Coordinate);
	return abs(mod(Square.x + Square.y, 2.0));
}
