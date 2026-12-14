// Compute Shader for GPU Particles with Scene Depth Collision and 3D Curl Noise

struct GpuParticle
{
    float3 position;
    float  age;
    float3 velocity;
    float  lifetime;
    float4 color;
    float  size;
    float  rotation;
    float2 pad;
};

cbuffer ParticleSimulationCB : register(b0)
{
    float4   g_gravity;           // xyz = gravity, w = dt
    float4   g_curlParams;        // x = strength, y = time, zw = unused
    float4   g_collisionParams;   // x = restitution, y = enableCollision, zw = unused
    float4x4 g_viewProj;
    float4x4 g_invViewProj;
    uint     g_maxParticles;
    uint3    g_pad;
};

RWStructuredBuffer<GpuParticle> g_particles    : register(u0);
Texture2D<float>                g_depthTexture : register(t0);
SamplerState                    g_depthSampler : register(s0);

float3 evaluateCurlNoise(float3 pos, float time)
{
    const float k = 0.5f;
    float x = pos.x * k;
    float y = pos.y * k;
    float z = pos.z * k;
    float t = time * 0.5f;

    float vx = -k * sin(y - t) - k * cos(z + t);
    float vy = -k * sin(z - t) - k * cos(x + t);
    float vz = -k * sin(x - t) - k * cos(y + t);

    return float3(vx, vy, vz);
}

[numthreads(64, 1, 1)]
void main(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    uint particleID = dispatchThreadID.x;
    if (particleID >= g_maxParticles)
    {
        return;
    }

    GpuParticle p = g_particles[particleID];

    if (p.age >= p.lifetime)
    {
        return;
    }

    float dt = g_gravity.w;
    p.age += dt;

    if (p.age >= p.lifetime)
    {
        p.size = 0.0f;
        g_particles[particleID] = p;
        return;
    }

    // Curl noise
    float3 curl = evaluateCurlNoise(p.position, g_curlParams.y) * g_curlParams.x;

    // Velocity and position integration
    p.velocity += (g_gravity.xyz + curl) * dt;
    p.position += p.velocity * dt;

    // Depth-buffer collision check
    if (g_collisionParams.y > 0.5f)
    {
        float4 clipPos = mul(float4(p.position, 1.0f), g_viewProj);
        if (clipPos.w > 0.001f)
        {
            float3 ndc = clipPos.xyz / clipPos.w;
            float2 uv = float2(ndc.x * 0.5f + 0.5f, -ndc.y * 0.5f + 0.5f);

            if (uv.x >= 0.0f && uv.x <= 1.0f && uv.y >= 0.0f && uv.y <= 1.0f)
            {
                float sceneDepth = g_depthTexture.SampleLevel(g_depthSampler, uv, 0);
                // In reversed-Z: near=1, far=0. If ndc.z < sceneDepth, particle is behind surface
                if (ndc.z < sceneDepth && ndc.z > 0.0f)
                {
                    // Bounce off ground normal (approximate up normal or gradient)
                    float3 normal = float3(0.0f, 1.0f, 0.0f);
                    float vDotN = dot(p.velocity, normal);
                    if (vDotN < 0.0f)
                    {
                        p.velocity = (p.velocity - 2.0f * vDotN * normal) * g_collisionParams.x;
                    }
                }
            }
        }
    }

    g_particles[particleID] = p;
}
