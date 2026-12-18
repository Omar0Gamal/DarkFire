// DarkFire Engine - ConvolveIBLCS.hlsl
// Equirect environment convolution (cs_5_0), one output mip per dispatch:
//   mode 0: GGX prefilter for split-sum specular (N = V = R), roughness from the constant buffer
//   mode 1: cosine-weighted irradiance, stored as average incoming radiance (E / pi), for diffuse
// Both use filtered importance sampling (source mip chosen from the sample's solid angle), so bright sources
// such as the sun are integrated without fireflies and without clamping their energy away.

Texture2D<float4> g_InputEnv      : register(t0);
SamplerState      g_LinearSampler : register(s0);

cbuffer CBConvolve : register(b0)
{
	uint2 outputDims;
	float roughness;
	uint  mode;
};

RWTexture2D<float4> g_OutputMip   : register(u0);

static const float PI = 3.14159265358979323846f;
static const float TWO_PI = 6.28318530717958647692f;

float RadicalInverse_VdC(uint bits)
{
	bits = (bits << 16u) | (bits >> 16u);
	bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
	bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
	bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
	bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
	return float(bits) * 2.3283064365386963e-10f; // / 0x100000000
}

float2 Hammersley(uint i, uint N)
{
	return float2(float(i) / float(N), RadicalInverse_VdC(i));
}

float3 ImportanceSampleGGX(float2 Xi, float3 N, float rough)
{
	float a = rough * rough;
	float phi = TWO_PI * Xi.x;
	float cosTheta = sqrt(saturate((1.0f - Xi.y) / (1.0f + (a * a - 1.0f) * Xi.y)));
	float sinTheta = sqrt(saturate(1.0f - cosTheta * cosTheta));

	float3 H;
	H.x = cos(phi) * sinTheta;
	H.y = sin(phi) * sinTheta;
	H.z = cosTheta;

	float3 up = abs(N.z) < 0.999f ? float3(0.0f, 0.0f, 1.0f) : float3(1.0f, 0.0f, 0.0f);
	float3 tangent = normalize(cross(up, N));
	float3 bitangent = cross(N, tangent);

	return normalize(tangent * H.x + bitangent * H.y + N * H.z);
}

float2 DirToEquirectUV(float3 dir)
{
	float phi = atan2(dir.z, dir.x);
	float theta = asin(clamp(dir.y, -1.0f, 1.0f));
	return float2(phi * (0.5f / PI) + 0.5f, 0.5f - theta / PI);
}

float3 EquirectUVToDir(float2 uv)
{
	float phi = (uv.x - 0.5f) * TWO_PI;
	float theta = (0.5f - uv.y) * PI;
	float cosTheta = cos(theta);
	return float3(cosTheta * cos(phi), sin(theta), cosTheta * sin(phi));
}

// Cosine-weighted hemisphere integral of the environment around N, divided by pi: the average incoming
// radiance that Lighting.hlsli multiplies by albedo (no extra 1/pi there).
float3 convolveIrradiance(float3 N, float srcW, float srcH, float maxSrcMip)
{
	float3 up = abs(N.y) < 0.999f ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f);
	float3 tangent = normalize(cross(up, N));
	float3 bitangent = cross(N, tangent);

	const uint kNumSamples = 2048u;
	float3 sum = float3(0.0f, 0.0f, 0.0f);
	for (uint i = 0u; i < kNumSamples; ++i)
	{
		float2 Xi = Hammersley(i, kNumSamples);
		float phi = TWO_PI * Xi.x;
		float cosTheta = sqrt(1.0f - Xi.y);
		float sinTheta = sqrt(Xi.y);
		float3 L = tangent * (cos(phi) * sinTheta) + bitangent * (sin(phi) * sinTheta) + N * cosTheta;

		// pdf = cos / pi; pick the source mip whose texel solid angle matches the sample's.
		float pdf = max(cosTheta / PI, 1e-4f);
		float saSample = 1.0f / (float(kNumSamples) * pdf);
		float cosLat = max(sqrt(max(1.0f - L.y * L.y, 0.0f)), 0.08f);
		float saTexel = (TWO_PI / max(srcW, 1.0f)) * (PI / max(srcH, 1.0f)) * cosLat;
		float mipLevel = clamp(0.5f * log2(max(saSample / max(saTexel, 1e-9f), 1.0f)) + 1.0f, 0.0f, maxSrcMip);
		sum += g_InputEnv.SampleLevel(g_LinearSampler, DirToEquirectUV(L), mipLevel).rgb;
	}
	// Monte Carlo estimate of (1/pi) * integral(L cos) with cosine sampling is the plain sample mean.
	return sum / float(kNumSamples);
}

[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadId : SV_DispatchThreadID)
{
	if (dispatchThreadId.x >= outputDims.x || dispatchThreadId.y >= outputDims.y)
	{
		return;
	}

	float2 uv = (float2(dispatchThreadId.xy) + 0.5f) / float2(outputDims);
	float3 N = normalize(EquirectUVToDir(uv));

	float srcW = float(outputDims.x);
	float srcH = float(outputDims.y);
	uint srcMips = 1u;
	g_InputEnv.GetDimensions(0, srcW, srcH, srcMips);
	float maxSrcMip = max(float(srcMips) - 1.0f, 0.0f);

	if (mode == 1u)
	{
		g_OutputMip[dispatchThreadId.xy] = float4(convolveIrradiance(N, srcW, srcH, maxSrcMip), 1.0f);
		return;
	}

	// Mirror reflection: resample the source at the mip that matches the output texel size.
	if (roughness < 0.005f)
	{
		float srcMip = clamp(log2(max(srcW / float(outputDims.x), 1.0f)), 0.0f, maxSrcMip);
		g_OutputMip[dispatchThreadId.xy] = float4(g_InputEnv.SampleLevel(g_LinearSampler, uv, srcMip).rgb, 1.0f);
		return;
	}

	float3 R = N;
	float3 V = R;

	float3 prefilteredColor = float3(0.0f, 0.0f, 0.0f);
	float totalWeight = 0.0f;

	float a = roughness * roughness;
	float a2 = a * a;

	const uint kNumSamples = 512u;
	for (uint i = 0u; i < kNumSamples; ++i)
	{
		float2 Xi = Hammersley(i, kNumSamples);
		float3 H = ImportanceSampleGGX(Xi, N, roughness);
		float3 L = normalize(2.0f * dot(V, H) * H - V);

		float NdotL = max(dot(N, L), 0.0f);
		if (NdotL > 0.0f)
		{
			float NdotH = max(dot(N, H), 0.0f);
			float denom = (NdotH * NdotH) * (a2 - 1.0f) + 1.0f;
			float D = a2 / max(PI * denom * denom, 1e-6f);
			float pdf = max(D * 0.25f, 1e-6f);
			float saSample = 1.0f / (float(kNumSamples) * pdf);
			float cosLat = max(sqrt(max(1.0f - L.y * L.y, 0.0f)), 0.08f);
			float saTexel = (TWO_PI / max(srcW, 1.0f)) * (PI / max(srcH, 1.0f)) * cosLat;
			float mipLevel = clamp(0.5f * log2(max(saSample / max(saTexel, 1e-9f), 1.0f)), 0.0f, maxSrcMip);

			float2 sampleUV = DirToEquirectUV(L);
			float3 envSample = g_InputEnv.SampleLevel(g_LinearSampler, sampleUV, mipLevel).rgb;
			prefilteredColor += envSample * NdotL;
			totalWeight += NdotL;
		}
	}

	prefilteredColor = (totalWeight > 0.0f) ? (prefilteredColor / totalWeight) : g_InputEnv.SampleLevel(g_LinearSampler, uv, 0).rgb;
	g_OutputMip[dispatchThreadId.xy] = float4(prefilteredColor, 1.0f);
}
