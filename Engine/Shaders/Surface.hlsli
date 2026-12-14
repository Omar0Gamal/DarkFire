#ifndef DARKFIRE_SURFACE_HLSLI
#define DARKFIRE_SURFACE_HLSLI

#include "NormalMapping.hlsli"

struct SurfaceData
{
	float4 albedo;
	float3 normalWS;
	float  roughness;
	float  metallic;
	float  matOcclusion;
	float  matAO;
	float3 emissive;
	float3 F0;
};

SurfaceData evaluateSurface(PSInput input, bool isFrontFace)
{
	SurfaceData s;

	float2 uv = input.texcoord;
	float4 albedoTex;
	if (g_Material.alphaCutoff > 0.001f)
	{
		float mipLevel = g_TextureAlbedo.CalculateLevelOfDetail(g_SamplerAnisoWrap, uv);
		albedoTex = g_TextureAlbedo.SampleBias(g_SamplerAnisoWrap, uv, -0.35f);
		albedoTex.a *= (1.0f + clamp(mipLevel, 0.0f, 4.0f) * 0.22f);
	}
	else
	{
		albedoTex = g_TextureAlbedo.SampleBias(g_SamplerAnisoWrap, uv, -0.25f);
	}
	s.albedo = albedoTex * g_Material.baseColorFactor * input.color;

	if (g_Material.materialFlags & DF_MAT_FLAG_PROCEDURAL_CHECKER)
	{
		float2 p = input.positionWS.xz * g_Material.tilingOffset.xy + g_Material.tilingOffset.zw;
		float2 w = max(abs(ddx(p)) + abs(ddy(p)), 0.0001f);
		float2 i = 2.0f * (abs(frac((p - 0.5f * w) * 0.5f) - 0.5f) - abs(frac((p + 0.5f * w) * 0.5f) - 0.5f)) / w;
		float checker = 0.5f - 0.5f * i.x * i.y;
		float3 darkTile = float3(0.14f, 0.15f, 0.17f);
		float3 lightTile = float3(0.42f, 0.44f, 0.48f);
		s.albedo.rgb = lerp(darkTile, lightTile, checker) * g_Material.baseColorFactor.rgb * input.color.rgb;
	}

	// Mip-preserving alpha test so thin foliage and chains don't wink out across TAA jitter frames
	if (g_Material.alphaCutoff > 0.001f)
	{
		clip(s.albedo.a - min(g_Material.alphaCutoff, 0.35f));
	}

	// Bayer 4x4 Dithered LOD Cross-Fade (Decima Engine D2)
	if (abs(g_Object.lodBlend) > 0.001f)
	{
		static const float s_Bayer4x4[16] = {
			 0.0f/16.0f,  8.0f/16.0f,  2.0f/16.0f, 10.0f/16.0f,
			12.0f/16.0f,  4.0f/16.0f, 14.0f/16.0f,  6.0f/16.0f,
			 3.0f/16.0f, 11.0f/16.0f,  1.0f/16.0f,  9.0f/16.0f,
			15.0f/16.0f,  7.0f/16.0f, 13.0f/16.0f,  5.0f/16.0f
		};
		uint2 pix = uint2(input.positionCS.xy) & 3u;
		float bayer = s_Bayer4x4[pix.y * 4u + pix.x];
		if (g_Object.lodBlend > 0.0f && bayer > g_Object.lodBlend) clip(-1.0f);
		if (g_Object.lodBlend < 0.0f && bayer < -g_Object.lodBlend) clip(-1.0f);
	}

	float3 N = normalize(input.normalWS);
	float4 tangentWS = input.tangentWS;
	if (!isFrontFace && (g_Material.materialFlags & DF_MAT_FLAG_TWO_SIDED))
	{
		N = -N;
		tangentWS.w = -tangentWS.w;
	}

	if (length(tangentWS.xyz) > 0.1f)
	{
		N = computePerturbedNormal(N, tangentWS, uv);
	}

	// Micro-detail normal mapping with RNM (Reoriented Normal Mapping)
	if (g_Material.materialFlags & DF_MAT_FLAG_HAS_DETAIL_MAP)
	{
		float2 detailUV = uv * g_Material.detailTilingScale.xy;
		float4 detailSamp = g_TextureDetail.Sample(g_SamplerAnisoWrap, detailUV);
		float2 detailXY = detailSamp.xy * 2.0f - 1.0f;
		float detailZ = (detailSamp.z > 0.01f) ? (detailSamp.z * 2.0f - 1.0f) : sqrt(saturate(1.0f - dot(detailXY, detailXY)));
		float3 detailNormalMap = float3(detailXY, detailZ);
		if (g_Material.materialFlags & DF_MAT_FLAG_FLIP_NORMAL_Y)
		{
			detailNormalMap.y = -detailNormalMap.y;
		}
		detailNormalMap.xy *= g_Material.detailTilingScale.z;
		if (length(tangentWS.xyz) > 0.1f)
		{
			float3 T = normalize(tangentWS.xyz - dot(tangentWS.xyz, input.normalWS) * input.normalWS);
			float3 B = cross(input.normalWS, T) * tangentWS.w;
			float3x3 TBN = float3x3(T, B, input.normalWS);
			float3 detailWS = mul(float3(detailNormalMap.xy, 0.0f), TBN);
			N = normalize(N + detailWS);
		}
	}
	s.normalWS = N;

	float4 mrSample = g_TextureMetallicRoughness.Sample(g_SamplerAnisoWrap, uv);
	float metallic = 0.0f;
	float roughness = 0.5f;
	float matOcclusion = 1.0f;

	if (g_Material.materialFlags & DF_MAT_FLAG_MASK_MAP_PACKED)
	{
		metallic = clamp(mrSample.r * g_Material.metallicFactor, 0.0f, 1.0f);
		matOcclusion = mrSample.g;
		float smoothness = mrSample.a;
		roughness = clamp((1.0f - smoothness) * g_Material.roughnessFactor, 0.005f, 1.0f);
	}
	else if (g_Material.materialFlags & DF_MAT_FLAG_ORM_PACKED)
	{
		matOcclusion = mrSample.r;
		roughness = clamp(mrSample.g * g_Material.roughnessFactor, 0.005f, 1.0f);
		metallic = clamp(mrSample.b * g_Material.metallicFactor, 0.0f, 1.0f);
	}
	else
	{
		roughness = clamp(mrSample.g * g_Material.roughnessFactor, 0.005f, 1.0f);
		metallic = clamp(mrSample.b * g_Material.metallicFactor, 0.0f, 1.0f);
		if (g_Material.materialFlags & DF_MAT_FLAG_HAS_OCCLUSION_MAP)
		{
			matOcclusion = g_TextureOcclusion.Sample(g_SamplerAnisoWrap, uv).r;
		}
	}

	// Remap rough floor textures when scaled > 1.2 so low micro-roughness texels stay dry matte stone
	if (g_Material.roughnessFactor > 1.2f)
	{
		roughness = clamp(lerp(0.56f, 0.92f, mrSample.g), 0.56f, 0.92f);
	}

	// Specular anti-aliasing (Tokuyoshi & Kaplanyan 2019): widen the GGX lobe by the screen-space variance of the
	// shading normal, so bumps smaller than a pixel give a stable broader highlight instead of shimmering sparkles.
	// Only normal/detail-mapped surfaces need it; smooth meshes keep their exact lobe (mirror spheres stay mirrors).
	s.roughness = roughness;
	if (g_Material.materialFlags & (DF_MAT_FLAG_HAS_NORMAL_MAP | DF_MAT_FLAG_HAS_DETAIL_MAP))
	{
		float3 dNdx = ddx(N);
		float3 dNdy = ddy(N);
		float normalVariance = 0.25f * (dot(dNdx, dNdx) + dot(dNdy, dNdy));
		float kernelRoughness2 = min(2.0f * normalVariance, 0.18f);
		float alpha = roughness * roughness;
		s.roughness = sqrt(sqrt(saturate(alpha * alpha + kernelRoughness2)));
	}
	s.metallic = metallic;
	s.matOcclusion = matOcclusion;
	s.matAO = lerp(1.0f, matOcclusion, g_Material.occlusionStrength);

	float3 F0 = float3(0.04f, 0.04f, 0.04f);
	s.F0 = lerp(F0, s.albedo.rgb, s.metallic);

	float4 emissiveTex = (g_Material.materialFlags & DF_MAT_FLAG_HAS_EMISSIVE_MAP)
		? g_TextureEmissive.Sample(g_SamplerAnisoWrap, uv)
		: float4(1.0f, 1.0f, 1.0f, 1.0f);
	s.emissive = clamp(emissiveTex.rgb * g_Material.emissiveFactor.rgb * g_Material.emissiveFactor.a, 0.0f, 50.0f);

	return s;
}

#endif // DARKFIRE_SURFACE_HLSLI
