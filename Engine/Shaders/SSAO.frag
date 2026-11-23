#version 450

// Ground truth style horizon based ambient occlusion (Jimenez et al. 2016) from the depth buffer alone. Normals are
// reconstructed from depth. Output is visibility: 1 = unoccluded.

layout(push_constant) uniform FSSAO
{
	mat4 InverseProjection;
	vec4 Params0; // x: radius (world units), y: falloff multiplier, z: falloff offset, w: final power
	vec4 Params1; // x: 1 / width, y: 1 / height, z: 0.5 * projection[0][0], w: 0.5 * projection[1][1]
	vec4 Params2; // x: intensity
} SSAO;

layout(set = 0, binding = 16) uniform texture2D DepthTexture;
layout(set = 0, binding = 32) uniform sampler DepthSampler;

layout(location = 0) in vec2 InUV;
layout(location = 0) out vec4 OutColor;

const float PI = 3.14159265359;
const int SliceCount = 3;
const int StepCount = 8;

float InterleavedGradientNoise(vec2 Position)
{
	return fract(52.9829189 * fract(dot(Position, vec2(0.06711056, 0.00583715))));
}

float SampleDepth(vec2 UV)
{
	return textureLod(sampler2D(DepthTexture, DepthSampler), UV, 0.0).r;
}

vec3 ViewPosition(vec2 UV)
{
	// NVRHI flips the viewport, so v = 0 is the top of the screen (clip y = +1).
	const vec4 Clip = vec4(UV.x * 2.0 - 1.0, 1.0 - UV.y * 2.0, SampleDepth(UV), 1.0);
	const vec4 View = SSAO.InverseProjection * Clip;
	return View.xyz / View.w;
}

float FastAcos(float X)
{
	return acos(clamp(X, -1.0, 1.0));
}

void main()
{
	const vec2 Texel = SSAO.Params1.xy;
	if (SampleDepth(InUV) >= 1.0)
	{
		OutColor = vec4(1.0);
		return;
	}

	const vec3 PC = ViewPosition(InUV);
	const vec3 PL = ViewPosition(InUV - vec2(Texel.x, 0.0));
	const vec3 PR = ViewPosition(InUV + vec2(Texel.x, 0.0));
	const vec3 PUp = ViewPosition(InUV - vec2(0.0, Texel.y));
	const vec3 PDown = ViewPosition(InUV + vec2(0.0, Texel.y));

	// Use the neighbour closest in depth on each axis so silhouettes do not smear the normal.
	const vec3 Right = abs(PL.z - PC.z) < abs(PR.z - PC.z) ? PC - PL : PR - PC;
	const vec3 Up = abs(PUp.z - PC.z) < abs(PDown.z - PC.z) ? PUp - PC : PC - PDown;
	const vec3 Normal = normalize(cross(Right, Up));
	const vec3 ViewVector = normalize(-PC);

	const float Radius = SSAO.Params0.x;
	vec2 RadiusUV = vec2(Radius * SSAO.Params1.z, Radius * SSAO.Params1.w) / max(-PC.z, 1e-4);
	RadiusUV = min(RadiusUV, vec2(0.25));
	if (RadiusUV.x < Texel.x * 1.5)
	{
		OutColor = vec4(1.0);
		return;
	}

	const float NoiseSlice = InterleavedGradientNoise(gl_FragCoord.xy);
	const float NoiseStep = InterleavedGradientNoise(gl_FragCoord.xy + vec2(5.588238, 5.588238));

	float Visibility = 0.0;
	for (int Slice = 0; Slice < SliceCount; ++Slice)
	{
		const float Phi = (float(Slice) + NoiseSlice) * PI / float(SliceCount);
		const vec2 Omega = vec2(cos(Phi), sin(Phi)); // view space direction, y up
		const vec2 OmegaUV = vec2(Omega.x * RadiusUV.x, -Omega.y * RadiusUV.y);
		const float MinStep = 1.0 / max(length(OmegaUV / Texel), 1.0);

		const vec3 DirectionVector = vec3(Omega, 0.0);
		const vec3 OrthoDirection = DirectionVector - dot(DirectionVector, ViewVector) * ViewVector;
		const vec3 Axis = normalize(cross(OrthoDirection, ViewVector));
		const vec3 ProjectedNormal = Normal - Axis * dot(Normal, Axis);
		const float SignNormal = sign(dot(OrthoDirection, ProjectedNormal));
		float ProjectedLength = length(ProjectedNormal);
		const float CosNormal = clamp(dot(ProjectedNormal, ViewVector) / max(ProjectedLength, 1e-5), 0.0, 1.0);
		const float N = SignNormal * FastAcos(CosNormal);

		const float LowHorizonCos0 = cos(N + PI * 0.5);
		const float LowHorizonCos1 = cos(N - PI * 0.5);
		float HorizonCos0 = LowHorizonCos0;
		float HorizonCos1 = LowHorizonCos1;

		for (int Step = 0; Step < StepCount; ++Step)
		{
			float S = (float(Step) + NoiseStep) / float(StepCount);
			S = max(S * S, MinStep);
			const vec2 Offset = OmegaUV * S;

			const vec3 Delta0 = ViewPosition(InUV + Offset) - PC;
			const vec3 Delta1 = ViewPosition(InUV - Offset) - PC;
			const float Dist0 = max(length(Delta0), 1e-5);
			const float Dist1 = max(length(Delta1), 1e-5);
			float Shc0 = dot(Delta0 / Dist0, ViewVector);
			float Shc1 = dot(Delta1 / Dist1, ViewVector);
			const float Weight0 = clamp(Dist0 * SSAO.Params0.y + SSAO.Params0.z, 0.0, 1.0);
			const float Weight1 = clamp(Dist1 * SSAO.Params0.y + SSAO.Params0.z, 0.0, 1.0);
			Shc0 = mix(LowHorizonCos0, Shc0, Weight0);
			Shc1 = mix(LowHorizonCos1, Shc1, Weight1);
			HorizonCos0 = max(HorizonCos0, Shc0);
			HorizonCos1 = max(HorizonCos1, Shc1);
		}

		ProjectedLength = mix(ProjectedLength, 1.0, 0.05);
		float H0 = -FastAcos(HorizonCos1);
		float H1 = FastAcos(HorizonCos0);
		H0 = N + clamp(H0 - N, -PI * 0.5, PI * 0.5);
		H1 = N + clamp(H1 - N, -PI * 0.5, PI * 0.5);
		const float IArc0 = (CosNormal + 2.0 * H0 * sin(N) - cos(2.0 * H0 - N)) * 0.25;
		const float IArc1 = (CosNormal + 2.0 * H1 * sin(N) - cos(2.0 * H1 - N)) * 0.25;
		Visibility += ProjectedLength * (IArc0 + IArc1);
	}

	Visibility = clamp(Visibility / float(SliceCount), 0.0, 1.0);
	Visibility = pow(Visibility, SSAO.Params0.w);
	OutColor = vec4(mix(1.0, Visibility, SSAO.Params2.x));
}
