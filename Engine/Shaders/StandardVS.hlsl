#include "Common.hlsli"

struct GpuInstanceBufferData
{
	float4x4 world;
	float4x4 invWorld;
	uint entityId;
	float lodBlend;
	float2 pad;
};

StructuredBuffer<GpuInstanceBufferData> g_InstanceBuffer : register(t0);

PSInput main(VSInput input, uint instanceId : SV_InstanceID)
{
	PSInput output;

#ifdef DF_INSTANCING
	float4x4 world = input.instanceWorld;
	uint entityId = input.instanceEntityId;
	float3 r0 = world[0].xyz;
	float3 r1 = world[1].xyz;
	float3 r2 = world[2].xyz;
	float3x3 normalMatrix = float3x3(
		cross(r1, r2),
		cross(r2, r0),
		cross(r0, r1)
	);
#else
	float4x4 world;
	float4x4 invWorld;
	uint entityId;
	if (g_Object.useGpuInstanceBuffer != 0)
	{
		GpuInstanceBufferData inst = g_InstanceBuffer[g_Object.firstInstanceOffset + instanceId];
		world = inst.world;
		invWorld = inst.invWorld;
		entityId = inst.entityId;
	}
	else
	{
		world = g_Object.worldMatrix;
		invWorld = g_Object.invWorldMatrix;
		entityId = g_Object.entityId;
	}
	float3x3 normalMatrix = (float3x3)transpose(invWorld);
#endif

	float4 worldPos = mul(float4(input.position, 1.0f), world);
	output.positionWS = worldPos.xyz;
	output.positionCS = mul(worldPos, g_View.viewProjMatrix);

	output.normalWS = normalize(mul(input.normal, normalMatrix));
	output.tangentWS = float4(normalize(mul(input.tangent.xyz, (float3x3)world)), input.tangent.w);

	output.texcoord = input.texcoord * g_Material.tilingOffset.xy + g_Material.tilingOffset.zw;
	output.color = input.color;
	output.entityId = entityId;
	output.curPositionCS = output.positionCS;
	output.prevPositionCS = mul(worldPos, g_View.prevViewProjMatrix);

	return output;
}
