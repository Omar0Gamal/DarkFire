#include "Common.hlsli"

// Temporal accumulation for GTAO. The raw AO uses a different noise rotation every frame; this pass reprojects
// last frame's accumulated AO to the current pixel (static-world reprojection through the depth buffer) and
// blends the new sample in. History is rejected where the reprojected point's view depth does not match the
// depth stored with the history (disocclusion), or when it falls off screen.
// Output: R = accumulated AO, G = linear view depth of this pixel (for next frame's rejection test),
//         B = number of frames accumulated. New or disoccluded pixels average 1/(n+1) until the blend reaches
//         g_BlendNew, so they converge in a few frames instead of staying noisy.

#define g_TextureRawSSAO     g_TextureAlbedo
#define g_TextureSSAOHistory g_TextureCustom0

cbuffer CBSSAOTemporal : register(b5)
{
	float2 g_TexelSize;
	float  g_BlendNew;     // steady-state weight of the new sample when history is accepted
	float  g_HistoryValid; // 0 after a reset (first frame, resize, SSAO re-enabled)
};

struct FullscreenVSOutput
{
	float4 positionCS : SV_Position;
	float2 texcoord   : TEXCOORD0;
};

float4 main(FullscreenVSOutput input) : SV_Target
{
	float2 uv = input.texcoord;
	float depth = g_TextureDepth.SampleLevel(g_SamplerPointClamp, uv, 0).r;
	float raw = g_TextureRawSSAO.SampleLevel(g_SamplerPointClamp, uv, 0).r;
	if (depth <= 0.00001f)
	{
		return float4(1.0f, 0.0f, 0.0f, 0.0f);
	}

	float4 clip = float4(uv.x * 2.0f - 1.0f, (1.0f - uv.y) * 2.0f - 1.0f, depth, 1.0f);
	float4 viewH = mul(clip, g_View.invProjMatrix);
	float linearZ = abs(viewH.z / max(abs(viewH.w), 1e-5f));
	if (g_HistoryValid < 0.5f)
	{
		return float4(raw, linearZ, 1.0f, 0.0f);
	}

	float4 world = mul(clip, g_View.invViewProjMatrix);
	world /= max(abs(world.w), 1e-5f);
	float4 prevClip = mul(world, g_View.prevViewProjMatrix);
	if (prevClip.w <= 1e-4f)
	{
		return float4(raw, linearZ, 1.0f, 0.0f);
	}
	float2 prevUV = float2(prevClip.x / prevClip.w * 0.5f + 0.5f, -prevClip.y / prevClip.w * 0.5f + 0.5f);
	if (any(prevUV < 0.0f) || any(prevUV > 1.0f))
	{
		return float4(raw, linearZ, 1.0f, 0.0f);
	}

	// prevClip.w is this point's view depth in the previous camera; the history stores the depth that was there.
	float3 history = g_TextureSSAOHistory.SampleLevel(g_SamplerPointClamp, prevUV, 0).rgb;
	float depthError = abs(history.y - prevClip.w) / max(prevClip.w, 1e-3f);
	if (depthError > 0.02f)
	{
		return float4(raw, linearZ, 1.0f, 0.0f);
	}

	float count = min(history.z + 1.0f, 64.0f);
	float blend = max(1.0f / count, g_BlendNew);
	return float4(lerp(history.x, raw, blend), linearZ, count, 0.0f);
}
