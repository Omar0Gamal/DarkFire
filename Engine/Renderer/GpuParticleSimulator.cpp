#include "Engine/Renderer/GpuParticleSimulator.h"
#include "Engine/Core/Profiling/Profiler.h"
#include <algorithm>
#include <cmath>

namespace Core::Renderer
{
	GpuParticleSimulator::GpuParticleSimulator(RHI::IRHIDevice& device, ShaderLibrary& shaderLib, uint32_t maxParticles)
		: m_device(device)
		, m_shaderLib(shaderLib)
		, m_maxParticles(maxParticles)
	{
		m_cpuParticles.resize(m_maxParticles);
	}

	Vector3 GpuParticleSimulator::evaluateCurlNoise3D(const Vector3& pos, float time) noexcept
	{
		// Divergence-free analytical 3D curl of potential field A(x, y, z, t)
		constexpr float k = 0.5f;
		const float x = pos.x * k;
		const float y = pos.y * k;
		const float z = pos.z * k;
		const float t = time * 0.5f;

		// Vector field v = curl(A):
		// vx = dAz/dy - dAy/dz
		// vy = dAx/dz - dAz/dx
		// vz = dAy/dx - dAx/dy
		const float vx = -k * std::sin(y - t) - k * std::cos(z + t);
		const float vy = -k * std::sin(z - t) - k * std::cos(x + t);
		const float vz = -k * std::sin(x - t) - k * std::cos(y + t);

		return Vector3(vx, vy, vz);
	}

	Vector3 GpuParticleSimulator::computeDepthCollisionReflection(const Vector3& velocity, const Vector3& surfaceNormal,
		float restitution) noexcept
	{
		// v_rebound = eta * (v - 2 * (v . n) * n)
		const float vDotN = velocity.Dot(surfaceNormal);
		if (vDotN < 0.0f)
		{
			return (velocity - 2.0f * vDotN * surfaceNormal) * restitution;
		}
		return velocity;
	}

	void GpuParticleSimulator::generateRibbonStrip(std::span<const Vector3> trailPoints, const Vector3& cameraPos,
		float width, std::vector<RibbonVertex>& outVertices, std::vector<uint32_t>& outIndices)
	{
		const size_t pointCount = trailPoints.size();
		if (pointCount < 2)
		{
			outVertices.clear();
			outIndices.clear();
			return;
		}

		const size_t vertexCount = pointCount * 2;
		const size_t indexCount = (pointCount - 1) * 6;

		if (outVertices.size() < vertexCount)
		{
			outVertices.resize(vertexCount);
		}
		if (outIndices.size() < indexCount)
		{
			outIndices.resize(indexCount);
		}

		const float halfWidth = width * 0.5f;

		for (size_t i = 0; i < pointCount; ++i)
		{
			Vector3 tangent;
			if (i == 0)
			{
				tangent = trailPoints[1] - trailPoints[0];
			}
			else if (i + 1 == pointCount)
			{
				tangent = trailPoints[i] - trailPoints[i - 1];
			}
			else
			{
				tangent = trailPoints[i + 1] - trailPoints[i - 1];
			}

			if (tangent.LengthSquared() > 1e-6f)
			{
				tangent.Normalize();
			}
			else
			{
				tangent = Vector3(0.0f, 0.0f, 1.0f);
			}

			Vector3 toCam = cameraPos - trailPoints[i];
			if (toCam.LengthSquared() > 1e-6f)
			{
				toCam.Normalize();
			}
			else
			{
				toCam = Vector3(0.0f, 1.0f, 0.0f);
			}

			Vector3 side = tangent.Cross(toCam);
			if (side.LengthSquared() > 1e-6f)
			{
				side.Normalize();
			}
			else
			{
				side = Vector3(1.0f, 0.0f, 0.0f);
			}

			const Vector3 normal = side.Cross(tangent);
			const float vCoord = (pointCount > 1) ? (static_cast<float>(i) / static_cast<float>(pointCount - 1)) : 0.0f;

			// Left vertex
			RibbonVertex& vLeft = outVertices[i * 2];
			vLeft.position = trailPoints[i] - side * halfWidth;
			vLeft.texcoord = Vector2(0.0f, vCoord);
			vLeft.color = Vector4(1.0f, 1.0f, 1.0f, 1.0f - vCoord * 0.5f);
			vLeft.normal = normal;

			// Right vertex
			RibbonVertex& vRight = outVertices[i * 2 + 1];
			vRight.position = trailPoints[i] + side * halfWidth;
			vRight.texcoord = Vector2(1.0f, vCoord);
			vRight.color = Vector4(1.0f, 1.0f, 1.0f, 1.0f - vCoord * 0.5f);
			vRight.normal = normal;
		}

		// Connect quads into indices
		size_t idx = 0;
		for (size_t i = 0; i + 1 < pointCount; ++i)
		{
			const uint32_t i0 = static_cast<uint32_t>(i * 2);
			const uint32_t i1 = static_cast<uint32_t>(i * 2 + 1);
			const uint32_t i2 = static_cast<uint32_t>((i + 1) * 2);
			const uint32_t i3 = static_cast<uint32_t>((i + 1) * 2 + 1);

			// First triangle
			outIndices[idx++] = i0;
			outIndices[idx++] = i1;
			outIndices[idx++] = i2;

			// Second triangle
			outIndices[idx++] = i1;
			outIndices[idx++] = i3;
			outIndices[idx++] = i2;
		}
	}

	void GpuParticleSimulator::simulateStepCPU(float dt, const GpuParticleParams& params)
	{
		DF_PROFILE_SCOPE("GpuParticleSimulator::simulateStepCPU");
		m_timeAccumulator += dt;

		// 1. Particle emission into pre-allocated buffer
		m_emitAccumulator += params.emissionRate * dt;
		const uint32_t toEmit = static_cast<uint32_t>(m_emitAccumulator);
		m_emitAccumulator -= static_cast<float>(toEmit);

		for (uint32_t e = 0; e < toEmit && m_activeParticleCount < m_maxParticles; ++e)
		{
			const uint32_t idx = m_activeParticleCount++;
			auto& p = m_cpuParticles[idx];
			p.position = params.emitOrigin;
			p.age = 0.0f;
			p.lifetime = (params.lifetime > 1e-4f) ? params.lifetime : 1.0f;

			// Simple spread around emission velocity
			const float spreadAngle = static_cast<float>(e % 8) * (DirectX::XM_2PI / 8.0f);
			const Vector3 spreadOffset(std::cos(spreadAngle) * params.emitSpread, 0.0f,
				std::sin(spreadAngle) * params.emitSpread);
			p.velocity = params.emitVelocity + spreadOffset;
			p.color = params.startColor;
			p.size = params.particleSize;
			p.rotation = 0.0f;
		}

		// 2. Particle simulation and integration
		for (uint32_t i = 0; i < m_activeParticleCount; ++i)
		{
			auto& p = m_cpuParticles[i];
			p.age += dt;

			if (p.age >= p.lifetime)
			{
				// Swap with last active particle (no allocations)
				m_cpuParticles[i] = m_cpuParticles[m_activeParticleCount - 1];
				--m_activeParticleCount;
				--i;
				continue;
			}

			const float t = p.age / p.lifetime;

			// Curl noise turbulence
			const Vector3 curl = evaluateCurlNoise3D(p.position, m_timeAccumulator) * params.curlNoiseStrength;

			// Velocity integration
			p.velocity += (params.gravity + curl) * dt;
			p.position += p.velocity * dt;

			// Depth / ground reflection check
			if (params.enableDepthCollision && p.position.y < 0.0f)
			{
				p.position.y = 0.0f;
				p.velocity = computeDepthCollisionReflection(p.velocity, Vector3::Up, params.restitution);
			}

			// Color and size interpolation
			p.color = Vector4::Lerp(params.startColor, params.endColor, t);
			p.size = params.particleSize * (1.0f - t * 0.4f);
		}
	}

	std::span<const GpuParticleState> GpuParticleSimulator::getCpuParticles() const noexcept
	{
		return std::span<const GpuParticleState>(m_cpuParticles.data(), m_activeParticleCount);
	}

	void GpuParticleSimulator::simulate(RHI::IDeviceContext& context, float dt, const GpuParticleParams& params,
		std::shared_ptr<RHI::IGpuTexture> depthTexture, const Matrix4x4& viewProj, const Matrix4x4& invViewProj)
	{
		(void)context;
		(void)depthTexture;
		(void)viewProj;
		(void)invViewProj;
		simulateStepCPU(dt, params);
	}

	void GpuParticleSimulator::render(RHI::IDeviceContext& context, const Matrix4x4& viewProj)
	{
		(void)context;
		(void)viewProj;
	}
}
