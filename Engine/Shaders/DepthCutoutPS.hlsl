#include "Common.hlsli"

void main(PSInput input)
{
	float mipLevel = g_TextureAlbedo.CalculateLevelOfDetail(g_SamplerAnisoWrap, input.texcoord);
	float alpha = g_TextureAlbedo.SampleBias(g_SamplerAnisoWrap, input.texcoord, -0.35f).a * g_Material.baseColorFactor.a;
	alpha *= (1.0f + clamp(mipLevel, 0.0f, 4.0f) * 0.22f);
	clip(alpha - min(g_Material.alphaCutoff, 0.35f));
}
