cbuffer UIBatchConstants : register(b0)
{
	float2 u_ScreenSize;
	float2 u_Padding;
};

struct UIVertexInput
{
	float2 position : POSITION;
	float2 uv       : TEXCOORD0;
	float4 color    : COLOR0;
};

struct UIPixelInput
{
	float4 position : SV_POSITION;
	float2 uv       : TEXCOORD0;
	float4 color    : COLOR0;
};

UIPixelInput main(UIVertexInput input)
{
	UIPixelInput output;
	// Convert top-left pixel coordinates [0, ScreenSize] to NDC [-1, 1]
	float2 ndc;
	ndc.x = (input.position.x / u_ScreenSize.x) * 2.0f - 1.0f;
	ndc.y = 1.0f - (input.position.y / u_ScreenSize.y) * 2.0f;
	output.position = float4(ndc, 0.0f, 1.0f);
	output.uv = input.uv;
	output.color = input.color;
	return output;
}
