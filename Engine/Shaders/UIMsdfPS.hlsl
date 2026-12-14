Texture2D g_MsdfAtlas : register(t0);
SamplerState g_Sampler : register(s0);

cbuffer UIMsdfConstants : register(b1)
{
	float4 u_OutlineColor;
	float u_ScreenPxRange;
	float u_OutlineWidth;
	float2 u_Padding;
};

struct UIPixelInput
{
	float4 position : SV_POSITION;
	float2 uv       : TEXCOORD0;
	float4 color    : COLOR0;
};

float median(float r, float g, float b)
{
	return max(min(r, g), min(max(r, g), b));
}

float4 main(UIPixelInput input) : SV_TARGET
{
	float3 msd = g_MsdfAtlas.Sample(g_Sampler, input.uv).rgb;
	float sd = median(msd.r, msd.g, msd.b) - 0.5f;

	// Screen-space antialiased distance
	float2 unitRange = float2(u_ScreenPxRange, u_ScreenPxRange);
	float2 screenTexSize = float2(1.0f / max(1e-5f, fwidth(input.uv.x)), 1.0f / max(1e-5f, fwidth(input.uv.y)));
	float screenPxDistance = sd * dot(unitRange, 0.5f / screenTexSize);

	float textAlpha = clamp(screenPxDistance + 0.5f, 0.0f, 1.0f);
	float4 baseColor = float4(input.color.rgb, input.color.a * textAlpha);

	if (u_OutlineWidth > 0.0f)
	{
		float outlineAlpha = clamp(screenPxDistance + u_OutlineWidth + 0.5f, 0.0f, 1.0f);
		float4 outCol = float4(u_OutlineColor.rgb, u_OutlineColor.a * outlineAlpha);
		return lerp(outCol, baseColor, textAlpha);
	}

	return baseColor;
}
