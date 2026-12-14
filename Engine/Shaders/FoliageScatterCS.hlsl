//=============================================================================
// FoliageScatterCS.hlsl - JIT GPU Compute Foliage Scatter & Frustum Cull
// Generates GrassInstanceData on a 2D camera-centered grid with filtering
//=============================================================================

#pragma pack_matrix(row_major)

#include "Shared/Bindings.h"

cbuffer CBFoliageScatter : register(b0)
{
	float4 g_CameraPosRadius;  // xyz = cameraPos, w = maxRadius
	float4 g_GridParams;       // x = gridResolution, y = spacing, z = minAltitude, w = maxAltitude
	float4 g_BladeParams;      // x = bladeHeightMin, y = bladeHeightMax, z = bladeWidth, w = maxSlope
	float4 g_FrustumPlanes[6]; // Frustum culling planes (dot(p, plane.xyz) + plane.w >= 0)
};

RWStructuredBuffer<GrassInstanceData> g_OutInstances : register(u0);
RWStructuredBuffer<uint>              g_OutCounter   : register(u1);

float Hash21(float2 p)
{
	p = frac(p * float2(123.34f, 456.21f));
	p += dot(p, p + 45.32f);
	return frac(p.x * p.y);
}

float2 Hash22(float2 p)
{
	float n = Hash21(p);
	return float2(n, Hash21(p + n));
}

// Procedural ground height and normal approximation
float EvaluateTerrainHeight(float2 worldXZ)
{
	float2 p = worldXZ * 0.02f;
	float h = sin(p.x) * cos(p.y) * 4.0f + sin(p.x * 2.3f + p.y * 1.7f) * 2.0f;
	return h;
}

float3 EvaluateTerrainNormal(float2 worldXZ)
{
	float eps = 0.2f;
	float hL = EvaluateTerrainHeight(worldXZ - float2(eps, 0.0f));
	float hR = EvaluateTerrainHeight(worldXZ + float2(eps, 0.0f));
	float hD = EvaluateTerrainHeight(worldXZ - float2(0.0f, eps));
	float hU = EvaluateTerrainHeight(worldXZ + float2(0.0f, eps));
	return normalize(float3(hL - hR, 2.0f * eps, hD - hU));
}

bool FrustumCullSphere(float3 center, float radius)
{
	[unroll]
	for (int i = 0; i < 6; ++i)
	{
		if (dot(float4(center, 1.0f), g_FrustumPlanes[i]) < -radius)
		{
			return false;
		}
	}
	return true;
}

[numthreads(64, 1, 1)]
void main(uint3 dispatchThreadId : SV_DispatchThreadID)
{
	uint index = dispatchThreadId.x;
	uint gridDim = (uint)g_GridParams.x;
	uint totalBlades = gridDim * gridDim;
	if (index >= totalBlades)
		return;

	uint gridX = index % gridDim;
	uint gridZ = index / gridDim;

	float spacing = g_GridParams.y;
	float halfExt = 0.5f * (float)gridDim * spacing;

	float2 jitter = Hash22(float2(gridX, gridZ) * 17.13f) * 2.0f - 1.0f;
	float2 localXZ = (float2(gridX, gridZ) * spacing - halfExt) + jitter * (spacing * 0.45f);

	float3 cameraPos = g_CameraPosRadius.xyz;
	float maxRadius = g_CameraPosRadius.w;
	float2 worldXZ = cameraPos.xz + localXZ;

	float distSq = dot(localXZ, localXZ);
	if (distSq > maxRadius * maxRadius)
		return;

	float height = EvaluateTerrainHeight(worldXZ);
	float minAlt = g_GridParams.z;
	float maxAlt = g_GridParams.w;
	if (height < minAlt || height > maxAlt)
		return;

	float3 normal = EvaluateTerrainNormal(worldXZ);
	float slope = 1.0f - normal.y;
	if (slope > g_BladeParams.w)
		return;

	float3 worldPos = float3(worldXZ.x, height, worldXZ.y);
	float hRand = Hash21(float2(worldXZ.x, worldXZ.y) * 31.41f);
	float bladeHeight = lerp(g_BladeParams.x, g_BladeParams.y, hRand);

	if (!FrustumCullSphere(worldPos + float3(0.0f, bladeHeight * 0.5f, 0.0f), bladeHeight))
		return;

	float yaw = Hash21(worldXZ * 53.17f) * 6.2831853f;
	float colorVar = Hash21(worldXZ * 97.43f);

	GrassInstanceData inst;
	inst.positionScale = float4(worldPos, bladeHeight);
	inst.rotationColor = float4(sin(yaw), cos(yaw), g_BladeParams.z, colorVar);

	uint writeIdx;
	InterlockedAdd(g_OutCounter[0], 1, writeIdx);
	g_OutInstances[writeIdx] = inst;
}
