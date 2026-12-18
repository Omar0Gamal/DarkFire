#include "Common.hlsli"

cbuffer CBSSAOBuffer : register(b5)
{
	CBSSAO g_SSAO;
};

struct FullscreenVSOutput
{
	float4 positionCS : SV_Position;
	float2 texcoord   : TEXCOORD0;
};

float3 GetViewPos(float2 uv, float depth)
{
	float4 clip = float4(uv.x * 2.0f - 1.0f, (1.0f - uv.y) * 2.0f - 1.0f, depth, 1.0f);
	float4 viewH = mul(clip, g_View.invProjMatrix);
	return viewH.xyz / viewH.w;
}

// Interleaved gradient noise (Jimenez 2014): decorrelates slice angles and step offsets between neighbouring
// pixels so the bilateral blur averages them into a smooth result.
float InterleavedGradientNoise(float2 pixel)
{
	return frac(52.9829189f * frac(dot(pixel, float2(0.06711056f, 0.00583715f))));
}

// Integral of cos(theta - n) * |sin(theta)| over [n, h] for one side of a GTAO slice (Jimenez et al. 2016).
float GTAO_IntegrateArc(float h, float n)
{
	return 0.25f * (-cos(2.0f * h - n) + cos(n) + 2.0f * h * sin(n));
}

float4 main(FullscreenVSOutput input) : SV_Target
{
	float depth = g_TextureDepth.SampleLevel(g_SamplerPointClamp, input.texcoord, 0).r;
	// Far plane / sky in reversed-Z is depth ~ 0.0
	if (depth <= 0.00001f)
	{
		return float4(1.0f, 1.0f, 1.0f, 1.0f);
	}

	float3 viewPos = GetViewPos(input.texcoord, depth);

	// Prefer G-Buffer world-space normal transformed to view space to avoid depth-derivative seam artifacts;
	// fall back to best-of-4 depth derivatives only when G-Buffer normal texture is unbound (Forward prepass).
	float4 nrSample = g_TextureNormalRoughness.SampleLevel(g_SamplerPointClamp, input.texcoord, 0);
	float3 normalVS;
	if (dot(nrSample, nrSample) > 1e-6f)
	{
		float3 normalWS = normalize(nrSample.xyz * 2.0f - 1.0f);
		normalVS = normalize(mul(normalWS, (float3x3)g_View.viewMatrix));
	}
	else
	{
		float2 texel = g_SSAO.invResolution;
		float depthL = g_TextureDepth.SampleLevel(g_SamplerPointClamp, input.texcoord + float2(-texel.x, 0.0f), 0).r;
		float depthR = g_TextureDepth.SampleLevel(g_SamplerPointClamp, input.texcoord + float2( texel.x, 0.0f), 0).r;
		float depthT = g_TextureDepth.SampleLevel(g_SamplerPointClamp, input.texcoord + float2(0.0f, -texel.y), 0).r;
		float depthB = g_TextureDepth.SampleLevel(g_SamplerPointClamp, input.texcoord + float2(0.0f,  texel.y), 0).r;

		float3 vL = GetViewPos(input.texcoord + float2(-texel.x, 0.0f), depthL);
		float3 vR = GetViewPos(input.texcoord + float2( texel.x, 0.0f), depthR);
		float3 vT = GetViewPos(input.texcoord + float2(0.0f, -texel.y), depthT);
		float3 vB = GetViewPos(input.texcoord + float2(0.0f,  texel.y), depthB);

		float3 dX1 = vR - viewPos;
		float3 dX0 = viewPos - vL;
		float3 dY0 = viewPos - vT;
		float3 dY1 = vB - viewPos;
		bool validL = (input.texcoord.x - texel.x) >= 0.0f;
		bool validR = (input.texcoord.x + texel.x) <= 1.0f;
		bool validT = (input.texcoord.y - texel.y) >= 0.0f;
		bool validB = (input.texcoord.y + texel.y) <= 1.0f;
		float3 dX = (!validL) ? dX1 : ((!validR) ? dX0 : (abs(dX1.z) < abs(dX0.z) ? dX1 : dX0));
		float3 dY = (!validT) ? dY1 : ((!validB) ? dY0 : (abs(dY1.z) < abs(dY0.z) ? dY1 : dY0));
		float3 crossN = cross(dX, dY);
		float lenN = length(crossN);
		normalVS = lenN > 1e-10f ? (crossN / lenN) : float3(0.0f, 0.0f, -1.0f);
	}

	if (dot(normalVS, -viewPos) < 0.0f)
	{
		normalVS = -normalVS;
	}

	// Ground-truth ambient occlusion (Jimenez et al. 2016, XeGTAO formulation): for each screen-space slice find the
	// highest unoccluded horizon on both sides, then integrate the cosine-weighted visible arc analytically. Each
	// slice is normalised by its own unoccluded integral, so open flat surfaces are exactly 1 at any slice count.
	float worldRadius = max(g_SSAO.radius, 0.10f);
	float3 viewVec = normalize(-viewPos);
	float viewZ = max(viewPos.z, 1e-3f);
	float radiusPixels = worldRadius * g_View.projMatrix._11 * 0.5f / (g_SSAO.invResolution.x * viewZ);
	if (radiusPixels < 1.0f)
	{
		return float4(1.0f, 1.0f, 1.0f, 1.0f);
	}

	// Occluders fade out over the outer 60% of the radius so distant geometry never darkens (no halos).
	const float falloffRange = 0.6f * worldRadius;
	const float falloffMul = -1.0f / falloffRange;
	const float falloffAdd = (worldRadius - falloffRange) / falloffRange + 1.0f;
	const float minStep = 1.3f / radiusPixels; // skip the centre pixel itself

	uint stepCount = clamp(g_SSAO.sampleCount / 4u, 2u, 8u);
	const uint sliceCount = 2u;
	// The noise is offset by a different irrational step each frame (R2 sequence), so SSAOTemporalPS averages
	// new slice angles and step offsets every frame instead of re-sampling the same ones.
	float frame = float(g_SSAO.frameIndex % 1024u);
	float noiseSlice = frac(InterleavedGradientNoise(input.positionCS.xy) + frame * 0.7548776662f);
	float noiseStep = frac(InterleavedGradientNoise(input.positionCS.yx + 17.0f) + frame * 0.5698402910f);

	float visible = 0.0f;
	float unoccluded = 0.0f;
	[unroll]
	for (uint slice = 0u; slice < sliceCount; ++slice)
	{
		float phi = (float(slice) + noiseSlice) * (PI / float(sliceCount));
		float3 dirVS = float3(cos(phi), sin(phi), 0.0f);
		float2 omegaUV = float2(dirVS.x, -dirVS.y) * radiusPixels * g_SSAO.invResolution; // screen y points down

		float3 orthoDir = dirVS - dot(dirVS, viewVec) * viewVec;
		float3 axis = normalize(cross(orthoDir, viewVec));
		float3 projN = normalVS - axis * dot(normalVS, axis);
		float projNLen = length(projN);
		if (projNLen < 1e-4f) continue;
		float cosN = saturate(dot(projN, viewVec) / projNLen);
		float n = sign(dot(orthoDir, projN)) * acos(cosN);

		float lowCos0 = cos(n + 0.5f * PI);
		float lowCos1 = cos(n - 0.5f * PI);
		float horizonCos0 = lowCos0;
		float horizonCos1 = lowCos1;

		[loop]
		for (uint step = 0u; step < stepCount; ++step)
		{
			float t = (float(step) + noiseStep) / float(stepCount);
			t = t * t + minStep; // denser near the pixel, where occlusion matters most
			float2 offset = omegaUV * t;

			float2 uv0 = input.texcoord + offset;
			float2 uv1 = input.texcoord - offset;
			float d0 = g_TextureDepth.SampleLevel(g_SamplerPointClamp, uv0, 0).r;
			float d1 = g_TextureDepth.SampleLevel(g_SamplerPointClamp, uv1, 0).r;
			bool in0 = all(uv0 >= 0.0f) && all(uv0 <= 1.0f) && d0 > 0.00001f;
			bool in1 = all(uv1 >= 0.0f) && all(uv1 <= 1.0f) && d1 > 0.00001f;

			if (in0)
			{
				float3 delta = GetViewPos(uv0, d0) - viewPos;
				float dist = length(delta);
				float weight = saturate(dist * falloffMul + falloffAdd);
				float shc = lerp(lowCos0, dot(delta / max(dist, 1e-5f), viewVec), weight);
				horizonCos0 = max(horizonCos0, shc);
			}
			if (in1)
			{
				float3 delta = GetViewPos(uv1, d1) - viewPos;
				float dist = length(delta);
				float weight = saturate(dist * falloffMul + falloffAdd);
				float shc = lerp(lowCos1, dot(delta / max(dist, 1e-5f), viewVec), weight);
				horizonCos1 = max(horizonCos1, shc);
			}
		}

		// Depth-bias the horizons slightly so self-occlusion from depth quantisation never shows on flat surfaces.
		float biasCos = clamp(g_SSAO.bias, 0.0f, 0.1f);
		horizonCos0 = max(lowCos0, horizonCos0 - biasCos);
		horizonCos1 = max(lowCos1, horizonCos1 - biasCos);

		float h0 = -acos(clamp(horizonCos1, -1.0f, 1.0f));
		float h1 = acos(clamp(horizonCos0, -1.0f, 1.0f));
		h0 = n + clamp(h0 - n, -0.5f * PI, 0.5f * PI);
		h1 = n + clamp(h1 - n, -0.5f * PI, 0.5f * PI);
		float open0 = n - 0.5f * PI;
		float open1 = n + 0.5f * PI;
		visible += projNLen * (GTAO_IntegrateArc(h0, n) + GTAO_IntegrateArc(h1, n));
		unoccluded += projNLen * (GTAO_IntegrateArc(open0, n) + GTAO_IntegrateArc(open1, n));
	}

	float gtao = (unoccluded > 1e-5f) ? saturate(visible / unoccluded) : 1.0f;
	float visibility = saturate(1.0f - (1.0f - gtao) * g_SSAO.intensity);
	float ao = pow(visibility, max(g_SSAO.power, 0.1f));

	return float4(ao, ao, ao, 1.0f);
}
