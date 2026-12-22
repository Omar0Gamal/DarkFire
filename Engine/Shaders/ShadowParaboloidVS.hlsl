#include "Common.hlsli"
#include "Shared/Bindings.h"

cbuffer CBParaboloidShadowBuffer : HLSL_REG_B(DF_SLOT_CB_PARABOLOID_SHADOW)
{
	CBParaboloidShadow g_Paraboloid;
};

struct GpuInstanceBufferData
{
	float4x4 world;
	float4x4 invWorld;
	uint entityId;
	float lodBlend;
	float2 pad;
};

// Shadow batches draw N instances with their worlds in t0 (same path as ShadowVS); using only g_Object.worldMatrix
// rasterized every instance at the first one's transform.
StructuredBuffer<GpuInstanceBufferData> g_InstanceBuffer : register(t0);

PSInput main(VSInput input, uint instanceId : SV_InstanceID)
{
	float4x4 world = g_Object.worldMatrix;
	uint entityId = g_Object.entityId;
	if (g_Object.useGpuInstanceBuffer != 0)
	{
		world = g_InstanceBuffer[g_Object.firstInstanceOffset + instanceId].world;
		entityId = g_InstanceBuffer[g_Object.firstInstanceOffset + instanceId].entityId;
	}
	float4 worldPos = mul(float4(input.position, 1.0f), world);
	float4 lightPos = mul(worldPos, g_Paraboloid.lightViewMatrix);

	float L = length(lightPos.xyz);
	float3 P = lightPos.xyz / max(L, 0.0001f);

	float zSign = g_Paraboloid.paraboloidParams.z; // +1.0 for front hemisphere, -1.0 for back hemisphere
	P.z *= zSign;

	// Paraboloid projection: (x / (z + 1), y / (z + 1))
	float2 proj = P.xy / max(P.z + 1.0f, 0.001f);
	float normDepth = (L - g_Paraboloid.paraboloidParams.x) / max(g_Paraboloid.paraboloidParams.y - g_Paraboloid.paraboloidParams.x, 0.001f);

	// Remap to atlas viewport sub-rect
	float2 atlasPos = proj * g_Paraboloid.atlasViewport.zw + g_Paraboloid.atlasViewport.xy;

	PSInput output;
	output.positionCS = float4(atlasPos, saturate(normDepth), 1.0f);
	output.positionWS = worldPos.xyz;
	output.normalWS = input.normal;
	output.texcoord = input.texcoord;
	output.tangentWS = float4(1.0f, 0.0f, 0.0f, 1.0f);
	output.color = float4(normDepth, 0.0f, 0.0f, 1.0f);
	output.entityId = entityId;
	output.curPositionCS = output.positionCS;
	output.prevPositionCS = output.positionCS;

	return output;
}
