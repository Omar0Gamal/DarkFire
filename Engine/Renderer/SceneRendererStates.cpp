#include "SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include <algorithm>
#include <array>
#include <d3d11.h>

namespace Core::Renderer
{
	void SceneRenderer::initializeConstantBuffersAndStates()
	{
		m_uploadRing.initialize(m_device, 16 * 1024 * 1024);

		// 1. PerFrame Constant Buffer
		RHI::GpuBufferDesc frameDesc{};
		frameDesc.size = sizeof(CBPerFrame);
		frameDesc.usage = RHI::BufferUsage::Default;
		frameDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto frameRes = m_device.createBuffer(frameDesc);
		if (frameRes.isOk()) m_cbFrame = *frameRes;

		// 2. PerView Constant Buffer
		RHI::GpuBufferDesc viewDesc{};
		viewDesc.size = sizeof(CBPerView);
		viewDesc.usage = RHI::BufferUsage::Default;
		viewDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto viewRes = m_device.createBuffer(viewDesc);
		if (viewRes.isOk()) m_cbView = *viewRes;

		// 3. PerPass Constant Buffer
		RHI::GpuBufferDesc passDesc{};
		passDesc.size = sizeof(CBPerPass);
		passDesc.usage = RHI::BufferUsage::Default;
		passDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto passRes = m_device.createBuffer(passDesc);
		if (passRes.isOk()) m_cbPass = *passRes;

		// 4. PerMaterial Constant Buffer
		RHI::GpuBufferDesc matDesc{};
		matDesc.size = sizeof(CBPerMaterial);
		matDesc.usage = RHI::BufferUsage::Default;
		matDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto matRes = m_device.createBuffer(matDesc);
		if (matRes.isOk()) m_cbMaterial = *matRes;

		// 5. Directional Shadow Constant Buffer
		RHI::GpuBufferDesc shadowBufDesc{};
		shadowBufDesc.size = sizeof(CBShadow);
		shadowBufDesc.usage = RHI::BufferUsage::Default;
		shadowBufDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto shadowBufRes = m_device.createBuffer(shadowBufDesc);
		if (shadowBufRes.isOk()) m_cbShadow = *shadowBufRes;

		// 6. PostProcess & Feature Constant Buffers
		RHI::GpuBufferDesc ppDesc{};
		ppDesc.size = sizeof(CBPostProcess);
		ppDesc.usage = RHI::BufferUsage::Default;
		ppDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto ppRes = m_device.createBuffer(ppDesc);
		if (ppRes.isOk()) m_cbPostProcess = *ppRes;

		RHI::GpuBufferDesc envDesc{};
		envDesc.size = sizeof(CBEnvironment);
		envDesc.usage = RHI::BufferUsage::Default;
		envDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto envRes = m_device.createBuffer(envDesc);
		if (envRes.isOk()) m_cbEnvironment = *envRes;

		RHI::GpuBufferDesc ssaoDesc{};
		ssaoDesc.size = sizeof(CBSSAO);
		ssaoDesc.usage = RHI::BufferUsage::Default;
		ssaoDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto ssaoRes = m_device.createBuffer(ssaoDesc);
		if (ssaoRes.isOk()) m_cbSSAO = *ssaoRes;

		RHI::GpuBufferDesc blurDesc{};
		blurDesc.size = 16;
		blurDesc.usage = RHI::BufferUsage::Default;
		blurDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto blurRes = m_device.createBuffer(blurDesc);
		if (blurRes.isOk()) m_cbSSAOBlur = *blurRes;

		RHI::GpuBufferDesc bloomDesc{};
		bloomDesc.size = sizeof(CBBloom);
		bloomDesc.usage = RHI::BufferUsage::Default;
		bloomDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto bloomRes = m_device.createBuffer(bloomDesc);
		if (bloomRes.isOk()) m_cbBloom = *bloomRes;

		RHI::GpuBufferDesc fxaaDesc{};
		fxaaDesc.size = sizeof(CBFXAA);
		fxaaDesc.usage = RHI::BufferUsage::Default;
		fxaaDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto fxaaRes = m_device.createBuffer(fxaaDesc);
		if (fxaaRes.isOk()) m_cbFXAA = *fxaaRes;

		// Nature Constant Buffers (Phases 5-7)
		RHI::GpuBufferDesc terrainDesc{};
		terrainDesc.size = sizeof(CBTerrain);
		terrainDesc.usage = RHI::BufferUsage::Default;
		terrainDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto terrainRes = m_device.createBuffer(terrainDesc);
		if (terrainRes.isOk()) m_cbTerrain = *terrainRes;

		RHI::GpuBufferDesc foliageDesc{};
		foliageDesc.size = sizeof(CBFoliage);
		foliageDesc.usage = RHI::BufferUsage::Default;
		foliageDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto foliageRes = m_device.createBuffer(foliageDesc);
		if (foliageRes.isOk()) m_cbFoliage = *foliageRes;

		RHI::GpuBufferDesc waterDesc{};
		waterDesc.size = sizeof(CBWater);
		waterDesc.usage = RHI::BufferUsage::Default;
		waterDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto waterRes = m_device.createBuffer(waterDesc);
		if (waterRes.isOk()) m_cbWater = *waterRes;

		// Milestone 1 (Tier 2/3): Hi-Z SSR, DDGI & Subsurface Scattering Constant Buffers
		RHI::GpuBufferDesc ssrCbDesc{};
		ssrCbDesc.size = sizeof(CBSSR);
		ssrCbDesc.usage = RHI::BufferUsage::Default;
		ssrCbDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto ssrCbRes = m_device.createBuffer(ssrCbDesc);
		if (ssrCbRes.isOk()) m_cbSSR = *ssrCbRes;

		RHI::GpuBufferDesc ddgiCbDesc{};
		ddgiCbDesc.size = sizeof(CBDDGI);
		ddgiCbDesc.usage = RHI::BufferUsage::Default;
		ddgiCbDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto ddgiCbRes = m_device.createBuffer(ddgiCbDesc);
		if (ddgiCbRes.isOk()) m_cbDDGI = *ddgiCbRes;

		RHI::GpuBufferDesc sssCbDesc{};
		sssCbDesc.size = sizeof(CBSSS);
		sssCbDesc.usage = RHI::BufferUsage::Default;
		sssCbDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto sssCbRes = m_device.createBuffer(sssCbDesc);
		if (sssCbRes.isOk()) m_cbSSS = *sssCbRes;

		// Milestone 2: Atmospheric Lighting, Volumetrics & Camera VFX Constant & Structured Buffers
		RHI::GpuBufferDesc mbCbDesc{};
		mbCbDesc.size = sizeof(CBMotionBlur);
		mbCbDesc.usage = RHI::BufferUsage::Default;
		mbCbDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto mbCbRes = m_device.createBuffer(mbCbDesc);
		if (mbCbRes.isOk()) m_cbMotionBlur = *mbCbRes;

		RHI::GpuBufferDesc vfCbDesc{};
		vfCbDesc.size = sizeof(CBVolumetricFog);
		vfCbDesc.usage = RHI::BufferUsage::Default;
		vfCbDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto vfCbRes = m_device.createBuffer(vfCbDesc);
		if (vfCbRes.isOk()) m_cbVolumetricFog = *vfCbRes;

		RHI::GpuBufferDesc vfiCbDesc{};
		vfiCbDesc.size = sizeof(CBVolumetricFogIntegrate);
		vfiCbDesc.usage = RHI::BufferUsage::Default;
		vfiCbDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto vfiCbRes = m_device.createBuffer(vfiCbDesc);
		if (vfiCbRes.isOk()) m_cbVolumetricFogIntegrate = *vfiCbRes;

		RHI::GpuBufferDesc histCbDesc{};
		histCbDesc.size = sizeof(CBLuminanceHistogram);
		histCbDesc.usage = RHI::BufferUsage::Default;
		histCbDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto histCbRes = m_device.createBuffer(histCbDesc);
		if (histCbRes.isOk()) m_cbHistogram = *histCbRes;

		RHI::GpuBufferDesc avgCbDesc{};
		avgCbDesc.size = sizeof(CBLuminanceAverage);
		avgCbDesc.usage = RHI::BufferUsage::Default;
		avgCbDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto avgCbRes = m_device.createBuffer(avgCbDesc);
		if (avgCbRes.isOk()) m_cbAverage = *avgCbRes;

		RHI::GpuBufferDesc psCbDesc{};
		psCbDesc.size = sizeof(CBParaboloidShadow);
		psCbDesc.usage = RHI::BufferUsage::Default;
		psCbDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto psCbRes = m_device.createBuffer(psCbDesc);
		if (psCbRes.isOk()) m_cbParaboloidShadow = *psCbRes;

		RHI::GpuBufferDesc lumaHistDesc{};
		lumaHistDesc.size = sizeof(uint32_t) * 64;
		lumaHistDesc.usage = RHI::BufferUsage::Default;
		lumaHistDesc.bindFlags = RHI::BufferBindFlags::ShaderResource | RHI::BufferBindFlags::UnorderedAccess;
		lumaHistDesc.structureByteStride = sizeof(uint32_t);
		auto lumaHistRes = m_device.createBuffer(lumaHistDesc);
		if (lumaHistRes.isOk()) m_bufLuminanceHistogram = *lumaHistRes;

		RHI::GpuBufferDesc lumaAvgDesc{};
		lumaAvgDesc.size = sizeof(float) * 4;
		lumaAvgDesc.usage = RHI::BufferUsage::Default;
		lumaAvgDesc.bindFlags = RHI::BufferBindFlags::ShaderResource | RHI::BufferBindFlags::UnorderedAccess;
		lumaAvgDesc.structureByteStride = sizeof(float);
		auto lumaAvgRes = m_device.createBuffer(lumaAvgDesc);
		if (lumaAvgRes.isOk())
		{
			m_bufAdaptedLuminance = *lumaAvgRes;
			const float initLuma[4] = { 0.18f, 1.0f, 0.0f, 0.0f };
			if (m_context) m_context->updateSubresource(m_bufAdaptedLuminance, initLuma, sizeof(initLuma));
		}

		// Tier 1: TAA, Clustered Lighting & GPU Culling Constant Buffers
		RHI::GpuBufferDesc taaCbDesc{};
		taaCbDesc.size = sizeof(CBTAA);
		taaCbDesc.usage = RHI::BufferUsage::Default;
		taaCbDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto taaCbRes = m_device.createBuffer(taaCbDesc);
		if (taaCbRes.isOk()) m_cbTAA = *taaCbRes;

		RHI::GpuBufferDesc cbClusterBuildDesc{};
		cbClusterBuildDesc.size = sizeof(CBClusterBuild);
		cbClusterBuildDesc.usage = RHI::BufferUsage::Default;
		cbClusterBuildDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto cbClusterBuildRes = m_device.createBuffer(cbClusterBuildDesc);
		if (cbClusterBuildRes.isOk()) m_cbClusterBuild = *cbClusterBuildRes;

		RHI::GpuBufferDesc cbClusterAssignDesc{};
		cbClusterAssignDesc.size = sizeof(CBClusterAssign);
		cbClusterAssignDesc.usage = RHI::BufferUsage::Default;
		cbClusterAssignDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto cbClusterAssignRes = m_device.createBuffer(cbClusterAssignDesc);
		if (cbClusterAssignRes.isOk()) m_cbClusterAssign = *cbClusterAssignRes;

		RHI::GpuBufferDesc cbCullDesc{};
		cbCullDesc.size = sizeof(CBCullData);
		cbCullDesc.usage = RHI::BufferUsage::Default;
		cbCullDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto cbCullRes = m_device.createBuffer(cbCullDesc);
		if (cbCullRes.isOk()) m_cbCull = *cbCullRes;

		// Clustered Dynamic Lighting 16x16x24 Buffers (6,144 clusters)
		RHI::GpuBufferDesc aabbBufDesc{};
		aabbBufDesc.size = 6144 * sizeof(ClusterAABB);
		aabbBufDesc.usage = RHI::BufferUsage::Default;
		aabbBufDesc.bindFlags = RHI::BufferBindFlags::ShaderResource | RHI::BufferBindFlags::UnorderedAccess;
		aabbBufDesc.structureByteStride = sizeof(ClusterAABB);
		auto aabbRes = m_device.createBuffer(aabbBufDesc);
		if (aabbRes.isOk()) m_bufClusterAABBs = *aabbRes;

		RHI::GpuBufferDesc gridBufDesc{};
		gridBufDesc.size = 6144 * sizeof(uint32_t) * 2; // uint2
		gridBufDesc.usage = RHI::BufferUsage::Default;
		gridBufDesc.bindFlags = RHI::BufferBindFlags::ShaderResource | RHI::BufferBindFlags::UnorderedAccess;
		gridBufDesc.structureByteStride = sizeof(uint32_t) * 2;
		auto gridRes = m_device.createBuffer(gridBufDesc);
		if (gridRes.isOk()) m_bufClusterGrid = *gridRes;

		RHI::GpuBufferDesc lightIdxBufDesc{};
		lightIdxBufDesc.size = 6144 * 64 * sizeof(uint32_t); // 393,216 indices
		lightIdxBufDesc.usage = RHI::BufferUsage::Default;
		lightIdxBufDesc.bindFlags = RHI::BufferBindFlags::ShaderResource | RHI::BufferBindFlags::UnorderedAccess;
		lightIdxBufDesc.structureByteStride = sizeof(uint32_t);
		auto lightIdxRes = m_device.createBuffer(lightIdxBufDesc);
		if (lightIdxRes.isOk()) m_bufClusterLightIndices = *lightIdxRes;

		RHI::GpuBufferDesc counterBufDesc{};
		counterBufDesc.size = 16;
		counterBufDesc.usage = RHI::BufferUsage::Default;
		counterBufDesc.bindFlags = RHI::BufferBindFlags::UnorderedAccess;
		counterBufDesc.structureByteStride = sizeof(uint32_t);
		auto counterRes = m_device.createBuffer(counterBufDesc);
		if (counterRes.isOk()) m_bufClusterCounter = *counterRes;

		// Initialize Compute Kernels
		struct ComputeKernelEntry
		{
			ComputeKernel* kernel;
			const char* name;
			const char* file;
			uint32_t cbSize;
		};

		const ComputeKernelEntry kernels[] = {
			{ &m_csClusterBuild,          "ClusterBuildAABBsCS",      "ClusterBuildAABBsCS.hlsl",      sizeof(CBClusterBuild) },
			{ &m_csClusterAssign,         "ClusterLightAssignCS",     "ClusterLightAssignCS.hlsl",     sizeof(CBClusterAssign) },
			{ &m_csCullInstances,         "CullInstancesCS",          "CullInstancesCS.hlsl",          sizeof(CBCullData) },
			{ &m_csHiZBuild,              "HiZBuildCS",               "HiZBuildCS.hlsl",               sizeof(Math::Vector4) },
			{ &m_csDDGIRadianceGather,    "DDGIRadianceGatherCS",     "DDGIRadianceGatherCS.hlsl",     sizeof(CBDDGI) },
			{ &m_csDDGIDepthGather,       "DDGIDepthGatherCS",        "DDGIDepthGatherCS.hlsl",        sizeof(CBDDGI) },
			{ &m_csTileMax,               "TileMaxCS",                "TileMaxCS.hlsl",                sizeof(uint32_t) * 4 },
			{ &m_csNeighborMax,           "NeighborMaxCS",            "NeighborMaxCS.hlsl",            sizeof(uint32_t) * 4 },
			{ &m_csVolumetricFog,         "VolumetricFogCS",          "VolumetricFogCS.hlsl",          sizeof(CBVolumetricFog) },
			{ &m_csVolumetricFogIntegrate,"VolumetricFogIntegrateCS", "VolumetricFogIntegrateCS.hlsl", sizeof(CBVolumetricFogIntegrate) },
			{ &m_csLuminanceHistogram,    "LuminanceHistogramCS",     "LuminanceHistogramCS.hlsl",     sizeof(CBLuminanceHistogram) },
			{ &m_csLuminanceAverage,      "LuminanceAverageCS",       "LuminanceAverageCS.hlsl",       sizeof(CBLuminanceAverage) }
		};

		constexpr size_t kernelCount = std::size(kernels);
		for (size_t i = 0; i < kernelCount; ++i)
		{
			const float frac = 0.02f + 0.25f * (static_cast<float>(i) / static_cast<float>(kernelCount));
			reportInitProgress(frac, "Compute Shaders", kernels[i].file);
			kernels[i].kernel->init(m_device, m_shaderLibrary, kernels[i].name, kernels[i].file, kernels[i].cbSize);
		}

		// 7. Lights Structured Buffer (Support up to 64 lights per pass)
		RHI::GpuBufferDesc lightDesc{};
		lightDesc.size = sizeof(LightData) * 64;
		lightDesc.usage = RHI::BufferUsage::Default;
		lightDesc.bindFlags = RHI::BufferBindFlags::ShaderResource;
		lightDesc.structureByteStride = sizeof(LightData);
		auto lightRes = m_device.createBuffer(lightDesc);
		if (lightRes.isOk()) m_bufLights = *lightRes;

		RHI::GpuBufferDesc ddgiPrimDesc{};
		ddgiPrimDesc.size = sizeof(DDGIScenePrimitive) * kMaxDDGIPrimitives;
		ddgiPrimDesc.usage = RHI::BufferUsage::Default;
		ddgiPrimDesc.bindFlags = RHI::BufferBindFlags::ShaderResource;
		ddgiPrimDesc.structureByteStride = sizeof(DDGIScenePrimitive);
		auto ddgiPrimRes = m_device.createBuffer(ddgiPrimDesc);
		if (ddgiPrimRes.isOk()) m_bufDDGIPrimitives = *ddgiPrimRes;

		RHI::GpuBufferDesc ddgiOffsetDesc{};
		ddgiOffsetDesc.size = sizeof(Math::Vector4) * kMaxDDGIProbes;
		ddgiOffsetDesc.usage = RHI::BufferUsage::Default;
		ddgiOffsetDesc.bindFlags = RHI::BufferBindFlags::ShaderResource;
		ddgiOffsetDesc.structureByteStride = sizeof(Math::Vector4);
		auto ddgiOffsetRes = m_device.createBuffer(ddgiOffsetDesc);
		if (ddgiOffsetRes.isOk()) m_bufDDGIProbeOffsets = *ddgiOffsetRes;

		// 8. Pipeline States
		RHI::RasterizerStateDesc rsDesc{};
		rsDesc.fillMode = RHI::FillMode::Solid;
		rsDesc.cullMode = RHI::CullMode::Back;
		rsDesc.frontCounterClockwise = false;
		m_rsSolid = m_device.getOrCreateRasterizerState(rsDesc);

		RHI::RasterizerStateDesc rsNoneDesc{};
		rsNoneDesc.fillMode = RHI::FillMode::Solid;
		rsNoneDesc.cullMode = RHI::CullMode::None;
		rsNoneDesc.frontCounterClockwise = false;
		m_rsCullNone = m_device.getOrCreateRasterizerState(rsNoneDesc);

		// Shadow pass: Standard depth test (LessEqual), write enabled
		RHI::DepthStencilStateDesc dsShadowDesc{};
		dsShadowDesc.depthEnable = true;
		dsShadowDesc.depthWrite = true;
		dsShadowDesc.depthFunc = RHI::ComparisonFunc::LessEqual;
		m_dssShadow = m_device.getOrCreateDepthStencilState(dsShadowDesc);

		// Depth Prepass: test & write GreaterEqual (Reversed-Z)
		RHI::DepthStencilStateDesc dsPrepassDesc{};
		dsPrepassDesc.depthEnable = true;
		dsPrepassDesc.depthWrite = true;
		dsPrepassDesc.depthFunc = RHI::ComparisonFunc::GreaterEqual;
		m_dssDepthPrepass = m_device.getOrCreateDepthStencilState(dsPrepassDesc);

		// Opaque Pass: test & write GreaterEqual (Reversed-Z)
		RHI::DepthStencilStateDesc dsDesc{};
		dsDesc.depthEnable = true;
		dsDesc.depthWrite = true;
		dsDesc.depthFunc = RHI::ComparisonFunc::GreaterEqual;
		m_dssOpaque = m_device.getOrCreateDepthStencilState(dsDesc);

		// Skybox: depth == 0.0 (far plane in reversed-Z), no depth write
		RHI::DepthStencilStateDesc dsSkyDesc{};
		dsSkyDesc.depthEnable = true;
		dsSkyDesc.depthWrite = false;
		dsSkyDesc.depthFunc = RHI::ComparisonFunc::Equal;
		m_dssSky = m_device.getOrCreateDepthStencilState(dsSkyDesc);

		// Transparent: depth test GreaterEqual, no depth write
		RHI::DepthStencilStateDesc dsTransDesc{};
		dsTransDesc.depthEnable = true;
		dsTransDesc.depthWrite = false;
		dsTransDesc.depthFunc = RHI::ComparisonFunc::GreaterEqual;
		m_dssTransparent = m_device.getOrCreateDepthStencilState(dsTransDesc);

		// Blend States
		RHI::BlendStateDesc bsAlpha{};
		bsAlpha.blendEnable = true;
		bsAlpha.srcBlend = RHI::BlendFactor::SrcAlpha;
		bsAlpha.destBlend = RHI::BlendFactor::InvSrcAlpha;
		bsAlpha.blendOp = RHI::BlendOp::Add;
		bsAlpha.srcBlendAlpha = RHI::BlendFactor::One;
		bsAlpha.destBlendAlpha = RHI::BlendFactor::Zero;
		bsAlpha.blendOpAlpha = RHI::BlendOp::Add;
		m_bsAlphaBlend = m_device.getOrCreateBlendState(bsAlpha);

		RHI::BlendStateDesc bsAdd{};
		bsAdd.blendEnable = true;
		bsAdd.srcBlend = RHI::BlendFactor::One;
		bsAdd.destBlend = RHI::BlendFactor::One;
		bsAdd.blendOp = RHI::BlendOp::Add;
		bsAdd.srcBlendAlpha = RHI::BlendFactor::One;
		bsAdd.destBlendAlpha = RHI::BlendFactor::One;
		bsAdd.blendOpAlpha = RHI::BlendOp::Add;
		m_bsAdditive = m_device.getOrCreateBlendState(bsAdd);

		RHI::BlendStateDesc bsPma{};
		bsPma.blendEnable = true;
		bsPma.srcBlend = RHI::BlendFactor::One;
		bsPma.destBlend = RHI::BlendFactor::InvSrcAlpha;
		bsPma.blendOp = RHI::BlendOp::Add;
		bsPma.srcBlendAlpha = RHI::BlendFactor::One;
		bsPma.destBlendAlpha = RHI::BlendFactor::InvSrcAlpha;
		bsPma.blendOpAlpha = RHI::BlendOp::Add;
		m_bsPremultipliedAlpha = m_device.getOrCreateBlendState(bsPma);

		// Samplers
		RHI::SamplerStateDesc smpLinearWrap{};
		smpLinearWrap.filter = RHI::FilterMode::Linear;
		smpLinearWrap.addressU = RHI::AddressMode::Wrap;
		smpLinearWrap.addressV = RHI::AddressMode::Wrap;
		smpLinearWrap.addressW = RHI::AddressMode::Wrap;
		m_samplerLinearWrap = m_device.getOrCreateSamplerState(smpLinearWrap);

		RHI::SamplerStateDesc smpAnisoWrap{};
		smpAnisoWrap.filter = RHI::FilterMode::Anisotropic;
		smpAnisoWrap.maxAnisotropy = 16;
		smpAnisoWrap.addressU = RHI::AddressMode::Wrap;
		smpAnisoWrap.addressV = RHI::AddressMode::Wrap;
		smpAnisoWrap.addressW = RHI::AddressMode::Wrap;
		m_samplerAnisoWrap = m_device.getOrCreateSamplerState(smpAnisoWrap);

		RHI::SamplerStateDesc smpLinearClamp{};
		smpLinearClamp.filter = RHI::FilterMode::Linear;
		smpLinearClamp.addressU = RHI::AddressMode::Clamp;
		smpLinearClamp.addressV = RHI::AddressMode::Clamp;
		smpLinearClamp.addressW = RHI::AddressMode::Clamp;
		m_samplerLinearClamp = m_device.getOrCreateSamplerState(smpLinearClamp);

		RHI::SamplerStateDesc smpPointClamp{};
		smpPointClamp.filter = RHI::FilterMode::Point;
		smpPointClamp.addressU = RHI::AddressMode::Clamp;
		smpPointClamp.addressV = RHI::AddressMode::Clamp;
		smpPointClamp.addressW = RHI::AddressMode::Clamp;
		m_samplerPointClamp = m_device.getOrCreateSamplerState(smpPointClamp);

		// Directional Shadow Comparison Sampler (LessEqual, Border 1.0)
		RHI::SamplerStateDesc smpShadow{};
		smpShadow.filter = RHI::FilterMode::Linear;
		smpShadow.addressU = RHI::AddressMode::Border;
		smpShadow.addressV = RHI::AddressMode::Border;
		smpShadow.addressW = RHI::AddressMode::Border;
		smpShadow.comparisonFunc = RHI::ComparisonFunc::LessEqual;
		smpShadow.borderColor[0] = 1.0f;
		smpShadow.borderColor[1] = 1.0f;
		smpShadow.borderColor[2] = 1.0f;
		smpShadow.borderColor[3] = 1.0f;
		m_samplerShadow = m_device.getOrCreateSamplerState(smpShadow);

	}
}
