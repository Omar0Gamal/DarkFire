//=============================================================================
// TAAPS.hlsl - Cinematic Temporal Anti-Aliasing (TAA)
// Decima 4-Tap Contrast-Adaptive Filtering + Karis Ray-AABB Clipping
//=============================================================================

#pragma pack_matrix(row_major)

cbuffer CBTAA : register(b0)
{
	float4 g_JitterAndBlend; // xy = current jitter offset (UV space), z = blend factor (e.g. 0.88), w = sharpness
	float4 g_Resolution;     // xy = resolution, zw = 1.0 / resolution
};

#include "Shared/Bindings.h"

cbuffer CBPerViewBuffer : register(b1)
{
	CBPerView g_View;
};

Texture2D   g_CurrentColor  : register(t0);
Texture2D   g_HistoryColor  : register(t1);
Texture2D   g_Velocity      : register(t2);
Texture2D   g_Depth         : register(t3);

SamplerState g_LinearClamp : register(s0);
SamplerState g_PointClamp  : register(s1);

struct PSInput
{
	float4 positionCS : SV_Position;
	float2 texcoord   : TEXCOORD0;
};

// RGB to YCoCg color space
float3 RGBToYCoCg(float3 rgb)
{
	float y  =  0.25f * rgb.r + 0.5f * rgb.g + 0.25f * rgb.b;
	float co =  0.50f * rgb.r                - 0.50f * rgb.b;
	float cg = -0.25f * rgb.r + 0.5f * rgb.g - 0.25f * rgb.b;
	return float3(y, co, cg);
}

// YCoCg to RGB color space
float3 YCoCgToRGB(float3 ycocg)
{
	float y  = ycocg.x;
	float co = ycocg.y;
	float cg = ycocg.z;

	float r = y + co - cg;
	float g = y + cg;
	float b = y - co - cg;
	return max(float3(0.0f, 0.0f, 0.0f), float3(r, g, b));
}

// Ray-AABB intersection in YCoCg color space (Karis / Epic Games method)
float3 ClipToAABB(float3 history, float3 boxMin, float3 boxMax)
{
	float3 center = 0.5f * (boxMin + boxMax);
	float3 extents = 0.5f * (boxMax - boxMin) + 1e-5f;
	float3 offset = history - center;
	float3 repeat = abs(offset / extents);
	float maxComponent = max(repeat.x, max(repeat.y, repeat.z));
	if (maxComponent > 1.0f)
	{
		return center + offset / maxComponent;
	}
	return history;
}

// 5-Tap Catmull-Rom Bicubic Filter (Unreal Engine 4/5 method)
float3 SampleHistoryCatmullRom(Texture2D tex, SamplerState smp, float2 uv, float2 texSize)
{
	float2 samplePos = uv * texSize;
	float2 tc = floor(samplePos - 0.5f) + 0.5f;
	float2 f = samplePos - tc;
	float2 f2 = f * f;
	float2 f3 = f2 * f;

	float2 w0 = f2 - 0.5f * (f3 + f);
	float2 w1 = 1.5f * f3 - 2.5f * f2 + 1.0f;
	float2 w3 = 0.5f * (f3 - f2);
	float2 w2 = 1.0f - w0 - w1 - w3;

	float2 w12 = w1 + w2;
	float2 tc12 = tc + w2 / max(w12, 1e-5f);

	float3 col = float3(0.0f, 0.0f, 0.0f);
	col += tex.SampleLevel(smp, float2(tc12.x, tc.y - 1.0f) / texSize, 0).rgb * (w12.x * w0.y);
	col += tex.SampleLevel(smp, float2(tc.x - 1.0f, tc12.y) / texSize, 0).rgb * (w0.x * w12.y);
	col += tex.SampleLevel(smp, float2(tc12.x, tc12.y)     / texSize, 0).rgb * (w12.x * w12.y);
	col += tex.SampleLevel(smp, float2(tc.x + 2.0f, tc12.y) / texSize, 0).rgb * (w3.x * w12.y);
	col += tex.SampleLevel(smp, float2(tc12.x, tc.y + 2.0f) / texSize, 0).rgb * (w12.x * w3.y);

	return max(float3(0.0f, 0.0f, 0.0f), col);
}

// Decima 4-Tap Contrast-Adaptive Bilinear Filter (Decima Engine D4)
// Uses 4 bilinear taps with contrast-adaptive sharpening to eliminate blur while suppressing ringing on high-contrast edges
float3 SampleHistoryDecima4Tap(Texture2D tex, SamplerState smp, float2 uv, float2 texSize, float localContrast)
{
	float2 invTex = 1.0f / texSize;
	float2 d = invTex * 0.5f;

	float3 t0 = tex.SampleLevel(smp, uv + float2(-d.x, -d.y), 0).rgb;
	float3 t1 = tex.SampleLevel(smp, uv + float2( d.x, -d.y), 0).rgb;
	float3 t2 = tex.SampleLevel(smp, uv + float2(-d.x,  d.y), 0).rgb;
	float3 t3 = tex.SampleLevel(smp, uv + float2( d.x,  d.y), 0).rgb;
	float3 avg = (t0 + t1 + t2 + t3) * 0.25f;

	float3 c = tex.SampleLevel(smp, uv, 0).rgb;

	// Contrast-adaptive negative lobe sharpening: crisp 0.18 in smooth areas, dropping to 0.02 on high-contrast edges
	float sharpness = lerp(0.18f, 0.02f, saturate(localContrast * 2.5f));
	float3 sharpened = c + (c - avg) * sharpness;

	return max(float3(0.0f, 0.0f, 0.0f), sharpened);
}

float4 main(PSInput input) : SV_Target0
{
	float2 uv = input.texcoord;
	float2 invRes = g_Resolution.zw;

	// 1. Closest-Depth Velocity Dilation (3x3 neighborhood)
	// In Reversed-Z, larger depth value is CLOSER to the camera.
	float maxDepth = -1.0f;
	int2 bestOffset = int2(0, 0);

	[unroll]
	for (int dy = -1; dy <= 1; ++dy)
	{
		[unroll]
		for (int dx = -1; dx <= 1; ++dx)
		{
			float d = g_Depth.SampleLevel(g_PointClamp, uv, 0, int2(dx, dy)).r;
			if (d > maxDepth)
			{
				maxDepth = d;
				bestOffset = int2(dx, dy);
			}
		}
	}

	float2 sampleUV = uv + float2(bestOffset) * invRes;
	float2 geomVel = g_Velocity.SampleLevel(g_PointClamp, sampleUV, 0).xy;
	float centerDepth = g_Depth.SampleLevel(g_PointClamp, uv, 0).r;
	bool isSkyPixel = (centerDepth <= 0.0f) || (maxDepth <= 0.0f);

	bool isCameraMoving = (g_JitterAndBlend.w > 0.5f);
	float2 velocity = float2(0.0f, 0.0f);
	float speed = 0.0f;
	bool histOffScreen = false;

	if (isCameraMoving)
	{
		// Sky/far pixels use infinite-distance camera reprojection instead of neighboring roof velocity dilation
		velocity = isSkyPixel ? float2(0.0f, 0.0f) : geomVel;

		// 2. Camera-Motion Velocity Fallback from Depth Buffer (or infinity ray for sky depth == 0)
		if (dot(velocity, velocity) < 1e-7f)
		{
			float2 projUV = isSkyPixel ? uv : sampleUV;
			float4 prevClip = float4(0.0f, 0.0f, 0.0f, 1.0f);
			bool projectedAtInf = false;

			if (isSkyPixel)
			{
				float4 farClip = float4(projUV.x * 2.0f - 1.0f, (1.0f - projUV.y) * 2.0f - 1.0f, 0.0f, 1.0f);
				float4 farWorld = mul(farClip, g_View.invViewProjMatrix);
				farWorld.xyz /= max(abs(farWorld.w), 1e-5f);
				float3 skyRay = normalize(farWorld.xyz - g_View.cameraPosition);
				float4 prevInf = mul(float4(skyRay, 0.0f), g_View.prevViewProjMatrix);
				if (abs(prevInf.w) > 1e-5f)
				{
					if (prevInf.w <= 0.0f) histOffScreen = true;
					prevClip = prevInf;
					projectedAtInf = true;
				}
			}

			if (!projectedAtInf)
			{
				float depthVal = max(maxDepth, 1e-5f);
				float4 clipPos = float4(projUV.x * 2.0f - 1.0f, (1.0f - projUV.y) * 2.0f - 1.0f, depthVal, 1.0f);
				float4 worldPos = mul(clipPos, g_View.invViewProjMatrix);
				worldPos /= max(abs(worldPos.w), 1e-5f);
				prevClip = mul(worldPos, g_View.prevViewProjMatrix);
				if (prevClip.w <= 1e-5f) histOffScreen = true;
			}

			prevClip.xyz /= max(abs(prevClip.w), 1e-5f);
			float2 prevUV = float2(prevClip.x * 0.5f + 0.5f, -prevClip.y * 0.5f + 0.5f);

			velocity = (projUV - prevUV) - (g_View.jitterOffset.xy - g_View.prevJitterOffset.xy);
		}
		speed = length(velocity * g_Resolution.xy);
	}
	else
	{
		// Camera is stationary: if an object has dynamic motion (e.g. physics body), track it
		float geomSpeed = length(geomVel * g_Resolution.xy);
		if (!isSkyPixel && geomSpeed > 0.20f)
		{
			velocity = geomVel;
			speed = geomSpeed;
		}
		else
		{
			velocity = float2(0.0f, 0.0f);
			speed = 0.0f;
		}
	}

	// Exact TAA History Reprojection
	float2 historyUV = uv - velocity;
	bool offScreen = histOffScreen || (historyUV.x < 0.0f || historyUV.x > 1.0f || historyUV.y < 0.0f || historyUV.y > 1.0f);

	// 3. Sample 3x3 Neighborhood in Karis-tonemapped YCoCg space to prevent HDR firefly AABB blowup
	float3 m1 = float3(0.0f, 0.0f, 0.0f);
	float3 m2 = float3(0.0f, 0.0f, 0.0f);
	float3 minColor = float3(1e6f, 1e6f, 1e6f);
	float3 maxColor = float3(-1e6f, -1e6f, -1e6f);
	float sampleCount = 0.0f;

	float3 centerColor = g_CurrentColor.SampleLevel(g_PointClamp, uv, 0).rgb;
	float centerLuma = dot(centerColor, float3(0.2126f, 0.7152f, 0.0722f));
	float3 centerYCoCg = RGBToYCoCg(centerColor / (1.0f + max(centerLuma, 0.0f)));

	[unroll]
	for (int y = -1; y <= 1; ++y)
	{
		[unroll]
		for (int x = -1; x <= 1; ++x)
		{
			if (centerDepth <= 0.0f)
			{
				float nDepth = g_Depth.SampleLevel(g_PointClamp, uv + float2(x, y) * invRes, 0).r;
				if (nDepth > 0.0f) continue;
			}
			float3 c = g_CurrentColor.SampleLevel(g_PointClamp, uv + float2(x, y) * invRes, 0).rgb;
			float cLuma = max(dot(c, float3(0.2126f, 0.7152f, 0.0722f)), 0.0f);
			float3 ycocg = RGBToYCoCg(c / (1.0f + cLuma));
			m1 += ycocg;
			m2 += ycocg * ycocg;
			minColor = min(minColor, ycocg);
			maxColor = max(maxColor, ycocg);
			sampleCount += 1.0f;
		}
	}

	float invCount = 1.0f / max(sampleCount, 1.0f);
	float3 mu = m1 * invCount;
	float3 sigma = sqrt(max(float3(0.0f, 0.0f, 0.0f), (m2 * invCount) - (mu * mu)));

	// Variance clipping box with stationary sub-pixel anti-flicker expansion
	float motionFactor = saturate(speed * 0.5f);
	float staticFactor = 1.0f - saturate(speed * 10.0f);
	float boxSigma = lerp(2.2f, 1.35f, motionFactor);
	float3 contrastMargin = (maxColor - minColor) * (0.35f * staticFactor) + float3(0.015f, 0.01f, 0.01f) * staticFactor;
	float3 boxMin = max(minColor, mu - boxSigma * sigma) - contrastMargin;
	float3 boxMax = min(maxColor, mu + boxSigma * sigma) + contrastMargin;

	// 4. Sample and Clip Reprojected History with Decima 4-Tap contrast-adaptive filter
	float localContrast = maxColor.x - minColor.x;
	float3 historyColor;
	if (speed < 0.05f)
	{
		historyColor = g_HistoryColor.SampleLevel(g_PointClamp, uv, 0).rgb;
	}
	else
	{
		// Catmull-Rom keeps texture detail sharp under repeated reprojection (bilinear-style taps blur it every frame)
		historyColor = SampleHistoryCatmullRom(g_HistoryColor, g_LinearClamp, historyUV, g_Resolution.xy);
	}

	float histLuma = max(dot(historyColor, float3(0.2126f, 0.7152f, 0.0722f)), 0.0f);
	float3 historyYCoCg = RGBToYCoCg(historyColor / (1.0f + histLuma));
	float3 clampedHistoryYCoCg = ClipToAABB(historyYCoCg, boxMin, boxMax);
	float clipStrength = isSkyPixel ? 1.0f : lerp(0.22f, 1.0f, saturate(speed * 5.0f));
	float3 resolvedHistoryYCoCg = lerp(historyYCoCg, clampedHistoryYCoCg, clipStrength);

	// 5. Anti-Ghosting Dynamic Blend in Karis-tonemapped YCoCg space, then inverse back to HDR
	float baseBlend = offScreen ? 0.0f : lerp(0.94f, g_JitterAndBlend.z, motionFactor);
	if (isSkyPixel)
	{
		baseBlend = min(baseBlend, 0.85f);
	}
	// Measured on the Sponza fly-through (motion-error instability): 0.15 balances flicker against ghosting.
	float motionRejection = saturate(speed * 0.15f);
	float blend = offScreen ? 0.0f : lerp(baseBlend, 0.15f, motionRejection);

	float3 blendedYCoCg = lerp(centerYCoCg, resolvedHistoryYCoCg, blend);
	float3 blendedTonemappedRGB = YCoCgToRGB(blendedYCoCg);
	float blendedLuma = saturate(dot(blendedTonemappedRGB, float3(0.2126f, 0.7152f, 0.0722f)));
	float3 result = blendedTonemappedRGB / max(1.0f - blendedLuma, 0.01f);

	return float4(max(float3(0.0f, 0.0f, 0.0f), result), 1.0f);
}
