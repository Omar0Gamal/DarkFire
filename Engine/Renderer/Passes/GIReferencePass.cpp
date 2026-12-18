#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include <d3d11.h>
#include <cstring>
#include <fstream>
#include <vector>

// Path-traced irradiance reference (see IrradianceReferenceCS.hlsl). Off unless enabled; Player
// --gi-reference turns it on, accumulates one path per grid point per frame after the DDGI update, and
// writes reference.pfm / ddgi.pfm for Scripts/gi_reference_compare.py.
namespace df::renderer
{
	namespace
	{
		constexpr uint32_t kGIReferenceBounces = 6;

		// Reads an R32G32B32A32_FLOAT texture back to the CPU.
		bool readbackRGBA32F(void* nativeDevice, void* nativeContext, const TexturePtr& texture,
			std::vector<float>& out, uint32_t& width, uint32_t& height)
		{
			auto* device = static_cast<ID3D11Device*>(nativeDevice);
			auto* ctx = static_cast<ID3D11DeviceContext*>(nativeContext);
			auto* source = static_cast<ID3D11Texture2D*>(texture ? texture->getNativeHandle() : nullptr);
			if (!device || !ctx || !source) return false;

			D3D11_TEXTURE2D_DESC desc{};
			source->GetDesc(&desc);
			desc.Usage = D3D11_USAGE_STAGING;
			desc.BindFlags = 0;
			desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			desc.MiscFlags = 0;
			ID3D11Texture2D* staging = nullptr;
			if (FAILED(device->CreateTexture2D(&desc, nullptr, &staging))) return false;
			ctx->CopyResource(staging, source);

			D3D11_MAPPED_SUBRESOURCE mapped{};
			const bool ok = SUCCEEDED(ctx->Map(staging, 0, D3D11_MAP_READ, 0, &mapped));
			if (ok)
			{
				width = desc.Width;
				height = desc.Height;
				out.resize(static_cast<size_t>(width) * height * 4u);
				for (uint32_t y = 0; y < height; ++y)
				{
					std::memcpy(&out[static_cast<size_t>(y) * width * 4u],
						static_cast<const uint8_t*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch,
						static_cast<size_t>(width) * 4u * sizeof(float));
				}
				ctx->Unmap(staging, 0);
			}
			staging->Release();
			return ok;
		}

		// Portable float map (RGB, little endian, bottom-up rows). rgb is divided by alpha when divideByAlpha.
		bool writePfm(const std::filesystem::path& path, const std::vector<float>& rgba, uint32_t width,
			uint32_t height, bool divideByAlpha)
		{
			std::ofstream file(path, std::ios::binary);
			if (!file) return false;
			file << "PF\n" << width << " " << height << "\n-1.0\n";
			std::vector<float> row(static_cast<size_t>(width) * 3u);
			for (uint32_t y = height; y-- > 0;)
			{
				for (uint32_t x = 0; x < width; ++x)
				{
					const float* p = &rgba[(static_cast<size_t>(y) * width + x) * 4u];
					const float scale = divideByAlpha ? (p[3] > 0.0f ? 1.0f / p[3] : 0.0f) : 1.0f;
					row[x * 3u + 0u] = p[0] * scale;
					row[x * 3u + 1u] = p[1] * scale;
					row[x * 3u + 2u] = p[2] * scale;
				}
				file.write(reinterpret_cast<const char*>(row.data()), static_cast<std::streamsize>(row.size() * 4u));
			}
			return static_cast<bool>(file);
		}
	}

	void SceneRenderer::enableGIReference(uint32_t stride)
	{
		m_giReference.enabled = true;
		m_giReference.stride = std::max(stride, 1u);
		m_giReference.frames = 0;
	}

	void SceneRenderer::accumulateGIReference(const RenderScene& scene)
	{
		if (!m_giReference.enabled || !m_shaders.csIrradianceReference.isValid() || !m_targets.depthTexture) return;

		const uint32_t width = std::max(1u, m_width / m_giReference.stride);
		const uint32_t height = std::max(1u, m_height / m_giReference.stride);
		if (!m_giReference.accum || m_giReference.accum->getDesc().width != width ||
			m_giReference.accum->getDesc().height != height)
		{
			rhi::GpuTextureDesc desc{};
			desc.width = width;
			desc.height = height;
			desc.format = rhi::PixelFormat::R32G32B32A32_FLOAT;
			desc.bindFlags = rhi::BufferBindFlags::ShaderResource | rhi::BufferBindFlags::UnorderedAccess;
			const std::vector<float> zeros(static_cast<size_t>(width) * height * 4u, 0.0f);
			auto accum = m_device.createTexture(desc, zeros.data());
			auto ddgi = m_device.createTexture(desc, zeros.data());
			if (!accum.isOk() || !ddgi.isOk()) return;
			m_giReference.accum = *accum;
			m_giReference.ddgi = *ddgi;
			m_giReference.frames = 0;
		}

		// passDDGI unbinds its inputs after the gather; bind what the reference reads.
		bindDDGIInputs(scene);
		if (m_cb.ddgi) m_context->setConstantBufferCS(DF_SLOT_CB_DDGI, m_cb.ddgi);
		if (m_ddgi.primitivesBuffer)
			m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_PRIMITIVES, m_ddgi.primitivesBuffer);
		if (m_ddgi.bvhNodesBuffer)
			m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_BVH_NODES, m_ddgi.bvhNodesBuffer);
		if (m_ddgi.trianglesBuffer)
			m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_TRIANGLES, m_ddgi.trianglesBuffer);
		if (m_ddgi.probeOffsetsBuffer)
			m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_OFFSETS, m_ddgi.probeOffsetsBuffer);
		if (m_ddgi.radianceAtlas) m_context->setShaderResourceCS(DF_SLOT_TEX_DDGI_IRRADIANCE, m_ddgi.radianceAtlas);
		if (m_ddgi.depthAtlas) m_context->setShaderResourceCS(DF_SLOT_TEX_DDGI_DEPTH, m_ddgi.depthAtlas);
		const bool ssaoActive = scene.environment.enableSSAO && m_targets.ssaoBlurredTexture;
		m_context->setShaderResourceCS(DF_SLOT_TEX_SSAO,
			ssaoActive ? m_targets.ssaoBlurredTexture : m_defaults.whiteTexture);

		struct
		{
			uint32_t width, height, stride, frame, bounces, pad[3];
		} cb{width, height, m_giReference.stride, m_giReference.frames, kGIReferenceBounces, {0, 0, 0}};
		auto& kernel = m_shaders.csIrradianceReference;
		kernel.setConstants(*m_context, cb);
		kernel.setOutput(*m_context, 0, m_giReference.accum);
		kernel.setOutput(*m_context, 1, m_giReference.ddgi);
		kernel.dispatchThreads(*m_context, width, height);
		++m_giReference.frames;

		m_context->setUnorderedAccessViewCS(0, nullptr);
		m_context->setUnorderedAccessViewCS(1, nullptr);
		m_context->setConstantBufferCS(0, nullptr);
		m_context->setShaderResourceCS(DF_SLOT_TEX_DDGI_IRRADIANCE, nullptr);
		m_context->setShaderResourceCS(DF_SLOT_TEX_DDGI_DEPTH, nullptr);
		m_context->setShaderResourceCS(DF_SLOT_TEX_SSAO, nullptr);
		m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_PRIMITIVES, nullptr);
		m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_BVH_NODES, nullptr);
		m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_TRIANGLES, nullptr);
		m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_OFFSETS, nullptr);
		m_context->setShaderResourceBufferCS(DF_SLOT_BUF_LIGHTS, nullptr);
		m_context->setShaderResourceCS(DF_SLOT_TEX_SKY_EQUIRECT, nullptr);
		m_context->setShaderResourceCS(DF_SLOT_TEX_IRRADIANCE_IBL, nullptr);
		m_context->setShaderResourceCS(DF_SLOT_TEX_SHADOW_MAP, nullptr);
		m_context->setShaderResourceCS(DF_SLOT_TEX_DEPTH, nullptr);
		m_context->setConstantBufferCS(DF_SLOT_CB_DDGI, nullptr);
		m_context->setConstantBufferCS(DF_SLOT_CB_SHADOW, nullptr);
		m_context->setConstantBufferCS(DF_SLOT_CB_PER_PASS, nullptr);
		m_context->setConstantBufferCS(DF_SLOT_CB_PER_VIEW, nullptr);
	}

	bool SceneRenderer::saveGIReference(const std::filesystem::path& directory)
	{
		if (!m_giReference.accum || m_giReference.frames == 0) return false;
		std::vector<float> accum, ddgi;
		uint32_t w = 0, h = 0, w2 = 0, h2 = 0;
		if (!readbackRGBA32F(m_device.getNativeDevice(), m_device.getNativeContext(), m_giReference.accum, accum, w,
				h) ||
			!readbackRGBA32F(m_device.getNativeDevice(), m_device.getNativeContext(), m_giReference.ddgi, ddgi, w2, h2))
		{
			return false;
		}
		std::error_code ec;
		std::filesystem::create_directories(directory, ec);
		std::vector<float> ao(ddgi.size());
		for (size_t i = 0; i + 3 < ddgi.size(); i += 4)
		{
			ao[i] = ao[i + 1] = ao[i + 2] = ddgi[i + 3]; // the AO the lit pass applies at this point
			ao[i + 3] = 1.0f;
		}
		const bool ok = writePfm(directory / "reference.pfm", accum, w, h, true) &&
						writePfm(directory / "ddgi.pfm", ddgi, w2, h2, false) &&
						writePfm(directory / "ao.pfm", ao, w2, h2, false);
		DF_LOG_INFO("Renderer", "GI reference: {} paths per point ({} bounces), {}x{} points (stride {}) -> {}",
			m_giReference.frames, kGIReferenceBounces, w, h, m_giReference.stride, directory.string());
		return ok;
	}
}
