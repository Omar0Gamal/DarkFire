//=============================================================================
// CullInstancesCS.hlsl - High-Performance GPU-Driven Frustum & Cascade Culling
//=============================================================================

struct GpuInstanceData
{
	float4x4 world;
	float4x4 prevWorld;
	float3   aabbMin;
	float    pad0;
	float3   aabbMax;
	uint     entityId;
	uint     materialId;
	uint     batchId;
	uint     startIndex;
	uint     indexCount;
};

struct DrawIndexedInstancedIndirectArgs
{
	uint indexCountPerInstance;
	uint instanceCount;
	uint startIndexLocation;
	int  baseVertexLocation;
	uint startInstanceLocation;
};

cbuffer CBCullData : register(b0)
{
	float4   g_FrustumPlanes[6];       // Camera frustum planes (xyz = normal, w = distance)
	float4   g_CascadePlanes[24];      // 4 Cascades x 6 planes
	uint     g_InstanceCount;
	uint     g_CascadeCount;
	uint     g_BatchCount;
	uint     g_Pad0;                   // bit 0: enableHiZOcclusion
	float4x4 g_PrevViewProj;           // Previous frame ViewProj for Hi-Z projection
	float4   g_HiZParams;              // x = width, y = height, z = maxMip, w = nearZ
};

StructuredBuffer<GpuInstanceData> g_Instances : register(t0);
Texture2D<float>                  g_HiZTexture : register(t1);
SamplerState                      g_PointSampler : register(s0);

// UAV outputs
RWStructuredBuffer<DrawIndexedInstancedIndirectArgs> g_CameraIndirectArgs : register(u0);
RWStructuredBuffer<uint>                             g_CameraVisibleInstances : register(u1);
RWStructuredBuffer<DrawIndexedInstancedIndirectArgs> g_CascadeIndirectArgs : register(u2);
RWStructuredBuffer<uint>                             g_CascadeVisibleInstances : register(u3);

// AABB vs Plane intersection test
// Returns true if the bounding box is at least partially in the positive half-space of the plane
bool isAABBOutsidePlane(float3 bMin, float3 bMax, float4 plane)
{
	float3 p;
	p.x = (plane.x >= 0.0f) ? bMax.x : bMin.x;
	p.y = (plane.y >= 0.0f) ? bMax.y : bMin.y;
	p.z = (plane.z >= 0.0f) ? bMax.z : bMin.z;

	return (dot(plane.xyz, p) + plane.w) < 0.0f;
}

// Full 6-plane frustum test for camera
bool testCameraFrustum(float3 bMin, float3 bMax)
{
	[unroll]
	for (uint i = 0; i < 6; ++i)
	{
		if (isAABBOutsidePlane(bMin, bMax, g_FrustumPlanes[i]))
		{
			return false;
		}
	}
	return true;
}

// Full 6-plane frustum test for shadow cascade
bool testCascadeFrustum(float3 bMin, float3 bMax, uint cascadeIndex)
{
	uint offset = cascadeIndex * 6;
	[unroll]
	for (uint i = 0; i < 6; ++i)
	{
		if (isAABBOutsidePlane(bMin, bMax, g_CascadePlanes[offset + i]))
		{
			return false;
		}
	}
	return true;
}

// Transform local AABB to world space
void transformAABB(float3 lMin, float3 lMax, float4x4 world, out float3 wMin, out float3 wMax)
{
	float3 center = (lMin + lMax) * 0.5f;
	float3 extents = (lMax - lMin) * 0.5f;

	float3 wCenter = mul(float4(center, 1.0f), world).xyz;

	// Absolute rotation matrix times extents
	float3x3 m = (float3x3)world;
	float3 wExtents = float3(
		dot(abs(float3(m[0][0], m[1][0], m[2][0])), extents),
		dot(abs(float3(m[0][1], m[1][1], m[2][1])), extents),
		dot(abs(float3(m[0][2], m[1][2], m[2][2])), extents)
	);

	wMin = wCenter - wExtents;
	wMax = wCenter + wExtents;
}

// Optional Hi-Z pyramid testing (Phase 2)
bool testCameraHiZ(float3 wMin, float3 wMax)
{
	float3 boxCorners[8] = {
		float3(wMin.x, wMin.y, wMin.z),
		float3(wMax.x, wMin.y, wMin.z),
		float3(wMin.x, wMax.y, wMin.z),
		float3(wMax.x, wMax.y, wMin.z),
		float3(wMin.x, wMin.y, wMax.z),
		float3(wMax.x, wMin.y, wMax.z),
		float3(wMin.x, wMax.y, wMax.z),
		float3(wMax.x, wMax.y, wMax.z)
	};

	float2 minUV = float2(1.0f, 1.0f);
	float2 maxUV = float2(0.0f, 0.0f);
	float closestDepth = 0.0f; // in reversed-Z, larger depth is closer to camera

	float nearZ = (g_HiZParams.w > 0.0f) ? g_HiZParams.w : 0.001f;

	[unroll]
	for (uint i = 0; i < 8; ++i)
	{
		float4 clipPos = mul(float4(boxCorners[i], 1.0f), g_PrevViewProj);
		if (clipPos.w <= nearZ)
		{
			// Straddling or behind near plane -> conservatively visible
			return true;
		}

		float3 ndc = clipPos.xyz / clipPos.w;
		if (ndc.z > 1.0f || ndc.z <= 0.0f)
		{
			// Closer than near plane -> conservatively visible
			return true;
		}

		float2 uv = float2(ndc.x * 0.5f + 0.5f, -ndc.y * 0.5f + 0.5f);
		minUV = min(minUV, uv);
		maxUV = max(maxUV, uv);
		closestDepth = max(closestDepth, ndc.z);
	}

	minUV = saturate(minUV);
	maxUV = saturate(maxUV);

	float2 size = (maxUV - minUV) * g_HiZParams.xy;
	float maxDelta = max(size.x, size.y);
	float mipLevel = clamp(ceil(log2(max(maxDelta, 1.0f))), 0.0f, g_HiZParams.z);

	float d00 = g_HiZTexture.SampleLevel(g_PointSampler, minUV, mipLevel);
	float d10 = g_HiZTexture.SampleLevel(g_PointSampler, float2(maxUV.x, minUV.y), mipLevel);
	float d01 = g_HiZTexture.SampleLevel(g_PointSampler, float2(minUV.x, maxUV.y), mipLevel);
	float d11 = g_HiZTexture.SampleLevel(g_PointSampler, maxUV, mipLevel);

	float occluderMinDepth = min(min(d00, d10), min(d01, d11));

	if (closestDepth < occluderMinDepth - 1e-4f)
	{
		return false; // occluded
	}

	return true;
}

[numthreads(64, 1, 1)]
void main(uint3 dispatchThreadId : SV_DispatchThreadID)
{
	uint instanceId = dispatchThreadId.x;
	if (instanceId >= g_InstanceCount)
	{
		return;
	}

	GpuInstanceData inst = g_Instances[instanceId];

	float3 wMin, wMax;
	transformAABB(inst.aabbMin, inst.aabbMax, inst.world, wMin, wMax);

	// 1. Camera View Frustum Culling
	bool cameraVisible = testCameraFrustum(wMin, wMax);
	if (cameraVisible && (g_Pad0 & 1))
	{
		cameraVisible = testCameraHiZ(wMin, wMax);
	}

	if (cameraVisible)
	{
		uint batchId = inst.batchId;
		uint writeOffset;
		InterlockedAdd(g_CameraIndirectArgs[batchId].instanceCount, 1, writeOffset);
		// Write instance index to compacted visible buffer
		uint visibleIndex = batchId * g_InstanceCount + writeOffset;
		g_CameraVisibleInstances[visibleIndex] = instanceId;
	}

	// 2. Shadow Cascades Culling
	for (uint c = 0; c < g_CascadeCount && c < 4; ++c)
	{
		bool cascadeVisible = testCascadeFrustum(wMin, wMax, c);
		if (cascadeVisible)
		{
			uint cascadeBatchId = c * g_BatchCount + inst.batchId;
			uint cascadeWriteOffset;
			InterlockedAdd(g_CascadeIndirectArgs[cascadeBatchId].instanceCount, 1, cascadeWriteOffset);
			uint cascadeVisibleIndex = cascadeBatchId * g_InstanceCount + cascadeWriteOffset;
			g_CascadeVisibleInstances[cascadeVisibleIndex] = instanceId;
		}
	}
}
