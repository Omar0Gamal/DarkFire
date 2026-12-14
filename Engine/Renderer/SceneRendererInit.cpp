#include "SceneRenderer.h"
#include "Engine/Renderer/DebugRenderer.h"
#include "Engine/Core/Log/Log.h"
#include <algorithm>
#include <array>
#include <d3d11.h>

#if defined(TRACY_ENABLE)
	#include "tracy/TracyD3D11.hpp"
#endif

namespace Core::Renderer
{
	SceneRenderer::SceneRenderer(RHI::IRHIDevice& device, InitProgressCallback progressCb)
		: m_device(device)
		, m_context(device.getImmediate())
		, m_shaderLibrary(device)
		, m_initProgressCb(std::move(progressCb))
	{
#if defined(TRACY_ENABLE)
		auto* nativeDev = static_cast<ID3D11Device*>(device.getNativeDevice());
		auto* nativeCtx = static_cast<ID3D11DeviceContext*>(device.getNativeContext());
		if (nativeDev && nativeCtx)
		{
			m_tracyD3D11Ctx = TracyD3D11Context(nativeDev, nativeCtx);
		}
#endif
		m_orderedLights.reserve(64);
		initializeResources();
		m_initProgressCb = nullptr;
	}

	void SceneRenderer::reportInitProgress(float fraction, const char* stage, const char* detail)
	{
		if (m_initProgressCb)
		{
			m_initProgressCb(fraction, stage, detail);
		}
	}

	SceneRenderer::~SceneRenderer()
	{
#if defined(TRACY_ENABLE)
		while (m_gpuZoneDepth > 0)
		{
			endGpuPassZone();
		}
		if (m_tracyD3D11Ctx)
		{
			auto* d3d11Ctx = static_cast<tracy::D3D11Ctx*>(m_tracyD3D11Ctx);
			TracyD3D11Destroy(d3d11Ctx);
			m_tracyD3D11Ctx = nullptr;
		}
#endif
		if (m_stagingEntityId)
		{
			static_cast<ID3D11Texture2D*>(m_stagingEntityId)->Release();
			m_stagingEntityId = nullptr;
		}
	}

	void SceneRenderer::initializeResources()
	{
		initializeConstantBuffersAndStates();

		// 9. Shaders & Input Layouts
		const std::vector<RHI::InputElementDesc> inputElements = {
			{ "POSITION", 0, RHI::PixelFormat::R32G32B32_FLOAT, 0, 0, false },
			{ "NORMAL", 0, RHI::PixelFormat::R32G32B32_FLOAT, 0, 12, false },
			{ "TEXCOORD", 0, RHI::PixelFormat::R32G32_FLOAT, 0, 24, false },
			{ "TANGENT", 0, RHI::PixelFormat::R32G32B32A32_FLOAT, 0, 32, false },
			{ "COLOR", 0, RHI::PixelFormat::R32G32B32A32_FLOAT, 0, 48, false }
		};

		enum class ShaderStage { VS, PS, HS, DS };
		struct ShaderEntry
		{
			ShaderStage stage;
			const char* file;
			void* targetPtr;
		};

		const ShaderEntry shaderTable[] = {
			{ ShaderStage::VS, "StandardVS.hlsl",         &m_vsStandard },
			{ ShaderStage::PS, "StandardPS.hlsl",         &m_psStandard },
			{ ShaderStage::VS, "ShadowVS.hlsl",           &m_vsShadow },
			{ ShaderStage::VS, "FullscreenVS.hlsl",       &m_vsFullscreen },
			{ ShaderStage::PS, "SkyPS.hlsl",              &m_psSky },
			{ ShaderStage::PS, "SSAOPS.hlsl",             &m_psSSAO },
			{ ShaderStage::PS, "SSAOBlurPS.hlsl",         &m_psSSAOBlur },
			{ ShaderStage::PS, "BloomPrefilterPS.hlsl",   &m_psBloomPrefilter },
			{ ShaderStage::PS, "BloomDownsamplePS.hlsl",  &m_psBloomDownsample },
			{ ShaderStage::PS, "BloomUpsamplePS.hlsl",    &m_psBloomUpsample },
			{ ShaderStage::PS, "TonemapPS.hlsl",          &m_psTonemap },
			{ ShaderStage::PS, "LocalExposureLumaPS.hlsl", &m_psLocalExposureLuma },
			{ ShaderStage::PS, "LocalExposureDownPS.hlsl", &m_psLocalExposureDown },
			{ ShaderStage::PS, "FXAAPS.hlsl",             &m_psFXAA },
			{ ShaderStage::PS, "DepthCutoutPS.hlsl",      &m_psDepthCutout },
			{ ShaderStage::PS, "ShadowCutoutPS.hlsl",     &m_psShadowCutout },
			{ ShaderStage::PS, "GBufferPS.hlsl",          &m_psGBuffer },
			{ ShaderStage::PS, "DeferredLightingPS.hlsl", &m_psDeferredLighting },
			{ ShaderStage::VS, "DecalVS.hlsl",            &m_vsDecal },
			{ ShaderStage::PS, "DecalPS.hlsl",            &m_psDecal },
			{ ShaderStage::HS, "StandardHS.hlsl",         &m_hsStandard },
			{ ShaderStage::DS, "StandardDS.hlsl",         &m_dsStandard },
			{ ShaderStage::VS, "TerrainVS.hlsl",          &m_vsTerrain },
			{ ShaderStage::PS, "TerrainPS.hlsl",          &m_psTerrain },
			{ ShaderStage::VS, "GrassVS.hlsl",            &m_vsGrass },
			{ ShaderStage::PS, "GrassPS.hlsl",            &m_psGrass },
			{ ShaderStage::VS, "WaterVS.hlsl",            &m_vsWater },
			{ ShaderStage::PS, "WaterPS.hlsl",            &m_psWater },
			{ ShaderStage::PS, "TAAPS.hlsl",              &m_psTAA },
			{ ShaderStage::PS, "SSRPS.hlsl",              &m_psSSR },
			{ ShaderStage::PS, "SubsurfacePS.hlsl",       &m_psSubsurface },
			{ ShaderStage::PS, "MotionBlurPS.hlsl",       &m_psMotionBlur },
			{ ShaderStage::VS, "ShadowParaboloidVS.hlsl", &m_vsShadowParaboloid }
		};

		constexpr size_t shaderCount = std::size(shaderTable);
		for (size_t i = 0; i < shaderCount; ++i)
		{
			const float frac = 0.28f + 0.52f * (static_cast<float>(i) / static_cast<float>(shaderCount));
			reportInitProgress(frac, "Graphics Shaders", shaderTable[i].file);
			switch (shaderTable[i].stage)
			{
			case ShaderStage::VS:
				if (auto r = m_shaderLibrary.getOrCreateVertexShader(shaderTable[i].file); r.isOk())
					*static_cast<std::shared_ptr<RHI::IVertexShader>*>(shaderTable[i].targetPtr) = *r;
				break;
			case ShaderStage::PS:
				if (auto r = m_shaderLibrary.getOrCreatePixelShader(shaderTable[i].file); r.isOk())
					*static_cast<std::shared_ptr<RHI::IPixelShader>*>(shaderTable[i].targetPtr) = *r;
				break;
			case ShaderStage::HS:
				if (auto r = m_shaderLibrary.getOrCreateHullShader(shaderTable[i].file); r.isOk())
					*static_cast<std::shared_ptr<RHI::IHullShader>*>(shaderTable[i].targetPtr) = *r;
				break;
			case ShaderStage::DS:
				if (auto r = m_shaderLibrary.getOrCreateDomainShader(shaderTable[i].file); r.isOk())
					*static_cast<std::shared_ptr<RHI::IDomainShader>*>(shaderTable[i].targetPtr) = *r;
				break;
			}
		}

		if (m_vsStandard)
		{
			auto layoutRes = m_device.createInputLayout(inputElements, m_vsStandard->getBytecode());
			if (layoutRes.isOk()) m_inputLayout = *layoutRes;
		}
		if (m_vsShadow)
		{
			auto shadowLayoutRes = m_device.createInputLayout(inputElements, m_vsShadow->getBytecode());
			if (shadowLayoutRes.isOk()) m_inputLayoutShadow = *shadowLayoutRes;
		}
		if (m_vsShadowParaboloid)
		{
			auto paraLayoutRes = m_device.createInputLayout(inputElements, m_vsShadowParaboloid->getBytecode());
			if (paraLayoutRes.isOk()) m_inputLayoutShadowParaboloid = *paraLayoutRes;
		}

		// Milestone 2: 3D Froxel Volumetric Fog Textures (160x90x64 R16G16B16A16_FLOAT)
		RHI::GpuTextureDesc froxelDesc{};
		froxelDesc.width = 160;
		froxelDesc.height = 90;
		froxelDesc.depth = 64;
		froxelDesc.format = RHI::PixelFormat::R16G16B16A16_FLOAT;
		froxelDesc.bindFlags = RHI::BufferBindFlags::ShaderResource | RHI::BufferBindFlags::UnorderedAccess;
		auto fRawRes = m_device.createTexture(froxelDesc);
		if (fRawRes.isOk()) m_volumetricFogRaw = *fRawRes;
		auto fHist0Res = m_device.createTexture(froxelDesc);
		if (fHist0Res.isOk()) m_volumetricFogHistory[0] = *fHist0Res;
		auto fHist1Res = m_device.createTexture(froxelDesc);
		if (fHist1Res.isOk()) m_volumetricFogHistory[1] = *fHist1Res;
		auto fIntRes = m_device.createTexture(froxelDesc);
		if (fIntRes.isOk()) m_volumetricFogIntegrated = *fIntRes;

		// Milestone 1 (Tier 2/3): DDGI Radiance & Depth Atlases
		RHI::GpuTextureDesc ddgiRadDesc{};
		ddgiRadDesc.width = 512;
		ddgiRadDesc.height = 512;
		ddgiRadDesc.format = RHI::PixelFormat::R16G16B16A16_FLOAT;
		ddgiRadDesc.bindFlags = RHI::BufferBindFlags::ShaderResource | RHI::BufferBindFlags::UnorderedAccess;
		auto ddgiRadRes = m_device.createTexture(ddgiRadDesc);
		if (ddgiRadRes.isOk()) m_ddgiRadianceAtlas = *ddgiRadRes;

		RHI::GpuTextureDesc ddgiRadHistDesc = ddgiRadDesc;
		ddgiRadHistDesc.bindFlags = RHI::BufferBindFlags::ShaderResource;
		auto ddgiRadHistRes = m_device.createTexture(ddgiRadHistDesc);
		if (ddgiRadHistRes.isOk()) m_ddgiRadianceHistory = *ddgiRadHistRes;

		RHI::GpuTextureDesc ddgiDepthDesc{};
		ddgiDepthDesc.width = 512;
		ddgiDepthDesc.height = 1024;
		ddgiDepthDesc.format = RHI::PixelFormat::R16G16_FLOAT;
		ddgiDepthDesc.bindFlags = RHI::BufferBindFlags::ShaderResource | RHI::BufferBindFlags::UnorderedAccess;
		auto ddgiDepthRes = m_device.createTexture(ddgiDepthDesc);
		if (ddgiDepthRes.isOk()) m_ddgiDepthAtlas = *ddgiDepthRes;

		RHI::GpuTextureDesc ddgiDepthHistDesc = ddgiDepthDesc;
		ddgiDepthHistDesc.bindFlags = RHI::BufferBindFlags::ShaderResource;
		auto ddgiDepthHistRes = m_device.createTexture(ddgiDepthHistDesc);
		if (ddgiDepthHistRes.isOk()) m_ddgiDepthHistory = *ddgiDepthHistRes;
		m_ddgiHistoryValid = false;

		// Debug Line Shaders & Dynamic Vertex Buffer (Phase 8)
		auto vsDebugLineRes = m_shaderLibrary.getOrCreateVertexShader("DebugLineVS.hlsl");
		if (vsDebugLineRes.isOk())
		{
			m_vsDebugLine = *vsDebugLineRes;
			const std::vector<RHI::InputElementDesc> debugLineElements = {
				{ "POSITION", 0, RHI::PixelFormat::R32G32B32_FLOAT, 0, 0, false },
				{ "COLOR", 0, RHI::PixelFormat::R32G32B32A32_FLOAT, 0, 12, false }
			};
			auto dlLayoutRes = m_device.createInputLayout(debugLineElements, m_vsDebugLine->getBytecode());
			if (dlLayoutRes.isOk()) m_inputLayoutDebugLine = *dlLayoutRes;
		}
		auto psDebugLineRes = m_shaderLibrary.getOrCreatePixelShader("DebugLinePS.hlsl");
		if (psDebugLineRes.isOk()) m_psDebugLine = *psDebugLineRes;

		m_vbDebugLinesCapacity = 4096;
		RHI::GpuBufferDesc vbDebugDesc{};
		vbDebugDesc.size = m_vbDebugLinesCapacity * sizeof(DebugVertex);
		vbDebugDesc.usage = RHI::BufferUsage::Dynamic;
		vbDebugDesc.bindFlags = RHI::BufferBindFlags::VertexBuffer;
		auto vbDebugRes = m_device.createBuffer(vbDebugDesc);
		if (vbDebugRes.isOk()) m_vbDebugLines = *vbDebugRes;

		m_cachedBatches.reserve(256);
		m_cachedInstances.reserve(16384);
		m_cachedDrawItems.reserve(16384);
		m_cachedTransparentMeshes.reserve(256);
		m_gpuInstanceBufferCapacity = 16384;
		RHI::GpuBufferDesc instBufDesc{};
		instBufDesc.size = m_gpuInstanceBufferCapacity * sizeof(InstanceData);
		instBufDesc.usage = RHI::BufferUsage::Default;
		instBufDesc.bindFlags = RHI::BufferBindFlags::ShaderResource;
		instBufDesc.structureByteStride = sizeof(InstanceData);
		auto instBufRes = m_device.createBuffer(instBufDesc);
		if (instBufRes.isOk()) m_gpuInstanceBuffer = *instBufRes;

		m_grassBladeMesh = createGpuMesh(CreateGrassBladeMesh(5));

		// 10. Default 1x1 Textures (Fix B4: defaultMRPix has R=1, G=1, B=1 so untextured factors scale cleanly)
		RHI::GpuTextureDesc tex1x1{};
		tex1x1.width = 1;
		tex1x1.height = 1;
		tex1x1.format = RHI::PixelFormat::R8G8B8A8_UNORM;
		tex1x1.bindFlags = RHI::BufferBindFlags::ShaderResource;

		const uint32_t whitePix = 0xFFFFFFFF;
		auto wTex = m_device.createTexture(tex1x1, &whitePix);
		if (wTex.isOk()) m_whiteTexture = *wTex;

		const uint32_t flatNormPix = 0xFFFF8080; // RGBA = 128, 128, 255, 255
		auto nTex = m_device.createTexture(tex1x1, &flatNormPix);
		if (nTex.isOk()) m_flatNormalTexture = *nTex;

		const uint32_t defaultMRPix = 0xFFFFFFFF; // RGBA = 255, 255, 255, 255 (AO=1, Rough=1, Metal=1)
		auto mrTex = m_device.createTexture(tex1x1, &defaultMRPix);
		if (mrTex.isOk()) m_defaultMRTexture = *mrTex;

		const uint32_t blackPix = 0xFF000000;
		auto bTex = m_device.createTexture(tex1x1, &blackPix);
		if (bTex.isOk()) m_blackTexture = *bTex;

		// 10b. Generate 2D Split-Sum GGX BRDF LUT
		reportInitProgress(0.84f, "Renderer Targets", "Content/Baked/BrdfLut.dds");
		generateBRDFLUT();

		// 11. Directional Shadow Map Texture (2048x2048 D32_FLOAT)
		RHI::GpuTextureDesc shadowDesc{};
		shadowDesc.width = kShadowMapResolution;
		shadowDesc.height = kShadowMapResolution;
		shadowDesc.format = RHI::PixelFormat::D32_FLOAT;
		shadowDesc.bindFlags = RHI::BufferBindFlags::DepthStencil | RHI::BufferBindFlags::ShaderResource;
		auto shadowRes = m_device.createTexture(shadowDesc);
		if (shadowRes.isOk()) m_shadowMapTexture = *shadowRes;
		m_shadowAtlasAllocator.initialize(kShadowMapResolution, kShadowMapResolution);

		// 12. Seed Builtin Meshes
		auto cubeData = CreateCubeMesh(1.0f);
		auto cubeGpu = createGpuMesh(cubeData);
		m_meshCache[""] = cubeGpu;
		m_meshCache["Cube"] = cubeGpu;
		m_meshCache["cube"] = cubeGpu;
		m_meshCache["cube.obj"] = cubeGpu;
		m_meshCache["builtin:cube"] = cubeGpu;
		m_meshCache["/engine/Content/cube.obj"] = cubeGpu;

		auto sphereData = CreateSphereMesh(0.5f, 16, 32);
		auto sphereGpu = createGpuMesh(sphereData);
		m_meshCache["Sphere"] = sphereGpu;
		m_meshCache["sphere"] = sphereGpu;
		m_meshCache["sphere.obj"] = sphereGpu;
		m_meshCache["builtin:sphere"] = sphereGpu;
		m_meshCache["/engine/Content/sphere.obj"] = sphereGpu;

		auto planeData = CreatePlaneMesh(1.0f, 1.0f);
		auto planeGpu = createGpuMesh(planeData);
		m_meshCache["Plane"] = planeGpu;
		m_meshCache["plane"] = planeGpu;
		m_meshCache["plane.obj"] = planeGpu;
		m_meshCache["builtin:plane"] = planeGpu;
		m_meshCache["/engine/Content/plane.obj"] = planeGpu;

		// Unit billboard quad for particles: XY [-0.5, 0.5] facing -Z
		MeshData quadData;
		quadData.vertices.push_back({ { -0.5f, -0.5f, 0.0f }, { 0.0f, 0.0f, -1.0f }, { 0.0f, 1.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } });
		quadData.vertices.push_back({ {  0.5f, -0.5f, 0.0f }, { 0.0f, 0.0f, -1.0f }, { 1.0f, 1.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } });
		quadData.vertices.push_back({ {  0.5f,  0.5f, 0.0f }, { 0.0f, 0.0f, -1.0f }, { 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } });
		quadData.vertices.push_back({ { -0.5f,  0.5f, 0.0f }, { 0.0f, 0.0f, -1.0f }, { 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } });
		quadData.indices = { 0, 1, 2, 0, 2, 3 };
		m_billboardQuadMesh = createGpuMesh(quadData);

		reportInitProgress(0.95f, "Renderer Targets", "Render pipelines & framebuffers");
		buildDefaultPipelines();
		resize(m_width, m_height);
		reportInitProgress(1.0f, "Renderer Targets", "Renderer ready");
	}

	RenderPipeline& SceneRenderer::getPipeline(RenderPipelineType type) noexcept
	{
		switch (type)
		{
		case RenderPipelineType::Deferred:
			return m_deferredPipeline;
		case RenderPipelineType::Custom:
			return m_customPipeline;
		case RenderPipelineType::ForwardPlus:
		default:
			return m_forwardPipeline;
		}
	}

	const RenderPipeline& SceneRenderer::getPipeline(RenderPipelineType type) const noexcept
	{
		switch (type)
		{
		case RenderPipelineType::Deferred:
			return m_deferredPipeline;
		case RenderPipelineType::Custom:
			return m_customPipeline;
		case RenderPipelineType::ForwardPlus:
		default:
			return m_forwardPipeline;
		}
	}

	void SceneRenderer::buildDefaultPipelines()
	{
		m_forwardPipeline.clear();
		m_forwardPipeline.addLambdaPass("ShadowPass", [this](SceneRenderer&, const RenderScene& s, const RenderView& v) {
			passShadows(s, v);
		});
		m_forwardPipeline.addLambdaPass("VolumetricFogPass", [this](SceneRenderer&, const RenderScene& s, const RenderView& v) {
			passVolumetricFog(s, v);
		});
		m_forwardPipeline.addLambdaPass("DDGIPass", [this](SceneRenderer&, const RenderScene& s, const RenderView&) {
			passDDGI(s);
		});
		m_forwardPipeline.addLambdaPass("DepthPrepass", [this](SceneRenderer&, const RenderScene& s, const RenderView& v) {
			RHI::Viewport vp{ 0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f };
			m_context->setViewport(vp);
			bool ssaoEnabled = s.environment.enableSSAO;
			if (v.overrides.overrideSSAO) ssaoEnabled = v.overrides.enableSSAO;
			if (ssaoEnabled || s.environment.enableContactShadows)
			{
				passDepthPrepass(s);
			}
		});
		m_forwardPipeline.addLambdaPass("SSAOPass", [this](SceneRenderer&, const RenderScene& s, const RenderView& v) {
			passSSAO(s, v);
		});
		m_forwardPipeline.addLambdaPass("ForwardOpaquePass", [this](SceneRenderer&, const RenderScene& s, const RenderView&) {
			passOpaque(s);
		});
		m_forwardPipeline.addLambdaPass("HiZBuildPass", [this](SceneRenderer&, const RenderScene&, const RenderView&) {
			passHiZBuild();
		});
		m_forwardPipeline.addLambdaPass("SSRPass", [this](SceneRenderer&, const RenderScene& s, const RenderView& v) {
			passSSR(s, v);
		});
		m_forwardPipeline.addLambdaPass("DecalPass", [this](SceneRenderer&, const RenderScene& s, const RenderView&) {
			passDecals(s, false);
		});
		m_forwardPipeline.addLambdaPass("TerrainPass", [this](SceneRenderer&, const RenderScene& s, const RenderView&) {
			passTerrain(s);
		});
		m_forwardPipeline.addLambdaPass("FoliagePass", [this](SceneRenderer&, const RenderScene& s, const RenderView&) { passFoliage(s); });
		m_forwardPipeline.addLambdaPass("SkyboxPass", [this](SceneRenderer&, const RenderScene& s, const RenderView&) { passSkybox(s); });
		m_forwardPipeline.addLambdaPass("WaterPass", [this](SceneRenderer&, const RenderScene& s, const RenderView&) { passWater(s); });
		m_forwardPipeline.addLambdaPass("TransparentPass", [this](SceneRenderer&, const RenderScene& s, const RenderView&) { passTransparent(s); });
		m_forwardPipeline.addLambdaPass("SubsurfacePass", [this](SceneRenderer&, const RenderScene& s, const RenderView&) { passSubsurface(s); });
		m_forwardPipeline.addLambdaPass("DebugLinesPass", [this](SceneRenderer&, const RenderScene& s, const RenderView& v) { passDebugLines(s, v); });
		m_forwardPipeline.addLambdaPass("TAAPass", [this](SceneRenderer&, const RenderScene& s, const RenderView& v) { passTAA(s, v); });
		m_forwardPipeline.addLambdaPass("MotionBlurPass", [this](SceneRenderer&, const RenderScene& s, const RenderView& v) { passMotionBlur(s, v); });
		m_forwardPipeline.addLambdaPass("AutoExposurePass", [this](SceneRenderer&, const RenderScene& s, const RenderView& v) { passAutoExposure(s, v); });
		m_forwardPipeline.addLambdaPass("BloomPass", [this](SceneRenderer&, const RenderScene& s, const RenderView&) { passBloom(s); });
		m_forwardPipeline.addLambdaPass("PostProcessPass", [this](SceneRenderer&, const RenderScene& s, const RenderView& v) { passPostProcess(s, v); });

		m_deferredPipeline.clear();
		m_deferredPipeline.addLambdaPass("ShadowPass", [this](SceneRenderer&, const RenderScene& s, const RenderView& v) { passShadows(s, v); });
		m_deferredPipeline.addLambdaPass("VolumetricFogPass", [this](SceneRenderer&, const RenderScene& s, const RenderView& v) { passVolumetricFog(s, v); });
		m_deferredPipeline.addLambdaPass("DDGIPass", [this](SceneRenderer&, const RenderScene& s, const RenderView&) { passDDGI(s); });
		m_deferredPipeline.addLambdaPass("GBufferPass", [this](SceneRenderer&, const RenderScene& s, const RenderView&) {
			RHI::Viewport vp{ 0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f };
			m_context->setViewport(vp);
			passGBuffer(s);
		});
		m_deferredPipeline.addLambdaPass("HiZBuildPass", [this](SceneRenderer&, const RenderScene&, const RenderView&) { passHiZBuild(); });
		m_deferredPipeline.addLambdaPass("SSRPass", [this](SceneRenderer&, const RenderScene& s, const RenderView& v) { passSSR(s, v); });
		m_deferredPipeline.addLambdaPass("DecalPass", [this](SceneRenderer&, const RenderScene& s, const RenderView&) { passDecals(s, true); });
		m_deferredPipeline.addLambdaPass("SSAOPass", [this](SceneRenderer&, const RenderScene& s, const RenderView& v) { passSSAO(s, v); });
		m_deferredPipeline.addLambdaPass("DeferredLightingPass", [this](SceneRenderer&, const RenderScene& s, const RenderView&) { passDeferredLighting(s); });
		m_deferredPipeline.addLambdaPass("SubsurfacePass", [this](SceneRenderer&, const RenderScene& s, const RenderView&) { passSubsurface(s); });
		m_deferredPipeline.addLambdaPass("TerrainPass", [this](SceneRenderer&, const RenderScene& s, const RenderView&) { passTerrain(s); });
		m_deferredPipeline.addLambdaPass("FoliagePass", [this](SceneRenderer&, const RenderScene& s, const RenderView&) { passFoliage(s); });
		m_deferredPipeline.addLambdaPass("SkyboxPass", [this](SceneRenderer&, const RenderScene& s, const RenderView&) { passSkybox(s); });
		m_deferredPipeline.addLambdaPass("WaterPass", [this](SceneRenderer&, const RenderScene& s, const RenderView&) { passWater(s); });
		m_deferredPipeline.addLambdaPass("TransparentPass", [this](SceneRenderer&, const RenderScene& s, const RenderView&) { passTransparent(s); });
		m_deferredPipeline.addLambdaPass("DebugLinesPass", [this](SceneRenderer&, const RenderScene& s, const RenderView& v) { passDebugLines(s, v); });
		m_deferredPipeline.addLambdaPass("TAAPass", [this](SceneRenderer&, const RenderScene& s, const RenderView& v) { passTAA(s, v); });
		m_deferredPipeline.addLambdaPass("MotionBlurPass", [this](SceneRenderer&, const RenderScene& s, const RenderView& v) { passMotionBlur(s, v); });
		m_deferredPipeline.addLambdaPass("AutoExposurePass", [this](SceneRenderer&, const RenderScene& s, const RenderView& v) { passAutoExposure(s, v); });
		m_deferredPipeline.addLambdaPass("BloomPass", [this](SceneRenderer&, const RenderScene& s, const RenderView&) { passBloom(s); });
		m_deferredPipeline.addLambdaPass("PostProcessPass", [this](SceneRenderer&, const RenderScene& s, const RenderView& v) { passPostProcess(s, v); });
	}
}
