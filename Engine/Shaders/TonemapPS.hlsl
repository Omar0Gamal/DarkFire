Texture2D g_TextureHDR                    : register(t0);
StructuredBuffer<float> g_AdaptedLuminance : register(t2);
Texture2D<float> g_TextureDepth           : register(t9);
Texture2D g_TextureBloom                  : register(t10);
Texture2D g_TextureSSAO                   : register(t11);
Texture2D g_TextureShadowMap              : register(t13);
Texture2D g_TextureNormalRoughness        : register(t15);
Texture2D<float> g_TextureLocalExposureFine   : register(t17); // log2 luminance, 1/16 res
Texture2D<float> g_TextureLocalExposureCoarse : register(t18); // log2 luminance, 1/64 res

Texture2D g_TextureAlbedoMetallic         : register(t16);
Texture3D g_TextureColorLUT               : register(t20);
Texture2D g_TextureVelocity               : register(t21);
Texture2D g_TextureSSR                    : register(t24);
Texture2D<float4> g_TextureDDGIRadiance   : register(t26);
Texture2D<float2> g_TextureDDGIDepth      : register(t27);
StructuredBuffer<float4> g_DDGIProbeOffsets : register(t30);

SamplerState g_SamplerPointClamp  : register(s2);
SamplerState g_SamplerLinearClamp : register(s1);

#include "Shared/Bindings.h"
#include "DDGICommon.hlsli"

cbuffer CBPostProcessBuffer : register(b0)
{
	CBPostProcess g_Post;
};

cbuffer CBPerViewBuffer : register(b1)
{
	CBPerView g_View;
};

cbuffer CBDDGIBuffer : register(b8)
{
	CBDDGI g_DDGI;
};

struct FullscreenVSOutput
{
	float4 positionCS : SV_Position;
	float2 texcoord   : TEXCOORD0;
};

// ACES Filmic tonemapper with AP1 Gamut Compression (Stephen Hill / ACES fitted)
float3 TonemapACES(float3 color)
{
	static const float3x3 ACESInputMat = float3x3(
		0.59719f, 0.35458f, 0.04823f,
		0.07600f, 0.90834f, 0.01566f,
		0.02840f, 0.13383f, 0.83777f
	);

	static const float3x3 ACESOutputMat = float3x3(
		 1.60475f, -0.53108f, -0.07367f,
		-0.10208f,  1.10813f, -0.00605f,
		-0.00327f, -0.07276f,  1.07602f
	);

	color = mul(ACESInputMat, color);

	// RRT and ODT curve fit
	float3 a = color * (color + 0.0245786f) - 0.000090537f;
	float3 b = color * (0.983729f * color + 0.4329510f) + 0.238081f;
	color = a / b;

	color = mul(ACESOutputMat, color);
	return saturate(color);
}

// AgX tonemapper (Troy Sobotka / Blender 4.x / Three.js)
static const float3x3 AgX_InputMatrix = float3x3(
	0.842479062253094, 0.0784335999999992, 0.079223746654848,
	0.0423282422610123, 0.878468036492047, 0.079161664536979,
	0.0423756549057051, 0.0780507008696803, 0.879737351659843
);

static const float3x3 AgX_OutputMatrix = float3x3(
	1.196879024258300, -0.052896851700204, -0.052971635532578,
	-0.098020881140137, 1.151903129904170, -0.098043450125866,
	-0.099029744079720, -0.098961176844843, 1.151073672641160
);

float3 AgXDefaultContrastApprox(float3 x)
{
	float3 x2 = x * x;
	float3 x4 = x2 * x2;
	return + 15.5f * x4 * x2
	       - 40.14f * x4 * x
	       + 31.96f * x4
	       - 6.868f * x2 * x
	       + 0.4298f * x2
	       + 0.1191f * x
	       - 0.00232f;
}

float3 TonemapAgX(float3 val)
{
	val = max(val, 0.0f);
	val = mul(AgX_InputMatrix, val);

	// AgX Log encoding: min -10.0 EV, max +6.5 EV
	const float minEV = -10.0f;
	const float maxEV = 6.5f;
	val = clamp(log2(max(val, 1e-6f)) * (1.0f / (maxEV - minEV)) - (minEV / (maxEV - minEV)), 0.0f, 1.0f);
	val = clamp(AgXDefaultContrastApprox(val), 0.0f, 1.0f);
	val = mul(AgX_OutputMatrix, val);
	// The AgX curve outputs display-encoded values; linearize (EOTF 2.2) so the caller's sRGB encode
	// is not applied twice (which lifted shadows and washed out color).
	val = pow(max(val, 0.0f), 2.2f);
	return saturate(val);
}

// Reinhard tonemapper
// Reinhard-Jodie tonemapper (eliminates highlight hue shifts)
float3 TonemapReinhardJodie(float3 c)
{
	float luma = dot(c, float3(0.2126f, 0.7152f, 0.0722f));
	float3 tc = c / (1.0f + c);
	return lerp(c / (1.0f + luma), tc, tc);
}

// Reinhard tonemapper
float3 TonemapReinhard(float3 x)
{
	return x / (1.0f + x);
}

// Khronos PBR Neutral tonemapper
float3 TonemapNeutral(float3 color)
{
	static const float startCompression = 0.8f - 0.04f;
	static const float desaturation = 0.15f;

	float x = min(color.r, min(color.g, color.b));
	float offset = x < 0.08f ? x - 6.25f * x * x : 0.04f;
	color -= offset;

	float peak = max(color.r, max(color.g, color.b));
	if (peak < startCompression) return color;

	const float d = 1.0f - startCompression;
	float newPeak = 1.0f - d * d / (peak + d - startCompression);
	color *= newPeak / peak;

	float g = 1.0f - 1.0f / (desaturation * (peak - newPeak) + 1.0f);
	return lerp(color, newPeak.xxx, g);
}

// Exact piecewise sRGB Opto-Electronic Transfer Function (OETF)
float3 LinearToSRGBExact(float3 c)
{
	c = max(c, float3(0.0f, 0.0f, 0.0f));
	float3 lo = c * 12.92f;
	float3 hi = 1.055f * pow(c, float3(1.0f / 2.4f, 1.0f / 2.4f, 1.0f / 2.4f)) - 0.055f;
	return float3(
		c.r <= 0.0031308f ? lo.r : hi.r,
		c.g <= 0.0031308f ? lo.g : hi.g,
		c.b <= 0.0031308f ? lo.b : hi.b
	);
}

float3 RenderDDGIProbeDebugSpheres(float2 uv, float3 backgroundHDR)
{
	float3 bg = LinearToSRGBExact(TonemapACES(backgroundHDR * max(g_Post.exposure, 0.0001f))) * 0.30f;
	if (g_DDGI.ddgiParams.w < 0.5f)
	{
		return bg;
	}

	float3 gridOrigin = g_DDGI.gridOriginSpacing.xyz;
	float spacing = max(g_DDGI.gridOriginSpacing.w, 0.1f);
	uint3 counts = uint3(max(g_DDGI.gridCountsExtents.xyz, float3(1.0f, 1.0f, 1.0f)));
	float sphereR = min(0.11f * spacing, 0.13f);

	float2 ndcXY = uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f);
	float4 pNearH = mul(float4(ndcXY, 1.0f, 1.0f), g_View.invViewProjMatrix);
	float4 pFarH  = mul(float4(ndcXY, 0.05f, 1.0f), g_View.invViewProjMatrix);
	float3 pNear = pNearH.xyz / max(abs(pNearH.w), 1e-6f);
	float3 pFar  = pFarH.xyz / max(abs(pFarH.w), 1e-6f);
	float3 rayOrig = pNear;
	float3 rayDir  = normalize(pFar - pNear);

	float sceneDist = 1e9f;
	float depthZ = g_TextureDepth.SampleLevel(g_SamplerPointClamp, uv, 0).r;
	if (depthZ > 1e-6f)
	{
		float4 worldH = mul(float4(ndcXY, depthZ, 1.0f), g_View.invViewProjMatrix);
		float3 worldPos = worldH.xyz / max(abs(worldH.w), 1e-6f);
		sceneDist = length(worldPos - rayOrig);
	}

	// Quick ray-AABB test against the full DDGI probe volume (including max relocation margin)
	float3 halfGrid = (float3(counts) * 0.5f - 0.5f) * spacing + sphereR + 0.5f * spacing;
	float3 boxMin = gridOrigin - halfGrid;
	float3 boxMax = gridOrigin + halfGrid;
	float3 invD = float3(
		abs(rayDir.x) > 1e-6f ? (1.0f / rayDir.x) : 1e8f,
		abs(rayDir.y) > 1e-6f ? (1.0f / rayDir.y) : 1e8f,
		abs(rayDir.z) > 1e-6f ? (1.0f / rayDir.z) : 1e8f);
	float3 t0 = (boxMin - rayOrig) * invD;
	float3 t1 = (boxMax - rayOrig) * invD;
	float tEnter = max(max(min(t0.x, t1.x), min(t0.y, t1.y)), max(min(t0.z, t1.z), 0.0f));
	float tExit  = min(min(max(t0.x, t1.x), max(t0.y, t1.y)), min(max(t0.z, t1.z), sceneDist));
	if (tEnter > tExit)
	{
		return bg;
	}

	float bestT = sceneDist;
	uint  bestIdx = 0xFFFFFFFFu;
	float3 bestN = float3(0.0f, 1.0f, 0.0f);

	uint maxZ = min(counts.z, 24u);
	uint maxY = min(counts.y, 16u);
	uint maxX = min(counts.x, 24u);

	[loop]
	for (uint iz = 0u; iz < maxZ; ++iz)
	{
		[loop]
		for (uint iy = 0u; iy < maxY; ++iy)
		{
			[loop]
			for (uint ix = 0u; ix < maxX; ++ix)
			{
				uint pIdx = ix + iy * counts.x + iz * (counts.x * counts.y);
				if (g_DDGIProbeOffsets[pIdx].w < 0.5f)
				{
					continue;
				}
				float3 offsetXYZ = g_DDGIProbeOffsets[pIdx].xyz;
				float3 center = gridOrigin + (float3(ix, iy, iz) - float3(counts) * 0.5f + 0.5f) * spacing + offsetXYZ;
				float3 oc = rayOrig - center;
				float b = dot(oc, rayDir);
				float c = dot(oc, oc) - sphereR * sphereR;
				float disc = b * b - c;
				if (disc >= 0.0f)
				{
					float tHit = -b - sqrt(disc);
					if (tHit > 0.01f && tHit < bestT)
					{
						bestT = tHit;
						bestIdx = pIdx;
						bestN = normalize((rayOrig + rayDir * tHit) - center);
					}
				}
			}
		}
	}

	if (bestIdx == 0xFFFFFFFFu)
	{
		return bg;
	}

	float radW = 512.0f, radH = 256.0f;
	g_TextureDDGIRadiance.GetDimensions(radW, radH);
	float depthW = 512.0f, depthH = 256.0f;
	g_TextureDDGIDepth.GetDimensions(depthW, depthH);

	uint tileX = bestIdx % 32u;
	uint tileY = bestIdx / 32u;
	float2 octUV = ddgiOctEncode(bestN);

	float2 radUV = (float2(tileX * 8u, tileY * 8u) + 1.0f + octUV * 6.0f) / max(float2(radW, radH), float2(1.0f, 1.0f));
	float2 depUV = (float2(tileX * 16u, tileY * 16u) + 1.0f + octUV * 14.0f) / max(float2(depthW, depthH), float2(1.0f, 1.0f));

	float4 radSample = g_TextureDDGIRadiance.SampleLevel(g_SamplerLinearClamp, radUV, 0);
	float2 depMoments = g_TextureDDGIDepth.SampleLevel(g_SamplerLinearClamp, depUV, 0).rg;

	float3 irradVis = LinearToSRGBExact(TonemapACES(radSample.rgb * max(g_DDGI.ddgiParams.z, 1.0f)));

	float ndv = saturate(dot(bestN, -rayDir));
	float rim = 1.0f - smoothstep(0.14f, 0.24f, ndv);
	float wireX = 1.0f - smoothstep(0.025f, 0.055f, abs(bestN.x));
	float wireY = 1.0f - smoothstep(0.025f, 0.055f, abs(bestN.y));
	float wireZ = 1.0f - smoothstep(0.025f, 0.055f, abs(bestN.z));
	float wire = max(rim, max(wireX, max(wireY, wireZ)));

	// Draw a thin red wireframe/outline ONLY for trapped or inactive probes
	if (g_DDGIProbeOffsets[bestIdx].w < 0.5f || radSample.a < 0.5f || depMoments.x <= 0.0005f)
	{
		return lerp(irradVis * 0.25f, float3(1.0f, 0.08f, 0.08f), wire);
	}

	// Zero-irradiance dark-room probes keep true (0,0,0) interior with a faint 0.05 gray wireframe outline
	float maxIrrad = max(irradVis.r, max(irradVis.g, irradVis.b));
	if (maxIrrad < 0.002f)
	{
		return lerp(irradVis, float3(0.05f, 0.05f, 0.05f), wire);
	}

	return irradVis;
}

// Cubic B-spline sample of the coarse log-luminance level with 4 bilinear taps (Sigg & Hadwiger 2005).
float SampleLocalExposureBSpline(float2 uv)
{
	float w, h;
	g_TextureLocalExposureCoarse.GetDimensions(w, h);
	float2 size = float2(w, h);
	float2 p = uv * size - 0.5f;
	float2 i = floor(p);
	float2 f = p - i;
	float2 f2 = f * f;
	float2 f3 = f2 * f;
	float2 w0 = (-f3 + 3.0f * f2 - 3.0f * f + 1.0f) / 6.0f;
	float2 w1 = (3.0f * f3 - 6.0f * f2 + 4.0f) / 6.0f;
	float2 w2 = (-3.0f * f3 + 3.0f * f2 + 3.0f * f + 1.0f) / 6.0f;
	float2 w3 = f3 / 6.0f;
	float2 g0 = w0 + w1;
	float2 g1 = w2 + w3;
	float2 t0 = (i - 0.5f + w1 / g0) / size;
	float2 t1 = (i + 1.5f + w3 / g1) / size;
	return g0.y * (g0.x * g_TextureLocalExposureCoarse.SampleLevel(g_SamplerLinearClamp, float2(t0.x, t0.y), 0)
	             + g1.x * g_TextureLocalExposureCoarse.SampleLevel(g_SamplerLinearClamp, float2(t1.x, t0.y), 0))
	     + g1.y * (g0.x * g_TextureLocalExposureCoarse.SampleLevel(g_SamplerLinearClamp, float2(t0.x, t1.y), 0)
	             + g1.x * g_TextureLocalExposureCoarse.SampleLevel(g_SamplerLinearClamp, float2(t1.x, t1.y), 0));
}

float4 main(FullscreenVSOutput input) : SV_Target
{
	// Phase 3 Debug Views:
	//   0 = Final Lit + Tonemapped
	//   1 = BaseColor / Albedo Clay Override (0.8 gray, shaded & tonemapped)
	//   2 = Raw SSAO Buffer (R8 grayscale)
	//   3 = Raw DDGI Diffuse Irradiance Only
	//   4 = DDGI Probe Debug Spheres (octahedral irradiance & Chebyshev moments; red = trapped)
	//   5 = White Furnace Error Heatmap (abs(pixel - 1.0) * 10.0)
	//   6..11 = Legacy diagnostic buffers
	if (g_Post.debugView == 2u) // Raw SSAO Buffer
	{
		float ssao = g_TextureSSAO.SampleLevel(g_SamplerPointClamp, input.texcoord, 0).r;
		return float4(ssao, ssao, ssao, 1.0f);
	}
	if (g_Post.debugView == 3u) // Raw DDGI Diffuse Irradiance Only
	{
		float depthZ = g_TextureDepth.SampleLevel(g_SamplerPointClamp, input.texcoord, 0).r;
		if (depthZ <= 1e-6f)
		{
			return float4(0.0f, 0.0f, 0.0f, 1.0f);
		}
		float2 ndcXY = input.texcoord * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f);
		float4 worldH = mul(float4(ndcXY, depthZ, 1.0f), g_View.invViewProjMatrix);
		float3 worldPos = worldH.xyz / max(abs(worldH.w), 1e-6f);
		float3 N = normalize(g_TextureNormalRoughness.SampleLevel(g_SamplerPointClamp, input.texcoord, 0).xyz * 2.0f - 1.0f);
		float3 V = normalize(g_View.cameraPosition - worldPos);
		float blendW = 0.0f;
		float3 ddgi = ddgiSampleVolume(
			g_TextureDDGIRadiance,
			g_TextureDDGIDepth,
			g_DDGIProbeOffsets,
			g_SamplerLinearClamp,
			g_DDGI,
			worldPos,
			N,
			V,
			blendW);
		ddgi *= max(g_DDGI.ddgiParams.z, 0.0f) * blendW;
		return float4(LinearToSRGBExact(TonemapACES(ddgi)), 1.0f);
	}
	if (g_Post.debugView == 4u) // DDGI Probe Debug Spheres
	{
		float3 hdrBg = g_TextureHDR.SampleLevel(g_SamplerPointClamp, input.texcoord, 0).rgb;
		return float4(RenderDDGIProbeDebugSpheres(input.texcoord, hdrBg), 1.0f);
	}
	if (g_Post.debugView == 5u) // White Furnace Error Heatmap: abs(pixel - 1.0) * 10.0
	{
		float3 hdrVal = g_TextureHDR.SampleLevel(g_SamplerPointClamp, input.texcoord, 0).rgb;
		float3 errScaled = abs(hdrVal - float3(1.0f, 1.0f, 1.0f)) * 10.0f;
		float errMag = saturate(max(errScaled.r, max(errScaled.g, errScaled.b)));
		float3 heat = (errMag < 0.25f)
			? lerp(float3(0.02f, 0.10f, 0.35f), float3(0.05f, 0.85f, 0.35f), errMag * 4.0f)
			: ((errMag < 0.55f)
				? lerp(float3(0.05f, 0.85f, 0.35f), float3(1.0f, 0.90f, 0.0f), (errMag - 0.25f) / 0.30f)
				: lerp(float3(1.0f, 0.90f, 0.0f), float3(1.0f, 0.05f, 0.02f), (errMag - 0.55f) / 0.45f));
		return float4(heat, 1.0f);
	}
	if (g_Post.debugView == 6u) // Bloom only
	{
		float3 bloom = g_TextureBloom.SampleLevel(g_SamplerLinearClamp, input.texcoord, 0).rgb;
		return float4(bloom, 1.0f);
	}
	if (g_Post.debugView == 7u) // Shadow Map depth only
	{
		float sm = g_TextureShadowMap.SampleLevel(g_SamplerPointClamp, input.texcoord, 0).r;
		return float4(sm, sm, sm, 1.0f);
	}
	if (g_Post.debugView == 8u) // World Normals
	{
		float3 normals = g_TextureNormalRoughness.SampleLevel(g_SamplerPointClamp, input.texcoord, 0).rgb;
		return float4(normals, 1.0f);
	}
	if (g_Post.debugView == 9u) // Albedo
	{
		float3 albedo = g_TextureAlbedoMetallic.SampleLevel(g_SamplerPointClamp, input.texcoord, 0).rgb;
		return float4(albedo, 1.0f);
	}
	if (g_Post.debugView == 10u) // Metallic / Roughness
	{
		float4 nm = g_TextureNormalRoughness.SampleLevel(g_SamplerPointClamp, input.texcoord, 0);
		float4 am = g_TextureAlbedoMetallic.SampleLevel(g_SamplerPointClamp, input.texcoord, 0);
		return float4(0.0f, abs(nm.a), am.a, 1.0f);
	}
	if (g_Post.debugView == 11u) // Motion Vectors / SSR
	{
		float2 vel = g_TextureVelocity.SampleLevel(g_SamplerPointClamp, input.texcoord, 0).rg;
		return float4(saturate(abs(vel.x) * 50.0f), saturate(abs(vel.y) * 50.0f), saturate(length(vel) * 25.0f), 1.0f);
	}

	float3 hdr = g_TextureHDR.SampleLevel(g_SamplerPointClamp, input.texcoord, 0).rgb;

	// Composite bloom
	if (g_Post.bloomIntensity > 0.0001f)
	{
		float3 bloom = g_TextureBloom.SampleLevel(g_SamplerLinearClamp, input.texcoord, 0).rgb;
		hdr += bloom * g_Post.bloomIntensity * g_Post.bloomTint.rgb;
	}

	// Exposure (combine manual/EV compensation with GPU histogram adapted exposure when enabled)
	float autoExposure = 1.0f;
	if (g_Post.pad0 > 0.5f)
	{
		float adapted = g_AdaptedLuminance[1];
		if (adapted > 0.0001f)
		{
			autoExposure = clamp(adapted, 0.05f, 20.0f);
		}
	}
	float3 color = hdr * max(g_Post.exposure, 0.0001f) * autoExposure;

	// Local exposure: compress large-scale brightness differences (sunlit courtyard vs shaded arcade) toward
	// mid-grey while keeping each pixel's local contrast, like the eye's local adaptation.
	if (g_Post.localExposure.x > 0.001f)
	{
		// Base layer = 1/64-res log luminance, B-spline filtered so it is smooth (C2) and slides stably under
		// camera motion. (Switching per pixel to a finer level made the exposure field swim, seen as waves.)
		float exposureLog = log2(max(g_Post.exposure * autoExposure, 1e-4f));
		float baseLog = SampleLocalExposureBSpline(input.texcoord) + exposureLog;
		float pixelLog = log2(max(dot(color, float3(0.2126f, 0.7152f, 0.0722f)), 1e-6f));
		const float midGreyLog = -2.473931f; // log2(0.18)
		float targetLog = midGreyLog + (baseLog - midGreyLog) * (1.0f - g_Post.localExposure.x);
		float deltaLog = targetLog - baseLog;
		// Highlights are compressed gently so sunlight and sky keep their brightness. Shadows are lifted, but a pixel
		// much brighter than its surroundings (sky seen through a dark arch) is not, which prevents glowing halos.
		float aboveBase = max(pixelLog - baseLog, 0.0f) / max(g_Post.localExposure.y, 0.1f);
		deltaLog = (deltaLog < 0.0f) ? deltaLog * 0.35f : deltaLog * saturate(1.0f - aboveBase);
		color *= exp2(clamp(deltaLog, -2.0f, 3.0f));
	}

	// Color filter / White balance in linear HDR scene-referred space
	color *= g_Post.colorFilter.rgb;

	// Vignette (smooth optical falloff in linear space)
	if (g_Post.vignetteIntensity > 0.001f)
	{
		float2 uv = input.texcoord - 0.5f;
		float dist = length(uv);
		float inner = max(0.1f, 0.75f - g_Post.vignetteSmoothness * 0.5f);
		float outer = inner + max(g_Post.vignetteSmoothness * 0.5f, 0.1f);
		float vig = 1.0f - smoothstep(inner, outer, dist * (g_Post.vignetteIntensity + 0.5f));
		color *= saturate(vig);
	}

	// Tonemapper selection: 0=ACES, 1=Reinhard, 2=Linear/None, 3=AgX, 4=Neutral, 5=ReinhardJodie
	if (g_Post.tonemapper == 0u)
	{
		color = TonemapACES(color);
	}
	else if (g_Post.tonemapper == 1u)
	{
		color = TonemapReinhard(color);
	}
	else if (g_Post.tonemapper == 2u)
	{
		color = saturate(color);
	}
	else if (g_Post.tonemapper == 3u)
	{
		color = TonemapAgX(color);
	}
	else if (g_Post.tonemapper == 5u)
	{
		color = TonemapReinhardJodie(color);
	}
	else if (g_Post.tonemapper == 4u)
	{
		color = TonemapNeutral(color);
	}
	else
	{
		color = TonemapACES(color);
	}

	// Encode to perceptual display space honoring g_Post.gamma (exact IEC sRGB when gamma ~ 2.2)
	float targetGamma = max(g_Post.gamma, 0.1f);
	float3 display = (abs(targetGamma - 2.2f) < 0.01f)
		? LinearToSRGBExact(color)
		: pow(max(color, 0.0f), 1.0f / targetGamma);

	// Display-space Contrast (pivoted around perceptual 0.5 mid-gray)
	if (abs(g_Post.contrast - 1.0f) > 0.001f)
	{
		display = saturate((display - 0.5f) * g_Post.contrast + 0.5f);
	}

	// Display-space Saturation
	if (abs(g_Post.saturation - 1.0f) > 0.001f)
	{
		float luma = dot(display, float3(0.2126f, 0.7152f, 0.0722f));
		display = saturate(lerp(float3(luma, luma, luma), display, g_Post.saturation));
	}

	// 3D Color Grading LUT Sampling in display space (32x32x32)
	float3 lutUVW = display * ((32.0f - 1.0f) / 32.0f) + (0.5f / 32.0f);
	float3 lutColor = g_TextureColorLUT.SampleLevel(g_SamplerLinearClamp, lutUVW, 0.0f).rgb;
	if (any(lutColor > 0.0001f))
	{
		display = lutColor;
	}

	float3 srgb = display;

	// Triangular noise dither (±0.5 LSB) to eliminate banding in gradients
	float2 p = input.positionCS.xy;
	float r0 = frac(sin(dot(p, float2(12.9898f, 78.233f))) * 43758.5453f);
	float r1 = frac(sin(dot(p + 0.5f, float2(39.346f, 11.135f))) * 43758.5453f);
	float dither = (r0 + r1 - 1.0f) * (1.0f / 255.0f);
	srgb += dither;

	// Pack perceptual luma in alpha for single-pass FXAA
	float luma = dot(srgb, float3(0.299f, 0.587f, 0.114f));

	return float4(saturate(srgb), luma);
}
