#include "SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include <algorithm>
#include <array>
#include <d3d11.h>

namespace df::renderer
{
	void SceneRenderer::initializeConstantBuffersAndStates()
	{
		m_uploadRing.initialize(m_device, 16 * 1024 * 1024);

		// 1. PerFrame Constant Buffer
		rhi::GpuBufferDesc frameDesc{};
		frameDesc.size = sizeof(CBPerFrame);
		frameDesc.usage = rhi::BufferUsage::Default;
		frameDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto frameRes = m_device.createBuffer(frameDesc);
		if (frameRes.isOk()) m_cbFrame = *frameRes;

		// 2. PerView Constant Buffer
		rhi::GpuBufferDesc viewDesc{};
		viewDesc.size = sizeof(CBPerView);
		viewDesc.usage = rhi::BufferUsage::Default;
		viewDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto viewRes = m_device.createBuffer(viewDesc);
		if (viewRes.isOk()) m_cbView = *viewRes;

		// 3. PerPass Constant Buffer
		rhi::GpuBufferDesc passDesc{};
		passDesc.size = sizeof(CBPerPass);
		passDesc.usage = rhi::BufferUsage::Default;
		passDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto passRes = m_device.createBuffer(passDesc);
		if (passRes.isOk()) m_cbPass = *passRes;

		// 4. PerMaterial Constant Buffer
		rhi::GpuBufferDesc matDesc{};
		matDesc.size = sizeof(CBPerMaterial);
		matDesc.usage = rhi::BufferUsage::Default;
		matDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto matRes = m_device.createBuffer(matDesc);
		if (matRes.isOk()) m_cbMaterial = *matRes;

		// 5. Directional Shadow Constant Buffer
		rhi::GpuBufferDesc shadowBufDesc{};
		shadowBufDesc.size = sizeof(CBShadow);
		shadowBufDesc.usage = rhi::BufferUsage::Default;
		shadowBufDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto shadowBufRes = m_device.createBuffer(shadowBufDesc);
		if (shadowBufRes.isOk()) m_cbShadow = *shadowBufRes;

		// 6. PostProcess & Feature Constant Buffers
		rhi::GpuBufferDesc ppDesc{};
		ppDesc.size = sizeof(CBPostProcess);
		ppDesc.usage = rhi::BufferUsage::Default;
		ppDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto ppRes = m_device.createBuffer(ppDesc);
		if (ppRes.isOk()) m_cbPostProcess = *ppRes;

		rhi::GpuBufferDesc envDesc{};
		envDesc.size = sizeof(CBEnvironment);
		envDesc.usage = rhi::BufferUsage::Default;
		envDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto envRes = m_device.createBuffer(envDesc);
		if (envRes.isOk()) m_cbEnvironment = *envRes;

		rhi::GpuBufferDesc ssaoDesc{};
		ssaoDesc.size = sizeof(CBSSAO);
		ssaoDesc.usage = rhi::BufferUsage::Default;
		ssaoDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto ssaoRes = m_device.createBuffer(ssaoDesc);
		if (ssaoRes.isOk()) m_cbSSAO = *ssaoRes;

		rhi::GpuBufferDesc blurDesc{};
		blurDesc.size = 16;
		blurDesc.usage = rhi::BufferUsage::Default;
		blurDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto blurRes = m_device.createBuffer(blurDesc);
		if (blurRes.isOk()) m_cbSSAOBlur = *blurRes;

		rhi::GpuBufferDesc bloomDesc{};
		bloomDesc.size = sizeof(CBBloom);
		bloomDesc.usage = rhi::BufferUsage::Default;
		bloomDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto bloomRes = m_device.createBuffer(bloomDesc);
		if (bloomRes.isOk()) m_cbBloom = *bloomRes;

		rhi::GpuBufferDesc fxaaDesc{};
		fxaaDesc.size = sizeof(CBFXAA);
		fxaaDesc.usage = rhi::BufferUsage::Default;
		fxaaDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto fxaaRes = m_device.createBuffer(fxaaDesc);
		if (fxaaRes.isOk()) m_cbFXAA = *fxaaRes;

		// Nature Constant Buffers (Phases 5-7)
		rhi::GpuBufferDesc terrainDesc{};
		terrainDesc.size = sizeof(CBTerrain);
		terrainDesc.usage = rhi::BufferUsage::Default;
		terrainDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto terrainRes = m_device.createBuffer(terrainDesc);
		if (terrainRes.isOk()) m_cbTerrain = *terrainRes;

		rhi::GpuBufferDesc foliageDesc{};
		foliageDesc.size = sizeof(CBFoliage);
		foliageDesc.usage = rhi::BufferUsage::Default;
		foliageDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto foliageRes = m_device.createBuffer(foliageDesc);
		if (foliageRes.isOk()) m_cbFoliage = *foliageRes;

		rhi::GpuBufferDesc waterDesc{};
		waterDesc.size = sizeof(CBWater);
		waterDesc.usage = rhi::BufferUsage::Default;
		waterDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto waterRes = m_device.createBuffer(waterDesc);
		if (waterRes.isOk()) m_cbWater = *waterRes;

		// Milestone 1 (Tier 2/3): Hi-Z SSR, DDGI & Subsurface Scattering Constant Buffers
		rhi::GpuBufferDesc ssrCbDesc{};
		ssrCbDesc.size = sizeof(CBSSR);
		ssrCbDesc.usage = rhi::BufferUsage::Default;
		ssrCbDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto ssrCbRes = m_device.createBuffer(ssrCbDesc);
		if (ssrCbRes.isOk()) m_cbSSR = *ssrCbRes;

		rhi::GpuBufferDesc ddgiCbDesc{};
		ddgiCbDesc.size = sizeof(CBDDGI);
		ddgiCbDesc.usage = rhi::BufferUsage::Default;
		ddgiCbDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto ddgiCbRes = m_device.createBuffer(ddgiCbDesc);
		if (ddgiCbRes.isOk()) m_cbDDGI = *ddgiCbRes;

		rhi::GpuBufferDesc sssCbDesc{};
		sssCbDesc.size = sizeof(CBSSS);
		sssCbDesc.usage = rhi::BufferUsage::Default;
		sssCbDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto sssCbRes = m_device.createBuffer(sssCbDesc);
		if (sssCbRes.isOk()) m_cbSSS = *sssCbRes;

		// Milestone 2: Atmospheric Lighting, Volumetrics & Camera VFX Constant & Structured Buffers
		rhi::GpuBufferDesc mbCbDesc{};
		mbCbDesc.size = sizeof(CBMotionBlur);
		mbCbDesc.usage = rhi::BufferUsage::Default;
		mbCbDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto mbCbRes = m_device.createBuffer(mbCbDesc);
		if (mbCbRes.isOk()) m_cbMotionBlur = *mbCbRes;

		rhi::GpuBufferDesc vfCbDesc{};
		vfCbDesc.size = sizeof(CBVolumetricFog);
		vfCbDesc.usage = rhi::BufferUsage::Default;
		vfCbDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto vfCbRes = m_device.createBuffer(vfCbDesc);
		if (vfCbRes.isOk()) m_cbVolumetricFog = *vfCbRes;

		rhi::GpuBufferDesc vfiCbDesc{};
		vfiCbDesc.size = sizeof(CBVolumetricFogIntegrate);
		vfiCbDesc.usage = rhi::BufferUsage::Default;
		vfiCbDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto vfiCbRes = m_device.createBuffer(vfiCbDesc);
		if (vfiCbRes.isOk()) m_cbVolumetricFogIntegrate = *vfiCbRes;

		rhi::GpuBufferDesc histCbDesc{};
		histCbDesc.size = sizeof(CBLuminanceHistogram);
		histCbDesc.usage = rhi::BufferUsage::Default;
		histCbDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto histCbRes = m_device.createBuffer(histCbDesc);
		if (histCbRes.isOk()) m_cbHistogram = *histCbRes;

		rhi::GpuBufferDesc avgCbDesc{};
		avgCbDesc.size = sizeof(CBLuminanceAverage);
		avgCbDesc.usage = rhi::BufferUsage::Default;
		avgCbDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto avgCbRes = m_device.createBuffer(avgCbDesc);
		if (avgCbRes.isOk()) m_cbAverage = *avgCbRes;

		rhi::GpuBufferDesc psCbDesc{};
		psCbDesc.size = sizeof(CBParaboloidShadow);
		psCbDesc.usage = rhi::BufferUsage::Default;
		psCbDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto psCbRes = m_device.createBuffer(psCbDesc);
		if (psCbRes.isOk()) m_cbParaboloidShadow = *psCbRes;

		rhi::GpuBufferDesc lumaHistDesc{};
		lumaHistDesc.size = sizeof(uint32_t) * 64;
		lumaHistDesc.usage = rhi::BufferUsage::Default;
		lumaHistDesc.bindFlags = rhi::BufferBindFlags::ShaderResource | rhi::BufferBindFlags::UnorderedAccess;
		lumaHistDesc.structureByteStride = sizeof(uint32_t);
		auto lumaHistRes = m_device.createBuffer(lumaHistDesc);
		if (lumaHistRes.isOk()) m_bufLuminanceHistogram = *lumaHistRes;

		rhi::GpuBufferDesc lumaAvgDesc{};
		lumaAvgDesc.size = sizeof(float) * 4;
		lumaAvgDesc.usage = rhi::BufferUsage::Default;
		lumaAvgDesc.bindFlags = rhi::BufferBindFlags::ShaderResource | rhi::BufferBindFlags::UnorderedAccess;
		lumaAvgDesc.structureByteStride = sizeof(float);
		auto lumaAvgRes = m_device.createBuffer(lumaAvgDesc);
		if (lumaAvgRes.isOk())
		{
			m_bufAdaptedLuminance = *lumaAvgRes;
			const float initLuma[4] = {0.18f, 1.0f, 0.0f, 0.0f};
			if (m_context) m_context->updateSubresource(m_bufAdaptedLuminance, initLuma, sizeof(initLuma));
		}

		// Tier 1: TAA, Clustered Lighting & GPU Culling Constant Buffers
		rhi::GpuBufferDesc taaCbDesc{};
		taaCbDesc.size = sizeof(CBTAA);
		taaCbDesc.usage = rhi::BufferUsage::Default;
		taaCbDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto taaCbRes = m_device.createBuffer(taaCbDesc);
		if (taaCbRes.isOk()) m_cbTAA = *taaCbRes;

		rhi::GpuBufferDesc cbClusterBuildDesc{};
		cbClusterBuildDesc.size = sizeof(CBClusterBuild);
		cbClusterBuildDesc.usage = rhi::BufferUsage::Default;
		cbClusterBuildDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto cbClusterBuildRes = m_device.createBuffer(cbClusterBuildDesc);
		if (cbClusterBuildRes.isOk()) m_cbClusterBuild = *cbClusterBuildRes;

		rhi::GpuBufferDesc cbClusterAssignDesc{};
		cbClusterAssignDesc.size = sizeof(CBClusterAssign);
		cbClusterAssignDesc.usage = rhi::BufferUsage::Default;
		cbClusterAssignDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto cbClusterAssignRes = m_device.createBuffer(cbClusterAssignDesc);
		if (cbClusterAssignRes.isOk()) m_cbClusterAssign = *cbClusterAssignRes;

		rhi::GpuBufferDesc cbCullDesc{};
		cbCullDesc.size = sizeof(CBCullData);
		cbCullDesc.usage = rhi::BufferUsage::Default;
		cbCullDesc.bindFlags = rhi::BufferBindFlags::ConstantBuffer;
		auto cbCullRes = m_device.createBuffer(cbCullDesc);
		if (cbCullRes.isOk()) m_cbCull = *cbCullRes;

		// Clustered Dynamic Lighting 16x16x24 Buffers (6,144 clusters)
		rhi::GpuBufferDesc aabbBufDesc{};
		aabbBufDesc.size = 6144 * sizeof(ClusterAABB);
		aabbBufDesc.usage = rhi::BufferUsage::Default;
		aabbBufDesc.bindFlags = rhi::BufferBindFlags::ShaderResource | rhi::BufferBindFlags::UnorderedAccess;
		aabbBufDesc.structureByteStride = sizeof(ClusterAABB);
		auto aabbRes = m_device.createBuffer(aabbBufDesc);
		if (aabbRes.isOk()) m_bufClusterAABBs = *aabbRes;

		rhi::GpuBufferDesc gridBufDesc{};
		gridBufDesc.size = 6144 * sizeof(uint32_t) * 2; // uint2
		gridBufDesc.usage = rhi::BufferUsage::Default;
		gridBufDesc.bindFlags = rhi::BufferBindFlags::ShaderResource | rhi::BufferBindFlags::UnorderedAccess;
		gridBufDesc.structureByteStride = sizeof(uint32_t) * 2;
		auto gridRes = m_device.createBuffer(gridBufDesc);
		if (gridRes.isOk()) m_bufClusterGrid = *gridRes;

		rhi::GpuBufferDesc lightIdxBufDesc{};
		lightIdxBufDesc.size = 6144 * 64 * sizeof(uint32_t); // 393,216 indices
		lightIdxBufDesc.usage = rhi::BufferUsage::Default;
		lightIdxBufDesc.bindFlags = rhi::BufferBindFlags::ShaderResource | rhi::BufferBindFlags::UnorderedAccess;
		lightIdxBufDesc.structureByteStride = sizeof(uint32_t);
		auto lightIdxRes = m_device.createBuffer(lightIdxBufDesc);
		if (lightIdxRes.isOk()) m_bufClusterLightIndices = *lightIdxRes;

		rhi::GpuBufferDesc counterBufDesc{};
		counterBufDesc.size = 16;
		counterBufDesc.usage = rhi::BufferUsage::Default;
		counterBufDesc.bindFlags = rhi::BufferBindFlags::UnorderedAccess;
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
			{&m_csClusterBuild, "ClusterBuildAABBsCS", "ClusterBuildAABBsCS.hlsl", sizeof(CBClusterBuild)},
			{&m_csClusterAssign, "ClusterLightAssignCS", "ClusterLightAssignCS.hlsl", sizeof(CBClusterAssign)},
			{&m_csCullInstances, "CullInstancesCS", "CullInstancesCS.hlsl", sizeof(CBCullData)},
			{&m_csHiZBuild, "HiZBuildCS", "HiZBuildCS.hlsl", sizeof(math::Vector4)},
			{&m_csDDGIRadianceGather, "DDGIRadianceGatherCS", "DDGIRadianceGatherCS.hlsl", sizeof(CBDDGI)},
			{&m_csDDGIDepthGather, "DDGIDepthGatherCS", "DDGIDepthGatherCS.hlsl", sizeof(CBDDGI)},
			{&m_csTileMax, "TileMaxCS", "TileMaxCS.hlsl", sizeof(uint32_t) * 4},
			{&m_csNeighborMax, "NeighborMaxCS", "NeighborMaxCS.hlsl", sizeof(uint32_t) * 4},
			{&m_csVolumetricFog, "VolumetricFogCS", "VolumetricFogCS.hlsl", sizeof(CBVolumetricFog)},
			{&m_csVolumetricFogIntegrate, "VolumetricFogIntegrateCS", "VolumetricFogIntegrateCS.hlsl",
				sizeof(CBVolumetricFogIntegrate)},
			{&m_csLuminanceHistogram, "LuminanceHistogramCS", "LuminanceHistogramCS.hlsl",
				sizeof(CBLuminanceHistogram)},
			{&m_csLuminanceAverage, "LuminanceAverageCS", "LuminanceAverageCS.hlsl", sizeof(CBLuminanceAverage)}};

		constexpr size_t kernelCount = std::size(kernels);
		for (size_t i = 0; i < kernelCount; ++i)
		{
			const float frac = 0.02f + 0.25f * (static_cast<float>(i) / static_cast<float>(kernelCount));
			reportInitProgress(frac, "Compute Shaders", kernels[i].file);
			kernels[i].kernel->init(m_device, m_shaderLibrary, kernels[i].name, kernels[i].file, kernels[i].cbSize);
		}

		// 7. Lights Structured Buffer (Support up to 64 lights per pass)
		rhi::GpuBufferDesc lightDesc{};
		lightDesc.size = sizeof(LightData) * 64;
		lightDesc.usage = rhi::BufferUsage::Default;
		lightDesc.bindFlags = rhi::BufferBindFlags::ShaderResource;
		lightDesc.structureByteStride = sizeof(LightData);
		auto lightRes = m_device.createBuffer(lightDesc);
		if (lightRes.isOk()) m_bufLights = *lightRes;

		rhi::GpuBufferDesc ddgiPrimDesc{};
		ddgiPrimDesc.size = sizeof(DDGIScenePrimitive) * kMaxDDGIPrimitives;
		ddgiPrimDesc.usage = rhi::BufferUsage::Default;
		ddgiPrimDesc.bindFlags = rhi::BufferBindFlags::ShaderResource;
		ddgiPrimDesc.structureByteStride = sizeof(DDGIScenePrimitive);
		auto ddgiPrimRes = m_device.createBuffer(ddgiPrimDesc);
		if (ddgiPrimRes.isOk()) m_bufDDGIPrimitives = *ddgiPrimRes;

		rhi::GpuBufferDesc ddgiOffsetDesc{};
		ddgiOffsetDesc.size = sizeof(math::Vector4) * kMaxDDGIProbes;
		ddgiOffsetDesc.usage = rhi::BufferUsage::Default;
		ddgiOffsetDesc.bindFlags = rhi::BufferBindFlags::ShaderResource;
		ddgiOffsetDesc.structureByteStride = sizeof(math::Vector4);
		auto ddgiOffsetRes = m_device.createBuffer(ddgiOffsetDesc);
		if (ddgiOffsetRes.isOk()) m_bufDDGIProbeOffsets = *ddgiOffsetRes;

		// 8. Pipeline States
		rhi::RasterizerStateDesc rsDesc{};
		rsDesc.fillMode = rhi::FillMode::Solid;
		rsDesc.cullMode = rhi::CullMode::Back;
		rsDesc.frontCounterClockwise = false;
		m_rsSolid = m_device.getOrCreateRasterizerState(rsDesc);

		rhi::RasterizerStateDesc rsNoneDesc{};
		rsNoneDesc.fillMode = rhi::FillMode::Solid;
		rsNoneDesc.cullMode = rhi::CullMode::None;
		rsNoneDesc.frontCounterClockwise = false;
		m_rsCullNone = m_device.getOrCreateRasterizerState(rsNoneDesc);

		// Shadow pass: Standard depth test (LessEqual), write enabled
		rhi::DepthStencilStateDesc dsShadowDesc{};
		dsShadowDesc.depthEnable = true;
		dsShadowDesc.depthWrite = true;
		dsShadowDesc.depthFunc = rhi::ComparisonFunc::LessEqual;
		m_dssShadow = m_device.getOrCreateDepthStencilState(dsShadowDesc);

		// Depth Prepass: test & write GreaterEqual (Reversed-Z)
		rhi::DepthStencilStateDesc dsPrepassDesc{};
		dsPrepassDesc.depthEnable = true;
		dsPrepassDesc.depthWrite = true;
		dsPrepassDesc.depthFunc = rhi::ComparisonFunc::GreaterEqual;
		m_dssDepthPrepass = m_device.getOrCreateDepthStencilState(dsPrepassDesc);

		// Opaque Pass: test & write GreaterEqual (Reversed-Z)
		rhi::DepthStencilStateDesc dsDesc{};
		dsDesc.depthEnable = true;
		dsDesc.depthWrite = true;
		dsDesc.depthFunc = rhi::ComparisonFunc::GreaterEqual;
		m_dssOpaque = m_device.getOrCreateDepthStencilState(dsDesc);

		// Skybox: depth == 0.0 (far plane in reversed-Z), no depth write
		rhi::DepthStencilStateDesc dsSkyDesc{};
		dsSkyDesc.depthEnable = true;
		dsSkyDesc.depthWrite = false;
		dsSkyDesc.depthFunc = rhi::ComparisonFunc::Equal;
		m_dssSky = m_device.getOrCreateDepthStencilState(dsSkyDesc);

		// Transparent: depth test GreaterEqual, no depth write
		rhi::DepthStencilStateDesc dsTransDesc{};
		dsTransDesc.depthEnable = true;
		dsTransDesc.depthWrite = false;
		dsTransDesc.depthFunc = rhi::ComparisonFunc::GreaterEqual;
		m_dssTransparent = m_device.getOrCreateDepthStencilState(dsTransDesc);

		// Blend States
		rhi::BlendStateDesc bsAlpha{};
		bsAlpha.blendEnable = true;
		bsAlpha.srcBlend = rhi::BlendFactor::SrcAlpha;
		bsAlpha.destBlend = rhi::BlendFactor::InvSrcAlpha;
		bsAlpha.blendOp = rhi::BlendOp::Add;
		bsAlpha.srcBlendAlpha = rhi::BlendFactor::One;
		bsAlpha.destBlendAlpha = rhi::BlendFactor::Zero;
		bsAlpha.blendOpAlpha = rhi::BlendOp::Add;
		m_bsAlphaBlend = m_device.getOrCreateBlendState(bsAlpha);

		rhi::BlendStateDesc bsAdd{};
		bsAdd.blendEnable = true;
		bsAdd.srcBlend = rhi::BlendFactor::One;
		bsAdd.destBlend = rhi::BlendFactor::One;
		bsAdd.blendOp = rhi::BlendOp::Add;
		bsAdd.srcBlendAlpha = rhi::BlendFactor::One;
		bsAdd.destBlendAlpha = rhi::BlendFactor::One;
		bsAdd.blendOpAlpha = rhi::BlendOp::Add;
		m_bsAdditive = m_device.getOrCreateBlendState(bsAdd);

		rhi::BlendStateDesc bsPma{};
		bsPma.blendEnable = true;
		bsPma.srcBlend = rhi::BlendFactor::One;
		bsPma.destBlend = rhi::BlendFactor::InvSrcAlpha;
		bsPma.blendOp = rhi::BlendOp::Add;
		bsPma.srcBlendAlpha = rhi::BlendFactor::One;
		bsPma.destBlendAlpha = rhi::BlendFactor::InvSrcAlpha;
		bsPma.blendOpAlpha = rhi::BlendOp::Add;
		m_bsPremultipliedAlpha = m_device.getOrCreateBlendState(bsPma);

		// Samplers
		rhi::SamplerStateDesc smpLinearWrap{};
		smpLinearWrap.filter = rhi::FilterMode::Linear;
		smpLinearWrap.addressU = rhi::AddressMode::Wrap;
		smpLinearWrap.addressV = rhi::AddressMode::Wrap;
		smpLinearWrap.addressW = rhi::AddressMode::Wrap;
		m_samplerLinearWrap = m_device.getOrCreateSamplerState(smpLinearWrap);

		rhi::SamplerStateDesc smpAnisoWrap{};
		smpAnisoWrap.filter = rhi::FilterMode::Anisotropic;
		smpAnisoWrap.maxAnisotropy = 16;
		smpAnisoWrap.addressU = rhi::AddressMode::Wrap;
		smpAnisoWrap.addressV = rhi::AddressMode::Wrap;
		smpAnisoWrap.addressW = rhi::AddressMode::Wrap;
		m_samplerAnisoWrap = m_device.getOrCreateSamplerState(smpAnisoWrap);

		rhi::SamplerStateDesc smpLinearClamp{};
		smpLinearClamp.filter = rhi::FilterMode::Linear;
		smpLinearClamp.addressU = rhi::AddressMode::Clamp;
		smpLinearClamp.addressV = rhi::AddressMode::Clamp;
		smpLinearClamp.addressW = rhi::AddressMode::Clamp;
		m_samplerLinearClamp = m_device.getOrCreateSamplerState(smpLinearClamp);

		rhi::SamplerStateDesc smpPointClamp{};
		smpPointClamp.filter = rhi::FilterMode::Point;
		smpPointClamp.addressU = rhi::AddressMode::Clamp;
		smpPointClamp.addressV = rhi::AddressMode::Clamp;
		smpPointClamp.addressW = rhi::AddressMode::Clamp;
		m_samplerPointClamp = m_device.getOrCreateSamplerState(smpPointClamp);

		// Directional Shadow Comparison Sampler (LessEqual, Border 1.0)
		rhi::SamplerStateDesc smpShadow{};
		smpShadow.filter = rhi::FilterMode::Linear;
		smpShadow.addressU = rhi::AddressMode::Border;
		smpShadow.addressV = rhi::AddressMode::Border;
		smpShadow.addressW = rhi::AddressMode::Border;
		smpShadow.comparisonFunc = rhi::ComparisonFunc::LessEqual;
		smpShadow.borderColor[0] = 1.0f;
		smpShadow.borderColor[1] = 1.0f;
		smpShadow.borderColor[2] = 1.0f;
		smpShadow.borderColor[3] = 1.0f;
		m_samplerShadow = m_device.getOrCreateSamplerState(smpShadow);
	}
}
