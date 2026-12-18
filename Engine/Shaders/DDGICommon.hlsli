#ifndef DARKFIRE_DDGI_COMMON_HLSLI
#define DARKFIRE_DDGI_COMMON_HLSLI

#include "Shared/Bindings.h"

float2 ddgiSignNotZero(float2 v)
{
	return float2(v.x >= 0.0f ? 1.0f : -1.0f, v.y >= 0.0f ? 1.0f : -1.0f);
}

// Octahedral encoding mapping unit direction -> [0, 1]^2
float2 ddgiOctEncode(float3 n)
{
	float l1 = abs(n.x) + abs(n.y) + abs(n.z);
	n /= max(l1, 1e-6f);
	float2 oct = (n.z >= 0.0f) ? n.xy : ((1.0f - abs(n.yx)) * ddgiSignNotZero(n.xy));
	return oct * 0.5f + 0.5f;
}

// Octahedral decoding mapping [0, 1]^2 -> normalized 3D vector
float3 ddgiOctDecode(float2 f)
{
	f = f * 2.0f - 1.0f;
	float3 n = float3(f.x, f.y, 1.0f - abs(f.x) - abs(f.y));
	float t = saturate(-n.z);
	n.xy += (n.xy >= 0.0f ? -t : t);
	return normalize(n);
}

// Maps a border texel coordinate inside an NxN tile (with 1-texel border around (N-2)x(N-2) interior)
// to the corresponding wrapped interior texel coordinate (Cigolle et al. / Majercik DDGI).
uint2 ddgiWrapBorderTexelCoord(uint2 coord, uint tileSize)
{
	uint maxCoord = tileSize - 1u;
	uint innerEnd = tileSize - 2u;

	if (coord.x == 0u && coord.y == 0u) return uint2(innerEnd, innerEnd);
	if (coord.x == maxCoord && coord.y == 0u) return uint2(1u, innerEnd);
	if (coord.x == 0u && coord.y == maxCoord) return uint2(innerEnd, 1u);
	if (coord.x == maxCoord && coord.y == maxCoord) return uint2(1u, 1u);

	if (coord.y == 0u) return uint2(tileSize - 1u - coord.x, 1u);
	if (coord.y == maxCoord) return uint2(tileSize - 1u - coord.x, innerEnd);
	if (coord.x == 0u) return uint2(1u, tileSize - 1u - coord.y);
	if (coord.x == maxCoord) return uint2(innerEnd, tileSize - 1u - coord.y);

	return coord;
}

// Deterministic per-probe per-frame 3D SO(3) rotation for temporally stratified ray gathering
float3x3 ddgiGetProbeRayRotation(uint probeIndex, uint frameIndex)
{
	float a1 = frac((float(frameIndex) * 0.754877666f) + float(probeIndex) * 0.381966011f) * 6.283185307f;
	float z = frac((float(frameIndex) * 0.569840291f) + float(probeIndex) * 0.618033988f) * 2.0f - 1.0f;
	float r = sqrt(max(1.0f - z * z, 0.0f));
	float3 axis = normalize(float3(cos(a1) * r, sin(a1) * r, z));
	float angle = frac((float(frameIndex) * 0.430159709f) + float(probeIndex) * 0.276393202f) * 6.283185307f;
	float s = sin(angle);
	float c = cos(angle);
	float oc = 1.0f - c;
	return float3x3(
		oc * axis.x * axis.x + c,           oc * axis.x * axis.y - axis.z * s, oc * axis.z * axis.x + axis.y * s,
		oc * axis.x * axis.y + axis.z * s,  oc * axis.y * axis.y + c,          oc * axis.y * axis.z - axis.x * s,
		oc * axis.z * axis.x - axis.y * s,  oc * axis.y * axis.z + axis.x * s, oc * axis.z * axis.z + c
	);
}

// Shared DDGI volume sampler. Probe weights (trilinear, normal wrap, Chebyshev visibility) are computed once
// for the surface point and normal N; irradiance is fetched around N and, when sampleSecond is set, also
// around secondDir from the same probes (lighting uses this for the reflection direction, which costs one
// extra atlas fetch per probe instead of a second full lookup).
float3 ddgiSampleVolumeTwoDirs(
	Texture2D<float4> radAtlas,
	Texture2D<float2> depthAtlas,
	StructuredBuffer<float4> probeOffsets,
	SamplerState linearClampSmp,
	CBDDGI cbDDGI,
	float3 worldPos,
	float3 N,
	float3 V,
	bool sampleSecond,
	float3 secondDir,
	out float3 outSecond,
	out float outBlendWeight)
{
	outBlendWeight = 0.0f;
	outSecond = float3(0.0f, 0.0f, 0.0f);
	if (cbDDGI.ddgiParams.w < 0.5f)
	{
		return float3(0.0f, 0.0f, 0.0f);
	}

	float3 gridOrigin = cbDDGI.gridOriginSpacing.xyz;
	float probeSpacing = max(cbDDGI.gridOriginSpacing.w, 0.001f);
	float3 probeCounts = max(cbDDGI.gridCountsExtents.xyz, float3(1.0f, 1.0f, 1.0f));
	float normalBias = clamp(cbDDGI.gridCountsExtents.w, 0.02f, probeSpacing * 0.14f);

	float3 worldGridPos = (worldPos - gridOrigin) / probeSpacing + (probeCounts * 0.5f - 0.5f);
	float3 distFromMin = worldGridPos;
	float3 distFromMax = (probeCounts - 1.0f) - worldGridPos;
	if (any(distFromMin < -1.25f) || any(distFromMax < -1.25f))
	{
		return float3(0.0f, 0.0f, 0.0f);
	}
	float minBoundDist = min(distFromMin.x, min(distFromMin.y, min(distFromMin.z, min(distFromMax.x, min(distFromMax.y, distFromMax.z)))));
	float edgeFade = smoothstep(-1.25f, -0.80f, minBoundDist);
	if (minBoundDist >= -0.80f)
	{
		edgeFade = 1.0f;
	}

	// Clamp surface-biased sample point strictly inside room / grid volume cavity bounds so corners stay inside
	float3 volHalf = max(probeCounts * 0.5f - 0.04f, float3(0.25f, 0.25f, 0.25f)) * probeSpacing;
	float3 biasedPos = worldPos + N * normalBias + V * (normalBias * 0.25f);
	biasedPos = clamp(biasedPos, gridOrigin - volHalf, gridOrigin + volHalf);

	float3 gridPos = (biasedPos - gridOrigin) / probeSpacing + (probeCounts * 0.5f - 0.5f);
	float3 clampedGridPos = clamp(gridPos, float3(0.0f, 0.0f, 0.0f), probeCounts - 1.0001f);

	int3 baseProbe = clamp(int3(floor(clampedGridPos)), int3(0, 0, 0), max(int3(probeCounts) - int3(2, 2, 2), int3(0, 0, 0)));
	float3 alpha = saturate(clampedGridPos - float3(baseProbe));

	float radWidth = 512.0f, radHeight = 256.0f;
	radAtlas.GetDimensions(radWidth, radHeight);
	float2 invRadAtlasSize = 1.0f / max(float2(radWidth, radHeight), float2(1.0f, 1.0f));

	float depthWidth = 512.0f, depthHeight = 256.0f;
	depthAtlas.GetDimensions(depthWidth, depthHeight);
	float2 invDepthAtlasSize = 1.0f / max(float2(depthWidth, depthHeight), float2(1.0f, 1.0f));

	float2 octIrradUV = ddgiOctEncode(N);
	float2 octSecondUV = sampleSecond ? ddgiOctEncode(secondDir) : octIrradUV;
	float3 totalRadiance = float3(0.0f, 0.0f, 0.0f);
	float3 totalSecond = float3(0.0f, 0.0f, 0.0f);
	float totalWeight = 0.0f;

	int maxX = (probeCounts.x > 1.5f) ? 1 : 0;
	int maxY = (probeCounts.y > 1.5f) ? 1 : 0;
	int maxZ = (probeCounts.z > 1.5f) ? 1 : 0;

	[unroll]
	for (int z = 0; z <= 1; ++z)
	{
		if (z > maxZ) continue;
		[unroll]
		for (int y = 0; y <= 1; ++y)
		{
			if (y > maxY) continue;
			[unroll]
			for (int x = 0; x <= 1; ++x)
			{
				if (x > maxX) continue;
				int3 cornerProbe = baseProbe + int3(x, y, z);
				uint probeIndex = (uint)cornerProbe.x + (uint)cornerProbe.y * (uint)probeCounts.x + (uint)cornerProbe.z * ((uint)probeCounts.x * (uint)probeCounts.y);

				float4 offsetData = probeOffsets[probeIndex];
				if (offsetData.w < 0.5f)
				{
					continue;
				}

				float3 probeWorldPos = gridOrigin + (float3(cornerProbe) - probeCounts * 0.5f + 0.5f) * probeSpacing + offsetData.xyz;

				float3 pointToProbe = probeWorldPos - biasedPos;
				float dist = length(pointToProbe);
				float3 dirToProbe = (dist > 0.001f) ? (pointToProbe / dist) : N;

				float trilinearWeight = ((x == 1) ? alpha.x : (1.0f - alpha.x)) *
				                        ((y == 1) ? alpha.y : (1.0f - alpha.y)) *
				                        ((z == 1) ? alpha.z : (1.0f - alpha.z));

				// McGuire smooth wrap normal weight prevents hard grid seams at grazing angles
				float wrapN = max(0.0001f, (dot(dirToProbe, N) + 1.0f) * 0.5f);
				float normalWeight = (wrapN * wrapN) + 0.2f;

				// Interior-mapped octahedral depth (ray dir -dirToProbe) & irradiance (surface normal N) lookup
				uint probesPerRow = 32u;
				uint tileX = probeIndex % probesPerRow;
				uint tileY = probeIndex / probesPerRow;

				float2 octVisUV = ddgiOctEncode(-dirToProbe);
				float2 depthAtlasUV = (float2(tileX * 16u, tileY * 16u) + 1.0f + octVisUV * 14.0f) * invDepthAtlasSize;
				float2 depthMoments = depthAtlas.SampleLevel(linearClampSmp, depthAtlasUV, 0).rg;

				float2 radAtlasUV = (float2(tileX * 8u, tileY * 8u) + 1.0f + octIrradUV * 6.0f) * invRadAtlasSize;
				float4 probeRadSample = radAtlas.SampleLevel(linearClampSmp, radAtlasUV, 0);

				float mean = depthMoments.x;
				if (probeRadSample.a < 0.5f || mean <= 0.0005f)
				{
					continue;
				}

				float variance = max(abs(depthMoments.y - mean * mean), 0.045f * mean * mean + 1e-3f);
				float d = dist - mean;
				float chebyshevWeight = (d <= 0.0f) ? 1.0f : (variance / (variance + d * d));
				chebyshevWeight = chebyshevWeight * chebyshevWeight;
				chebyshevWeight = max(0.0f, chebyshevWeight - 0.005f);

				float weight = max(trilinearWeight * normalWeight * chebyshevWeight, 0.0f);
				if (weight > 1e-7f)
				{
					totalRadiance += probeRadSample.rgb * weight;
					totalWeight += weight;
					if (sampleSecond)
					{
						float2 secondUV = (float2(tileX * 8u, tileY * 8u) + 1.0f + octSecondUV * 6.0f) * invRadAtlasSize;
						totalSecond += radAtlas.SampleLevel(linearClampSmp, secondUV, 0).rgb * weight;
					}
				}
			}
		}
	}

	outBlendWeight = edgeFade;
	if (totalWeight < 1e-5f)
	{
		return float3(0.0f, 0.0f, 0.0f);
	}

	outSecond = totalSecond / totalWeight;
	return totalRadiance / totalWeight;
}

// Single-direction lookup, used by Lighting.hlsli, DDGIRadianceGatherCS, and TonemapPS debug view 3.
float3 ddgiSampleVolume(
	Texture2D<float4> radAtlas,
	Texture2D<float2> depthAtlas,
	StructuredBuffer<float4> probeOffsets,
	SamplerState linearClampSmp,
	CBDDGI cbDDGI,
	float3 worldPos,
	float3 N,
	float3 V,
	out float outBlendWeight)
{
	float3 unused;
	return ddgiSampleVolumeTwoDirs(radAtlas, depthAtlas, probeOffsets, linearClampSmp, cbDDGI, worldPos, N, V,
		false, N, unused, outBlendWeight);
}

struct DDGIRayHit
{
	bool   hit;
	bool   insideSolid;
	bool   hitBackface;
	float  t;
	float3 worldPos;
	float3 worldNormal;
	float3 albedo;
	float3 emissive;
	float  metallic;
	uint   flags;
};

DDGIRayHit ddgiTraceScenePrimitives(
	StructuredBuffer<DDGIScenePrimitive> primitives,
	uint primitiveCount,
	float3 rayOrigin,
	float3 rayDir,
	float tMaxLimit)
{
	DDGIRayHit best;
	best.hit = false;
	best.insideSolid = false;
	best.hitBackface = false;
	best.t = tMaxLimit;
	best.worldPos = float3(0.0f, 0.0f, 0.0f);
	best.worldNormal = float3(0.0f, 1.0f, 0.0f);
	best.albedo = float3(0.0f, 0.0f, 0.0f);
	best.emissive = float3(0.0f, 0.0f, 0.0f);
	best.metallic = 0.0f;
	best.flags = 0u;

	for (uint i = 0u; i < primitiveCount; ++i)
	{
		DDGIScenePrimitive prim = primitives[i];
		float3 origL = mul(float4(rayOrigin, 1.0f), prim.invWorldMatrix).xyz;
		float3 dirL = mul(float4(rayDir, 0.0f), prim.invWorldMatrix).xyz;
		float shapeType = prim.albedoShape.w;

		if (shapeType < 0.5f)
		{
			// Unit Box [-0.5, 0.5]^3
			if (all(abs(origL) < 0.495f))
			{
				best.insideSolid = true;
			}

			float3 invD = float3(
				abs(dirL.x) > 1e-6f ? (1.0f / dirL.x) : 1e8f,
				abs(dirL.y) > 1e-6f ? (1.0f / dirL.y) : 1e8f,
				abs(dirL.z) > 1e-6f ? (1.0f / dirL.z) : 1e8f);

			float3 t0 = (-0.5f - origL) * invD;
			float3 t1 = ( 0.5f - origL) * invD;
			float3 tSmall = min(t0, t1);
			float3 tBig = max(t0, t1);

			float tEnter = max(tSmall.x, max(tSmall.y, tSmall.z));
			float tExit = min(tBig.x, min(tBig.y, tBig.z));

			if (tEnter <= tExit && tExit > 0.001f)
			{
				bool isBackface = (tEnter <= 0.001f);
				float tCand = isBackface ? tExit : tEnter;
				if (tCand > 0.001f && tCand < best.t)
				{
					float3 hitL = origL + dirL * tCand;
					float3 absL = abs(hitL);
					float3 nL = float3(0.0f, 0.0f, 0.0f);
					if (absL.x >= absL.y && absL.x >= absL.z)
						nL.x = hitL.x >= 0.0f ? 1.0f : -1.0f;
					else if (absL.y >= absL.z)
						nL.y = hitL.y >= 0.0f ? 1.0f : -1.0f;
					else
						nL.z = hitL.z >= 0.0f ? 1.0f : -1.0f;

					best.hit = true;
					best.hitBackface = isBackface;
					best.t = tCand;
					best.worldPos = rayOrigin + rayDir * tCand;
					best.worldNormal = normalize(mul(nL, (float3x3)transpose(prim.invWorldMatrix)));
					if (isBackface) best.worldNormal = -best.worldNormal;
					best.albedo = prim.albedoShape.rgb;
					best.emissive = prim.emissiveFlags.rgb;
					best.metallic = prim.emissiveFlags.w;
				}
			}
		}
		else if (shapeType < 1.5f)
		{
			// Unit Sphere r = 0.5
			if (dot(origL, origL) < 0.24f)
			{
				best.insideSolid = true;
			}
			float a = dot(dirL, dirL);
			float b = 2.0f * dot(origL, dirL);
			float c = dot(origL, origL) - 0.25f;
			float disc = b * b - 4.0f * a * c;
			if (disc >= 0.0f && a > 1e-8f)
			{
				float sq = sqrt(disc);
				float tNear = (-b - sq) / (2.0f * a);
				float tFar = (-b + sq) / (2.0f * a);
				bool isBackface = (tNear <= 0.001f);
				float tCand = isBackface ? tFar : tNear;
				if (tCand > 0.001f && tCand < best.t)
				{
					float3 hitL = origL + dirL * tCand;
					best.hit = true;
					best.hitBackface = isBackface;
					best.t = tCand;
					best.worldPos = rayOrigin + rayDir * tCand;
					best.worldNormal = normalize(mul(normalize(hitL), (float3x3)transpose(prim.invWorldMatrix)));
					if (isBackface) best.worldNormal = -best.worldNormal;
					best.albedo = prim.albedoShape.rgb;
					best.emissive = prim.emissiveFlags.rgb;
					best.metallic = prim.emissiveFlags.w;
				}
			}
		}
		else
		{
			// Unit XZ Plane [-0.5, 0.5] at y = 0
			if (abs(dirL.y) > 1e-6f)
			{
				float tCand = -origL.y / dirL.y;
				if (tCand > 0.001f && tCand < best.t)
				{
					float3 hitL = origL + dirL * tCand;
					if (abs(hitL.x) <= 0.5f && abs(hitL.z) <= 0.5f)
					{
						float3 nL = float3(0.0f, origL.y >= 0.0f ? 1.0f : -1.0f, 0.0f);
						best.hit = true;
						best.hitBackface = false;
						best.t = tCand;
						best.worldPos = rayOrigin + rayDir * tCand;
						best.worldNormal = normalize(mul(nL, (float3x3)transpose(prim.invWorldMatrix)));
						best.albedo = prim.albedoShape.rgb;
						best.emissive = prim.emissiveFlags.rgb;
						best.metallic = prim.emissiveFlags.w;
					}
				}
			}
		}
	}

	return best;
}

bool ddgiIntersectRayAABB(float3 orig, float3 invD, float3 bMin, float3 bMax, float tMaxLimit, out float outTEnter)
{
	float3 t0 = (bMin - orig) * invD;
	float3 t1 = (bMax - orig) * invD;
	float3 tSmall = min(t0, t1);
	float3 tBig = max(t0, t1);
	outTEnter = max(tSmall.x, max(tSmall.y, tSmall.z));
	float tExit = min(tBig.x, min(tBig.y, tBig.z));
	return (tExit >= 0.0f) && (outTEnter <= tExit) && (outTEnter < tMaxLimit);
}

bool ddgiIntersectTriangle(
	DDGITriangle tri,
	float3 rayOrigin,
	float3 rayDir,
	float tMax,
	out float outT,
	out float3 outE1,
	out float3 outE2)
{
	outE1 = tri.v1 - tri.v0;
	outE2 = tri.v2 - tri.v0;
	outT = 0.0f;

	float3 pvec = cross(rayDir, outE2);
	float det = dot(outE1, pvec);
	if (abs(det) < 1e-7f) return false;

	float invDet = 1.0f / det;
	float3 tvec = rayOrigin - tri.v0;
	float u = dot(tvec, pvec) * invDet;
	if (u < -1e-4f || u > 1.0001f) return false;

	float3 qvec = cross(tvec, outE1);
	float v = dot(rayDir, qvec) * invDet;
	if (v < -1e-4f || (u + v) > 1.0002f) return false;

	float t = dot(outE2, qvec) * invDet;
	if (t <= 0.002f || t >= tMax) return false;

	outT = t;
	return true;
}

void ddgiTraceBVH(
	StructuredBuffer<DDGIBVHNode> bvhNodes,
	uint bvhNodeCount,
	StructuredBuffer<DDGITriangle> triangles,
	float3 rayOrigin,
	float3 rayDir,
	inout DDGIRayHit best)
{
	if (bvhNodeCount == 0u) return;

	float3 invD = float3(
		abs(rayDir.x) > 1e-7f ? (1.0f / rayDir.x) : 1e8f,
		abs(rayDir.y) > 1e-7f ? (1.0f / rayDir.y) : 1e8f,
		abs(rayDir.z) > 1e-7f ? (1.0f / rayDir.z) : 1e8f);

	float rootT = 0.0f;
	DDGIBVHNode root = bvhNodes[0];
	if (!ddgiIntersectRayAABB(rayOrigin, invD, root.bboxMin, root.bboxMax, best.t, rootT))
	{
		return;
	}

	uint stack[64];
	int sp = 0;
	stack[sp++] = 0u;

	while (sp > 0)
	{
		uint nodeIdx = stack[--sp];
		DDGIBVHNode node = bvhNodes[nodeIdx];

		if (node.triCount > 0u)
		{
			for (uint k = 0u; k < node.triCount; ++k)
			{
				DDGITriangle tri = triangles[node.leftFirst + k];
				float t = 0.0f;
				float3 e1 = float3(0.0f, 0.0f, 0.0f);
				float3 e2 = float3(0.0f, 0.0f, 0.0f);
				if (ddgiIntersectTriangle(tri, rayOrigin, rayDir, best.t, t, e1, e2))
				{
					float3 geomN = cross(e1, e2);
					float nLenSq = dot(geomN, geomN);
					geomN = (nLenSq > 1e-10f) ? (geomN * rsqrt(nLenSq)) : float3(0.0f, 1.0f, 0.0f);

					bool twoSided = (tri.flags & 1u) != 0u;
					bool backFacing = dot(rayDir, geomN) > 0.0f;
					bool isBackface = (!twoSided) && backFacing;

					best.hit = true;
					best.hitBackface = isBackface;
					best.t = t;
					best.worldPos = rayOrigin + rayDir * t;
					best.worldNormal = backFacing ? -geomN : geomN;
					best.albedo = tri.albedo;
					best.emissive = tri.emissive;
					best.metallic = tri.metallic;
					best.flags = tri.flags;
				}
			}
		}
		else
		{
			uint leftIdx = node.leftFirst;
			uint rightIdx = node.leftFirst + 1u;
			DDGIBVHNode leftNode = bvhNodes[leftIdx];
			DDGIBVHNode rightNode = bvhNodes[rightIdx];
			float tLeft = 0.0f;
			float tRight = 0.0f;
			bool hitLeft = ddgiIntersectRayAABB(rayOrigin, invD, leftNode.bboxMin, leftNode.bboxMax, best.t, tLeft);
			bool hitRight = ddgiIntersectRayAABB(rayOrigin, invD, rightNode.bboxMin, rightNode.bboxMax, best.t, tRight);

			if (hitLeft && hitRight)
			{
				if (tLeft <= tRight)
				{
					if (sp < 63) stack[sp++] = rightIdx;
					if (sp < 63) stack[sp++] = leftIdx;
				}
				else
				{
					if (sp < 63) stack[sp++] = leftIdx;
					if (sp < 63) stack[sp++] = rightIdx;
				}
			}
			else if (hitLeft && sp < 64)
			{
				stack[sp++] = leftIdx;
			}
			else if (hitRight && sp < 64)
			{
				stack[sp++] = rightIdx;
			}
		}
	}
}

bool ddgiTraceBVHShadow(
	StructuredBuffer<DDGIBVHNode> bvhNodes,
	uint bvhNodeCount,
	StructuredBuffer<DDGITriangle> triangles,
	float3 rayOrigin,
	float3 rayDir,
	float maxDist)
{
	if (bvhNodeCount == 0u) return false;

	float3 invD = float3(
		abs(rayDir.x) > 1e-7f ? (1.0f / rayDir.x) : 1e8f,
		abs(rayDir.y) > 1e-7f ? (1.0f / rayDir.y) : 1e8f,
		abs(rayDir.z) > 1e-7f ? (1.0f / rayDir.z) : 1e8f);

	float rootT = 0.0f;
	DDGIBVHNode root = bvhNodes[0];
	if (!ddgiIntersectRayAABB(rayOrigin, invD, root.bboxMin, root.bboxMax, maxDist, rootT))
	{
		return false;
	}

	uint stack[64];
	int sp = 0;
	stack[sp++] = 0u;

	while (sp > 0)
	{
		DDGIBVHNode node = bvhNodes[stack[--sp]];
		if (node.triCount > 0u)
		{
			for (uint k = 0u; k < node.triCount; ++k)
			{
				float t = 0.0f;
				float3 e1 = float3(0.0f, 0.0f, 0.0f);
				float3 e2 = float3(0.0f, 0.0f, 0.0f);
				if (ddgiIntersectTriangle(triangles[node.leftFirst + k], rayOrigin, rayDir, maxDist, t, e1, e2))
				{
					return true;
				}
			}
		}
		else
		{
			uint leftIdx = node.leftFirst;
			uint rightIdx = node.leftFirst + 1u;
			DDGIBVHNode leftNode = bvhNodes[leftIdx];
			DDGIBVHNode rightNode = bvhNodes[rightIdx];
			float tLeft = 0.0f;
			float tRight = 0.0f;
			bool hitLeft = ddgiIntersectRayAABB(rayOrigin, invD, leftNode.bboxMin, leftNode.bboxMax, maxDist, tLeft);
			bool hitRight = ddgiIntersectRayAABB(rayOrigin, invD, rightNode.bboxMin, rightNode.bboxMax, maxDist, tRight);
			if (hitLeft && hitRight)
			{
				if (tLeft <= tRight)
				{
					if (sp < 63) stack[sp++] = rightIdx;
					if (sp < 63) stack[sp++] = leftIdx;
				}
				else
				{
					if (sp < 63) stack[sp++] = leftIdx;
					if (sp < 63) stack[sp++] = rightIdx;
				}
			}
			else if (hitLeft && sp < 64)
			{
				stack[sp++] = leftIdx;
			}
			else if (hitRight && sp < 64)
			{
				stack[sp++] = rightIdx;
			}
		}
	}

	return false;
}

DDGIRayHit ddgiTraceSceneGeometry(
	StructuredBuffer<DDGIScenePrimitive> primitives,
	uint primitiveCount,
	StructuredBuffer<DDGIBVHNode> bvhNodes,
	uint bvhNodeCount,
	StructuredBuffer<DDGITriangle> triangles,
	float3 rayOrigin,
	float3 rayDir,
	float tMaxLimit)
{
	DDGIRayHit best = ddgiTraceScenePrimitives(primitives, primitiveCount, rayOrigin, rayDir, tMaxLimit);
	if (bvhNodeCount > 0u)
	{
		ddgiTraceBVH(bvhNodes, bvhNodeCount, triangles, rayOrigin, rayDir, best);
	}
	return best;
}

bool ddgiTraceShadowRay(
	StructuredBuffer<DDGIScenePrimitive> primitives,
	uint primitiveCount,
	float3 rayOrigin,
	float3 rayDir,
	float maxDist)
{
	DDGIRayHit hit = ddgiTraceScenePrimitives(primitives, primitiveCount, rayOrigin, rayDir, maxDist);
	return hit.hit;
}

bool ddgiTraceShadowRayBVH(
	StructuredBuffer<DDGIScenePrimitive> primitives,
	uint primitiveCount,
	StructuredBuffer<DDGIBVHNode> bvhNodes,
	uint bvhNodeCount,
	StructuredBuffer<DDGITriangle> triangles,
	float3 rayOrigin,
	float3 rayDir,
	float maxDist)
{
	if (bvhNodeCount > 0u && ddgiTraceBVHShadow(bvhNodes, bvhNodeCount, triangles, rayOrigin, rayDir, maxDist))
	{
		return true;
	}
	if (primitiveCount > 0u)
	{
		DDGIRayHit hit = ddgiTraceScenePrimitives(primitives, primitiveCount, rayOrigin, rayDir, maxDist);
		return hit.hit;
	}
	return false;
}

#endif // DARKFIRE_DDGI_COMMON_HLSLI
