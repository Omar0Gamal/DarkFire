#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Renderer/DebugRenderer.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/EngineContext.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <d3d11.h>

namespace df::renderer
{
	const GpuMesh& SceneRenderer::getOrCreateWaterMesh(const df::WaterComponent& wc)
	{
		uint64_t key = (static_cast<uint64_t>(wc.gridResolution) << 32) ^
					   static_cast<uint64_t>(std::bit_cast<uint32_t>(wc.planeSize));

		auto it = m_resources.waterMeshes.find(key);
		if (it != m_resources.waterMeshes.end())
		{
			return it->second;
		}

		MeshData data = createSubdividedPlaneMesh(wc.planeSize, wc.gridResolution);
		GpuMesh gpu = createGpuMesh(data);
		auto [insertedIt, inserted] = m_resources.waterMeshes.emplace(key, std::move(gpu));
		return insertedIt->second;
	}

	void SceneRenderer::passWater(const RenderScene& scene)
	{
		DF_PROFILE_SCOPE("passWater");
		if (scene.waters.empty() || !m_shaders.vsWater || !m_shaders.psWater || !m_targets.hdrTexture ||
			!m_targets.depthTexture)
		{
			return;
		}

		copyHdrForRefraction();
		bindWaterPipeline(scene);

		for (const auto& wi : scene.waters)
		{
			drawWaterSurface(wi);
		}

		m_context->setShaderResourcePS(DF_SLOT_TEX_CUSTOM0, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, nullptr);
		if (m_targets.shadowMapTexture) m_context->setShaderResourcePS(DF_SLOT_TEX_SHADOW_MAP, nullptr);
		if (m_targets.volumetricFogIntegrated) m_context->setShaderResourcePS(DF_SLOT_TEX_VOLUMETRIC_FOG, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_SKY_EQUIRECT, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_BRDF_LUT, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_VOLUMETRIC_FOG, nullptr);
		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_GRID, nullptr);
		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_INDICES, nullptr);
		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_LIGHTS, nullptr);
		m_context->setRenderTargets({}, nullptr);
	}

	// The water shader refracts the scene behind it, so it samples a copy of HDR rather than the target it writes.
	void SceneRenderer::copyHdrForRefraction()
	{
		// 1. Copy m_targets.hdrTexture to m_targets.refractionHdrCopyTexture for hazard-free seabed refraction
		auto* nativeCtx = static_cast<ID3D11DeviceContext*>(m_device.getNativeContext());
		if (nativeCtx && m_targets.refractionHdrCopyTexture && m_targets.hdrTexture)
		{
			auto* dstRes = static_cast<ID3D11Resource*>(m_targets.refractionHdrCopyTexture->getNativeHandle());
			auto* srcRes = static_cast<ID3D11Resource*>(m_targets.hdrTexture->getNativeHandle());
			if (dstRes && srcRes)
			{
				nativeCtx->CopyResource(dstRes, srcRes);
			}
		}
	}

	// HDR + entity-id targets without a depth target, so depth can be read as a shader resource for shoreline
	// foam and absorption; plus sky, BRDF LUT, clustered lights, shadows and fog.
	void SceneRenderer::bindWaterPipeline(const RenderScene& scene)
	{
		// 2. Set render target to HDR + entity ID without DSV, so m_targets.depthTexture can be read in PS as SRV (t9)
		std::shared_ptr<rhi::IGpuTexture> rtvs[] = {m_targets.hdrTexture, m_targets.entityIdTexture};
		m_context->setRenderTargets(std::span(rtvs), nullptr);

		rhi::Viewport fullVp{0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f};
		m_context->setViewport(fullVp);

		m_context->setPrimitiveTopology(rhi::PrimitiveTopology::TriangleList);
		if (m_shaders.inputLayout) m_context->setInputLayout(m_shaders.inputLayout);
		m_context->setVertexShader(m_shaders.vsWater);
		m_context->setPixelShader(m_shaders.psWater);
		if (m_states.rsSolid) m_context->setRasterizerState(m_states.rsSolid);
		m_context->setDepthStencilState(nullptr, 0);
		m_context->setBlendState(nullptr);

		if (m_targets.refractionHdrCopyTexture)
		{
			m_context->setShaderResourcePS(DF_SLOT_TEX_CUSTOM0, m_targets.refractionHdrCopyTexture);
		}
		else
		{
			m_context->setShaderResourcePS(DF_SLOT_TEX_CUSTOM0, m_defaults.whiteTexture);
		}
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, m_targets.depthTexture);

		// Bind Sky / Specular IBL Texture (slot 12)
		std::shared_ptr<rhi::IGpuTexture> skyTex = resolveSkyLightingTexture(scene);
		if (skyTex) m_context->setShaderResourcePS(DF_SLOT_TEX_SKY_EQUIRECT, skyTex);
		if (m_environment.brdfLutTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_BRDF_LUT, m_environment.brdfLutTexture);
		if (m_lighting.lights) m_context->setShaderResourceBufferPS(DF_SLOT_BUF_LIGHTS, m_lighting.lights);
		if (m_lighting.clusterGrid)
			m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_GRID, m_lighting.clusterGrid);
		if (m_lighting.clusterLightIndices)
			m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_INDICES, m_lighting.clusterLightIndices);
		if (m_targets.shadowMapTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_SHADOW_MAP, m_targets.shadowMapTexture);
		if (m_targets.volumetricFogIntegrated)
			m_context->setShaderResourcePS(DF_SLOT_TEX_VOLUMETRIC_FOG, m_targets.volumetricFogIntegrated);
		if (m_cb.shadow) m_context->setConstantBufferPS(DF_SLOT_CB_SHADOW, m_cb.shadow);

		if (m_states.samplerLinearClamp) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_CLAMP, m_states.samplerLinearClamp);
		if (m_states.samplerPointClamp) m_context->setSamplerPS(DF_SLOT_SMP_POINT_CLAMP, m_states.samplerPointClamp);
		if (m_states.samplerShadow) m_context->setSamplerPS(DF_SLOT_SMP_SHADOW, m_states.samplerShadow);
	}

	void SceneRenderer::drawWaterSurface(const RenderWaterInstance& wi)
	{
		const GpuMesh& gpuMesh = getOrCreateWaterMesh(wi.component);
		if (!gpuMesh.vertexBuffer || !gpuMesh.indexBuffer || gpuMesh.indexCount == 0) return;

		CBWater cb{};
		cb.waveParams = math::Vector4(wi.component.waveAmplitude, wi.component.waveFrequency, wi.component.waveSpeed,
			wi.component.waveSteepness);
		cb.shallowColor = math::Vector4(wi.component.shallowColor.R(), wi.component.shallowColor.G(),
			wi.component.shallowColor.B(), wi.component.shallowColor.A());
		cb.deepColor = math::Vector4(wi.component.deepColor.R(), wi.component.deepColor.G(), wi.component.deepColor.B(),
			wi.component.deepColor.A());
		cb.foamColor = math::Vector4(wi.component.foamColor.R(), wi.component.foamColor.G(), wi.component.foamColor.B(),
			wi.component.foamColor.A());
		cb.opticalParams = math::Vector4(wi.component.depthAbsorption, wi.component.foamDepthThreshold,
			wi.component.refractionStrength, wi.component.causticsIntensity);
		cb.waterExtra = math::Vector4(wi.component.waterLevel, wi.component.planeSize, wi.component.sssIntensity,
			wi.component.jacobianThreshold);
		cb.sssColor = math::Vector4(wi.component.sssColor.R(), wi.component.sssColor.G(), wi.component.sssColor.B(),
			wi.component.windAngle);

		if (m_cb.water)
		{
			m_context->updateSubresource(m_cb.water, &cb, sizeof(cb));
			m_context->setConstantBufferVS(DF_SLOT_CB_WATER, m_cb.water);
			m_context->setConstantBufferPS(DF_SLOT_CB_WATER, m_cb.water);
		}

		CBPerObject obj{};
		obj.worldMatrix = wi.world;
		obj.invWorldMatrix = wi.world.Invert();
		obj.entityId = wi.entityId;

		auto alloc = m_uploadRing.allocate(sizeof(CBPerObject), &obj);
		if (alloc.isValid())
		{
			m_context->setConstantBufferSubrangeVS(DF_SLOT_CB_PER_OBJECT, alloc.buffer, alloc.firstConstant16,
				alloc.numConstants16);
		}

		m_context->setVertexBuffer(0, gpuMesh.vertexBuffer, sizeof(VertexMesh), 0);
		m_context->setIndexBuffer(gpuMesh.indexBuffer, rhi::PixelFormat::R32_UINT, 0);

		m_context->drawIndexed(gpuMesh.indexCount, 0, 0);
		m_stats.drawCallCount++;
	}

	std::shared_ptr<rhi::IGpuTexture> SceneRenderer::resolveSkyTexture(const RenderScene& scene)
	{
		std::shared_ptr<rhi::IGpuTexture> skyTex = scene.environment.skyboxTexture;
		if (!skyTex && !scene.environment.skyboxTexturePath.empty())
		{
			skyTex = getOrCreateTexture(scene.environment.skyboxTexturePath);
		}
		if (!skyTex)
		{
			skyTex =
				m_environment.proceduralEnvIBLTexture ? m_environment.proceduralEnvIBLTexture : m_defaults.blackTexture;
		}
		return skyTex;
	}

	// Sky texture for surface lighting. The procedural sky is baked pre-convolved already; an HDRI is
	// prefiltered once (GGX mips + irradiance) so specular and diffuse sample filtered radiance instead of the
	// plain box-filtered mips of the source image.
	std::shared_ptr<rhi::IGpuTexture> SceneRenderer::resolveSkyLightingTexture(const RenderScene& scene)
	{
		auto skyTex = resolveSkyTexture(scene);
		if (!skyTex || skyTex == m_environment.proceduralEnvIBLTexture || skyTex == m_defaults.blackTexture)
		{
			return skyTex;
		}
		if (skyTex != m_environment.skyLightingSource)
		{
			m_environment.skyLightingTexture = prefilterSkyForLighting(skyTex);
			m_environment.skyLightingSource = skyTex;
		}
		return m_environment.skyLightingTexture ? m_environment.skyLightingTexture : skyTex;
	}

	TexturePtr SceneRenderer::prefilterSkyForLighting(const TexturePtr& source)
	{
		if (!m_shaders.csConvolveIBL.isValid()) return nullptr;
		constexpr uint32_t kMips = 7; // 0..5: GGX roughness mip/5, 6: irradiance
		uint32_t width = 256;
		while (width < 1024 && width * 2 <= source->getDesc().width) width *= 2;

		rhi::GpuTextureDesc desc{};
		desc.width = width;
		desc.height = width / 2;
		desc.mipLevels = kMips;
		desc.format = rhi::PixelFormat::R16G16B16A16_FLOAT;
		desc.bindFlags = rhi::BufferBindFlags::ShaderResource | rhi::BufferBindFlags::UnorderedAccess;
		auto created = m_device.createTexture(desc);
		if (!created.isOk())
		{
			DF_LOG_WARN("Renderer", "Sky prefilter: could not create the lighting texture.");
			return nullptr;
		}
		TexturePtr out = *created;

		auto& kernel = m_shaders.csConvolveIBL;
		kernel.setInput(*m_context, 0, source);
		if (m_states.samplerLinearWrap) m_context->setSamplerCS(0, m_states.samplerLinearWrap);
		for (uint32_t mip = 0; mip < kMips; ++mip)
		{
			struct
			{
				uint32_t width;
				uint32_t height;
				float roughness;
				uint32_t mode;
			} cb{std::max(1u, desc.width >> mip), std::max(1u, desc.height >> mip),
				static_cast<float>(std::min(mip, 5u)) / 5.0f, mip == kMips - 1 ? 1u : 0u};
			kernel.setConstants(*m_context, cb);
			kernel.setOutput(*m_context, 0, out, mip);
			kernel.dispatchThreads(*m_context, cb.width, cb.height);
			m_context->setUnorderedAccessViewCS(0, nullptr);
		}
		m_context->setShaderResourceCS(0, nullptr);
		DF_LOG_INFO("Renderer", "Sky prefiltered for lighting: {}x{}, {} mips", desc.width, desc.height, kMips);
		return out;
	}

	void SceneRenderer::passDebugLines([[maybe_unused]] const RenderScene& scene,
		[[maybe_unused]] const RenderView& view)
	{
		const auto& vertices = DebugRenderer::getVertices();
		if (vertices.empty() || !m_shaders.vsDebugLine || !m_shaders.psDebugLine || !m_targets.hdrTexture)
		{
			DebugRenderer::clear();
			return;
		}

		uint32_t vertexCount = static_cast<uint32_t>(vertices.size());
		if (vertexCount > m_drawCache.debugLinesVertexCapacity || !m_drawCache.debugLinesVertexBuffer)
		{
			m_drawCache.debugLinesVertexCapacity = std::max(vertexCount * 2, 4096u);
			rhi::GpuBufferDesc desc{};
			desc.size = m_drawCache.debugLinesVertexCapacity * sizeof(DebugVertex);
			desc.usage = rhi::BufferUsage::Dynamic;
			desc.bindFlags = rhi::BufferBindFlags::VertexBuffer;
			auto res = m_device.createBuffer(desc);
			if (res.isOk())
			{
				m_drawCache.debugLinesVertexBuffer = *res;
			}
			else
			{
				DebugRenderer::clear();
				return;
			}
		}

		auto mapRes = m_context->map(m_drawCache.debugLinesVertexBuffer, true);
		if (mapRes.isOk())
		{
			std::memcpy(mapRes.value(), vertices.data(), vertexCount * sizeof(DebugVertex));
			m_context->unmap(m_drawCache.debugLinesVertexBuffer);
		}
		else
		{
			m_context->updateSubresource(m_drawCache.debugLinesVertexBuffer, vertices.data(),
				vertexCount * sizeof(DebugVertex));
		}

		std::shared_ptr<rhi::IGpuTexture> rtvs[] = {m_targets.hdrTexture};
		m_context->setRenderTargets(std::span(rtvs), m_targets.depthTexture);

		rhi::Viewport vp{};
		vp.x = 0.0f;
		vp.y = 0.0f;
		vp.width = static_cast<float>(m_width);
		vp.height = static_cast<float>(m_height);
		vp.minDepth = 0.0f;
		vp.maxDepth = 1.0f;
		m_context->setViewport(vp);

		m_context->setPrimitiveTopology(rhi::PrimitiveTopology::LineList);
		if (m_shaders.inputLayoutDebugLine) m_context->setInputLayout(m_shaders.inputLayoutDebugLine);
		m_context->setVertexShader(m_shaders.vsDebugLine);
		m_context->setPixelShader(m_shaders.psDebugLine);

		if (m_states.rsCullNone) m_context->setRasterizerState(m_states.rsCullNone);
		if (m_states.dssTransparent) m_context->setDepthStencilState(m_states.dssTransparent, 0);
		if (m_states.bsAlphaBlend) m_context->setBlendState(m_states.bsAlphaBlend);

		if (m_cb.view)
		{
			m_context->setConstantBufferVS(DF_SLOT_CB_PER_VIEW, m_cb.view);
		}

		m_context->setVertexBuffer(0, m_drawCache.debugLinesVertexBuffer, sizeof(DebugVertex), 0);
		m_context->draw(vertexCount, 0);
		m_stats.drawCallCount++;

		m_context->setRenderTargets({}, nullptr);
		DebugRenderer::clear();
	}
}
