#include "Shared/Bindings.h"
#include "Common.hlsli"
#include "Shadows.hlsli"
#include "DDGICommon.hlsli"

// Output updated radiance atlas (8x8 per probe: 6x6 interior + 1-texel wrapped octahedral border)
RWTexture2D<float4> g_OutputRadianceAtlas : register(u0);
#define g_PrevRadianceAtlas g_TextureAlbedo
StructuredBuffer<DDGIScenePrimitive> g_DDGIPrimitives : register(t1);
Texture2D<float2> g_DDGIDepthHistoryTex : register(t2);
StructuredBuffer<DDGIBVHNode>  g_DDGIBVHNodes  : HLSL_REG_T(DF_SLOT_BUF_DDGI_BVH_NODES);
StructuredBuffer<DDGITriangle> g_DDGITriangles : HLSL_REG_T(DF_SLOT_BUF_DDGI_TRIANGLES);

groupshared float4 s_RadianceTile[8][8];
groupshared float3 s_RawRayDir[6][6];
groupshared float3 s_RawRayRad[6][6];
groupshared uint   s_RadTrappedFlags[64];

float3 evalHitDirectLighting(
	float3 hitPos,
	float3 hitN,
	float3 hitAlbedo,
	uint hitFlags,
	uint primCount,
	uint bvhNodeCount)
{
	float3 totalDirect = float3(0.0f, 0.0f, 0.0f);
	uint numLights = min(g_Pass.lightCount, 64u);

	[loop]
	for (uint li = 0u; li < numLights; ++li)
	{
		LightData light = g_Lights[li];
		int type = (int)light.positionType.w;
		float3 L = float3(0.0f, 1.0f, 0.0f);
		float attenuation = 1.0f;
		float maxShadowDist = 50.0f;

		if (type == 0)
		{
			L = safeNormalize(-light.directionRange.xyz);
			maxShadowDist = 100.0f;
		}
		else if (type == 1)
		{
			float3 toLight = light.positionType.xyz - hitPos;
			float dist = length(toLight);
			float range = max(light.directionRange.w, 0.001f);
			if (dist > range) continue;
			L = (dist > 1e-4f) ? (toLight / dist) : float3(0.0f, 1.0f, 0.0f);
			float distOverRange = dist / range;
			float falloff = saturate(1.0f - distOverRange * distOverRange * distOverRange * distOverRange);
			attenuation = (falloff * falloff) / (dist * dist + 0.01f);
			maxShadowDist = max(dist - 0.03f, 0.01f);
		}
		else if (type == 2)
		{
			float3 toLight = light.positionType.xyz - hitPos;
			float dist = length(toLight);
			float range = max(light.directionRange.w, 0.001f);
			if (dist > range) continue;
			L = (dist > 1e-4f) ? (toLight / dist) : float3(0.0f, 1.0f, 0.0f);
			float cosAngle = dot(-L, safeNormalize(light.directionRange.xyz));
			float innerCos = light.spotAnglesPad.x;
			float outerCos = light.spotAnglesPad.y;
			float spotFactor = saturate((cosAngle - outerCos) / max(innerCos - outerCos, 0.0001f));
			float spotAtten = spotFactor * spotFactor;
			float distOverRange = dist / range;
			float falloff = saturate(1.0f - distOverRange * distOverRange * distOverRange * distOverRange);
			attenuation = spotAtten * (falloff * falloff) / (dist * dist + 0.01f);
			maxShadowDist = max(dist - 0.03f, 0.01f);
		}

		float NdotL = max(dot(hitN, L), 0.0f);
		if (NdotL > 0.0f)
		{
			float vis = 1.0f;
			if (primCount > 0u || bvhNodeCount > 0u)
			{
				if (ddgiTraceShadowRayBVH(g_DDGIPrimitives, primCount, g_DDGIBVHNodes, bvhNodeCount, g_DDGITriangles, hitPos + hitN * 0.02f, L, maxShadowDist))
				{
					vis = 0.0f;
				}
			}
			else if (type == 0)
			{
				vis = sampleVolumetricShadow(hitPos + hitN * 0.05f);
			}

			if (vis > 0.0f)
			{
				float3 radiance = light.colorIntensity.rgb * light.colorIntensity.a * attenuation * vis;
				totalDirect += hitAlbedo * INV_PI * radiance * NdotL;
			}
		}

		// Thin-cloth transmission: sunlit hanging curtains transmit warm filtered light into shaded corridors
		if ((hitFlags & 2u) != 0u)
		{
			float backNdotL = max(dot(-hitN, L), 0.0f);
			if (backNdotL > 0.0f)
			{
				float backVis = 1.0f;
				if (primCount > 0u || bvhNodeCount > 0u)
				{
					if (ddgiTraceShadowRayBVH(g_DDGIPrimitives, primCount, g_DDGIBVHNodes, bvhNodeCount, g_DDGITriangles, hitPos - hitN * 0.03f, L, maxShadowDist))
					{
						backVis = 0.0f;
					}
				}
				else if (type == 0)
				{
					backVis = sampleVolumetricShadow(hitPos - hitN * 0.05f);
				}

				if (backVis > 0.0f)
				{
					float3 radiance = light.colorIntensity.rgb * light.colorIntensity.a * attenuation * backVis;
					totalDirect += hitAlbedo * INV_PI * radiance * backNdotL * 0.18f;
				}
			}
		}
	}

	return totalDirect;
}

// Radiance of a ray that escaped the scene geometry (BVH path): occlusion is already resolved by the
// trace, so return the sky as-is (no horizon fade). Same multiplier as the visible sky and surface IBL.
float3 evalEscapedRayRadiance(float3 rayDir)
{
	float phi = atan2(rayDir.z, rayDir.x);
	float theta = acos(clamp(rayDir.y, -1.0f, 1.0f));
	float2 eqUV = float2(phi * (0.5f * INV_PI) + 0.5f, theta * INV_PI);
	return g_TextureSkyEquirect.SampleLevel(g_SamplerLinearWrap, eqUV, 4.0f).rgb * g_Pass.ambientLightColor.a;
}

// Procedural fallback (no scene geometry): approximate occlusion with a horizon fade and indoor mask.
float3 evalSkyAlongRay(float3 rayDir, float indoorMask)
{
	float phi = atan2(rayDir.z, rayDir.x);
	float theta = acos(clamp(rayDir.y, -1.0f, 1.0f));
	float2 eqUV = float2(phi * (0.5f * INV_PI) + 0.5f, theta * INV_PI);
	float3 skySample = g_TextureSkyEquirect.SampleLevel(g_SamplerLinearWrap, eqUV, 4.0f).rgb;
	float skyVis = smoothstep(-0.20f, 0.50f, rayDir.y) * indoorMask;
	// Same sky radiance multiplier as the visible sky and surface IBL (environment skyIntensity).
	return skySample * g_Pass.ambientLightColor.a * skyVis;
}

[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadID : SV_DispatchThreadID, uint3 groupID : SV_GroupID, uint3 groupThreadID : SV_GroupThreadID, uint groupIndex : SV_GroupIndex)
{
	uint probeIndex = groupID.z;
	uint3 probeCounts = uint3(g_DDGI.gridCountsExtents.xyz);
	if (probeCounts.x == 0u || probeCounts.y == 0u || probeCounts.z == 0u) return;

	uint probeZ = probeIndex / (probeCounts.x * probeCounts.y);
	uint rem = probeIndex % (probeCounts.x * probeCounts.y);
	uint probeY = rem / probeCounts.x;
	uint probeX = rem % probeCounts.x;
	if (probeX >= probeCounts.x || probeY >= probeCounts.y || probeZ >= probeCounts.z) return;

	float3 gridOrigin = g_DDGI.gridOriginSpacing.xyz;
	float spacing = max(g_DDGI.gridOriginSpacing.w, 0.1f);
	float4 offsetData = g_DDGIProbeOffsets[probeIndex];
	float3 probeWorldPos = gridOrigin + (float3(probeX, probeY, probeZ) - float3(probeCounts) * 0.5f + 0.5f) * spacing + offsetData.xyz;
	float3x3 rayRot = ddgiGetProbeRayRotation(probeIndex, g_DDGI.ddgiPrimitiveCounts.y);

	uint2 texel = groupThreadID.xy; // [0..7, 0..7]
	bool isInterior = (texel.x >= 1u && texel.x <= 6u && texel.y >= 1u && texel.y <= 6u);

	uint primCount = g_DDGI.ddgiPrimitiveCounts.x;
	uint bvhNodeCount = g_DDGI.ddgiPrimitiveCounts.z;
	float energyPreservation = clamp(g_DDGI.ddgiParams.x, 0.1f, 1.5f);
	uint trappedLocal = 0u;
	uint localBackfaceHits = 0u;
	float3 gatheredRadiance = float3(0.0f, 0.0f, 0.0f);

	if (isInterior)
	{
		float2 interiorIdx = float2(texel - uint2(1u, 1u));
		float maxTraceDist = max(spacing * 12.0f, 30.0f);

		if (primCount > 0u || bvhNodeCount > 0u)
		{
			// Stratified 2x2 sub-rays per interior texel (36*4 = 144 rays per probe per frame)
			float3 accum = float3(0.0f, 0.0f, 0.0f);
			// [loop], not [unroll]: unrolling inlines the full BVH traversal 4x and makes FXC take minutes.
			[loop]
			for (uint sy = 0u; sy < 2u; ++sy)
			{
				[loop]
				for (uint sx = 0u; sx < 2u; ++sx)
				{
					float2 subUV = (interiorIdx + float2((sx + 0.5f) * 0.5f, (sy + 0.5f) * 0.5f)) / 6.0f;
					float3 rayDir = mul(ddgiOctDecode(subUV), rayRot);

					DDGIRayHit hit = ddgiTraceSceneGeometry(g_DDGIPrimitives, primCount, g_DDGIBVHNodes, bvhNodeCount, g_DDGITriangles, probeWorldPos, rayDir, maxTraceDist);
					if (hit.insideSolid) trappedLocal |= 2u;

					if (hit.hit)
					{
						if (hit.hitBackface) localBackfaceHits++;

						// Unity-style albedo boost applies to all bounced light (direct-at-hit and multi-bounce).
						float3 bounceAlbedo = pow(saturate(hit.albedo), 1.0f / max(g_DDGI.bounceParams.x, 1.0f));
						float3 hitDirect = evalHitDirectLighting(hit.worldPos, hit.worldNormal, bounceAlbedo, hit.flags, primCount, bvhNodeCount);

						// Recursive multi-bounce indirect irradiance sampled from previous-frame DDGI atlases
						float3 hitIndirect = float3(0.0f, 0.0f, 0.0f);
						if (g_DDGI.ddgiParams.y > 0.001f)
						{
							float bounceWeight = 0.0f;
							float3 prevIrrad = ddgiSampleVolume(
								g_PrevRadianceAtlas,
								g_DDGIDepthHistoryTex,
								g_DDGIProbeOffsets,
								g_SamplerLinearClamp,
								g_DDGI,
								hit.worldPos,
								hit.worldNormal,
								-rayDir,
								bounceWeight);
							// Outgoing diffuse radiance of the hit = albedo * (E/pi); prevIrrad already stores E/pi.
							hitIndirect = prevIrrad * bounceWeight * bounceAlbedo * energyPreservation;

							// Thin cloth also transmits the indirect light arriving on its far side (matches the
							// surface shader's kClothTransmittance), so spaces behind curtains are not starved.
							if ((hit.flags & 2u) != 0u)
							{
								float backWeight = 0.0f;
								float3 backIrrad = ddgiSampleVolume(
									g_PrevRadianceAtlas,
									g_DDGIDepthHistoryTex,
									g_DDGIProbeOffsets,
									g_SamplerLinearClamp,
									g_DDGI,
									hit.worldPos - hit.worldNormal * 0.05f,
									-hit.worldNormal,
									rayDir,
									backWeight);
								hitIndirect += backIrrad * backWeight * bounceAlbedo * 0.20f * energyPreservation;
							}
						}
						float3 raySample = hitDirect + hitIndirect + hit.emissive;
						float rayLum = dot(raySample, float3(0.2126f, 0.7152f, 0.0722f));
						const float kMaxRayLuminance = 16.0f;
						if (rayLum > kMaxRayLuminance)
						{
							raySample *= (kMaxRayLuminance / rayLum);
						}
						accum += raySample;
					}
					else
					{
						accum += evalEscapedRayRadiance(rayDir);
					}
				}
			}
			gatheredRadiance = accum * 0.25f;
		}
		else
		{
			// Outdoor procedural fallback when scene primitive proxy buffer is empty
			float2 octUV = (interiorIdx + 0.5f) / 6.0f;
			float3 rayDir = ddgiOctDecode(octUV);
			float3 bounceSamplePos = probeWorldPos + rayDir * spacing;
			float probeSunVis = sampleVolumetricShadow(probeWorldPos);
			float bounceSunVis = sampleVolumetricShadow(bounceSamplePos);

			float3 sunDir = float3(0.0f, 1.0f, 0.0f);
			float3 sunColor = float3(0.0f, 0.0f, 0.0f);
			if (g_Pass.lightCount > 0 && (int)g_Lights[0].positionType.w == 0)
			{
				sunDir = safeNormalize(-g_Lights[0].directionRange.xyz);
				sunColor = g_Lights[0].colorIntensity.rgb * g_Lights[0].colorIntensity.a;
			}
			float sunFacing = max(dot(-rayDir, sunDir), 0.0f);
			float groundBounce = max(-rayDir.y, 0.0f) * max(sunDir.y, 0.0f);
			float directionalSunBounce = (sunFacing * 0.75f + groundBounce * 0.65f) * bounceSunVis;
			float multiBounceFill = (0.14f + 0.18f * probeSunVis) * max(sunDir.y, 0.15f);
			float3 groundAlbedo = max(g_Pass.skyGroundColor.rgb, float3(0.10f, 0.085f, 0.07f));
			float3 bouncedSun = sunColor * groundAlbedo * (directionalSunBounce + multiBounceFill) * energyPreservation * (INV_PI * 0.5f);
			float indoorSkyMask = (g_Pass.shGridMax.w > 0.5f) ? lerp(0.28f, 0.72f, probeSunVis) : 1.0f;
			gatheredRadiance = bouncedSun + evalSkyAlongRay(rayDir, indoorSkyMask);
		}

		uint ix = texel.x - 1u;
		uint iy = texel.y - 1u;
		float3 canonicalDir = ddgiOctDecode((interiorIdx + 0.5f) / 6.0f);
		s_RawRayDir[iy][ix] = (primCount > 0u || bvhNodeCount > 0u) ? mul(canonicalDir, rayRot) : canonicalDir;
		s_RawRayRad[iy][ix] = gatheredRadiance;
	}

	s_RadTrappedFlags[groupIndex] = trappedLocal | (localBackfaceHits << 2u);
	GroupMemoryBarrierWithGroupSync();

	// Cosine-weighted hemisphere convolution over interior texels (Majercik 2019 DDGI irradiance blending)
	if (isInterior)
	{
		uint ix = texel.x - 1u;
		uint iy = texel.y - 1u;
		float3 texelDir = ddgiOctDecode((float2(ix, iy) + 0.5f) / 6.0f);
		float3 irradSum = float3(0.0f, 0.0f, 0.0f);
		float  weightSum = 0.0f;
		[unroll]
		for (uint ry = 0u; ry < 6u; ++ry)
		{
			[unroll]
			for (uint rx = 0u; rx < 6u; ++rx)
			{
				float w = max(dot(texelDir, s_RawRayDir[ry][rx]), 0.0f);
				irradSum += s_RawRayRad[ry][rx] * w;
				weightSum += w;
			}
		}
		float3 convolved = (weightSum > 1e-4f) ? (irradSum / weightSum) : float3(0.0f, 0.0f, 0.0f);
		s_RadianceTile[texel.y][texel.x] = float4(convolved, 1.0f);
	}
	else
	{
		s_RadianceTile[texel.y][texel.x] = float4(0.0f, 0.0f, 0.0f, 1.0f);
	}
	GroupMemoryBarrierWithGroupSync();

	bool isProbeTrapped = (offsetData.w < 0.5f);
	uint backfaceHits = 0u;
	for (uint i = 0u; i < 64u; ++i)
	{
		uint flg = s_RadTrappedFlags[i];
		if ((flg & 2u) != 0u) { isProbeTrapped = true; break; }
		backfaceHits += (flg >> 2u);
	}
	if (backfaceHits > 36u)
	{
		isProbeTrapped = true;
	}

	float4 finalRadiance = isInterior ? s_RadianceTile[texel.y][texel.x] : float4(0.0f, 0.0f, 0.0f, 1.0f);
	if (!isInterior)
	{
		uint2 wrapped = ddgiWrapBorderTexelCoord(texel, 8u);
		finalRadiance = s_RadianceTile[wrapped.y][wrapped.x];
	}

	uint numProbesPerRow = 32u;
	uint atlasTileX = probeIndex % numProbesPerRow;
	uint atlasTileY = probeIndex / numProbesPerRow;
	uint2 globalAtlasCoord = uint2(atlasTileX * 8u + texel.x, atlasTileY * 8u + texel.y);

	if (isProbeTrapped)
	{
		g_OutputRadianceAtlas[globalAtlasCoord] = float4(0.0f, 0.0f, 0.0f, 0.0f);
		return;
	}

	float hysteresis = (g_DDGI.ddgiParams.y > 0.001f) ? clamp(max(g_DDGI.ddgiParams.y, 0.965f), 0.0f, 0.985f) : 0.0f;
	if (hysteresis > 0.001f)
	{
		float4 prevSample = g_PrevRadianceAtlas[globalAtlasCoord];
		if (prevSample.a > 0.5f)
		{
			finalRadiance.rgb = lerp(finalRadiance.rgb, prevSample.rgb, hysteresis);
		}
	}

	finalRadiance.a = 1.0f;
	g_OutputRadianceAtlas[globalAtlasCoord] = finalRadiance;
}
