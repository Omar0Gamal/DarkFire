#include "SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include <algorithm>
#include <array>
#include <span>
#include <d3d11.h>

namespace df::renderer
{
	namespace
	{
		struct BufferSpec
		{
			BufferPtr* target;
			size_t size;
			rhi::BufferBindFlags bindFlags = rhi::BufferBindFlags::ConstantBuffer;
			size_t structureByteStride = 0;
		};

		// Creates each buffer with default usage; a target is only assigned when creation succeeds.
		void createBuffers(rhi::IRHIDevice& device, std::span<const BufferSpec> specs)
		{
			for (const BufferSpec& spec : specs)
			{
				rhi::GpuBufferDesc desc{};
				desc.size = spec.size;
				desc.usage = rhi::BufferUsage::Default;
				desc.bindFlags = spec.bindFlags;
				desc.structureByteStride = spec.structureByteStride;
				auto result = device.createBuffer(desc);
				if (result.isOk()) *spec.target = *result;
			}
		}

		void createRasterizerAndDepthStates(rhi::IRHIDevice& device, PipelineStates& states)
		{
			rhi::RasterizerStateDesc rsDesc{};
			rsDesc.fillMode = rhi::FillMode::Solid;
			rsDesc.cullMode = rhi::CullMode::Back;
			rsDesc.frontCounterClockwise = false;
			states.rsSolid = device.getOrCreateRasterizerState(rsDesc);

			rhi::RasterizerStateDesc rsNoneDesc{};
			rsNoneDesc.fillMode = rhi::FillMode::Solid;
			rsNoneDesc.cullMode = rhi::CullMode::None;
			rsNoneDesc.frontCounterClockwise = false;
			states.rsCullNone = device.getOrCreateRasterizerState(rsNoneDesc);

			// Shadow pass: Standard depth test (LessEqual), write enabled
			rhi::DepthStencilStateDesc dsShadowDesc{};
			dsShadowDesc.depthEnable = true;
			dsShadowDesc.depthWrite = true;
			dsShadowDesc.depthFunc = rhi::ComparisonFunc::LessEqual;
			states.dssShadow = device.getOrCreateDepthStencilState(dsShadowDesc);

			// Depth Prepass: test & write GreaterEqual (Reversed-Z)
			rhi::DepthStencilStateDesc dsPrepassDesc{};
			dsPrepassDesc.depthEnable = true;
			dsPrepassDesc.depthWrite = true;
			dsPrepassDesc.depthFunc = rhi::ComparisonFunc::GreaterEqual;
			states.dssDepthPrepass = device.getOrCreateDepthStencilState(dsPrepassDesc);

			// Opaque Pass: test & write GreaterEqual (Reversed-Z)
			rhi::DepthStencilStateDesc dsDesc{};
			dsDesc.depthEnable = true;
			dsDesc.depthWrite = true;
			dsDesc.depthFunc = rhi::ComparisonFunc::GreaterEqual;
			states.dssOpaque = device.getOrCreateDepthStencilState(dsDesc);

			// Skybox: depth == 0.0 (far plane in reversed-Z), no depth write
			rhi::DepthStencilStateDesc dsSkyDesc{};
			dsSkyDesc.depthEnable = true;
			dsSkyDesc.depthWrite = false;
			dsSkyDesc.depthFunc = rhi::ComparisonFunc::Equal;
			states.dssSky = device.getOrCreateDepthStencilState(dsSkyDesc);

			// Transparent: depth test GreaterEqual, no depth write
			rhi::DepthStencilStateDesc dsTransDesc{};
			dsTransDesc.depthEnable = true;
			dsTransDesc.depthWrite = false;
			dsTransDesc.depthFunc = rhi::ComparisonFunc::GreaterEqual;
			states.dssTransparent = device.getOrCreateDepthStencilState(dsTransDesc);
		}

		void createBlendAndSamplerStates(rhi::IRHIDevice& device, PipelineStates& states)
		{
			// Blend States
			rhi::BlendStateDesc bsAlpha{};
			bsAlpha.blendEnable = true;
			bsAlpha.srcBlend = rhi::BlendFactor::SrcAlpha;
			bsAlpha.destBlend = rhi::BlendFactor::InvSrcAlpha;
			bsAlpha.blendOp = rhi::BlendOp::Add;
			bsAlpha.srcBlendAlpha = rhi::BlendFactor::One;
			bsAlpha.destBlendAlpha = rhi::BlendFactor::Zero;
			bsAlpha.blendOpAlpha = rhi::BlendOp::Add;
			states.bsAlphaBlend = device.getOrCreateBlendState(bsAlpha);

			rhi::BlendStateDesc bsDecal = bsAlpha;
			bsDecal.srcBlendAlpha = rhi::BlendFactor::Zero;
			bsDecal.destBlendAlpha = rhi::BlendFactor::One;
			states.bsDecalKeepAlpha = device.getOrCreateBlendState(bsDecal);

			rhi::BlendStateDesc bsAdd{};
			bsAdd.blendEnable = true;
			bsAdd.srcBlend = rhi::BlendFactor::One;
			bsAdd.destBlend = rhi::BlendFactor::One;
			bsAdd.blendOp = rhi::BlendOp::Add;
			bsAdd.srcBlendAlpha = rhi::BlendFactor::One;
			bsAdd.destBlendAlpha = rhi::BlendFactor::One;
			bsAdd.blendOpAlpha = rhi::BlendOp::Add;
			states.bsAdditive = device.getOrCreateBlendState(bsAdd);

			rhi::BlendStateDesc bsPma{};
			bsPma.blendEnable = true;
			bsPma.srcBlend = rhi::BlendFactor::One;
			bsPma.destBlend = rhi::BlendFactor::InvSrcAlpha;
			bsPma.blendOp = rhi::BlendOp::Add;
			bsPma.srcBlendAlpha = rhi::BlendFactor::One;
			bsPma.destBlendAlpha = rhi::BlendFactor::InvSrcAlpha;
			bsPma.blendOpAlpha = rhi::BlendOp::Add;
			states.bsPremultipliedAlpha = device.getOrCreateBlendState(bsPma);

			// Samplers
			rhi::SamplerStateDesc smpLinearWrap{};
			smpLinearWrap.filter = rhi::FilterMode::Linear;
			smpLinearWrap.addressU = rhi::AddressMode::Wrap;
			smpLinearWrap.addressV = rhi::AddressMode::Wrap;
			smpLinearWrap.addressW = rhi::AddressMode::Wrap;
			states.samplerLinearWrap = device.getOrCreateSamplerState(smpLinearWrap);

			rhi::SamplerStateDesc smpAnisoWrap{};
			smpAnisoWrap.filter = rhi::FilterMode::Anisotropic;
			smpAnisoWrap.maxAnisotropy = 16;
			smpAnisoWrap.addressU = rhi::AddressMode::Wrap;
			smpAnisoWrap.addressV = rhi::AddressMode::Wrap;
			smpAnisoWrap.addressW = rhi::AddressMode::Wrap;
			states.samplerAnisoWrap = device.getOrCreateSamplerState(smpAnisoWrap);

			rhi::SamplerStateDesc smpLinearClamp{};
			smpLinearClamp.filter = rhi::FilterMode::Linear;
			smpLinearClamp.addressU = rhi::AddressMode::Clamp;
			smpLinearClamp.addressV = rhi::AddressMode::Clamp;
			smpLinearClamp.addressW = rhi::AddressMode::Clamp;
			states.samplerLinearClamp = device.getOrCreateSamplerState(smpLinearClamp);

			rhi::SamplerStateDesc smpPointClamp{};
			smpPointClamp.filter = rhi::FilterMode::Point;
			smpPointClamp.addressU = rhi::AddressMode::Clamp;
			smpPointClamp.addressV = rhi::AddressMode::Clamp;
			smpPointClamp.addressW = rhi::AddressMode::Clamp;
			states.samplerPointClamp = device.getOrCreateSamplerState(smpPointClamp);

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
			states.samplerShadow = device.getOrCreateSamplerState(smpShadow);
		}
	}

	void SceneRenderer::initializeConstantBuffersAndStates()
	{
		m_uploadRing.initialize(m_device, 16 * 1024 * 1024);

		const BufferSpec constantBuffers[] = {
			{&m_cb.frame, sizeof(CBPerFrame)},
			{&m_cb.view, sizeof(CBPerView)},
			{&m_cb.pass, sizeof(CBPerPass)},
			{&m_cb.material, sizeof(CBPerMaterial)},
			{&m_cb.shadow, sizeof(CBShadow)},
			{&m_cb.postProcess, sizeof(CBPostProcess)},
			{&m_cb.environment, sizeof(CBEnvironment)},
			{&m_cb.ssao, sizeof(CBSSAO)},
			{&m_cb.ssaoBlur, 16},
			{&m_cb.bloom, sizeof(CBBloom)},
			{&m_cb.fxaa, sizeof(CBFXAA)},
			{&m_cb.terrain, sizeof(CBTerrain)},
			{&m_cb.foliage, sizeof(CBFoliage)},
			{&m_cb.water, sizeof(CBWater)},
			{&m_cb.ssr, sizeof(CBSSR)},
			{&m_cb.ddgi, sizeof(CBDDGI)},
			{&m_cb.sss, sizeof(CBSSS)},
			{&m_cb.motionBlur, sizeof(CBMotionBlur)},
			{&m_cb.volumetricFog, sizeof(CBVolumetricFog)},
			{&m_cb.volumetricFogIntegrate, sizeof(CBVolumetricFogIntegrate)},
			{&m_cb.histogram, sizeof(CBLuminanceHistogram)},
			{&m_cb.average, sizeof(CBLuminanceAverage)},
			{&m_cb.paraboloidShadow, sizeof(CBParaboloidShadow)},
			{&m_cb.taa, sizeof(CBTAA)},
			{&m_cb.clusterBuild, sizeof(CBClusterBuild)},
			{&m_cb.clusterAssign, sizeof(CBClusterAssign)},
			{&m_cb.cull, sizeof(CBCullData)},
		};
		createBuffers(m_device, constantBuffers);

		const BufferSpec structuredBuffers[] = {
			{&m_targets.luminanceHistogram, sizeof(uint32_t) * 64,
				rhi::BufferBindFlags::ShaderResource | rhi::BufferBindFlags::UnorderedAccess, sizeof(uint32_t)},
			{&m_lighting.clusterAABBs, 6144 * sizeof(ClusterAABB),
				rhi::BufferBindFlags::ShaderResource | rhi::BufferBindFlags::UnorderedAccess, sizeof(ClusterAABB)},
			{&m_lighting.clusterGrid, 6144 * sizeof(uint32_t) * 2,
				rhi::BufferBindFlags::ShaderResource | rhi::BufferBindFlags::UnorderedAccess, sizeof(uint32_t) * 2},
			{&m_lighting.clusterLightIndices, 6144 * 64 * sizeof(uint32_t),
				rhi::BufferBindFlags::ShaderResource | rhi::BufferBindFlags::UnorderedAccess, sizeof(uint32_t)},
			{&m_lighting.clusterCounter, 16, rhi::BufferBindFlags::UnorderedAccess, sizeof(uint32_t)},
			{&m_lighting.lights, sizeof(LightData) * 64, rhi::BufferBindFlags::ShaderResource, sizeof(LightData)},
			{&m_ddgi.primitivesBuffer, sizeof(DDGIScenePrimitive) * kMaxDDGIPrimitives,
				rhi::BufferBindFlags::ShaderResource, sizeof(DDGIScenePrimitive)},
			{&m_ddgi.probeOffsetsBuffer, sizeof(math::Vector4) * kMaxDDGIProbes, rhi::BufferBindFlags::ShaderResource,
				sizeof(math::Vector4)},
		};
		createBuffers(m_device, structuredBuffers);

		rhi::GpuBufferDesc lumaAvgDesc{};
		lumaAvgDesc.size = sizeof(float) * 4;
		lumaAvgDesc.usage = rhi::BufferUsage::Default;
		lumaAvgDesc.bindFlags = rhi::BufferBindFlags::ShaderResource | rhi::BufferBindFlags::UnorderedAccess;
		lumaAvgDesc.structureByteStride = sizeof(float);
		auto lumaAvgRes = m_device.createBuffer(lumaAvgDesc);
		if (lumaAvgRes.isOk())
		{
			m_targets.adaptedLuminance = *lumaAvgRes;
			const float initLuma[4] = {0.18f, 1.0f, 0.0f, 0.0f};
			if (m_context) m_context->updateSubresource(m_targets.adaptedLuminance, initLuma, sizeof(initLuma));
		}

		initializeComputeKernels();

		createRasterizerAndDepthStates(m_device, m_states);
		createBlendAndSamplerStates(m_device, m_states);
	}

	void SceneRenderer::initializeComputeKernels()
	{
		struct ComputeKernelEntry
		{
			ComputeKernel* kernel;
			const char* name;
			const char* file;
			uint32_t cbSize;
		};

		const ComputeKernelEntry kernels[] = {
			{&m_shaders.csClusterBuild, "ClusterBuildAABBsCS", "ClusterBuildAABBsCS.hlsl", sizeof(CBClusterBuild)},
			{&m_shaders.csClusterAssign, "ClusterLightAssignCS", "ClusterLightAssignCS.hlsl", sizeof(CBClusterAssign)},
			{&m_shaders.csCullInstances, "CullInstancesCS", "CullInstancesCS.hlsl", sizeof(CBCullData)},
			{&m_shaders.csHiZBuild, "HiZBuildCS", "HiZBuildCS.hlsl", sizeof(math::Vector4)},
			{&m_shaders.csDDGIRadianceGather, "DDGIRadianceGatherCS", "DDGIRadianceGatherCS.hlsl", sizeof(CBDDGI)},
			{&m_shaders.csDDGIDepthGather, "DDGIDepthGatherCS", "DDGIDepthGatherCS.hlsl", sizeof(CBDDGI)},
			{&m_shaders.csConvolveIBL, "ConvolveIBLCS", "ConvolveIBLCS.hlsl", sizeof(uint32_t) * 4},
			{&m_shaders.csIrradianceReference, "IrradianceReferenceCS", "IrradianceReferenceCS.hlsl",
				sizeof(uint32_t) * 8},
			{&m_shaders.csTileMax, "TileMaxCS", "TileMaxCS.hlsl", sizeof(uint32_t) * 4},
			{&m_shaders.csNeighborMax, "NeighborMaxCS", "NeighborMaxCS.hlsl", sizeof(uint32_t) * 4},
			{&m_shaders.csVolumetricFog, "VolumetricFogCS", "VolumetricFogCS.hlsl", sizeof(CBVolumetricFog)},
			{&m_shaders.csVolumetricFogIntegrate, "VolumetricFogIntegrateCS", "VolumetricFogIntegrateCS.hlsl",
				sizeof(CBVolumetricFogIntegrate)},
			{&m_shaders.csLuminanceHistogram, "LuminanceHistogramCS", "LuminanceHistogramCS.hlsl",
				sizeof(CBLuminanceHistogram)},
			{&m_shaders.csLuminanceAverage, "LuminanceAverageCS", "LuminanceAverageCS.hlsl",
				sizeof(CBLuminanceAverage)}};

		constexpr size_t kernelCount = std::size(kernels);
		for (size_t i = 0; i < kernelCount; ++i)
		{
			const float frac = 0.02f + 0.25f * (static_cast<float>(i) / static_cast<float>(kernelCount));
			reportInitProgress(frac, "Compute Shaders", kernels[i].file);
			kernels[i].kernel->init(m_device, m_shaderLibrary, kernels[i].name, kernels[i].file, kernels[i].cbSize);
		}
	}
}
