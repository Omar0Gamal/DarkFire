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
	void SceneRenderer::resize(uint32_t width, uint32_t height)
	{
		if (width == 0 || height == 0) return;
		m_width = width;
		m_height = height;

		// 1. HDR Render Target (R16G16B16A16_FLOAT)
		rhi::GpuTextureDesc hdrDesc{};
		hdrDesc.width = width;
		hdrDesc.height = height;
		hdrDesc.format = rhi::PixelFormat::R16G16B16A16_FLOAT;
		hdrDesc.bindFlags = rhi::BufferBindFlags::RenderTarget | rhi::BufferBindFlags::ShaderResource;
		auto hdrRes = m_device.createTexture(hdrDesc);
		if (hdrRes.isOk()) m_targets.hdrTexture = *hdrRes;

		rhi::GpuTextureDesc prevHdrDesc = hdrDesc;
		prevHdrDesc.bindFlags = rhi::BufferBindFlags::ShaderResource;
		auto prevHdrRes = m_device.createTexture(prevHdrDesc);
		if (prevHdrRes.isOk()) m_targets.prevHdrTexture = *prevHdrRes;

		// 2. Depth Stencil Target (D32_FLOAT Reversed-Z / R32_TYPELESS)
		rhi::GpuTextureDesc depthDesc{};
		depthDesc.width = width;
		depthDesc.height = height;
		depthDesc.format = rhi::PixelFormat::D32_FLOAT;
		depthDesc.bindFlags = rhi::BufferBindFlags::DepthStencil | rhi::BufferBindFlags::ShaderResource;
		auto depthRes = m_device.createTexture(depthDesc);
		if (depthRes.isOk()) m_targets.depthTexture = *depthRes;

		// 3. Entity-ID Target (R32_UINT)
		rhi::GpuTextureDesc idDesc{};
		idDesc.width = width;
		idDesc.height = height;
		idDesc.format = rhi::PixelFormat::R32_UINT;
		idDesc.bindFlags = rhi::BufferBindFlags::RenderTarget | rhi::BufferBindFlags::ShaderResource;
		auto idRes = m_device.createTexture(idDesc);
		if (idRes.isOk()) m_targets.entityIdTexture = *idRes;

		// 4. Final LDR Target (R8G8B8A8_UNORM)
		rhi::GpuTextureDesc ldrDesc{};
		ldrDesc.width = width;
		ldrDesc.height = height;
		ldrDesc.format = rhi::PixelFormat::R8G8B8A8_UNORM;
		ldrDesc.bindFlags = rhi::BufferBindFlags::RenderTarget | rhi::BufferBindFlags::ShaderResource;
		auto ldrRes = m_device.createTexture(ldrDesc);
		if (ldrRes.isOk()) m_targets.finalLdrTexture = *ldrRes;

		// 5. Intermediate LDR Target for Post-Processing & FXAA
		rhi::GpuTextureDesc ldrIntermDesc = ldrDesc;
		auto ldrIntermRes = m_device.createTexture(ldrIntermDesc);
		if (ldrIntermRes.isOk()) m_targets.ldrIntermediateTexture = *ldrIntermRes;

		// 6. SSAO Full-Resolution Targets (R8_UNORM)
		rhi::GpuTextureDesc ssaoDesc{};
		ssaoDesc.width = width;
		ssaoDesc.height = height;
		ssaoDesc.format = rhi::PixelFormat::R8_UNORM;
		ssaoDesc.bindFlags = rhi::BufferBindFlags::RenderTarget | rhi::BufferBindFlags::ShaderResource;

		auto ssaoRawRes = m_device.createTexture(ssaoDesc);
		if (ssaoRawRes.isOk()) m_targets.ssaoRawTexture = *ssaoRawRes;

		auto ssaoBlurRes = m_device.createTexture(ssaoDesc);
		if (ssaoBlurRes.isOk()) m_targets.ssaoBlurredTexture = *ssaoBlurRes;

		// 7. Bloom Pyramid Targets (5 levels down and up, R16G16B16A16_FLOAT)
		uint32_t halfW = std::max((width + 1) / 2, 1u);
		uint32_t halfH = std::max((height + 1) / 2, 1u);
		uint32_t bw = halfW;
		uint32_t bh = halfH;
		for (uint32_t i = 0; i < 5; ++i)
		{
			rhi::GpuTextureDesc bloomDesc{};
			bloomDesc.width = std::max(bw, 1u);
			bloomDesc.height = std::max(bh, 1u);
			bloomDesc.format = rhi::PixelFormat::R16G16B16A16_FLOAT;
			bloomDesc.bindFlags = rhi::BufferBindFlags::RenderTarget | rhi::BufferBindFlags::ShaderResource;

			auto downRes = m_device.createTexture(bloomDesc);
			if (downRes.isOk()) m_targets.bloomDown[i] = *downRes;

			auto upRes = m_device.createTexture(bloomDesc);
			if (upRes.isOk()) m_targets.bloomUp[i] = *upRes;

			bw = std::max(bw / 2, 1u);
			bh = std::max(bh / 2, 1u);
		}

		// 7b. Local exposure log2-luminance pyramid (1/4, 1/8, 1/16, 1/32, 1/64 resolution)
		uint32_t lw = std::max((width + 3) / 4, 1u);
		uint32_t lh = std::max((height + 3) / 4, 1u);
		for (auto& level : m_targets.localExposureChain)
		{
			rhi::GpuTextureDesc leDesc{};
			leDesc.width = lw;
			leDesc.height = lh;
			leDesc.format = rhi::PixelFormat::R32_FLOAT;
			leDesc.bindFlags = rhi::BufferBindFlags::RenderTarget | rhi::BufferBindFlags::ShaderResource;
			auto leRes = m_device.createTexture(leDesc);
			level = leRes.isOk() ? *leRes : nullptr;
			lw = std::max(lw / 2, 1u);
			lh = std::max(lh / 2, 1u);
		}

		// 8. 4-MRT G-Buffer Targets (NormalRoughness: R16G16B16A16_FLOAT, AlbedoMetallic: R8G8B8A8_UNORM)
		rhi::GpuTextureDesc nrDesc{};
		nrDesc.width = width;
		nrDesc.height = height;
		nrDesc.format = rhi::PixelFormat::R16G16B16A16_FLOAT;
		nrDesc.bindFlags = rhi::BufferBindFlags::RenderTarget | rhi::BufferBindFlags::ShaderResource;
		auto nrRes = m_device.createTexture(nrDesc);
		if (nrRes.isOk()) m_targets.normalRoughnessTexture = *nrRes;

		rhi::GpuTextureDesc amDesc{};
		amDesc.width = width;
		amDesc.height = height;
		amDesc.format = rhi::PixelFormat::R8G8B8A8_UNORM;
		amDesc.bindFlags = rhi::BufferBindFlags::RenderTarget | rhi::BufferBindFlags::ShaderResource;
		auto amRes = m_device.createTexture(amDesc);
		if (amRes.isOk()) m_targets.albedoMetallicTexture = *amRes;

		// 9. G-Buffer Emissive + MaterialAO Target (R16G16B16A16_FLOAT, full-res)
		rhi::GpuTextureDesc emAoDesc{};
		emAoDesc.width = width;
		emAoDesc.height = height;
		emAoDesc.format = rhi::PixelFormat::R16G16B16A16_FLOAT;
		emAoDesc.bindFlags = rhi::BufferBindFlags::RenderTarget | rhi::BufferBindFlags::ShaderResource;
		auto emAoRes = m_device.createTexture(emAoDesc);
		if (emAoRes.isOk()) m_targets.gbufferEmissiveAOTexture = *emAoRes;

		// 10. Depth SRV Copy Target for Forward+ Contact Shadows (D32_FLOAT full-res)
		rhi::GpuTextureDesc depthCopyDesc{};
		depthCopyDesc.width = width;
		depthCopyDesc.height = height;
		depthCopyDesc.format = rhi::PixelFormat::D32_FLOAT;
		depthCopyDesc.bindFlags = rhi::BufferBindFlags::ShaderResource;
		auto depthCopyRes = m_device.createTexture(depthCopyDesc);
		if (depthCopyRes.isOk()) m_targets.depthCopyTexture = *depthCopyRes;

		// 11. Refraction HDR Copy Target (R16G16B16A16_FLOAT full-res)
		rhi::GpuTextureDesc refrDesc{};
		refrDesc.width = width;
		refrDesc.height = height;
		refrDesc.format = rhi::PixelFormat::R16G16B16A16_FLOAT;
		refrDesc.bindFlags = rhi::BufferBindFlags::ShaderResource;
		auto refrRes = m_device.createTexture(refrDesc);
		if (refrRes.isOk()) m_targets.refractionHdrCopyTexture = *refrRes;

		// 12. Velocity Target (R16G16_FLOAT full-res)
		rhi::GpuTextureDesc velDesc{};
		velDesc.width = width;
		velDesc.height = height;
		velDesc.format = rhi::PixelFormat::R16G16_FLOAT;
		velDesc.bindFlags = rhi::BufferBindFlags::RenderTarget | rhi::BufferBindFlags::ShaderResource;
		auto velRes = m_device.createTexture(velDesc);
		if (velRes.isOk()) m_targets.velocityTexture = *velRes;

		// 13. TAA History Ping-Pong Targets (R16G16B16A16_FLOAT full-res)
		rhi::GpuTextureDesc taaDesc{};
		taaDesc.width = width;
		taaDesc.height = height;
		taaDesc.format = rhi::PixelFormat::R16G16B16A16_FLOAT;
		taaDesc.bindFlags = rhi::BufferBindFlags::RenderTarget | rhi::BufferBindFlags::ShaderResource;
		auto taaHist0Res = m_device.createTexture(taaDesc);
		if (taaHist0Res.isOk()) m_targets.taaHistory[0] = *taaHist0Res;
		auto taaHist1Res = m_device.createTexture(taaDesc);
		if (taaHist1Res.isOk()) m_targets.taaHistory[1] = *taaHist1Res;
		m_targets.taaHistoryIndex = 0;

		// 14. SSR Target (R16G16B16A16_FLOAT full-res)
		rhi::GpuTextureDesc ssrDesc{};
		ssrDesc.width = width;
		ssrDesc.height = height;
		ssrDesc.format = rhi::PixelFormat::R16G16B16A16_FLOAT;
		ssrDesc.bindFlags = rhi::BufferBindFlags::RenderTarget | rhi::BufferBindFlags::ShaderResource;
		auto ssrRes = m_device.createTexture(ssrDesc);
		if (ssrRes.isOk()) m_targets.ssrTexture = *ssrRes;

		// 15. SSS Intermediate Target (R16G16B16A16_FLOAT full-res)
		rhi::GpuTextureDesc sssDesc = ssrDesc;
		auto sssRes = m_device.createTexture(sssDesc);
		if (sssRes.isOk()) m_targets.sssIntermediateTexture = *sssRes;

		// 16. Hi-Z Reversed-Z Depth Pyramid (R32_FLOAT half-res)
		rhi::GpuTextureDesc hiZDesc{};
		hiZDesc.width = std::max((width + 1) / 2, 1u);
		hiZDesc.height = std::max((height + 1) / 2, 1u);
		hiZDesc.format = rhi::PixelFormat::R32_FLOAT;
		hiZDesc.bindFlags = rhi::BufferBindFlags::ShaderResource | rhi::BufferBindFlags::UnorderedAccess;
		auto hiZRes = m_device.createTexture(hiZDesc);
		if (hiZRes.isOk()) m_targets.hiZTexture = *hiZRes;

		// 17. Motion Blur Velocity TileMax & NeighborMax (1/20th resolution)
		uint32_t tileW = std::max((width + 19) / 20, 1u);
		uint32_t tileH = std::max((height + 19) / 20, 1u);
		rhi::GpuTextureDesc tileDesc{};
		tileDesc.width = tileW;
		tileDesc.height = tileH;
		tileDesc.format = rhi::PixelFormat::R16G16_FLOAT;
		tileDesc.bindFlags = rhi::BufferBindFlags::ShaderResource | rhi::BufferBindFlags::UnorderedAccess;
		auto tileMaxRes = m_device.createTexture(tileDesc);
		if (tileMaxRes.isOk()) m_targets.tileMaxTexture = *tileMaxRes;

		auto neighMaxRes = m_device.createTexture(tileDesc);
		if (neighMaxRes.isOk()) m_targets.neighborMaxTexture = *neighMaxRes;

		// 18. Motion Blur Fullscreen Target (R16G16B16A16_FLOAT)
		rhi::GpuTextureDesc mbDesc{};
		mbDesc.width = width;
		mbDesc.height = height;
		mbDesc.format = rhi::PixelFormat::R16G16B16A16_FLOAT;
		mbDesc.bindFlags = rhi::BufferBindFlags::RenderTarget | rhi::BufferBindFlags::ShaderResource;
		auto mbRes = m_device.createTexture(mbDesc);
		if (mbRes.isOk()) m_targets.motionBlurTexture = *mbRes;

		m_lighting.clustersBuilt = false;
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
