#ifndef DARKFIRE_SHADOWS_HLSLI
#define DARKFIRE_SHADOWS_HLSLI

#include "BRDF.hlsli"

// 16-Tap Vogel Spiral Kernel
static const float2 s_vogelDisk16[16] = {
	float2( 0.0000f,  0.2500f), float2(-0.2443f,  0.2229f),
	float2( 0.1654f, -0.3245f), float2( 0.2030f,  0.3705f),
	float2(-0.4398f, -0.1179f), float2( 0.3164f, -0.3771f),
	float2( 0.0863f,  0.5432f), float2(-0.5052f, -0.2526f),
	float2( 0.5369f, -0.2737f), float2(-0.1627f,  0.6402f),
	float2(-0.4398f, -0.5284f), float2( 0.6974f, -0.0610f),
	float2(-0.4735f,  0.5643f), float2(-0.1299f, -0.7488f),
	float2( 0.7303f,  0.2872f), float2(-0.7583f,  0.2849f)
};

// Deterministic 5x5 Gaussian-weighted hardware bilinear PCF filter clamped to a shadow atlas tile
float filterShadowPCF5x5Clamped(float2 uv, float texelStep, float compareDepth, float2 uvMin, float2 uvMax)
{
	float shadow = 0.0f;
	float weightSum = 0.0f;
	[unroll]
	for (int y = -2; y <= 2; ++y)
	{
		[unroll]
		for (int x = -2; x <= 2; ++x)
		{
			float r2 = float(x * x + y * y);
			float w = exp(-0.42f * r2);
			float2 sampleUV = clamp(uv + float2(float(x), float(y)) * texelStep, uvMin, uvMax);
			shadow += g_TextureShadowMap.SampleCmpLevelZero(g_SamplerShadow, sampleUV, compareDepth) * w;
			weightSum += w;
		}
	}
	return shadow / weightSum;
}

// Deterministic 5x5 Gaussian-weighted hardware bilinear PCF filter (zero screen-space dither noise)
float filterShadowPCF5x5(float2 uv, float texelStep, float compareDepth)
{
	return filterShadowPCF5x5Clamped(uv, texelStep, compareDepth, float2(0.0f, 0.0f), float2(1.0f, 1.0f));
}

float4x4 getCascadeViewProj(int cascadeIndex)
{
	if (cascadeIndex == 0) return g_Shadow.lightViewProj;
	if (cascadeIndex == 1) return g_Shadow.cascadeViewProj1;
	if (cascadeIndex == 2) return g_Shadow.cascadeViewProj2;
	return g_Shadow.cascadeViewProj3;
}

// World-space size of one shadow texel in a cascade, read from its orthographic projection (x scale = 2 / width).
float cascadeTexelWorldSize(int cascadeIndex)
{
	float4x4 m = getCascadeViewProj(cascadeIndex);
	float atlasScale = (g_Shadow.shadowParams.z < 0.00035f) ? 0.5f : 1.0f;
	float cascadeTexels = 0.5f * atlasScale / g_Shadow.shadowParams.z;
	return 2.0f / (max(length(float3(m._11, m._21, m._31)), 1e-6f) * cascadeTexels);
}

// Sample single cascade slice from the 2x2 shadow atlas
float sampleCascadeSlice(float3 biasedPos, int cascadeIndex, float2 screenPos, float NdotL)
{
	float4 lightPosH;
	float2 quadOffset;
	if (cascadeIndex == 0)
	{
		lightPosH = mul(float4(biasedPos, 1.0f), g_Shadow.lightViewProj);
		quadOffset = float2(0.0f, 0.0f);
	}
	else if (cascadeIndex == 1)
	{
		lightPosH = mul(float4(biasedPos, 1.0f), g_Shadow.cascadeViewProj1);
		quadOffset = float2(0.5f, 0.0f);
	}
	else if (cascadeIndex == 2)
	{
		lightPosH = mul(float4(biasedPos, 1.0f), g_Shadow.cascadeViewProj2);
		quadOffset = float2(0.0f, 0.5f);
	}
	else
	{
		lightPosH = mul(float4(biasedPos, 1.0f), g_Shadow.cascadeViewProj3);
		quadOffset = float2(0.5f, 0.5f);
	}

	float3 shadowCoord = lightPosH.xyz / lightPosH.w;
	float2 uv = shadowCoord.xy * float2(0.5f, -0.5f) + float2(0.5f, 0.5f);

	if (uv.x < 0.001f || uv.x > 0.999f || uv.y < 0.001f || uv.y > 0.999f || shadowCoord.z < 0.0f || shadowCoord.z > 1.0f)
	{
		return 1.0f;
	}

	float atlasScale = (g_Shadow.shadowParams.z < 0.00035f) ? 0.5f : 1.0f;
	float2 atlasUV = (uv * 0.5f + quadOffset) * atlasScale;

	// Contiguous texel step keeps adjacent 2x2 hardware bilinear taps overlapping with zero stipple
	float invSize = g_Shadow.shadowParams.z;
	float softness = clamp(g_Shadow.shadowParams.w, 0.65f, 1.25f);
	float texelStep = invSize * softness * (1.0f + float(cascadeIndex) * 0.15f);

	// Receiver depth bias in metres, scaled by this cascade's texel size and the receiver slope, then converted to the
	// cascade's normalised depth. A fixed normalised bias meant over a metre in the far cascades (each spans ~200 m of
	// depth), which erased the shadows of thin casters such as hanging banners once the camera moved away.
	float4x4 cascadeM = getCascadeViewProj(cascadeIndex);
	float depthPerMeter = length(float3(cascadeM._13, cascadeM._23, cascadeM._33));
	float texelWorld = cascadeTexelWorldSize(cascadeIndex);
	float slopeFactor = sqrt(max(0.0f, 1.0f - NdotL * NdotL)) / max(NdotL, 0.1f);
	float biasMeters = texelWorld * (0.6f + 1.5f * min(slopeFactor, 3.0f)) + g_Shadow.shadowParams.x;
	float compareDepth = shadowCoord.z - biasMeters * depthPerMeter;

	// Deterministic 3x3 PCSS blocker search when enabled (no random rotation noise)
	if (g_Pass.fogParams.z > 0.5f && cascadeIndex <= 2)
	{
		float blockerSum = 0.0f;
		float blockerCount = 0.0f;
		[unroll]
		for (int by = -1; by <= 1; ++by)
		{
			[unroll]
			for (int bx = -1; bx <= 1; ++bx)
			{
				float2 bOffset = float2(float(bx), float(by)) * (texelStep * 1.35f);
				float shadowDepth = g_TextureShadowMap.SampleLevel(g_SamplerPointClamp, atlasUV + bOffset, 0).r;
				if (shadowDepth < compareDepth)
				{
					blockerSum += shadowDepth;
					blockerCount += 1.0f;
				}
			}
		}

		if (blockerCount > 0.0f)
		{
			float avgBlockerDepth = blockerSum / blockerCount;
			float penumbraRatio = saturate((compareDepth - avgBlockerDepth) / max(avgBlockerDepth, 0.01f)) * 18.0f;
			float blockerWeight = smoothstep(0.0f, 2.0f, blockerCount);
			texelStep *= lerp(1.0f, lerp(0.70f, 1.15f, saturate(penumbraRatio)), blockerWeight);
		}
	}

	return filterShadowPCF5x5(atlasUV, texelStep, compareDepth);
}

// Short-Range Screen-Space Micro Contact Shadows (12 steps, soft gradient without IGN dither)
float evaluateContactShadow(float3 worldPos, float3 L, float2 screenPos)
{
	if (g_Pass.fogParams.w < 0.5f) // Contact shadows disabled
	{
		return 1.0f;
	}

	float4 startClip = mul(float4(worldPos, 1.0f), g_View.viewProjMatrix);
	float3 endWS = worldPos + L * 0.14f;
	float4 endClip = mul(float4(endWS, 1.0f), g_View.viewProjMatrix);
	if (startClip.w <= 0.05f || endClip.w <= 0.05f)
	{
		return 1.0f;
	}

	float3 startNDC = startClip.xyz / startClip.w;
	float3 endNDC = endClip.xyz / endClip.w;

	float3 startUVZ = float3(startNDC.xy * float2(0.5f, -0.5f) + 0.5f, startNDC.z);
	float3 endUVZ = float3(endNDC.xy * float2(0.5f, -0.5f) + 0.5f, endNDC.z);
	float3 stepUVZ = (endUVZ - startUVZ) / 12.0f;

	float jitter = InterleavedGradientNoise(screenPos) * 0.25f;
	float3 rayUVZ = startUVZ + stepUVZ * (0.5f + jitter);

	// Reversed-Z depth thickness tolerance around ray depth
	float thicknessZ = abs(startUVZ.z - endUVZ.z) * 1.75f + 0.00015f;

	[unroll]
	for (int s = 0; s < 12; ++s)
	{
		if (any(rayUVZ.xy < 0.001f) || any(rayUVZ.xy > 0.999f))
		{
			break;
		}
		float sceneZ = g_TextureDepth.SampleLevel(g_SamplerPointClamp, rayUVZ.xy, 0).r;
		// In Reversed-Z, larger Z is closer to camera (occluder in front of ray)
		float deltaZ = sceneZ - rayUVZ.z;
		if (deltaZ > 0.00004f && deltaZ < thicknessZ)
		{
			float hitFade = saturate((deltaZ - 0.00004f) / 0.00020f) * (1.0f - saturate(deltaZ / thicknessZ));
			float stepFade = 1.0f - float(s) / 12.0f;
			return 1.0f - 0.40f * hitFade * stepFade;
		}
		rayUVZ += stepUVZ;
	}

	return 1.0f;
}

// 16-Tap Vogel Disk Hardware PCF Shadow Evaluation with 4-Cascade CSM & 10% Blend Band
float evaluateDirectionalShadow(float3 worldPos, float3 N, float3 L, float2 screenPos, uint matFlagsOverride = 0xFFFFFFFFu)
{
	if (g_Shadow.shadowExtra.z < 0.5f) // Shadow disabled
	{
		return 1.0f;
	}

	uint matFlags = (matFlagsOverride != 0xFFFFFFFFu) ? matFlagsOverride : g_Material.materialFlags;
	float3 geomN = N;
	if (matFlags & (DF_MAT_FLAG_TWO_SIDED | DF_MAT_FLAG_CLOTH | DF_MAT_FLAG_TRANSMISSION))
	{
		// Orient thin/two-sided geometry normal towards the incoming light direction L
		geomN = (dot(N, L) >= 0.0f) ? N : -N;
	}

	float rawNdotL = dot(geomN, L);
	if (rawNdotL <= 0.0f && !(matFlags & (DF_MAT_FLAG_TRANSMISSION | DF_MAT_FLAG_TWO_SIDED | DF_MAT_FLAG_CLOTH)))
	{
		return 1.0f - g_Shadow.shadowExtra.x;
	}

	float NdotL = saturate(rawNdotL);

	if (g_Shadow.shadowExtra.w > 1.5f) // Multi-cascade CSM enabled (4 cascades)
	{
		float4 viewPosH = mul(float4(worldPos, 1.0f), g_View.viewMatrix);
		float viewDepth = abs(viewPosH.z);

		int cascadeIdx = 0;
		float nextSplit = g_Shadow.cascadeSplits.x;
		float prevSplit = 0.0f;

		if (viewDepth > g_Shadow.cascadeSplits.z)
		{
			cascadeIdx = 3;
			nextSplit = g_Shadow.cascadeSplits.w;
			prevSplit = g_Shadow.cascadeSplits.z;
		}
		else if (viewDepth > g_Shadow.cascadeSplits.y)
		{
			cascadeIdx = 2;
			nextSplit = g_Shadow.cascadeSplits.z;
			prevSplit = g_Shadow.cascadeSplits.y;
		}
		else if (viewDepth > g_Shadow.cascadeSplits.x)
		{
			cascadeIdx = 1;
			nextSplit = g_Shadow.cascadeSplits.y;
			prevSplit = g_Shadow.cascadeSplits.x;
		}

		float sinL = sqrt(max(0.0f, 1.0f - NdotL * NdotL));
		float normalBias = (g_Shadow.shadowParams.y + cascadeTexelWorldSize(cascadeIdx)) * sinL;
		float3 biasedPos = worldPos + geomN * normalBias;

		float shadowTerm = sampleCascadeSlice(biasedPos, cascadeIdx, screenPos, NdotL);

		// 10% cross-cascade blend band
		float blendBand = max((nextSplit - prevSplit) * 0.10f, 0.5f);
		float distToNext = nextSplit - viewDepth;
		if (distToNext < blendBand && cascadeIdx < 3)
		{
			float normalBiasNext = (g_Shadow.shadowParams.y + cascadeTexelWorldSize(cascadeIdx + 1)) * sinL;
			float3 biasedPosNext = worldPos + geomN * normalBiasNext;
			float shadowNext = sampleCascadeSlice(biasedPosNext, cascadeIdx + 1, screenPos, NdotL);
			float alpha = 1.0f - saturate(distToNext / blendBand);
			shadowTerm = lerp(shadowTerm, shadowNext, alpha);
		}

		return lerp(1.0f - g_Shadow.shadowExtra.x, 1.0f, shadowTerm);
	}
	else // Single cascade / Spot light shadow
	{
		float normalBias = g_Shadow.shadowParams.y * sqrt(max(0.0f, 1.0f - NdotL * NdotL));
		float3 biasedPos = worldPos + geomN * normalBias;

		float4 lightPosH = mul(float4(biasedPos, 1.0f), g_Shadow.lightViewProj);
		float3 shadowCoord = lightPosH.xyz / lightPosH.w;
		float2 uv = shadowCoord.xy * float2(0.5f, -0.5f) + float2(0.5f, 0.5f);

		if (uv.x < 0.001f || uv.x > 0.999f || uv.y < 0.001f || uv.y > 0.999f || shadowCoord.z < 0.0f || shadowCoord.z > 1.0f)
		{
			return 1.0f;
		}

		float slopeFactor = sqrt(max(0.0f, 1.0f - NdotL * NdotL)) / max(NdotL, 0.1f);
		float depthBias = g_Shadow.shadowParams.x * (1.0f + min(slopeFactor, 3.5f));
		float compareDepth = shadowCoord.z - depthBias;

		float invSize = g_Shadow.shadowParams.z;
		float softness = clamp(g_Shadow.shadowParams.w, 0.65f, 1.25f);
		float texelStep = invSize * softness;

		float shadowTerm = filterShadowPCF5x5(uv, texelStep, compareDepth);
		return lerp(1.0f - g_Shadow.shadowExtra.x, 1.0f, shadowTerm);
	}
}

// Fast single-tap shadow map visibility query for volumetric fog & ambient sky occlusion
float sampleVolumetricShadow(float3 posWS)
{
	if (g_Shadow.shadowExtra.z < 0.5f)
	{
		return 1.0f;
	}

	bool isMultiCascade = (g_Shadow.shadowExtra.w > 1.5f);
	float4x4 cascades[4] = {
		g_Shadow.lightViewProj,
		g_Shadow.cascadeViewProj1,
		g_Shadow.cascadeViewProj2,
		g_Shadow.cascadeViewProj3
	};
	float2 quadOffsets[4] = {
		float2(0.0f, 0.0f),
		float2(0.5f, 0.0f),
		float2(0.0f, 0.5f),
		float2(0.5f, 0.5f)
	};

	// Select cascade purely by light-space bounds containment (view-independent for DDGI stability)
	int cascadeCount = isMultiCascade ? 4 : 1;
	float2 selectedUV = float2(0.0f, 0.0f);
	float2 selectedOffset = float2(0.0f, 0.0f);
	float selectedZ = 1.0f;
	bool found = false;

	[unroll]
	for (int c = 0; c < 4; ++c)
	{
		if (c >= cascadeCount) break;
		float4 lightPosH = mul(float4(posWS, 1.0f), cascades[c]);
		float3 shadowCoord = lightPosH.xyz / lightPosH.w;
		float2 uv = shadowCoord.xy * float2(0.5f, -0.5f) + float2(0.5f, 0.5f);
		if (uv.x >= 0.01f && uv.x <= 0.99f && uv.y >= 0.01f && uv.y <= 0.99f && shadowCoord.z >= 0.001f && shadowCoord.z <= 0.999f)
		{
			selectedUV = uv;
			selectedOffset = quadOffsets[c];
			selectedZ = shadowCoord.z;
			found = true;
			break;
		}
	}

	if (!found)
	{
		return 1.0f;
	}

	float atlasScale = (g_Shadow.shadowParams.z < 0.00035f) ? 0.5f : 1.0f;
	float2 atlasUV = isMultiCascade ? ((selectedUV * 0.5f + selectedOffset) * atlasScale) : selectedUV;
	return g_TextureShadowMap.SampleCmpLevelZero(g_SamplerShadow, atlasUV, selectedZ - 0.0025f);
}

// Spot Light Shadow Evaluation in Dynamic Shadow Atlas
float evaluateSpotShadow(LightData light, float3 worldPos, float3 N, float3 L, float2 screenPos, uint matFlagsOverride = 0xFFFFFFFFu)
{
	if (light.spotAnglesPad.z < 0.5f) return 1.0f;

	uint matFlags = (matFlagsOverride != 0xFFFFFFFFu) ? matFlagsOverride : g_Material.materialFlags;
	float3 geomN = N;
	if (matFlags & (DF_MAT_FLAG_TWO_SIDED | DF_MAT_FLAG_CLOTH | DF_MAT_FLAG_TRANSMISSION))
	{
		geomN = (dot(N, L) >= 0.0f) ? N : -N;
	}

	float rawNdotL = dot(geomN, L);
	if (rawNdotL <= 0.0f && !(matFlags & (DF_MAT_FLAG_TRANSMISSION | DF_MAT_FLAG_TWO_SIDED | DF_MAT_FLAG_CLOTH))) return 0.0f;

	float NdotL = saturate(rawNdotL);
	float sinTheta = sqrt(max(0.0f, 1.0f - NdotL * NdotL));
	float slopeFactor = sinTheta / max(NdotL, 0.1f);
	float normalBias = g_Shadow.shadowParams.y * sinTheta * 1.25f;
	float3 biasedPos = worldPos + geomN * normalBias;

	float4 lightPosH = mul(float4(biasedPos, 1.0f), light.shadowViewProj);
	float3 shadowCoord = lightPosH.xyz / max(abs(lightPosH.w), 0.00001f);
	float2 uv = shadowCoord.xy * float2(0.5f, -0.5f) + float2(0.5f, 0.5f);

	if (any(uv < 0.001f) || any(uv > 0.999f) || shadowCoord.z < 0.0f || shadowCoord.z > 1.0f)
	{
		return 1.0f;
	}

	float2 atlasUV = uv * light.shadowAtlasRect.zw + light.shadowAtlasRect.xy;
	float invSize = g_Shadow.shadowParams.z;
	float softness = clamp(g_Shadow.shadowParams.w, 0.75f, 1.5f);
	float texelStep = invSize * softness * 1.45f;
	float kernelBias = texelStep * 1.15f * (1.0f + min(slopeFactor, 3.0f));
	float depthBias = g_Shadow.shadowParams.x * (0.75f + 0.75f * min(slopeFactor, 4.0f)) + kernelBias;
	float compareDepth = shadowCoord.z - depthBias;

	float2 uvMin = light.shadowAtlasRect.xy + invSize * 0.5f;
	float2 uvMax = light.shadowAtlasRect.xy + light.shadowAtlasRect.zw - invSize * 0.5f;
	return filterShadowPCF5x5Clamped(atlasUV, texelStep, compareDepth, uvMin, uvMax);
}

// Omni-directional Point Light Dual-Paraboloid Shadow Evaluation
float evaluatePointShadow(LightData light, float3 worldPos, float3 N, float3 L, float2 screenPos)
{
	if (light.spotAnglesPad.z < 0.5f) return 1.0f;

	float NdotL = saturate(dot(N, L));
	float normalBias = g_Shadow.shadowParams.y * sqrt(max(0.0f, 1.0f - NdotL * NdotL));
	float3 biasedPos = worldPos + N * normalBias;

	float4 lightPos = mul(float4(biasedPos, 1.0f), light.shadowViewProj);
	float dist = length(lightPos.xyz);
	float range = max(light.directionRange.w, 0.1f);
	if (dist > range) return 1.0f;

	float3 P = lightPos.xyz / max(dist, 0.0001f);
	bool isFront = (P.z >= 0.0f);
	float zSign = isFront ? 1.0f : -1.0f;
	P.z *= zSign;

	float2 proj = P.xy / max(P.z + 1.0f, 0.001f);
	float2 uv = proj * float2(0.5f, -0.5f) + float2(0.5f, 0.5f);
	if (any(uv < 0.001f) || any(uv > 0.999f)) return 1.0f;

	float2 tileOffset = isFront ? float2(0.0f, 0.0f) : float2(light.shadowAtlasRect.z * 0.5f, 0.0f);
	float2 atlasUV = uv * float2(light.shadowAtlasRect.z * 0.5f, light.shadowAtlasRect.w) + light.shadowAtlasRect.xy + tileOffset;

	float normDepth = (dist - 0.1f) / (range - 0.1f);
	float compareDepth = normDepth - 0.005f;

	float invSize = g_Shadow.shadowParams.z;
	float filterRadius = invSize * 1.5f;

	float noise = InterleavedGradientNoise(screenPos);
	float phi = noise * 6.2831853f;
	float sinP, cosP;
	sincos(phi, sinP, cosP);
	float2x2 rotMat = float2x2(cosP, -sinP, sinP, cosP);

	float shadow = 0.0f;
	[unroll]
	for (int i = 0; i < 8; ++i)
	{
		float2 rotatedOffset = mul(s_vogelDisk16[i * 2], rotMat) * filterRadius;
		shadow += g_TextureShadowMap.SampleCmpLevelZero(g_SamplerShadow, atlasUV + rotatedOffset, compareDepth);
	}
	return shadow * 0.125f;
}

// Horizon Micro-Shadowing (Chan 2018, Unity HDRP Classic-Sponza MicroShadowing opacity: 0.5)
float computeMicroShadow(float NdotL, float ao)
{
	float aperture = 2.0f * ao * ao;
	float microShadow = saturate(abs(NdotL) + aperture - 1.0f);
	return lerp(1.0f, microShadow, 0.5f);
}

#endif // DARKFIRE_SHADOWS_HLSLI
