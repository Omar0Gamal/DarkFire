#include "Surface.hlsli"
#include "Lighting.hlsli"
#include "Atmosphere.hlsli"

struct PSOutput
{
	float4 color           : SV_Target0;
	uint   entityId        : SV_Target1;
	float4 normalRoughness : SV_Target2;
	float4 albedoMetallic  : SV_Target3;
	float2 velocity        : SV_Target4;
};

PSOutput main(PSInput input, bool isFrontFace : SV_IsFrontFace)
{
	SurfaceData s = evaluateSurface(input, isFrontFace);

	float3 V = normalize(g_View.cameraPosition - input.positionWS);
	float2 screenUV = input.positionCS.xy * g_View.invViewportSize;
	float ssao = g_TextureSSAO.SampleLevel(g_SamplerLinearClamp, screenUV, 0).r;
	float ao = ssao * s.matAO;

	float3 clayAlbedo = s.albedo.rgb;
	float clayMetallic = s.metallic;
	float3 clayF0 = s.F0;
	float3 clayEmissive = s.emissive;
	if (uint(g_Pass.pad2.x + 0.5f) == 1u)
	{
		clayAlbedo = float3(0.8f, 0.8f, 0.8f);
		clayMetallic = 0.0f;
		clayF0 = float3(0.04f, 0.04f, 0.04f);
		clayEmissive = float3(0.0f, 0.0f, 0.0f);
	}

	float3 directLighting = evaluateDirectLighting(
		s.normalWS,
		V,
		input.positionWS,
		input.positionCS.xy,
		clayAlbedo,
		s.roughness,
		clayMetallic,
		clayF0,
		ao,
		0xFFFFFFFFu,
		-1.0f,
		input.tangentWS.xyz);

	PSOutput output;
	float3 litColor = applyAtmosphericFog(directLighting + clayEmissive, input.positionWS, g_View.cameraPosition, input.positionCS.xy);
	output.color = float4(litColor, s.albedo.a);
	output.entityId = input.entityId;
	output.normalRoughness = float4(s.normalWS * 0.5f + 0.5f, s.roughness);
	output.albedoMetallic = float4(clayAlbedo, clayMetallic);

	// Screen-space velocity vector (UV space: +X right, +Y down, pure object & camera motion without subpixel jitter)
	float2 curPosNDC = input.curPositionCS.xy / max(input.curPositionCS.w, 0.0001f);
	float2 prevPosNDC = input.prevPositionCS.xy / max(input.prevPositionCS.w, 0.0001f);
	output.velocity = (curPosNDC - prevPosNDC) * float2(0.5f, -0.5f) - (g_View.jitterOffset.xy - g_View.prevJitterOffset.xy);

	return output;
}
