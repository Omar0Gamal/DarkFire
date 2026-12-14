// Local exposure, step 1: HDR scene colour -> log2 luminance at 1/4 resolution.
// Four bilinear taps at +/-1 source texel each average a 2x2 block, so every output texel is the
// log-average (geometric mean) of a 4x4 source block. Log space keeps bright sky texels from dominating.
Texture2D g_TextureSource : register(t0);
SamplerState g_SamplerLinearClamp : register(s1);

struct FullscreenVSOutput
{
	float4 positionCS : SV_Position;
	float2 texcoord   : TEXCOORD0;
};

float logLuma(float3 c)
{
	return log2(max(dot(c, float3(0.2126f, 0.7152f, 0.0722f)), 1e-6f));
}

float main(FullscreenVSOutput input) : SV_Target
{
	float w, h;
	g_TextureSource.GetDimensions(w, h);
	float2 ts = float2(1.0f / w, 1.0f / h);
	float2 uv = input.texcoord;
	float sum = logLuma(g_TextureSource.SampleLevel(g_SamplerLinearClamp, uv + float2(-ts.x, -ts.y), 0).rgb);
	sum += logLuma(g_TextureSource.SampleLevel(g_SamplerLinearClamp, uv + float2( ts.x, -ts.y), 0).rgb);
	sum += logLuma(g_TextureSource.SampleLevel(g_SamplerLinearClamp, uv + float2(-ts.x,  ts.y), 0).rgb);
	sum += logLuma(g_TextureSource.SampleLevel(g_SamplerLinearClamp, uv + float2( ts.x,  ts.y), 0).rgb);
	return sum * 0.25f;
}
