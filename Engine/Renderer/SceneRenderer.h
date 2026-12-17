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
#include "Engine/Shaders/Shared/Bindings.h"
#include "Engine/Renderer/ShadowAtlasAllocator.h"
#include "Engine/Renderer/SceneRendererTypes.h"
#include <unordered_map>
#include <memory>
#include <vector>
#include <functional>

namespace Core::Renderer
{
	struct DF_API SceneRendererConfig
	{
		bool enableBloom = true;
		bool enableFXAA = true;
		bool enableTonemapping = true;
		float exposure = 1.0f;
		float bloomThreshold = 1.0f;
		float bloomIntensity = 0.5f;
		bool enableMotionBlur = false;
		float motionBlurShutterAngle = 0.5f;
		float motionBlurMaxRadius = 32.0f;
		uint32_t shadowAtlasResolution = 4096;
	};

	class DF_API SceneRenderer
	{
	public:
		using InitProgressCallback = std::function<void(float fraction, const char* stage, const char* detail)>;

		explicit SceneRenderer(RHI::IRHIDevice& device, InitProgressCallback progressCb = {});
		~SceneRenderer();

		void setConfig(const SceneRendererConfig& config) { m_config = config; }
		[[nodiscard]] const SceneRendererConfig& getConfig() const noexcept { return m_config; }

		void resize(uint32_t width, uint32_t height);
		void render(const RenderScene& scene, const RenderView& view);

		// Entity Picking & Reversed-Z Ray Unprojection
		[[nodiscard]] uint32_t readEntityId(uint32_t x, uint32_t y) const;
		static Math::Ray unprojectRayReversedZ(
			float screenX,
			float screenY,
			float viewportWidth,
			float viewportHeight,
			const Math::Matrix& invViewProj) noexcept;

		static LodSelectionResult evaluateLodWithHysteresis(uint32_t availableLodCount, float distanceToCamera, int32_t lodBias, uint32_t previousLodIndex, float hysteresisRatio, float crossFadeWidth) noexcept;
		static float computeBayerDither4x4(uint32_t pixelX, uint32_t pixelY) noexcept;
		static bool testInstanceVisibilityHiZ(const Math::BoundingBox& localBounds, const Math::Matrix& worldMatrix, const Math::Vector4 frustumPlanes[6], const Math::Matrix& prevViewProj, const HiZPyramidCPU* hiZPyramid, bool cameraCutOrDisoccluded) noexcept;
		void beginGpuPassZone(const char* passName);
		void endGpuPassZone();

		// Targets access
		[[nodiscard]] TexturePtr getHDRTexture() const noexcept { return m_hdrTexture; }
		[[nodiscard]] TexturePtr getPrevHDRTexture() const noexcept { return m_prevHdrTexture; }
		[[nodiscard]] TexturePtr getDepthTexture() const noexcept { return m_depthTexture; }
		[[nodiscard]] TexturePtr getEntityIdTexture() const noexcept { return m_entityIdTexture; }
		[[nodiscard]] TexturePtr getFinalLDRTexture() const noexcept { return m_finalLdrTexture; }
		[[nodiscard]] TexturePtr getShadowMapTexture() const noexcept { return m_shadowMapTexture; }
		[[nodiscard]] TexturePtr getSSAORawTexture() const noexcept { return m_ssaoRawTexture; }
		[[nodiscard]] TexturePtr getSSAOBlurredTexture() const noexcept { return m_ssaoBlurredTexture; }
		[[nodiscard]] TexturePtr getNormalRoughnessTexture() const noexcept { return m_normalRoughnessTexture; }
		[[nodiscard]] TexturePtr getAlbedoMetallicTexture() const noexcept { return m_albedoMetallicTexture; }
		[[nodiscard]] TexturePtr getGBufferEmissiveAOTexture() const noexcept { return m_gbufferEmissiveAOTexture; }
		[[nodiscard]] TexturePtr getProceduralEnvIBLTexture() const noexcept { return m_proceduralEnvIBLTexture; }
		[[nodiscard]] TexturePtr getSpecularIBLTexture() const noexcept { return m_specularIBLTexture; }
		[[nodiscard]] TexturePtr getIrradianceIBLTexture() const noexcept { return m_irradianceIBLTexture; }
		[[nodiscard]] TexturePtr getColorLUTTexture() const noexcept { return m_colorLutTexture; }
		[[nodiscard]] TexturePtr getRefractionHDRCopyTexture() const noexcept { return m_refractionHdrCopyTexture; }
		[[nodiscard]] TexturePtr getSSRTexture() const noexcept { return m_ssrTexture; }
		[[nodiscard]] TexturePtr getHiZTexture() const noexcept { return m_hiZTexture; }
		[[nodiscard]] TexturePtr getDDGIRadianceAtlas() const noexcept { return m_ddgiRadianceAtlas; }
		[[nodiscard]] TexturePtr getDDGIDepthAtlas() const noexcept { return m_ddgiDepthAtlas; }
		[[nodiscard]] const GpuMesh& getGrassBladeMesh() const noexcept { return m_grassBladeMesh; }
		[[nodiscard]] TexturePtr getVolumetricFogTexture() const noexcept { return m_volumetricFogIntegrated; }
		[[nodiscard]] TexturePtr getMotionBlurTexture() const noexcept { return m_motionBlurTexture; }
		[[nodiscard]] const ShadowAtlasAllocator& getShadowAtlasAllocator() const noexcept { return m_shadowAtlasAllocator; }
		[[nodiscard]] RenderPipeline& getPipeline(RenderPipelineType type) noexcept;
		[[nodiscard]] const RenderPipeline& getPipeline(RenderPipelineType type) const noexcept;

		// Mesh, Material & Texture Resources
		const GpuMesh& getOrCreateMesh(const std::string& meshPath);
		const GpuMesh& getOrCreateTerrainMesh(const Core::TerrainComponent& tc);
		const GpuMesh& getOrCreateWaterMesh(const Core::WaterComponent& wc);
		std::shared_ptr<Material> getOrCreateMaterial(const std::string& materialPath);
		TexturePtr getOrCreateTexture(const std::string& texturePath, bool sRGB = false);
		TexturePtr getOrCreateORMTexture(const std::string& roughnessPath, const std::string& metallicPath);
		void preloadSceneAssets(const RenderScene& scene, const InitProgressCallback& progressCb = {});
		// Captures the last post-processed frame. Must be called after the scene renders and BEFORE Present:
		// flip-model back buffers are undefined after Present (and may contain third-party overlay pixels).
		// Prefer Runtime::Application::requestScreenshot, which services captures at the correct point in the frame.
		// swapChain is only used as a fallback when no frame has been rendered yet.
		bool saveScreenshot(const std::string& filePath, RHI::ISwapChain* swapChain = nullptr) const;

		// Stats
		[[nodiscard]] uint32_t getDrawCallCount() const noexcept { return m_drawCallCount; }
		[[nodiscard]] uint32_t getBatchCount() const noexcept { return m_batchCount; }
		[[nodiscard]] uint32_t getInstanceCount() const noexcept { return m_instanceCount; }
		[[nodiscard]] const RHI::UploadRing& getUploadRing() const noexcept { return m_uploadRing; }
		void setRenderScale(float scale) noexcept;
		[[nodiscard]] float getRenderScale() const noexcept { return m_renderScale; }
		[[nodiscard]] RHI::IRHIDevice& getDevice() noexcept { return m_device; }
		[[nodiscard]] const RHI::IRHIDevice& getDevice() const noexcept { return m_device; }

		static constexpr uint32_t kShadowMapResolution = 4096;
		static constexpr uint32_t kMaxDDGIPrimitives = 1024;

		void resetDDGIHistory() noexcept { m_ddgiHistoryValid = false; }
		[[nodiscard]] const std::vector<DDGIScenePrimitive>& getCachedDDGIPrimitives() const noexcept { return m_cachedDDGIPrimitives; }

	private:
		RHI::IRHIDevice& m_device;
		std::shared_ptr<RHI::IDeviceContext> m_context;
		RHI::UploadRing m_uploadRing;
		ShaderLibrary m_shaderLibrary;
		SceneRendererConfig m_config;

		uint32_t m_width = 1280;
		uint32_t m_height = 720;

		// Frame Targets
		TexturePtr m_hdrTexture;       // R16G16B16A16_FLOAT
		TexturePtr m_prevHdrTexture;   // R16G16B16A16_FLOAT previous frame copy for SSR
		TexturePtr m_depthTexture;     // D32_FLOAT / R32_TYPELESS
		TexturePtr m_entityIdTexture;  // R32_UINT
		TexturePtr m_finalLdrTexture;  // R8G8B8A8_UNORM
		// Target the most recent passPostProcess wrote (offscreen LDR, editor viewport texture or swap-chain back buffer).
		// Weak so a held back-buffer reference never blocks IDXGISwapChain::ResizeBuffers.
		std::weak_ptr<RHI::IGpuTexture> m_lastFinalTarget;
		TexturePtr m_shadowMapTexture; // 2048x2048 D32_FLOAT shadow depth map

		// Constant Buffers & Structured Buffers
		BufferPtr m_cbFrame;
		BufferPtr m_cbView;
		BufferPtr m_cbPass;
		BufferPtr m_bufLights;

		// Persistent Draw Item and Instance caches (zero per-frame allocations)
		std::vector<DrawItem> m_cachedDrawItems;
		std::vector<InstanceData> m_cachedInstances;
		std::vector<BatchedDrawCall> m_cachedBatches;
		std::vector<DDGIScenePrimitive> m_cachedDDGIPrimitives;
		std::vector<DDGIScenePrimitive> m_cachedDDGIUploadPrimitives;
		BufferPtr m_gpuInstanceBuffer;
		uint32_t m_gpuInstanceBufferCapacity = 0;
		std::vector<const RenderMeshInstance*> m_cachedTransparentMeshes;

				// Mesh, Material & Texture Caches
		std::unordered_map<std::string, GpuMesh> m_meshCache;
		std::unordered_map<std::string, std::shared_ptr<Material>> m_materialCache;
		std::unordered_map<std::string, TexturePtr> m_textureCache;
		std::unordered_map<std::string, Math::Vector3> m_textureAverageColorCache;

		// Pipeline States & Shaders
		std::shared_ptr<RHI::IVertexShader> m_vsStandard;
		std::shared_ptr<RHI::IPixelShader> m_psStandard;
		std::shared_ptr<RHI::IInputLayout> m_inputLayout;
		std::shared_ptr<RHI::IVertexShader> m_vsFullscreen;
		std::shared_ptr<RHI::IVertexShader> m_vsShadow;
		std::shared_ptr<RHI::IInputLayout> m_inputLayoutShadow;
		std::shared_ptr<RHI::IPixelShader> m_psSky;
		std::shared_ptr<RHI::IPixelShader> m_psSSAO;
		std::shared_ptr<RHI::IPixelShader> m_psSSAOBlur;
		std::shared_ptr<RHI::IPixelShader> m_psBloomPrefilter;
		std::shared_ptr<RHI::IPixelShader> m_psBloomDownsample;
		std::shared_ptr<RHI::IPixelShader> m_psBloomUpsample;
		std::shared_ptr<RHI::IPixelShader> m_psTonemap;
		std::shared_ptr<RHI::IPixelShader> m_psLocalExposureLuma;
		std::shared_ptr<RHI::IPixelShader> m_psLocalExposureDown;
		std::shared_ptr<RHI::IPixelShader> m_psFXAA;
		std::shared_ptr<RHI::IPixelShader> m_psDepthCutout;
		std::shared_ptr<RHI::IPixelShader> m_psShadowCutout;

		std::shared_ptr<RHI::IRasterizerState> m_rsSolid;
		std::shared_ptr<RHI::IRasterizerState> m_rsCullNone;
		std::shared_ptr<RHI::IDepthStencilState> m_dssShadow;
		std::shared_ptr<RHI::IDepthStencilState> m_dssDepthPrepass;
		std::shared_ptr<RHI::IDepthStencilState> m_dssOpaque;
		std::shared_ptr<RHI::IDepthStencilState> m_dssSky;
		std::shared_ptr<RHI::IDepthStencilState> m_dssTransparent;
		std::shared_ptr<RHI::IBlendState> m_bsAlphaBlend;
		std::shared_ptr<RHI::IBlendState> m_bsAdditive;
		std::shared_ptr<RHI::IBlendState> m_bsPremultipliedAlpha;

		std::shared_ptr<RHI::ISamplerState> m_samplerLinearWrap;
		std::shared_ptr<RHI::ISamplerState> m_samplerLinearClamp;
		std::shared_ptr<RHI::ISamplerState> m_samplerPointClamp;
		std::shared_ptr<RHI::ISamplerState> m_samplerAnisoWrap;
		std::shared_ptr<RHI::ISamplerState> m_samplerShadow;

		// Default Textures
		TexturePtr m_whiteTexture;
		TexturePtr m_flatNormalTexture;
		TexturePtr m_defaultMRTexture;
		TexturePtr m_blackTexture;
		TexturePtr m_brdfLutTexture;
		GpuMesh m_billboardQuadMesh;

		// Render Targets for Post-Processing & SSAO
		TexturePtr m_ssaoRawTexture;
		TexturePtr m_ssaoBlurredTexture;
		TexturePtr m_ldrIntermediateTexture;
		std::array<TexturePtr, 5> m_bloomDown;
		std::array<TexturePtr, 5> m_bloomUp;
		std::array<TexturePtr, 5> m_localExposureChain; // log2 luminance, 1/4 .. 1/64 resolution

		// G-Buffer 4-MRT & Depth Copy / IBL Textures
		TexturePtr m_normalRoughnessTexture;   // R16G16B16A16_FLOAT full-res
		TexturePtr m_albedoMetallicTexture;    // R8G8B8A8_UNORM full-res
		TexturePtr m_gbufferEmissiveAOTexture; // R16G16B16A16_FLOAT full-res
		TexturePtr m_depthCopyTexture;         // D32_FLOAT copy for Forward+ Contact Shadows
		TexturePtr m_proceduralEnvIBLTexture;  // 6-mip R16G16B16A16_FLOAT pre-convolved sky/sun IBL
		TexturePtr m_specularIBLTexture;        // Slot 17: Local prefiltered reflection probe
		TexturePtr m_irradianceIBLTexture;      // Slot 18: Diffuse irradiance probe
		TexturePtr m_colorLutTexture;           // Slot 20: 3D Color grading LUT (32x32x32)
		Math::Vector4 m_cachedEnvSkyZenith{ -1.0f, -1.0f, -1.0f, -1.0f };
		Math::Vector4 m_cachedEnvSkyHorizon{ -1.0f, -1.0f, -1.0f, -1.0f };
		Math::Vector4 m_cachedEnvSkyGround{ -1.0f, -1.0f, -1.0f, -1.0f };
		Math::Vector4 m_cachedEnvSunDir{ 0.0f, 0.0f, 0.0f, -1.0f };
		Math::Vector4 m_cachedEnvSunColor{ -1.0f, -1.0f, -1.0f, -1.0f };
		std::string   m_cachedBakedProbePath;

		// Dedicated CBs
		BufferPtr m_cbMaterial;
		BufferPtr m_cbShadow;
		BufferPtr m_cbPostProcess;
		BufferPtr m_cbEnvironment;
		BufferPtr m_cbSSAO;
		BufferPtr m_cbSSAOBlur;
		BufferPtr m_cbBloom;
		BufferPtr m_cbFXAA;
		BufferPtr m_cbTerrain;
		BufferPtr m_cbFoliage;
		BufferPtr m_cbWater;
		BufferPtr m_cbSSR;
		BufferPtr m_cbDDGI;
		BufferPtr m_cbSSS;

		// Deferred, Decal & Tessellation Shaders
		std::shared_ptr<RHI::IPixelShader> m_psGBuffer;
		std::shared_ptr<RHI::IPixelShader> m_psDeferredLighting;
		std::shared_ptr<RHI::IVertexShader> m_vsDecal;
		std::shared_ptr<RHI::IPixelShader> m_psDecal;
		std::shared_ptr<RHI::IHullShader> m_hsStandard;
		std::shared_ptr<RHI::IDomainShader> m_dsStandard;

		// Buildable Render Pipelines
		RenderPipeline m_forwardPipeline{ RenderPipelineType::ForwardPlus };
		RenderPipeline m_deferredPipeline{ RenderPipelineType::Deferred };
		RenderPipeline m_customPipeline{ RenderPipelineType::Custom };

		// Nature Shaders (Phases 5-7)
		std::shared_ptr<RHI::IVertexShader> m_vsTerrain;
		std::shared_ptr<RHI::IPixelShader> m_psTerrain;
		std::shared_ptr<RHI::IVertexShader> m_vsGrass;
		std::shared_ptr<RHI::IPixelShader> m_psGrass;
		std::shared_ptr<RHI::IVertexShader> m_vsWater;
		std::shared_ptr<RHI::IPixelShader> m_psWater;

		// Viewport Debug Line Shaders & Dynamic Buffer (Phase 8)
		std::shared_ptr<RHI::IVertexShader> m_vsDebugLine;
		std::shared_ptr<RHI::IPixelShader> m_psDebugLine;
		std::shared_ptr<RHI::IInputLayout> m_inputLayoutDebugLine;
		BufferPtr m_vbDebugLines;
		uint32_t m_vbDebugLinesCapacity = 0;

		// Velocity, TAA & Halton Jitter (Tier 1)
		TexturePtr m_velocityTexture;
		TexturePtr m_taaHistory[2];
		uint32_t m_taaHistoryIndex = 0;
		BufferPtr m_cbTAA;
		std::shared_ptr<RHI::IPixelShader> m_psTAA;
		bool m_enableTAA = true;
		Math::Vector2 m_jitterOffset{ 0.0f, 0.0f };
		Math::Vector2 m_prevJitterOffset{ 0.0f, 0.0f };
		Math::Matrix m_prevViewProjMatrix = Math::Matrix::Identity;
		Math::Matrix m_prevCameraViewMatrix = Math::Matrix::Identity;
		bool m_isCameraMoving = false;

		// Clustered Dynamic Lighting (Tier 1: 16x16x24 Clusters)
		ComputeKernel m_csClusterBuild;
		ComputeKernel m_csClusterAssign;
		BufferPtr m_bufClusterAABBs;
		BufferPtr m_bufClusterGrid;
		BufferPtr m_bufClusterLightIndices;
		BufferPtr m_bufClusterCounter;
		BufferPtr m_cbClusterBuild;
		BufferPtr m_cbClusterAssign;
		bool m_clustersBuilt = false;
		float m_prevClusterNearZ = 0.0f;
		float m_prevClusterFarZ = 0.0f;
		uint32_t m_prevClusterWidth = 0;
		uint32_t m_prevClusterHeight = 0;

		// GPU-Driven Culling & Indirect Drawing (Tier 1)
		ComputeKernel m_csCullInstances;
		BufferPtr m_bufGpuInstances;
		BufferPtr m_bufCameraIndirectArgs;
		BufferPtr m_bufCameraVisibleInstances;
		BufferPtr m_bufCascadeIndirectArgs;
		BufferPtr m_bufCascadeVisibleInstances;
		BufferPtr m_cbCull;
		uint32_t m_gpuInstanceCapacity = 0;
		uint32_t m_indirectBatchCapacity = 0;

		// Nature Meshes & Caches
		GpuMesh m_grassBladeMesh;
		std::unordered_map<uint64_t, GpuMesh> m_terrainMeshCache;
		std::unordered_map<uint64_t, GpuMesh> m_waterMeshCache;
		std::unordered_map<uint32_t, BufferPtr> m_foliageBufferCache;
		std::unordered_map<uint32_t, uint32_t> m_foliageCountCache;
		TexturePtr m_refractionHdrCopyTexture;

		// Milestone 1 (Tier 2/3): Hi-Z SSR, DDGI & Subsurface Scattering
		TexturePtr m_ssrTexture;
		TexturePtr m_hiZTexture;
		TexturePtr m_ddgiRadianceAtlas;
		TexturePtr m_ddgiRadianceHistory;
		TexturePtr m_ddgiDepthAtlas;
		TexturePtr m_ddgiDepthHistory;
		BufferPtr  m_bufDDGIPrimitives;
		BufferPtr  m_bufDDGIProbeOffsets;
		BufferPtr  m_bufDDGIBVHNodes;
		BufferPtr  m_bufDDGITriangles;
		uint32_t m_ddgiBvhNodeCapacity = 0;
		uint32_t m_ddgiTriangleCapacity = 0;
		std::vector<DDGIBVHNode> m_cachedDDGIBVHs;
		std::vector<DDGITriangle> m_cachedDDGITriangles;
		uint64_t m_cachedDDGIBVHHash = 0;
		uint32_t m_cachedDDGIBVHNodeCount = 0;
		static constexpr uint32_t kMaxDDGIProbes = 2048;
		bool m_ddgiHistoryValid = false;
		Math::Vector3 m_prevDDGIOrigin{ 0.0f, 0.0f, 0.0f };
		Math::Vector3 m_prevDDGICounts{ 0.0f, 0.0f, 0.0f };
		float m_prevDDGISpacing = 0.0f;
		TexturePtr m_sssIntermediateTexture;

		ComputeKernel m_csHiZBuild;
		ComputeKernel m_csDDGIRadianceGather;
		ComputeKernel m_csDDGIDepthGather;
		std::shared_ptr<RHI::IPixelShader> m_psSSR;
		std::shared_ptr<RHI::IPixelShader> m_psSubsurface;

		// Milestone 2 (Atmospheric Lighting, Volumetrics & Camera VFX)
		TexturePtr m_tileMaxTexture;
		TexturePtr m_neighborMaxTexture;
		TexturePtr m_motionBlurTexture;

		TexturePtr m_volumetricFogRaw;
		TexturePtr m_volumetricFogHistory[2];
		TexturePtr m_volumetricFogIntegrated;
		uint32_t m_volumetricFogHistoryIndex = 0;

		BufferPtr m_bufLuminanceHistogram;
		BufferPtr m_bufAdaptedLuminance;

		BufferPtr m_cbMotionBlur;
		BufferPtr m_cbVolumetricFog;
		BufferPtr m_cbVolumetricFogIntegrate;
		BufferPtr m_cbHistogram;
		BufferPtr m_cbAverage;
		BufferPtr m_cbParaboloidShadow;

		ComputeKernel m_csTileMax;
		ComputeKernel m_csNeighborMax;
		std::shared_ptr<RHI::IPixelShader> m_psMotionBlur;

		ComputeKernel m_csVolumetricFog;
		ComputeKernel m_csVolumetricFogIntegrate;
		ComputeKernel m_csLuminanceHistogram;
		ComputeKernel m_csLuminanceAverage;

		std::shared_ptr<RHI::IVertexShader> m_vsShadowParaboloid;
		std::shared_ptr<RHI::IInputLayout>  m_inputLayoutShadowParaboloid;

		ShadowAtlasAllocator m_shadowAtlasAllocator;

		// Staging texture for readEntityId
		mutable void* m_stagingEntityId = nullptr;

		// Performance Stats
		uint32_t m_drawCallCount = 0;
		uint32_t m_batchCount = 0;
		uint32_t m_instanceCount = 0;

		// Frame & Animation state
		float m_totalTime = 0.0f;
		uint32_t m_frameIndex = 0;
		float m_adaptedExposure = 1.0f;
		float m_renderScale = 1.0f;
		void* m_tracyD3D11Ctx = nullptr;
		uint32_t m_gpuZoneDepth = 0;
		uint64_t m_gpuZoneStorage[64] = {};
		std::vector<RenderLight> m_orderedLights;
		InitProgressCallback m_initProgressCb;

		void reportInitProgress(float fraction, const char* stage, const char* detail);
		void initializeResources();
		void initializeConstantBuffersAndStates();
		void buildDefaultPipelines();
		void generateBRDFLUT();
		void generateColorLUT();
		void updateProceduralEnvIBL(const RenderScene& scene);
		const std::vector<Submesh>& selectLodSubmeshes(const GpuMesh& gpuMesh, float distanceToCamera, int32_t lodBias, uint32_t& outTotalIndexCount) const;
		void executePasses(const RenderScene& scene, const RenderView& view);
		void passShadows(const RenderScene& scene, const RenderView& view);
		void renderShadowCasters(const RenderScene& scene, const Math::Matrix& vp, uint32_t cascadeIdx);
		void passDepthPrepass(const RenderScene& scene);
		void passSSAO(const RenderScene& scene, const RenderView& view);
		void passOpaque(const RenderScene& scene);
		void passGBuffer(const RenderScene& scene);
		void passDecals(const RenderScene& scene, bool isDeferred);
		void passDeferredLighting(const RenderScene& scene);
		void passSkybox(const RenderScene& scene);
		void passTerrain(const RenderScene& scene);
		void passFoliage(const RenderScene& scene);
		void passWater(const RenderScene& scene);
		void passTransparent(const RenderScene& scene);
		void passDebugLines(const RenderScene& scene, const RenderView& view);
		void passHiZBuild();
		void passSSR(const RenderScene& scene, const RenderView& view);
		void passDDGI(const RenderScene& scene);
		void passSubsurface(const RenderScene& scene);
		void passVolumetricFog(const RenderScene& scene, const RenderView& view);
		void passMotionBlur(const RenderScene& scene, const RenderView& view);
		void passAutoExposure(const RenderScene& scene, const RenderView& view);
		void passBloom(const RenderScene& scene);
		void passLocalExposure(const RenderScene& scene);
		void passTonemap(const RenderScene& scene, const RenderView& view, const TexturePtr& destination);
		void passFXAA(const RenderScene& scene, const TexturePtr& source, const TexturePtr& destination);
		void passTAA(const RenderScene& scene, const RenderView& view);
		void passPostProcess(const RenderScene& scene, const RenderView& view);
		void updateClusters(const RenderScene& scene, const RenderView& view);

	public:
		static float halton(uint32_t index, uint32_t base);
		void setTAAEnabled(bool enabled) noexcept { m_enableTAA = enabled; }
		[[nodiscard]] bool isTAAEnabled() const noexcept { return m_enableTAA; }
		[[nodiscard]] TexturePtr getVelocityTexture() const noexcept { return m_velocityTexture; }
		[[nodiscard]] BufferPtr getClusterGridBuffer() const noexcept { return m_bufClusterGrid; }
		[[nodiscard]] BufferPtr getClusterLightIndicesBuffer() const noexcept { return m_bufClusterLightIndices; }

	private:
		GpuMesh createGpuMesh(const MeshData& meshData);
		void cacheTextureAverageAlbedo(const std::string& texturePath, const void* scratchImage, bool sRGB);
		[[nodiscard]] Math::Vector3 getTextureAverageAlbedo(const std::string& texturePath) const;
		void buildGpuMeshDDGIBVH(const MeshData& meshData, GpuMesh& gpu);
	};
}
