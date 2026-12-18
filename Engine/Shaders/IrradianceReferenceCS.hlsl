#include "Shared/Bindings.h"
#include "Common.hlsli"
#include "Shadows.hlsli"
#include "DDGICommon.hlsli"

// Path-traced irradiance reference for checking DDGI (Player --gi-reference). For a grid of visible surface
// points it traces cosine-weighted multi-bounce paths through the same scene BVH, materials and lights the
// DDGI probes use, and accumulates the estimate of E / pi (average incoming radiance, the quantity DDGI
// stores) over frames. At the same point and normal it records what DDGI returns, so the two can be compared
// directly. Direct light at the surface point itself is excluded, as it is from DDGI.

StructuredBuffer<DDGIScenePrimitive> g_DDGIPrimitives : register(t1);
StructuredBuffer<DDGIBVHNode>  g_DDGIBVHNodes  : HLSL_REG_T(DF_SLOT_BUF_DDGI_BVH_NODES);
StructuredBuffer<DDGITriangle> g_DDGITriangles : HLSL_REG_T(DF_SLOT_BUF_DDGI_TRIANGLES);
#include "DDGIHitLighting.hlsli"

RWTexture2D<float4> g_RefAccum : register(u0); // rgb: sum of path estimates of E/pi, a: path count
RWTexture2D<float4> g_RefDDGI  : register(u1); // rgb: DDGI E/pi at the same point and normal, a: screen-space AO

// b0 is the kernel's own constant buffer (ComputeKernel binds it there); this pass reads no per-frame data.
cbuffer CBGIReference : register(b0)
{
	uint2 g_RefDims;   // output size
	uint  g_RefStride; // screen pixels per output texel
	uint  g_RefFrame;
	uint  g_RefBounces;
	uint3 g_RefPad;
};

uint pcgHash(uint v)
{
	uint state = v * 747796405u + 2891336453u;
	uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return (word >> 22u) ^ word;
}

float random01(inout uint seed)
{
	seed = pcgHash(seed);
	return float(seed) * (1.0f / 4294967296.0f);
}

float3 cosineSampleHemisphere(float3 N, float u1, float u2)
{
	float3 up = abs(N.y) < 0.999f ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f);
	float3 T = normalize(cross(up, N));
	float3 B = cross(N, T);
	float phi = 2.0f * PI * u1;
	float sinTheta = sqrt(u2);
	return normalize(T * (cos(phi) * sinTheta) + B * (sin(phi) * sinTheta) + N * sqrt(1.0f - u2));
}

float3 reconstructWorld(int2 pixel, float2 invScreen)
{
	float depth = g_TextureDepth.Load(int3(pixel, 0)).r;
	float2 uv = (float2(pixel) + 0.5f) * invScreen;
	float4 clip = float4(uv.x * 2.0f - 1.0f, (1.0f - uv.y) * 2.0f - 1.0f, depth, 1.0f);
	float4 world = mul(clip, g_View.invViewProjMatrix);
	return world.xyz / world.w;
}

// Geometric normal from the depth buffer: for each axis take the neighbour on the side with the smaller depth
// change, so silhouettes do not bend the normal.
float3 geometricNormal(int2 pixel, float3 P, float2 invScreen, int2 screen)
{
	int2 l = int2(max(pixel.x - 1, 0), pixel.y), r = int2(min(pixel.x + 1, screen.x - 1), pixel.y);
	int2 t = int2(pixel.x, max(pixel.y - 1, 0)), b = int2(pixel.x, min(pixel.y + 1, screen.y - 1));
	float3 dxR = reconstructWorld(r, invScreen) - P, dxL = P - reconstructWorld(l, invScreen);
	float3 dyB = reconstructWorld(b, invScreen) - P, dyT = P - reconstructWorld(t, invScreen);
	float3 dx = (dot(dxR, dxR) < dot(dxL, dxL)) ? dxR : dxL;
	float3 dy = (dot(dyB, dyB) < dot(dyT, dyT)) ? dyB : dyT;
	float3 N = normalize(cross(dy, dx));
	return (dot(N, g_View.cameraPosition - P) < 0.0f) ? -N : N;
}

float3 tracePath(float3 P, float3 N, inout uint seed, uint primCount, uint nodeCount)
{
	float3 radiance = float3(0.0f, 0.0f, 0.0f);
	float3 throughput = float3(1.0f, 1.0f, 1.0f);
	float3 origin = P + N * 0.02f;
	float3 normal = N;
	[loop]
	for (uint bounce = 0u; bounce < g_RefBounces; ++bounce)
	{
		float3 dir = cosineSampleHemisphere(normal, random01(seed), random01(seed));
		DDGIRayHit hit = ddgiTraceSceneGeometry(g_DDGIPrimitives, primCount, g_DDGIBVHNodes, nodeCount, g_DDGITriangles,
			origin, dir, 1000.0f);
		if (!hit.hit)
		{
			radiance += throughput * evalEscapedRayRadiance(dir);
			break;
		}
		// Same material response as the DDGI probe rays (albedo boost, cloth transmission, emissive).
		float3 albedo = pow(saturate(hit.albedo), 1.0f / max(g_DDGI.bounceParams.x, 1.0f));
		float3 hitN = (dot(hit.worldNormal, dir) > 0.0f) ? -hit.worldNormal : hit.worldNormal;
		radiance += throughput *
			(evalHitDirectLighting(hit.worldPos, hitN, albedo, hit.flags, primCount, nodeCount) + hit.emissive);
		// Lambertian bounce with cosine sampling: BRDF * cos / pdf = albedo.
		throughput *= albedo;
		origin = hit.worldPos + hitN * 0.01f;
		normal = hitN;
	}
	return radiance;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_RefDims.x || id.y >= g_RefDims.y) return;

	uint screenW = 1u, screenH = 1u;
	g_TextureDepth.GetDimensions(screenW, screenH);
	int2 screen = int2(screenW, screenH);
	float2 invScreen = 1.0f / float2(screen);
	int2 pixel = min(int2(id.xy * g_RefStride + g_RefStride / 2u), screen - 1);
	if (g_TextureDepth.Load(int3(pixel, 0)).r <= 0.00001f) return; // sky

	float3 P = reconstructWorld(pixel, invScreen);
	float3 N = geometricNormal(pixel, P, invScreen, screen);

	uint seed = pcgHash(id.x + id.y * 65536u) ^ pcgHash(g_RefFrame * 9781u + 1u);
	float3 estimate = tracePath(P, N, seed, g_DDGI.ddgiPrimitiveCounts.x, g_DDGI.ddgiPrimitiveCounts.z);
	g_RefAccum[id.xy] += float4(estimate, 1.0f);

	float ddgiWeight = 0.0f;
	float3 V = normalize(g_View.cameraPosition - P);
	float3 ddgi = ddgiSampleVolume(g_TextureDDGIRadiance, g_TextureDDGIDepth, g_DDGIProbeOffsets, g_SamplerLinearClamp,
		g_DDGI, P, N, V, ddgiWeight);
	// The AO the lit pass multiplies DDGI by at this pixel (last frame's result; the camera is static).
	float ao = g_TextureSSAO.Load(int3(pixel, 0)).r;
	g_RefDDGI[id.xy] = float4(ddgi * max(g_DDGI.ddgiParams.z, 0.0f) * ddgiWeight, ao);
}
