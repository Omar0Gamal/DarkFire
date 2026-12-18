#include "Common.hlsli"

#define g_TextureRawSSAO g_TextureAlbedo

cbuffer CBBlur : register(b5)
{
	float2 g_TexelSize;
	float2 g_Pad;
};

struct FullscreenVSOutput
{
	float4 positionCS : SV_Position;
	float2 texcoord   : TEXCOORD0;
};

float4 main(FullscreenVSOutput input) : SV_Target
{
	float centerDepth = g_TextureDepth.SampleLevel(g_SamplerPointClamp, input.texcoord, 0).r;
	if (centerDepth <= 0.00001f)
	{
		return float4(1.0f, 1.0f, 1.0f, 1.0f);
	}

	// The input is SSAOTemporalPS's output: AO in .r and linear view depth in .g, so each tap needs one fetch for
	// both (sky texels store depth 0, which the depth weight rejects).
	float centerZ = g_TextureRawSSAO.SampleLevel(g_SamplerPointClamp, input.texcoord, 0).g;
	float3 centerNRaw = g_TextureNormalRoughness.SampleLevel(g_SamplerPointClamp, input.texcoord, 0).xyz * 2.0f - 1.0f;
	float centerNLen = length(centerNRaw);
	float3 centerN = centerNLen > 0.1f ? (centerNRaw / centerNLen) : float3(0.0f, 0.0f, 1.0f);

	float totalAO = 0.0f;
	float totalWeight = 0.0f;

	// 5x5 Depth + Normal Bilateral Filter with sharp silhouette discontinuity cutoff
	float depthTolerance = max(0.08f, centerZ * 0.03f);

	[unroll]
	for (int x = -2; x <= 2; ++x)
	{
		[unroll]
		for (int y = -2; y <= 2; ++y)
		{
			float2 offset = float2((float)x, (float)y) * g_TexelSize;
			float2 sampleUV = input.texcoord + offset;

			float2 aoAndZ = g_TextureRawSSAO.SampleLevel(g_SamplerPointClamp, sampleUV, 0).rg;
			float sampleAO = aoAndZ.x;
			float sampleZ = aoAndZ.y;

			float3 sampleNRaw = g_TextureNormalRoughness.SampleLevel(g_SamplerPointClamp, sampleUV, 0).xyz * 2.0f - 1.0f;
			float sampleNLen = length(sampleNRaw);
			float3 sampleN = sampleNLen > 0.1f ? (sampleNRaw / sampleNLen) : centerN;
			float normalWeight = (centerNLen > 0.1f) ? pow(saturate(dot(centerN, sampleN)), 6.0f) : 1.0f;

			float spatialDist2 = (float)(x * x + y * y);
			float spatialWeight = exp(-spatialDist2 * 0.222f); // Gaussian sigma = 1.5
			float depthDiff = abs(centerZ - sampleZ);
			float dRatio = depthDiff / depthTolerance;
			float depthWeight = (dRatio > 2.5f) ? 0.0f : exp(-dRatio * dRatio * 3.0f);

			float weight = spatialWeight * depthWeight * normalWeight;
			totalAO += sampleAO * weight;
			totalWeight += weight;
		}
	}

	float finalAO = totalWeight > 0.0001f ? (totalAO / totalWeight) : 1.0f;
	return float4(finalAO, finalAO, finalAO, 1.0f);
}
