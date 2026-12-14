// 4-Weight Compute GPU Skinning Shader
// Transforms rest-pose position, normal, and tangent by the bone palette

struct SkinnedVertexInput
{
    float3 position;
    float3 normal;
    float2 texcoord;
    float4 tangent;
    float4 weights;
    uint4  boneIndices;
};

struct SkinnedVertexOutput
{
    float3 position;
    float3 normal;
    float2 texcoord;
    float4 tangent;
    float4 color;
};

cbuffer SkinningConstants : register(b0)
{
    uint g_vertexCount;
    uint3 g_pad;
};

StructuredBuffer<SkinnedVertexInput>   g_inputVertices  : register(t0);
StructuredBuffer<float4x4>             g_boneMatrices   : register(t1);
RWStructuredBuffer<SkinnedVertexOutput> g_outputVertices : register(u0);

[numthreads(64, 1, 1)]
void main(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    uint vertexID = dispatchThreadID.x;
    if (vertexID >= g_vertexCount)
    {
        return;
    }

    SkinnedVertexInput vIn = g_inputVertices[vertexID];

    float4 weights = vIn.weights;
    uint4 indices  = vIn.boneIndices;

    // Normalize weights if needed
    float weightSum = weights.x + weights.y + weights.z + weights.w;
    if (weightSum > 1e-6f)
    {
        weights /= weightSum;
    }
    else
    {
        weights = float4(1.0f, 0.0f, 0.0f, 0.0f);
    }

    float3 skinnedPos = float3(0.0f, 0.0f, 0.0f);
    float3 skinnedNormal = float3(0.0f, 0.0f, 0.0f);
    float3 skinnedTangent = float3(0.0f, 0.0f, 0.0f);

    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        float w = weights[i];
        if (w > 1e-6f)
        {
            uint bIdx = indices[i];
            float4x4 m = g_boneMatrices[bIdx];

            // DirectX SimpleMath row-vector convention: v * M
            skinnedPos     += w * mul(float4(vIn.position, 1.0f), m).xyz;
            skinnedNormal  += w * mul(float4(vIn.normal, 0.0f), m).xyz;
            skinnedTangent += w * mul(float4(vIn.tangent.xyz, 0.0f), m).xyz;
        }
    }

    SkinnedVertexOutput vOut;
    vOut.position = skinnedPos;
    vOut.normal   = normalize(skinnedNormal);
    vOut.texcoord = vIn.texcoord;
    vOut.tangent  = float4(normalize(skinnedTangent), vIn.tangent.w);
    vOut.color    = float4(1.0f, 1.0f, 1.0f, 1.0f);

    g_outputVertices[vertexID] = vOut;
}
