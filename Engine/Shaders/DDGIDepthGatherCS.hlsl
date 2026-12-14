#include "Shared/Bindings.h"
#include "Common.hlsli"
#include "DDGICommon.hlsli"

// Output updated depth atlas (16x16 per probe: 14x14 interior + 1-texel wrapped octahedral border)
RWTexture2D<float2> g_OutputDepthAtlas : register(u0);
Texture2D<float2> g_PrevDepthAtlas : register(t0);
StructuredBuffer<DDGIScenePrimitive> g_DDGIPrimitives : register(t1);
StructuredBuffer<DDGIBVHNode>  g_DDGIBVHNodes  : HLSL_REG_T(DF_SLOT_BUF_DDGI_BVH_NODES);
StructuredBuffer<DDGITriangle> g_DDGITriangles : HLSL_REG_T(DF_SLOT_BUF_DDGI_TRIANGLES);

groupshared float2 s_DepthTile[16][16];
groupshared float3 s_DepthRayDir[14][14];
groupshared float2 s_DepthRayDist[14][14];
groupshared uint   s_TrappedFlags[256];

[numthreads(16, 16, 1)]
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

	uint2 texel = groupThreadID.xy; // [0..15, 0..15]
	bool isInterior = (texel.x >= 1u && texel.x <= 14u && texel.y >= 1u && texel.y <= 14u);

	uint primCount = g_DDGI.ddgiPrimitiveCounts.x;
	uint bvhNodeCount = g_DDGI.ddgiPrimitiveCounts.z;
	uint trappedLocal = 0u;
	float2 newDepth = float2(spacing * 1.5f, spacing * spacing * 2.25f);

	if (isInterior)
	{
		float2 interiorIdx = float2(texel - uint2(1u, 1u));
		float maxTraceDist = max(spacing * 8.0f, 20.0f);

		// 1 centered ray per 14x14 interior texel (196 rays/probe); temporal hysteresis smooths Chebyshev depth moments
		float2 subUV = (interiorIdx + 0.5f) / 14.0f;
		float3 rayDir = ddgiOctDecode(subUV);

		float hitDist = spacing * 1.5f;
		if (primCount > 0u || bvhNodeCount > 0u)
		{
			DDGIRayHit hit = ddgiTraceSceneGeometry(g_DDGIPrimitives, primCount, g_DDGIBVHNodes, bvhNodeCount, g_DDGITriangles, probeWorldPos, rayDir, maxTraceDist);
			if (hit.insideSolid)
			{
				trappedLocal |= 2u;
			}
			if (hit.hit)
			{
				if (hit.hitBackface) trappedLocal |= 1u;
				hitDist = hit.t;
			}
			else
			{
				hitDist = maxTraceDist;
			}
		}
		hitDist = min(hitDist, spacing * 1.5f);
		newDepth = float2(hitDist, hitDist * hitDist);
		uint ix = texel.x - 1u;
		uint iy = texel.y - 1u;
		s_DepthRayDir[iy][ix] = rayDir;
		s_DepthRayDist[iy][ix] = newDepth;
	}

	s_TrappedFlags[groupIndex] = trappedLocal;
	GroupMemoryBarrierWithGroupSync();

	// Sharp cosine-power convolution over interior 14x14 depth moments before border wrap
	if (isInterior)
	{
		uint ix = texel.x - 1u;
		uint iy = texel.y - 1u;
		float3 depthTexelDir = ddgiOctDecode((float2(ix, iy) + 0.5f) / 14.0f);
		float2 depthSum = float2(0.0f, 0.0f);
		float  weightSum = 0.0f;
		for (uint ry = 0u; ry < 14u; ++ry)
		{
			for (uint rx = 0u; rx < 14u; ++rx)
			{
				float cosTheta = max(dot(depthTexelDir, s_DepthRayDir[ry][rx]), 0.0f);
				float w = (cosTheta > 0.0f) ? pow(cosTheta, 32.0f) : 0.0f;
				depthSum += s_DepthRayDist[ry][rx] * w;
				weightSum += w;
			}
		}
		s_DepthTile[texel.y][texel.x] = (weightSum > 1e-4f) ? (depthSum / weightSum) : s_DepthRayDist[iy][ix];
	}
	else
	{
		s_DepthTile[texel.y][texel.x] = float2(0.0f, 0.0f);
	}
	GroupMemoryBarrierWithGroupSync();

	// Determine if probe is trapped inside solid wall/object geometry (>25% backface hits or inside solid)
	bool isProbeTrapped = (offsetData.w < 0.5f);
	uint backfaceRayCount = 0u;
	for (uint i = 0u; i < 256u; ++i)
	{
		uint flg = s_TrappedFlags[i];
		if ((flg & 2u) != 0u) { isProbeTrapped = true; break; }
		if ((flg & 1u) != 0u) { backfaceRayCount++; }
	}
	if (backfaceRayCount * 4u > 196u)
	{
		isProbeTrapped = true;
	}

	// Copy wrapped opposite edges into 1-texel border
	float2 finalDepth = isInterior ? s_DepthTile[texel.y][texel.x] : float2(0.0f, 0.0f);
	if (!isInterior)
	{
		uint2 wrapped = ddgiWrapBorderTexelCoord(texel, 16u);
		finalDepth = s_DepthTile[wrapped.y][wrapped.x];
	}

	uint numProbesPerRow = 32u;
	uint atlasTileX = probeIndex % numProbesPerRow;
	uint atlasTileY = probeIndex / numProbesPerRow;
	uint2 globalAtlasCoord = uint2(atlasTileX * 16u + texel.x, atlasTileY * 16u + texel.y);

	if (isProbeTrapped)
	{
		g_OutputDepthAtlas[globalAtlasCoord] = float2(0.0f, 0.0f);
		return;
	}

	float hysteresis = clamp(g_DDGI.ddgiParams.y, 0.0f, 0.98f);
	float depthHysteresis = (hysteresis > 0.001f) ? max(hysteresis, 0.96f) : 0.0f;
	if (depthHysteresis > 0.001f)
	{
		float2 prevDepth = g_PrevDepthAtlas[globalAtlasCoord].rg;
		if (prevDepth.x > 0.0001f)
		{
			finalDepth = lerp(finalDepth, prevDepth, depthHysteresis);
		}
	}

	g_OutputDepthAtlas[globalAtlasCoord] = finalDepth;
}
