#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/RHI/IRHI.h"
#include "Engine/RHI/UploadRing.h"
#include "Engine/Renderer/RenderScene.h"
#include "Engine/Renderer/ShaderLibrary.h"
#include "Engine/Renderer/Material.h"
#include "Engine/Renderer/DrawItem.h"
#include "Engine/Renderer/HiZPyramid.h"
#include "Engine/Renderer/MeshPrimitives.h"
#include "Engine/Renderer/RenderPipeline.h"
#include "Engine/Renderer/ComputeKernel.h"
#include "Engine/Renderer/GpuPassTimer.h"
#include "Engine/Shaders/Shared/Bindings.h"
#include "Engine/Renderer/ShadowAtlasAllocator.h"
#include "Engine/Renderer/SceneRendererTypes.h"
#include <unordered_map>
#include <memory>
#include <vector>
#include <functional>
#include <array>
#include <cstdint>
#include <string>

namespace df::renderer
{
	// Render targets and per-frame GPU resources, recreated on resize.
	struct FrameTargets
	{
		TexturePtr hdrTexture;      // R16G16B16A16_FLOAT
		TexturePtr prevHdrTexture;  // R16G16B16A16_FLOAT previous frame copy for SSR
		TexturePtr depthTexture;    // D32_FLOAT / R32_TYPELESS
		TexturePtr entityIdTexture; // R32_UINT
		TexturePtr finalLdrTexture; // R8G8B8A8_UNORM
		// Target the most recent passPostProcess wrote (offscreen LDR, editor viewport texture or swap-chain back
		// buffer). Weak so a held back-buffer reference never blocks IDXGISwapChain::ResizeBuffers.
		std::weak_ptr<rhi::IGpuTexture> lastFinalTarget;
		TexturePtr shadowMapTexture; // 2048x2048 D32_FLOAT shadow depth map
		TexturePtr ssaoRawTexture;
		TexturePtr ssaoBlurredTexture;
		// Temporal GTAO accumulation (RGBA16F: AO, linear depth, frame count), ping-ponged each frame.
		std::array<TexturePtr, 2> ssaoHistory;
		uint32_t ssaoHistoryIndex = 0;
		bool ssaoHistoryValid = false;
		TexturePtr ldrIntermediateTexture;
		std::array<TexturePtr, 5> bloomDown;
		std::array<TexturePtr, 5> bloomUp;
		std::array<TexturePtr, 5> localExposureChain; // log2 luminance, 1/4 .. 1/64 resolution
		TexturePtr normalRoughnessTexture;            // R16G16B16A16_FLOAT full-res
		TexturePtr albedoMetallicTexture;             // R8G8B8A8_UNORM full-res
		TexturePtr gbufferEmissiveAOTexture;          // R16G16B16A16_FLOAT full-res
		TexturePtr depthCopyTexture;                  // D32_FLOAT copy for Forward+ Contact Shadows
		TexturePtr velocityTexture;
		TexturePtr taaHistory[2];
		uint32_t taaHistoryIndex = 0;
		TexturePtr refractionHdrCopyTexture;
		TexturePtr ssrTexture;
		TexturePtr hiZTexture;
		TexturePtr sssIntermediateTexture;
		TexturePtr tileMaxTexture;
		TexturePtr neighborMaxTexture;
		TexturePtr motionBlurTexture;
		TexturePtr volumetricFogRaw;
		TexturePtr volumetricFogHistory[2];
		TexturePtr volumetricFogIntegrated;
		uint32_t volumetricFogHistoryIndex = 0;
		BufferPtr luminanceHistogram;
		BufferPtr adaptedLuminance;
	};

	// Image-based lighting textures and the sky parameters they were built from.
	struct EnvironmentLighting
	{
		TexturePtr brdfLutTexture;
		TexturePtr proceduralEnvIBLTexture; // 6-mip R16G16B16A16_FLOAT pre-convolved sky/sun IBL
		TexturePtr specularIBLTexture;      // Slot 17: Local prefiltered reflection probe
		TexturePtr irradianceIBLTexture;    // Slot 18: Diffuse irradiance probe
		TexturePtr colorLutTexture;         // Slot 20: 3D Color grading LUT (32x32x32)
		// Lighting copy of an HDRI sky (see SceneRenderer::resolveSkyLightingTexture): mips 0-5 GGX-prefiltered
		// for roughness 0..1, mip 6 cosine-convolved irradiance. Rebuilt when the source texture changes.
		TexturePtr skyLightingTexture;
		TexturePtr skyLightingSource;
		math::Vector4 cachedSkyZenith{-1.0f, -1.0f, -1.0f, -1.0f};
		math::Vector4 cachedSkyHorizon{-1.0f, -1.0f, -1.0f, -1.0f};
		math::Vector4 cachedSkyGround{-1.0f, -1.0f, -1.0f, -1.0f};
		math::Vector4 cachedSunDir{0.0f, 0.0f, 0.0f, -1.0f};
		math::Vector4 cachedSunColor{-1.0f, -1.0f, -1.0f, -1.0f};
		std::string cachedBakedProbePath;
	};

	// Fallback textures and meshes bound when a material or effect has none.
	struct DefaultTextures
	{
		TexturePtr whiteTexture;
		TexturePtr flatNormalTexture;
		TexturePtr defaultMRTexture;
		TexturePtr blackTexture;
		GpuMesh billboardQuadMesh;
	};

	// Constant buffers, one per shader stage or effect.
	struct ConstantBuffers
	{
		BufferPtr frame;
		BufferPtr view;
		BufferPtr pass;
		BufferPtr material;
		BufferPtr shadow;
		BufferPtr postProcess;
		BufferPtr environment;
		BufferPtr ssao;
		BufferPtr ssaoBlur;
		BufferPtr bloom;
		BufferPtr fxaa;
		BufferPtr terrain;
		BufferPtr foliage;
		BufferPtr water;
		BufferPtr ssr;
		BufferPtr ddgi;
		BufferPtr sss;
		BufferPtr taa;
		BufferPtr clusterBuild;
		BufferPtr clusterAssign;
		BufferPtr cull;
		BufferPtr motionBlur;
		BufferPtr volumetricFog;
		BufferPtr volumetricFogIntegrate;
		BufferPtr histogram;
		BufferPtr average;
		BufferPtr paraboloidShadow;
	};

	// Rasterizer, depth-stencil, blend and sampler states shared by the passes.
	struct PipelineStates
	{
		std::shared_ptr<rhi::IRasterizerState> rsSolid;
		std::shared_ptr<rhi::IRasterizerState> rsCullNone;
		std::shared_ptr<rhi::IDepthStencilState> dssShadow;
		std::shared_ptr<rhi::IDepthStencilState> dssDepthPrepass;
		std::shared_ptr<rhi::IDepthStencilState> dssOpaque;
		std::shared_ptr<rhi::IDepthStencilState> dssSky;
		std::shared_ptr<rhi::IDepthStencilState> dssTransparent;
		std::shared_ptr<rhi::IBlendState> bsAlphaBlend;
		// Alpha-blends RGB but keeps the destination alpha: deferred decals draw into albedoMetallic, whose alpha
		// is metallic, and must not replace it with the decal's coverage.
		std::shared_ptr<rhi::IBlendState> bsDecalKeepAlpha;
		std::shared_ptr<rhi::IBlendState> bsAdditive;
		std::shared_ptr<rhi::IBlendState> bsPremultipliedAlpha;
		std::shared_ptr<rhi::ISamplerState> samplerLinearWrap;
		std::shared_ptr<rhi::ISamplerState> samplerLinearClamp;
		std::shared_ptr<rhi::ISamplerState> samplerPointClamp;
		std::shared_ptr<rhi::ISamplerState> samplerAnisoWrap;
		std::shared_ptr<rhi::ISamplerState> samplerShadow;
	};

	// Shaders, input layouts and compute kernels used by the passes.
	struct RendererShaders
	{
		std::shared_ptr<rhi::IVertexShader> vsStandard;
		std::shared_ptr<rhi::IPixelShader> psStandard;
		std::shared_ptr<rhi::IInputLayout> inputLayout;
		std::shared_ptr<rhi::IVertexShader> vsFullscreen;
		std::shared_ptr<rhi::IVertexShader> vsShadow;
		std::shared_ptr<rhi::IInputLayout> inputLayoutShadow;
		std::shared_ptr<rhi::IPixelShader> psSky;
		std::shared_ptr<rhi::IPixelShader> psSSAO;
		std::shared_ptr<rhi::IPixelShader> psSSAOBlur;
		std::shared_ptr<rhi::IPixelShader> psSSAOTemporal;
		std::shared_ptr<rhi::IPixelShader> psBloomPrefilter;
		std::shared_ptr<rhi::IPixelShader> psBloomDownsample;
		std::shared_ptr<rhi::IPixelShader> psBloomUpsample;
		std::shared_ptr<rhi::IPixelShader> psTonemap;
		std::shared_ptr<rhi::IPixelShader> psLocalExposureLuma;
		std::shared_ptr<rhi::IPixelShader> psLocalExposureDown;
		std::shared_ptr<rhi::IPixelShader> psFXAA;
		std::shared_ptr<rhi::IPixelShader> psDepthCutout;
		std::shared_ptr<rhi::IPixelShader> psShadowCutout;
		std::shared_ptr<rhi::IPixelShader> psGBuffer;
		std::shared_ptr<rhi::IPixelShader> psDeferredLighting;
		std::shared_ptr<rhi::IVertexShader> vsDecal;
		std::shared_ptr<rhi::IPixelShader> psDecal;
		std::shared_ptr<rhi::IHullShader> hsStandard;
		std::shared_ptr<rhi::IDomainShader> dsStandard;
		std::shared_ptr<rhi::IVertexShader> vsTerrain;
		std::shared_ptr<rhi::IPixelShader> psTerrain;
		std::shared_ptr<rhi::IVertexShader> vsGrass;
		std::shared_ptr<rhi::IPixelShader> psGrass;
		std::shared_ptr<rhi::IVertexShader> vsWater;
		std::shared_ptr<rhi::IPixelShader> psWater;
		std::shared_ptr<rhi::IVertexShader> vsDebugLine;
		std::shared_ptr<rhi::IPixelShader> psDebugLine;
		std::shared_ptr<rhi::IInputLayout> inputLayoutDebugLine;
		std::shared_ptr<rhi::IPixelShader> psTAA;
		std::shared_ptr<rhi::IPixelShader> psSSR;
		std::shared_ptr<rhi::IPixelShader> psSubsurface;
		std::shared_ptr<rhi::IPixelShader> psMotionBlur;
		std::shared_ptr<rhi::IVertexShader> vsShadowParaboloid;
		std::shared_ptr<rhi::IInputLayout> inputLayoutShadowParaboloid;
		ComputeKernel csClusterBuild;
		ComputeKernel csClusterAssign;
		ComputeKernel csCullInstances;
		ComputeKernel csHiZBuild;
		ComputeKernel csDDGIRadianceGather;
		ComputeKernel csConvolveIBL;
		ComputeKernel csIrradianceReference;
		ComputeKernel csDDGIDepthGather;
		ComputeKernel csTileMax;
		ComputeKernel csNeighborMax;
		ComputeKernel csVolumetricFog;
		ComputeKernel csVolumetricFogIntegrate;
		ComputeKernel csLuminanceHistogram;
		ComputeKernel csLuminanceAverage;
	};

	// Per-frame draw lists and instance buffers, kept between frames to avoid allocations.
	struct DrawCaches
	{
		std::vector<DrawItem> drawItems;
		std::vector<InstanceData> instances;
		std::vector<BatchedDrawCall> batches;
		std::vector<const RenderMeshInstance*> transparentMeshes;
		BufferPtr gpuInstanceBuffer;
		uint32_t gpuInstanceBufferCapacity = 0;
		BufferPtr debugLinesVertexBuffer;
		uint32_t debugLinesVertexCapacity = 0;
	};

	// GPU meshes, materials and textures loaded by path or generated per scene object.
	struct ResourceCaches
	{
		std::unordered_map<std::string, GpuMesh> meshes;
		std::unordered_map<std::string, std::shared_ptr<Material>> materials;
		std::unordered_map<std::string, TexturePtr> textures;
		std::unordered_map<std::string, math::Vector3> textureAverageColors;
		GpuMesh grassBladeMesh;
		std::unordered_map<uint64_t, GpuMesh> terrainMeshes;
		std::unordered_map<uint64_t, GpuMesh> waterMeshes;
		std::unordered_map<uint32_t, BufferPtr> foliageBuffers;
		std::unordered_map<uint32_t, uint32_t> foliageCounts;
	};

	// Light list and clustered-lighting buffers (16x16x24 clusters).
	struct LightingBuffers
	{
		BufferPtr lights;
		BufferPtr clusterAABBs;
		BufferPtr clusterGrid;
		BufferPtr clusterLightIndices;
		BufferPtr clusterCounter;
		bool clustersBuilt = false;
		float prevClusterNearZ = 0.0f;
		float prevClusterFarZ = 0.0f;
		// Projection terms the cluster AABBs depend on (FOV/aspect scale, depth mapping, perspective vs ortho).
		// The TAA jitter terms are left out so jitter does not force a rebuild every frame.
		float prevClusterProjTerms[6] = {};
		uint32_t prevClusterWidth = 0;
		uint32_t prevClusterHeight = 0;
	};

	// GPU-driven culling and indirect-draw buffers.
	struct GpuCulling
	{
		BufferPtr gpuInstances;
		BufferPtr cameraIndirectArgs;
		BufferPtr cameraVisibleInstances;
		BufferPtr cascadeIndirectArgs;
		BufferPtr cascadeVisibleInstances;
		uint32_t gpuInstanceCapacity = 0;
		uint32_t indirectBatchCapacity = 0;
	};

	// DDGI probe atlases, scene BVH buffers and the history used for temporal blending.
	struct DDGIState
	{
		std::vector<DDGIScenePrimitive> cachedPrimitives;
		std::vector<DDGIScenePrimitive> cachedUploadPrimitives;
		TexturePtr radianceAtlas;
		TexturePtr radianceHistory;
		TexturePtr depthAtlas;
		TexturePtr depthHistory;
		BufferPtr primitivesBuffer;
		BufferPtr probeOffsetsBuffer;
		BufferPtr bvhNodesBuffer;
		BufferPtr trianglesBuffer;
		uint32_t bvhNodeCapacity = 0;
		uint32_t triangleCapacity = 0;
		std::vector<DDGIBVHNode> cachedBVHs;
		std::vector<DDGITriangle> cachedTriangles;
		uint64_t cachedBVHHash = 0;
		uint64_t cachedBVHTopologyHash = 0;
		uint32_t framesSinceBVHBuild = 0;
		uint32_t cachedBVHNodeCount = 0;
		bool historyValid = false;
		// Depth moments use a fixed ray set, so in an unchanged scene the gather converges and can stop. After a
		// history reset one gather is exact (no blending); after a proxy primitive change it re-runs long enough
		// for the depth hysteresis (>= 0.96) to settle.
		uint32_t depthFramesRemaining = 0;
		// Frames gathered since the last history reset; drives the warm-up hysteresis (see buildDDGIConstants).
		uint32_t framesSinceReset = 0;
		bool depthHistoryStale = false;
		uint64_t depthPrimitiveHash = 0;
		math::Vector3 prevOrigin{0.0f, 0.0f, 0.0f};
		math::Vector3 prevCounts{0.0f, 0.0f, 0.0f};
		float prevSpacing = 0.0f;
	};

	// Path-traced irradiance reference (GIReferencePass.cpp), off unless enabled.
	struct GIReferenceState
	{
		bool enabled = false;
		uint32_t stride = 4;
		uint32_t frames = 0;
		TexturePtr accum; // RGBA32F: summed path estimates, path count
		TexturePtr ddgi;  // RGBA32F: DDGI at the same points, DDGI weight
	};

	// Frame counters and previous-frame camera data for TAA, motion vectors and exposure.
	struct TemporalState
	{
		bool enableTAA = true;
		math::Vector2 jitterOffset{0.0f, 0.0f};
		math::Vector2 prevJitterOffset{0.0f, 0.0f};
		math::Matrix prevViewProjMatrix = math::Matrix::Identity;
		math::Matrix prevCameraViewMatrix = math::Matrix::Identity;
		bool isCameraMoving = false;
		float totalTime = 0.0f;
		uint32_t frameIndex = 0;
		float adaptedExposure = 1.0f;
	};

	// Draw statistics for the last rendered frame.
	struct RenderStats
	{
		uint32_t drawCallCount = 0;
		uint32_t batchCount = 0;
		uint32_t instanceCount = 0;
	};

	// Tracy GPU zone context and the stack of open zones, plus the optional built-in pass timer.
	struct GpuProfilerZones
	{
		void* tracyContext = nullptr;
		uint32_t depth = 0;
		uint64_t storage[64] = {};
		GpuPassTimer timer;
	};
}
