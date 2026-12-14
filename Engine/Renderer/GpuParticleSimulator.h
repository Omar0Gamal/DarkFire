#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/RHI/IRHI.h"
#include "Engine/Renderer/ShaderLibrary.h"
#include <span>
#include <vector>
#include <memory>
#include <cstdint>

namespace Core::Renderer
{
	struct DF_API GpuParticleParams
	{
		uint32_t maxParticles = 65536;
		float emissionRate = 1000.0f;
		float lifetime = 3.0f;
		Vector3 gravity{ 0.0f, -9.81f, 0.0f };
		float curlNoiseStrength = 1.5f;
		bool enableDepthCollision = true;
		float restitution = 0.4f;
		Vector3 emitOrigin{ 0.0f, 0.0f, 0.0f };
		Vector3 emitVelocity{ 0.0f, 5.0f, 0.0f };
		float emitSpread = 0.5f;
		float particleSize = 0.1f;
		Vector4 startColor{ 1.0f, 1.0f, 1.0f, 1.0f };
		Vector4 endColor{ 1.0f, 1.0f, 1.0f, 0.0f };
	};

	struct DF_API GpuParticleState
	{
		Vector3 position{ 0.0f, 0.0f, 0.0f };
		float age = 0.0f;
		Vector3 velocity{ 0.0f, 0.0f, 0.0f };
		float lifetime = 0.0f;
		Vector4 color{ 1.0f, 1.0f, 1.0f, 1.0f };
		float size = 0.1f;
		float rotation = 0.0f;
		float pad[2]{ 0.0f, 0.0f };
	};

	struct DF_API RibbonVertex
	{
		Vector3 position{ 0.0f, 0.0f, 0.0f };
		Vector2 texcoord{ 0.0f, 0.0f };
		Vector4 color{ 1.0f, 1.0f, 1.0f, 1.0f };
		Vector3 normal{ 0.0f, 1.0f, 0.0f };
	};

	class DF_API GpuParticleSimulator
	{
	public:
		GpuParticleSimulator(RHI::IRHIDevice& device, ShaderLibrary& shaderLib, uint32_t maxParticles = 65536);
		~GpuParticleSimulator() = default;

		void simulate(RHI::IDeviceContext& context, float dt, const GpuParticleParams& params,
			std::shared_ptr<RHI::IGpuTexture> depthTexture,
			const Matrix4x4& viewProj, const Matrix4x4& invViewProj);

		void render(RHI::IDeviceContext& context, const Matrix4x4& viewProj);

		// CPU reference and hybrid simulation methods for testing and zero-heap execution
		static Vector3 evaluateCurlNoise3D(const Vector3& pos, float time) noexcept;
		static Vector3 computeDepthCollisionReflection(const Vector3& velocity, const Vector3& surfaceNormal, float restitution) noexcept;

		static void generateRibbonStrip(std::span<const Vector3> trailPoints, const Vector3& cameraPos, float width,
			std::vector<RibbonVertex>& outVertices, std::vector<uint32_t>& outIndices);

		void simulateStepCPU(float dt, const GpuParticleParams& params);

		[[nodiscard]] uint32_t getActiveParticleCount() const noexcept { return m_activeParticleCount; }
		[[nodiscard]] std::span<const GpuParticleState> getCpuParticles() const noexcept;

	private:
		RHI::IRHIDevice& m_device;
		ShaderLibrary& m_shaderLib;
		uint32_t m_maxParticles = 65536;
		uint32_t m_activeParticleCount = 0;
		float m_emitAccumulator = 0.0f;
		float m_timeAccumulator = 0.0f;

		std::vector<GpuParticleState> m_cpuParticles;

		std::shared_ptr<RHI::IGpuBuffer> m_particleBuffer;
		std::shared_ptr<RHI::IGpuBuffer> m_indirectDrawArgs;
		std::shared_ptr<RHI::IComputeShader> m_simulateCS;
	};
}
