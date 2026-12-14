#include "Common.hlsli"

cbuffer CBSSAOBuffer : register(b5)
{
	CBSSAO g_SSAO;
};

struct FullscreenVSOutput
{
	float4 positionCS : SV_Position;
	float2 texcoord   : TEXCOORD0;
};

float3 GetViewPos(float2 uv, float depth)
{
	float4 clip = float4(uv.x * 2.0f - 1.0f, (1.0f - uv.y) * 2.0f - 1.0f, depth, 1.0f);
	float4 viewH = mul(clip, g_View.invProjMatrix);
	return viewH.xyz / viewH.w;
}

// 4x4 spatial Bayer dither pattern for noise decorrelation
static const float s_bayer4x4[16] = {
	 0.0f / 16.0f,  8.0f / 16.0f,  2.0f / 16.0f, 10.0f / 16.0f,
	12.0f / 16.0f,  4.0f / 16.0f, 14.0f / 16.0f,  6.0f / 16.0f,
	 3.0f / 16.0f, 11.0f / 16.0f,  1.0f / 16.0f,  9.0f / 16.0f,
	15.0f / 16.0f,  7.0f / 16.0f, 13.0f / 16.0f,  5.0f / 16.0f
};

// GTAO inner horizon integral (Jimenez et al. 2016)
float GTAO_IntegrateHorizon(float h, float gamma)
{
	return -cos(2.0f * h - gamma) + cos(gamma) + 2.0f * h * sin(gamma);
}

float4 main(FullscreenVSOutput input) : SV_Target
{
	float depth = g_TextureDepth.SampleLevel(g_SamplerPointClamp, input.texcoord, 0).r;
	// Far plane / sky in reversed-Z is depth ~ 0.0
	if (depth <= 0.00001f)
	{
		return float4(1.0f, 1.0f, 1.0f, 1.0f);
	}

	float3 viewPos = GetViewPos(input.texcoord, depth);

	// Prefer G-Buffer world-space normal transformed to view space to avoid depth-derivative seam artifacts;
	// fall back to best-of-4 depth derivatives only when G-Buffer normal texture is unbound (Forward prepass).
	float4 nrSample = g_TextureNormalRoughness.SampleLevel(g_SamplerPointClamp, input.texcoord, 0);
	float3 normalVS;
	if (dot(nrSample, nrSample) > 1e-6f)
	{
		float3 normalWS = normalize(nrSample.xyz * 2.0f - 1.0f);
		normalVS = normalize(mul(normalWS, (float3x3)g_View.viewMatrix));
	}
	else
	{
		float2 texel = g_SSAO.invResolution;
		float depthL = g_TextureDepth.SampleLevel(g_SamplerPointClamp, input.texcoord + float2(-texel.x, 0.0f), 0).r;
		float depthR = g_TextureDepth.SampleLevel(g_SamplerPointClamp, input.texcoord + float2( texel.x, 0.0f), 0).r;
		float depthT = g_TextureDepth.SampleLevel(g_SamplerPointClamp, input.texcoord + float2(0.0f, -texel.y), 0).r;
		float depthB = g_TextureDepth.SampleLevel(g_SamplerPointClamp, input.texcoord + float2(0.0f,  texel.y), 0).r;

		float3 vL = GetViewPos(input.texcoord + float2(-texel.x, 0.0f), depthL);
		float3 vR = GetViewPos(input.texcoord + float2( texel.x, 0.0f), depthR);
		float3 vT = GetViewPos(input.texcoord + float2(0.0f, -texel.y), depthT);
		float3 vB = GetViewPos(input.texcoord + float2(0.0f,  texel.y), depthB);

		float3 dX1 = vR - viewPos;
		float3 dX0 = viewPos - vL;
		float3 dY0 = viewPos - vT;
		float3 dY1 = vB - viewPos;
		bool validL = (input.texcoord.x - texel.x) >= 0.0f;
		bool validR = (input.texcoord.x + texel.x) <= 1.0f;
		bool validT = (input.texcoord.y - texel.y) >= 0.0f;
		bool validB = (input.texcoord.y + texel.y) <= 1.0f;
		float3 dX = (!validL) ? dX1 : ((!validR) ? dX0 : (abs(dX1.z) < abs(dX0.z) ? dX1 : dX0));
		float3 dY = (!validT) ? dY1 : ((!validB) ? dY0 : (abs(dY1.z) < abs(dY0.z) ? dY1 : dY0));
		float3 crossN = cross(dX, dY);
		float lenN = length(crossN);
		normalVS = lenN > 1e-10f ? (crossN / lenN) : float3(0.0f, 0.0f, -1.0f);
	}

	if (dot(normalVS, -viewPos) < 0.0f)
	{
		normalVS = -normalVS;
	}

	float worldRadius = max(g_SSAO.radius, 0.10f);
	float biasMeters = clamp(g_SSAO.bias, 0.005f, 0.10f);
	uint sampleCount = clamp(g_SSAO.sampleCount, 1u, 16u);

	uint2 pixCoord = (uint2)input.positionCS.xy % 4u;
	float angle = s_bayer4x4[pixCoord.y * 4u + pixCoord.x] * (2.0f * PI);
	float3 up = (abs(normalVS.z) < 0.999f) ? float3(0.0f, 0.0f, 1.0f) : float3(1.0f, 0.0f, 0.0f);
	float3 T0 = normalize(cross(up, normalVS));
	float3 B0 = cross(normalVS, T0);
	float c = cos(angle);
	float s = sin(angle);
	float3 tangent = T0 * c + B0 * s;
	float3 bitangent = -T0 * s + B0 * c;

	float occlusion = 0.0f;
	[loop]
	for (uint i = 0u; i < sampleCount; ++i)
	{
		float3 k = g_SSAO.kernel[i].xyz;
		float3 sampleDirVS = tangent * k.x + bitangent * k.y + normalVS * k.z;
		float3 samplePosVS = viewPos + sampleDirVS * worldRadius;

		float4 clipOffset = mul(float4(samplePosVS, 1.0f), g_View.projMatrix);
		if (clipOffset.w <= 1e-5f) continue;

		float2 sampleUV = (clipOffset.xy / clipOffset.w) * float2(0.5f, -0.5f) + 0.5f;
		if (sampleUV.x < 0.0f || sampleUV.x > 1.0f || sampleUV.y < 0.0f || sampleUV.y > 1.0f)
		{
			continue;
		}

		float sampleDepth = g_TextureDepth.SampleLevel(g_SamplerPointClamp, sampleUV, 0).r;
		if (sampleDepth <= 0.00001f)
		{
			continue;
		}

		float3 sampleSurfVS = GetViewPos(sampleUV, sampleDepth);
		float zDelta = abs(viewPos.z - sampleSurfVS.z);
		float rangeCheck = 1.0f - smoothstep(worldRadius * 0.4f, worldRadius, zDelta);

		// In Left-Handed view space (+Z forward), smaller Z is closer to camera (in front of samplePosVS)
		if (sampleSurfVS.z <= samplePosVS.z - biasMeters && zDelta < worldRadius)
		{
			occlusion += rangeCheck;
		}
	}

	float visibility = saturate(1.0f - (occlusion / float(sampleCount)) * g_SSAO.intensity);
	float ao = pow(visibility, max(g_SSAO.power, 0.1f));

	return float4(ao, ao, ao, 1.0f);
}
