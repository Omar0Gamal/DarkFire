#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/VFS/AssetPathResolver.h"
#include <algorithm>
#include <cmath>
#include <thread>
#include <vector>
#include <span>
#include <d3d11.h>

namespace df::renderer
{
	namespace
	{
		using rhi::BufferBindFlags;
		using rhi::PixelFormat;

		rhi::GpuTextureDesc targetDesc(uint32_t width, uint32_t height, PixelFormat format, BufferBindFlags bindFlags)
		{
			rhi::GpuTextureDesc desc{};
			desc.width = width;
			desc.height = height;
			desc.format = format;
			desc.bindFlags = bindFlags;
			return desc;
		}

		// Replaces target only when creation succeeds, so a failed resize keeps the previous texture.
		void createTarget(rhi::IRHIDevice& device, std::shared_ptr<rhi::IGpuTexture>& target,
			const rhi::GpuTextureDesc& desc)
		{
			auto res = device.createTexture(desc);
			if (res.isOk()) target = *res;
		}
	}

	void SceneRenderer::activateViewSlot(uint32_t slot)
	{
		if (slot == m_activeViewSlot)
		{
			return;
		}
		ViewSlotState& current = m_viewSlots[m_activeViewSlot];
		current.targets = m_targets;
		current.temporal = m_temporal;
		current.width = m_width;
		current.height = m_height;
		current.valid = true;

		ViewSlotState& next = m_viewSlots[slot];
		if (next.valid)
		{
			m_targets = next.targets;
			m_temporal = next.temporal;
			m_width = next.width;
			m_height = next.height;
		}
		else
		{
			// First use: keep sharing the size-independent resources (shadow atlas, froxel volumes) and force
			// render() to resize, which gives this slot its own size-dependent targets (the saved slot keeps
			// the old ones). History starts empty.
			m_width = 0;
			m_height = 0;
			m_temporal.prevViewProjMatrix = math::Matrix::Identity;
			m_temporal.prevCameraViewMatrix = math::Matrix::Identity;
			m_temporal.frameIndex = 0;
		}
		m_activeViewSlot = slot;
		m_lighting.clustersBuilt = false; // the cluster AABB buffer is shared and was built for the other view
	}

	const FrameTargets& SceneRenderer::getSlotTargets(uint32_t slot, uint32_t& width, uint32_t& height) const
	{
		if (slot == m_activeViewSlot || slot >= kMaxViewSlots || !m_viewSlots[slot].valid)
		{
			width = m_width;
			height = m_height;
			return m_targets;
		}
		width = m_viewSlots[slot].width;
		height = m_viewSlots[slot].height;
		return m_viewSlots[slot].targets;
	}

	void SceneRenderer::resize(uint32_t width, uint32_t height)
	{
		if (width == 0 || height == 0) return;
		m_width = width;
		m_height = height;

		const BufferBindFlags rtSrv = BufferBindFlags::RenderTarget | BufferBindFlags::ShaderResource;
		const BufferBindFlags srvUav = BufferBindFlags::ShaderResource | BufferBindFlags::UnorderedAccess;
		const auto full = [&](PixelFormat format, BufferBindFlags flags)
		{ return targetDesc(width, height, format, flags); };

		createTarget(m_device, m_targets.hdrTexture, full(PixelFormat::R16G16B16A16_FLOAT, rtSrv));
		createTarget(m_device, m_targets.prevHdrTexture,
			full(PixelFormat::R16G16B16A16_FLOAT, BufferBindFlags::ShaderResource));
		// Reversed-Z depth, also read as a shader resource.
		createTarget(m_device, m_targets.depthTexture,
			full(PixelFormat::D32_FLOAT, BufferBindFlags::DepthStencil | BufferBindFlags::ShaderResource));
		createTarget(m_device, m_targets.entityIdTexture, full(PixelFormat::R32_UINT, rtSrv));
		createTarget(m_device, m_targets.finalLdrTexture, full(PixelFormat::R8G8B8A8_UNORM, rtSrv));
		createTarget(m_device, m_targets.ldrIntermediateTexture, full(PixelFormat::R8G8B8A8_UNORM, rtSrv));
		createTarget(m_device, m_targets.ssaoRawTexture, full(PixelFormat::R8_UNORM, rtSrv));
		createTarget(m_device, m_targets.ssaoBlurredTexture, full(PixelFormat::R8_UNORM, rtSrv));
		createTarget(m_device, m_targets.ssaoHistory[0], full(PixelFormat::R16G16B16A16_FLOAT, rtSrv));
		createTarget(m_device, m_targets.ssaoHistory[1], full(PixelFormat::R16G16B16A16_FLOAT, rtSrv));
		m_targets.ssaoHistoryValid = false;

		createBloomAndExposureChains(width, height);

		// G-buffer: normal+roughness, albedo+metallic, emissive+material AO.
		createTarget(m_device, m_targets.normalRoughnessTexture, full(PixelFormat::R16G16B16A16_FLOAT, rtSrv));
		createTarget(m_device, m_targets.albedoMetallicTexture, full(PixelFormat::R8G8B8A8_UNORM, rtSrv));
		createTarget(m_device, m_targets.gbufferEmissiveAOTexture, full(PixelFormat::R16G16B16A16_FLOAT, rtSrv));
		// Depth copy for forward contact shadows, HDR copy for water refraction.
		createTarget(m_device, m_targets.depthCopyTexture,
			full(PixelFormat::D32_FLOAT, BufferBindFlags::ShaderResource));
		createTarget(m_device, m_targets.refractionHdrCopyTexture,
			full(PixelFormat::R16G16B16A16_FLOAT, BufferBindFlags::ShaderResource));
		createTarget(m_device, m_targets.velocityTexture, full(PixelFormat::R16G16_FLOAT, rtSrv));
		createTarget(m_device, m_targets.taaHistory[0], full(PixelFormat::R16G16B16A16_FLOAT, rtSrv));
		createTarget(m_device, m_targets.taaHistory[1], full(PixelFormat::R16G16B16A16_FLOAT, rtSrv));
		m_targets.taaHistoryIndex = 0;
		createTarget(m_device, m_targets.ssrTexture, full(PixelFormat::R16G16B16A16_FLOAT, rtSrv));
		createTarget(m_device, m_targets.sssIntermediateTexture, full(PixelFormat::R16G16B16A16_FLOAT, rtSrv));

		// Half-resolution Hi-Z pyramid and 1/20-resolution motion-blur velocity tiles.
		createTarget(m_device, m_targets.hiZTexture,
			targetDesc(std::max((width + 1) / 2, 1u), std::max((height + 1) / 2, 1u), PixelFormat::R32_FLOAT, srvUav));
		const rhi::GpuTextureDesc tileDesc = targetDesc(std::max((width + 19) / 20, 1u),
			std::max((height + 19) / 20, 1u), PixelFormat::R16G16_FLOAT, srvUav);
		createTarget(m_device, m_targets.tileMaxTexture, tileDesc);
		createTarget(m_device, m_targets.neighborMaxTexture, tileDesc);
		createTarget(m_device, m_targets.motionBlurTexture, full(PixelFormat::R16G16B16A16_FLOAT, rtSrv));

		m_lighting.clustersBuilt = false;
	}

	// Bloom: five half-resolution-and-down levels, each with a down and an up target. Local exposure: log2
	// luminance at 1/4 to 1/64 resolution; a level that fails to create is cleared.
	void SceneRenderer::createBloomAndExposureChains(uint32_t width, uint32_t height)
	{
		const BufferBindFlags rtSrv = BufferBindFlags::RenderTarget | BufferBindFlags::ShaderResource;
		uint32_t bw = std::max((width + 1) / 2, 1u);
		uint32_t bh = std::max((height + 1) / 2, 1u);
		for (uint32_t i = 0; i < 5; ++i)
		{
			const auto bloomDesc =
				targetDesc(std::max(bw, 1u), std::max(bh, 1u), PixelFormat::R16G16B16A16_FLOAT, rtSrv);
			createTarget(m_device, m_targets.bloomDown[i], bloomDesc);
			createTarget(m_device, m_targets.bloomUp[i], bloomDesc);
			bw = std::max(bw / 2, 1u);
			bh = std::max(bh / 2, 1u);
		}

		uint32_t lw = std::max((width + 3) / 4, 1u);
		uint32_t lh = std::max((height + 3) / 4, 1u);
		for (auto& level : m_targets.localExposureChain)
		{
			auto leRes = m_device.createTexture(targetDesc(lw, lh, PixelFormat::R32_FLOAT, rtSrv));
			level = leRes.isOk() ? *leRes : nullptr;
			lw = std::max(lw / 2, 1u);
			lh = std::max(lh / 2, 1u);
		}
	}

	namespace
	{
		static float radicalInverseVdC(uint32_t bits)
		{
			bits = (bits << 16u) | (bits >> 16u);
			bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
			bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
			bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
			bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
			return static_cast<float>(bits) * 2.3283064365386963e-10f;
		}

		static math::Vector2 hammersley(uint32_t i, uint32_t N)
		{
			return math::Vector2(static_cast<float>(i) / static_cast<float>(N), radicalInverseVdC(i));
		}

		static math::Vector3 importanceSampleGGX(math::Vector2 Xi, math::Vector3 N, float roughness)
		{
			float a = roughness * roughness;
			float phi = 2.0f * 3.14159265359f * Xi.x;
			float cosTheta = std::sqrt((1.0f - Xi.y) / (1.0f + (a * a - 1.0f) * Xi.y));
			float sinTheta = std::sqrt(std::max(0.0f, 1.0f - cosTheta * cosTheta));

			math::Vector3 H(std::cos(phi) * sinTheta, std::sin(phi) * sinTheta, cosTheta);
			math::Vector3 up =
				std::abs(N.z) < 0.999f ? math::Vector3(0.0f, 0.0f, 1.0f) : math::Vector3(1.0f, 0.0f, 0.0f);
			math::Vector3 tangent = up.Cross(N);
			tangent.Normalize();
			math::Vector3 bitangent = N.Cross(tangent);

			return tangent * H.x + bitangent * H.y + N * H.z;
		}

		static math::Vector2 integrateBRDF(float NoV, float roughness)
		{
			math::Vector3 V(std::sqrt(std::max(0.0f, 1.0f - NoV * NoV)), 0.0f, NoV);
			math::Vector3 N(0.0f, 0.0f, 1.0f);

			float A = 0.0f;
			float B = 0.0f;
			const uint32_t kNumSamples = 128;

			for (uint32_t i = 0; i < kNumSamples; ++i)
			{
				math::Vector2 Xi = hammersley(i, kNumSamples);
				math::Vector3 H = importanceSampleGGX(Xi, N, roughness);
				math::Vector3 L = H * (2.0f * V.Dot(H)) - V;

				float NoL = std::max(L.z, 0.0f);
				float NoH = std::max(H.z, 0.0f);
				float VoH = std::max(V.Dot(H), 0.0f);

				if (NoL > 0.0f)
				{
					float k = (roughness * roughness) / 2.0f;
					float G_V = NoV / (NoV * (1.0f - k) + k);
					float G_L = NoL / (NoL * (1.0f - k) + k);
					float G = G_V * G_L;

					float G_Vis = (G * VoH) / (NoH * NoV);
					float Fc = std::pow(1.0f - VoH, 5.0f);

					A += (1.0f - Fc) * G_Vis;
					B += Fc * G_Vis;
				}
			}

			return math::Vector2(A / static_cast<float>(kNumSamples), B / static_cast<float>(kNumSamples));
		}

		static uint16_t floatToHalf(float f)
		{
			uint32_t x = *reinterpret_cast<uint32_t*>(&f);
			uint32_t sign = (x >> 16) & 0x8000;
			int32_t exp = ((x >> 23) & 0xFF) - 127 + 15;
			uint32_t mant = x & 0x7FFFFF;

			if (exp <= 0)
			{
				return static_cast<uint16_t>(sign);
			}
			else if (exp >= 31)
			{
				return static_cast<uint16_t>(sign | 0x7C00);
			}
			return static_cast<uint16_t>(sign | (exp << 10) | (mant >> 13));
		}
	}

	void SceneRenderer::generateBRDFLUT()
	{
		// 1. Fast-path: try loading pre-baked BRDF LUT in < 1 ms if present in VFS/disk
		if (df::AssetPathResolver::readBinary("Content/Baked/BrdfLut.dds").isOk())
		{
			auto bakedLut = getOrCreateTexture("Content/Baked/BrdfLut.dds", false);
			if (bakedLut)
			{
				m_environment.brdfLutTexture = bakedLut;
				DF_LOG_INFO("Renderer", "Loaded pre-baked BRDF LUT from Content/Baked/BrdfLut.dds (< 1 ms)");
				return;
			}
		}

		// 2. High-quality CPU fallback: 256x256 Split-Sum GGX BRDF LUT
		const uint32_t size = 256;
		std::vector<uint16_t> lutData(size * size * 4);

		uint32_t numThreads = std::max(1u, std::thread::hardware_concurrency());
		std::vector<std::thread> workers;
		uint32_t rowsPerThread = (size + numThreads - 1) / numThreads;

		for (uint32_t t = 0; t < numThreads; ++t)
		{
			uint32_t startY = t * rowsPerThread;
			uint32_t endY = std::min(size, startY + rowsPerThread);
			if (startY >= size) break;

			workers.emplace_back(
				[&lutData, startY, endY, size]()
				{
					for (uint32_t y = startY; y < endY; ++y)
					{
						float roughness =
							std::clamp((static_cast<float>(y) + 0.5f) / static_cast<float>(size), 0.001f, 1.0f);
						for (uint32_t x = 0; x < size; ++x)
						{
							float NoV =
								std::clamp((static_cast<float>(x) + 0.5f) / static_cast<float>(size), 0.001f, 1.0f);
							math::Vector2 res = integrateBRDF(NoV, roughness);

							size_t idx = (y * size + x) * 4;
							lutData[idx + 0] = floatToHalf(res.x);
							lutData[idx + 1] = floatToHalf(res.y);
							lutData[idx + 2] = floatToHalf(0.0f);
							lutData[idx + 3] = floatToHalf(1.0f);
						}
					}
				});
		}

		for (auto& w : workers)
		{
			if (w.joinable()) w.join();
		}

		rhi::SubresourceData subresource{};
		subresource.data = lutData.data();
		subresource.rowPitch = size * 4 * sizeof(uint16_t);
		subresource.slicePitch = static_cast<uint32_t>(lutData.size() * sizeof(uint16_t));

		rhi::GpuTextureDesc desc{};
		desc.width = size;
		desc.height = size;
		desc.mipLevels = 1;
		desc.arraySize = 1;
		desc.format = rhi::PixelFormat::R16G16B16A16_FLOAT;
		desc.usage = rhi::BufferUsage::Default;
		desc.bindFlags = rhi::BufferBindFlags::ShaderResource;

		auto res = m_device.createTexture(desc, lutData.data());
		if (res.isOk())
		{
			m_environment.brdfLutTexture = *res;
			DF_LOG_INFO("Renderer", "Generated 2D Split-Sum BRDF LUT (256x256 R16G16B16A16_FLOAT)");
		}
	}

	void SceneRenderer::generateColorLUT()
	{
		if (m_environment.colorLutTexture) return;

		// 1. Try loading prebaked 3D LUT
		if (df::AssetPathResolver::readBinary("Content/Baked/ColorLut.dds").isOk())
		{
			auto bakedLut = getOrCreateTexture("Content/Baked/ColorLut.dds", false);
			if (bakedLut)
			{
				m_environment.colorLutTexture = bakedLut;
				return;
			}
		}

		// 2. Generate neutral filmic 32x32x32 3D LUT
		constexpr uint32_t kLutSize = 32;
		std::vector<uint32_t> lutData(kLutSize * kLutSize * kLutSize);
		for (uint32_t b = 0; b < kLutSize; ++b)
		{
			float bf = static_cast<float>(b) / static_cast<float>(kLutSize - 1);
			for (uint32_t g = 0; g < kLutSize; ++g)
			{
				float gf = static_cast<float>(g) / static_cast<float>(kLutSize - 1);
				for (uint32_t r = 0; r < kLutSize; ++r)
				{
					float rf = static_cast<float>(r) / static_cast<float>(kLutSize - 1);
					uint8_t R = static_cast<uint8_t>(std::clamp(rf * 255.0f, 0.0f, 255.0f));
					uint8_t G = static_cast<uint8_t>(std::clamp(gf * 255.0f, 0.0f, 255.0f));
					uint8_t B = static_cast<uint8_t>(std::clamp(bf * 255.0f, 0.0f, 255.0f));
					uint8_t A = 255;
					lutData[b * kLutSize * kLutSize + g * kLutSize + r] = (A << 24) | (B << 16) | (G << 8) | R;
				}
			}
		}

		rhi::SubresourceData sub{};
		sub.data = lutData.data();
		sub.rowPitch = kLutSize * sizeof(uint32_t);
		sub.slicePitch = kLutSize * kLutSize * sizeof(uint32_t);

		rhi::GpuTextureDesc desc{};
		desc.width = kLutSize;
		desc.height = kLutSize;
		desc.depth = kLutSize;
		desc.mipLevels = 1;
		desc.arraySize = 1;
		desc.format = rhi::PixelFormat::R8G8B8A8_UNORM;
		desc.bindFlags = rhi::BufferBindFlags::ShaderResource;

		auto res = m_device.createTextureSubresources(desc, std::span<const rhi::SubresourceData>(&sub, 1));
		if (res.isOk())
		{
			m_environment.colorLutTexture = *res;
			DF_LOG_INFO("Renderer", "Generated Neutral 32x32x32 3D Color LUT");
		}
	}

	void SceneRenderer::setRenderScale(float scale) noexcept
	{
		m_renderScale = std::clamp(scale, 0.5f, 1.0f);
	}
}
