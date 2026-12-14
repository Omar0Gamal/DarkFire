Texture2D g_Texture : register(t0);
SamplerState g_Sampler : register(s0);

struct UIPixelInput
{
	float4 position : SV_POSITION;
	float2 uv       : TEXCOORD0;
	float4 color    : COLOR0;
};

float4 main(UIPixelInput input) : SV_TARGET
{
	float4 texColor = g_Texture.Sample(g_Sampler, input.uv);
	return texColor * input.color;
}
