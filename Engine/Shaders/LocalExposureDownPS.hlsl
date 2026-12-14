// Local exposure, step 2: halve the log2-luminance pyramid (box filter via four bilinear taps).
Texture2D<float> g_TextureSource : register(t0);
SamplerState g_SamplerLinearClamp : register(s1);

struct FullscreenVSOutput
{
	float4 positionCS : SV_Position;
	float2 texcoord   : TEXCOORD0;
};

float main(FullscreenVSOutput input) : SV_Target
{
	float w, h;
	g_TextureSource.GetDimensions(w, h);
	float2 ts = float2(0.5f / w, 0.5f / h);
	float2 uv = input.texcoord;
	float sum = g_TextureSource.SampleLevel(g_SamplerLinearClamp, uv + float2(-ts.x, -ts.y), 0);
	sum += g_TextureSource.SampleLevel(g_SamplerLinearClamp, uv + float2( ts.x, -ts.y), 0);
	sum += g_TextureSource.SampleLevel(g_SamplerLinearClamp, uv + float2(-ts.x,  ts.y), 0);
	sum += g_TextureSource.SampleLevel(g_SamplerLinearClamp, uv + float2( ts.x,  ts.y), 0);
	return sum * 0.25f;
}
