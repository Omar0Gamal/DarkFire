#pragma once
#include <array>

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
#include "Engine/Renderer/SceneRendererState.h"
#include "Engine/Renderer/SceneRendererTypes.h"
#include <filesystem>
#include <unordered_map>
#include <memory>
#include <vector>
#include <functional>

namespace DirectX
{
	class ScratchImage;
	struct TexMetadata;
}

namespace df::renderer::detail
{
	struct DDGIBVHSourceMesh;
}

namespace df::renderer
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

		explicit SceneRenderer(rhi::IRHIDevice& device, InitProgressCallback progressCb = {});
		~SceneRenderer();

		void setConfig(const SceneRendererConfig& config) { m_config = config; }
		[[nodiscard]] const SceneRendererConfig& getConfig() const noexcept { return m_config; }

		void resize(uint32_t width, uint32_t height);
		void render(const RenderScene& scene, const RenderView& view);

		// Entity Picking & Reversed-Z Ray Unprojection
		// Reads the entity id under (x, y) of the given view slot's last frame (slot 0: the editor scene view).
		[[nodiscard]] uint32_t readEntityId(uint32_t x, uint32_t y, uint32_t viewSlot = 0) const;
		[[nodiscard]] uint32_t getActiveViewSlot() const noexcept { return m_activeViewSlot; }
		static math::Ray unprojectRayReversedZ(float screenX, float screenY, float viewportWidth, float viewportHeight,
			const math::Matrix& invViewProj) noexcept;

		static LodSelectionResult evaluateLodWithHysteresis(uint32_t availableLodCount, float distanceToCamera,
			int32_t lodBias, uint32_t previousLodIndex, float hysteresisRatio, float crossFadeWidth) noexcept;
		static float computeBayerDither4x4(uint32_t pixelX, uint32_t pixelY) noexcept;
		static bool testInstanceVisibilityHiZ(const math::BoundingBox& localBounds, const math::Matrix& worldMatrix,
			const math::Vector4 frustumPlanes[6], const math::Matrix& prevViewProj, const HiZPyramidCPU* hiZPyramid,
			bool cameraCutOrDisoccluded) noexcept;
		void beginGpuPassZone(const char* passName);
		void endGpuPassZone();

		// Targets access
		[[nodiscard]] TexturePtr getHDRTexture() const noexcept { return m_targets.hdrTexture; }
		[[nodiscard]] TexturePtr getPrevHDRTexture() const noexcept { return m_targets.prevHdrTexture; }
		[[nodiscard]] TexturePtr getDepthTexture() const noexcept { return m_targets.depthTexture; }
		[[nodiscard]] TexturePtr getEntityIdTexture() const noexcept { return m_targets.entityIdTexture; }
		[[nodiscard]] TexturePtr getFinalLDRTexture() const noexcept { return m_targets.finalLdrTexture; }
		[[nodiscard]] TexturePtr getShadowMapTexture() const noexcept { return m_targets.shadowMapTexture; }
		[[nodiscard]] TexturePtr getSSAORawTexture() const noexcept { return m_targets.ssaoRawTexture; }
		[[nodiscard]] TexturePtr getSSAOBlurredTexture() const noexcept { return m_targets.ssaoBlurredTexture; }
		[[nodiscard]] TexturePtr getNormalRoughnessTexture() const noexcept { return m_targets.normalRoughnessTexture; }
		[[nodiscard]] TexturePtr getAlbedoMetallicTexture() const noexcept { return m_targets.albedoMetallicTexture; }
		[[nodiscard]] TexturePtr getGBufferEmissiveAOTexture() const noexcept
		{
			return m_targets.gbufferEmissiveAOTexture;
		}
		[[nodiscard]] TexturePtr getProceduralEnvIBLTexture() const noexcept
		{
			return m_environment.proceduralEnvIBLTexture;
		}
		[[nodiscard]] TexturePtr getSpecularIBLTexture() const noexcept { return m_environment.specularIBLTexture; }
		[[nodiscard]] TexturePtr getIrradianceIBLTexture() const noexcept { return m_environment.irradianceIBLTexture; }
		[[nodiscard]] TexturePtr getColorLUTTexture() const noexcept { return m_environment.colorLutTexture; }
		[[nodiscard]] TexturePtr getRefractionHDRCopyTexture() const noexcept
		{
			return m_targets.refractionHdrCopyTexture;
		}
		[[nodiscard]] TexturePtr getSSRTexture() const noexcept { return m_targets.ssrTexture; }
		[[nodiscard]] TexturePtr getHiZTexture() const noexcept { return m_targets.hiZTexture; }
		[[nodiscard]] TexturePtr getDDGIRadianceAtlas() const noexcept { return m_ddgi.radianceAtlas; }
		[[nodiscard]] TexturePtr getDDGIDepthAtlas() const noexcept { return m_ddgi.depthAtlas; }
		[[nodiscard]] const GpuMesh& getGrassBladeMesh() const noexcept { return m_resources.grassBladeMesh; }
		[[nodiscard]] TexturePtr getVolumetricFogTexture() const noexcept { return m_targets.volumetricFogIntegrated; }
		[[nodiscard]] TexturePtr getMotionBlurTexture() const noexcept { return m_targets.motionBlurTexture; }
		[[nodiscard]] const ShadowAtlasAllocator& getShadowAtlasAllocator() const noexcept
		{
			return m_shadowAtlasAllocator;
		}
		[[nodiscard]] RenderPipeline& getPipeline(RenderPipelineType type) noexcept;
		[[nodiscard]] const RenderPipeline& getPipeline(RenderPipelineType type) const noexcept;

		// Mesh, Material & Texture Resources
		const GpuMesh& getOrCreateMesh(const std::string& meshPath);
		const GpuMesh& getOrCreateTerrainMesh(const df::TerrainComponent& tc);
		const GpuMesh& getOrCreateWaterMesh(const df::WaterComponent& wc);
		std::shared_ptr<Material> getOrCreateMaterial(const std::string& materialPath);
		std::shared_ptr<Material> createFbxMaterial(const std::string& encodedKey);
		TexturePtr getOrCreateTexture(const std::string& texturePath, bool sRGB = false);
		TexturePtr getOrCreateORMTexture(const std::string& roughnessPath, const std::string& metallicPath);
		void preloadSceneAssets(const RenderScene& scene, const InitProgressCallback& progressCb = {});
		// Captures the last post-processed frame. Must be called after the scene renders and BEFORE Present:
		// flip-model back buffers are undefined after Present (and may contain third-party overlay pixels).
		// Prefer df::runtime::Application::requestScreenshot, which services captures at the correct point in the
		// frame. swapChain is only used as a fallback when no frame has been rendered yet.
		bool saveScreenshot(const std::string& filePath, rhi::ISwapChain* swapChain = nullptr) const;

		// Stats
		[[nodiscard]] uint32_t getDrawCallCount() const noexcept { return m_stats.drawCallCount; }
		[[nodiscard]] uint32_t getBatchCount() const noexcept { return m_stats.batchCount; }
		[[nodiscard]] uint32_t getInstanceCount() const noexcept { return m_stats.instanceCount; }
		[[nodiscard]] const rhi::UploadRing& getUploadRing() const noexcept { return m_uploadRing; }
		void setRenderScale(float scale) noexcept;
		[[nodiscard]] float getRenderScale() const noexcept { return m_renderScale; }
		[[nodiscard]] rhi::IRHIDevice& getDevice() noexcept { return m_device; }
		[[nodiscard]] const rhi::IRHIDevice& getDevice() const noexcept { return m_device; }

		static constexpr uint32_t kShadowMapResolution = 4096;
		static constexpr uint32_t kMaxDDGIPrimitives = 1024;

		void resetDDGIHistory() noexcept { m_ddgi.historyValid = false; }

		// Path-traced irradiance reference for checking DDGI: accumulates while enabled, then writes
		// reference.pfm and ddgi.pfm (E/pi at a grid of visible points, one every `stride` pixels).
		void enableGIReference(uint32_t stride);
		bool saveGIReference(const std::filesystem::path& directory);

		// Per-pass GPU timing (D3D11 timestamp queries). Off until enabled; returns false on the null RHI.
		bool enableGpuPassTimer(uint32_t skipFrames);
		[[nodiscard]] GpuPassTimer& getGpuPassTimer() noexcept { return m_gpuZones.timer; }
		[[nodiscard]] const std::vector<DDGIScenePrimitive>& getCachedDDGIPrimitives() const noexcept
		{
			return m_ddgi.cachedPrimitives;
		}

	private:
		rhi::IRHIDevice& m_device;
		std::shared_ptr<rhi::IDeviceContext> m_context;
		rhi::UploadRing m_uploadRing;
		ShaderLibrary m_shaderLibrary;
		SceneRendererConfig m_config;

		uint32_t m_width = 1280;
		uint32_t m_height = 720;

		// Saved state of the inactive view slots (see RenderView::viewSlot).
		struct ViewSlotState
		{
			FrameTargets targets;
			TemporalState temporal;
			uint32_t width = 0;
			uint32_t height = 0;
			bool valid = false;
		};
		static constexpr uint32_t kMaxViewSlots = 4;
		std::array<ViewSlotState, kMaxViewSlots> m_viewSlots{};
		uint32_t m_activeViewSlot = 0;
		void activateViewSlot(uint32_t slot);
		const FrameTargets& getSlotTargets(uint32_t slot, uint32_t& width, uint32_t& height) const;

		// Shared state, grouped by purpose (SceneRendererState.h)
		FrameTargets m_targets;
		EnvironmentLighting m_environment;
		DefaultTextures m_defaults;
		ConstantBuffers m_cb;
		PipelineStates m_states;
		RendererShaders m_shaders;
		DrawCaches m_drawCache;
		ResourceCaches m_resources;
		LightingBuffers m_lighting;
		GpuCulling m_culling;
		DDGIState m_ddgi;
		TemporalState m_temporal;
		RenderStats m_stats;
		GpuProfilerZones m_gpuZones;
		GIReferenceState m_giReference;

		// Buildable Render Pipelines
		RenderPipeline m_forwardPipeline{RenderPipelineType::ForwardPlus};
		RenderPipeline m_deferredPipeline{RenderPipelineType::Deferred};
		RenderPipeline m_customPipeline{RenderPipelineType::Custom};

		// Milestone 1 (Tier 2/3): Hi-Z SSR, DDGI & Subsurface Scattering
		static constexpr uint32_t kMaxDDGIProbes = 2048;

		ShadowAtlasAllocator m_shadowAtlasAllocator;

		// Staging texture for readEntityId
		mutable void* m_stagingEntityId = nullptr;

		// Frame & Animation state
		float m_renderScale = 1.0f;
		std::vector<RenderLight> m_orderedLights;
		InitProgressCallback m_initProgressCb;

		void reportInitProgress(float fraction, const char* stage, const char* detail);
		void initializeResources();
		void initializeConstantBuffersAndStates();
		void initializeComputeKernels();
		void buildDefaultPipelines();
		void generateBRDFLUT();
		void generateColorLUT();
		void updateProceduralEnvIBL(const RenderScene& scene);
		const std::vector<Submesh>& selectLodSubmeshes(const GpuMesh& gpuMesh, float distanceToCamera, int32_t lodBias,
			uint32_t& outTotalIndexCount) const;
		void executePasses(const RenderScene& scene, const RenderView& view);
		void passShadows(const RenderScene& scene, const RenderView& view);
		void renderShadowAtlas(const RenderScene& scene, const CBShadow& cbShadow, bool isMultiCascade);
		bool renderSpotLightShadow(const RenderScene& scene, const RenderLight& l, uint32_t i, const CBShadow& cbShadow,
			LightData& ld);
		bool renderPointLightShadow(const RenderScene& scene, const RenderLight& l, uint32_t i, LightData& ld);
		void renderShadowCasters(const RenderScene& scene, const math::Matrix& vp, uint32_t cascadeIdx);
		void collectShadowDrawItems(const RenderScene& scene, const math::Matrix& vp);
		void addShadowSubmeshItems(const RenderMeshInstance& mesh, const GpuMesh& gpuMesh,
			const std::vector<Submesh>& lodSubmeshes, const math::Matrix& worldLightVP);
		void drawShadowBatches();
		void bindShadowBatchState(const BatchedDrawCall& batch);
		void passDepthPrepass(const RenderScene& scene);
		void drawMeshDepth(const RenderScene& scene, const RenderMeshInstance& mesh);
		void drawSubmeshesDepth(const RenderScene& scene, const RenderMeshInstance& mesh,
			const std::vector<Submesh>& submeshes);
		void drawCutoutSubmeshDepth(Material* mat, const Submesh& sub);
		void drawTerrainGeometry(const RenderScene& scene);
		void copyDepthForContactShadows(const RenderScene& scene);
		void passSSAO(const RenderScene& scene, const RenderView& view);
		void passOpaque(const RenderScene& scene);
		void beginOpaqueTargets(const RenderScene& scene);
		void collectOpaqueDrawItems(const RenderScene& scene);
		bool bindOpaquePipeline(const RenderScene& scene);
		void bindOpaqueLightingResources(const RenderScene& scene);
		void bindOpaqueEnvironmentResources(const RenderScene& scene);
		void prepareOpaqueBatches();
		void drawOpaqueBatches(bool useTessellation);
		void drawBatchGeometry(const BatchedDrawCall& batch, bool useTessellation);
		void uploadDrawCacheInstances();
		void bindOpaqueBatchMaterial(Material* mat, bool useTessellation);
		void unbindOpaqueResources();
		void passGBuffer(const RenderScene& scene);
		void clearGBufferTargets(const RenderScene& scene);
		bool bindGBufferPipeline(const RenderScene& scene);
		void passDecals(const RenderScene& scene, bool isDeferred);
		void passDeferredLighting(const RenderScene& scene);
		void passSkybox(const RenderScene& scene);
		void passTerrain(const RenderScene& scene);
		void passFoliage(const RenderScene& scene);
		void bindFoliageResources(const RenderScene& scene);
		uint32_t uploadFoliageInstances(const RenderFoliageInstance& fi, std::vector<GrassInstanceData> instances);
		void drawFoliagePatch(const RenderFoliageInstance& fi, uint32_t count);
		void passWater(const RenderScene& scene);
		void copyHdrForRefraction();
		void bindWaterPipeline(const RenderScene& scene);
		void drawWaterSurface(const RenderWaterInstance& wi);
		// Skybox texture, else the texture at skyboxTexturePath, else procedural IBL, else black.
		std::shared_ptr<rhi::IGpuTexture> resolveSkyTexture(const RenderScene& scene);
		std::shared_ptr<rhi::IGpuTexture> resolveSkyLightingTexture(const RenderScene& scene);
		TexturePtr prefilterSkyForLighting(const TexturePtr& source);
		void passTransparent(const RenderScene& scene);
		void bindTransparentPipeline(const RenderScene& scene);
		void drawTransparentMesh(const RenderMeshInstance& mesh);
		void drawParticleBillboard(const RenderParticleInstance& p, const math::Vector3& camR,
			const math::Vector3& camU, const math::Vector3& camF);
		void passDebugLines(const RenderScene& scene, const RenderView& view);
		void passHiZBuild();
		void passSSR(const RenderScene& scene, const RenderView& view);
		void passDDGI(const RenderScene& scene);
		uint32_t packDDGIPrimitives(const RenderScene& scene, std::vector<detail::DDGIBVHSourceMesh>& bvhSources);
		void packDDGIMeshPrimitives(const RenderMeshInstance& mesh, float sceneAabbVolume, uint32_t& gpuPrimCount,
			std::vector<detail::DDGIBVHSourceMesh>& bvhSources);
		void emitDDGIPrimitive(const DDGIScenePrimitive& prim, bool hasBVH, uint32_t& gpuPrimCount);
		void trackDDGIDepthInputs(uint32_t gpuPrimCount);
		const TexturePtr& accumulateSSAO(uint32_t width, uint32_t height);
		void accumulateGIReference(const RenderScene& scene);
		void uploadDDGIBVH(const std::vector<detail::DDGIBVHSourceMesh>& bvhSources);
		CBDDGI buildDDGIConstants(const RenderScene& scene, uint32_t gpuPrimCount);
		void relocateDDGIProbes(uint32_t gpuPrimCount, uint32_t countX, uint32_t countY, uint32_t countZ,
			uint32_t totalProbes, CBDDGI& cbDDGI);
		void preserveDDGIHistory();
		void bindDDGIInputs(const RenderScene& scene);
		void dispatchDDGIGather(uint32_t totalProbes);
		void passSubsurface(const RenderScene& scene);
		void passVolumetricFog(const RenderScene& scene, const RenderView& view);
		void passMotionBlur(const RenderScene& scene, const RenderView& view);
		void passAutoExposure(const RenderScene& scene, const RenderView& view);
		void passBloom(const RenderScene& scene);
		void passLocalExposure(const RenderScene& scene);
		void passTonemap(const RenderScene& scene, const RenderView& view, const TexturePtr& destination);
		struct TonemapInputFlags
		{
			bool useLocalExposure = false;
			bool useGpuAutoExposure = false;
		};
		TonemapInputFlags bindTonemapInputs(const RenderScene& scene,
			const std::shared_ptr<rhi::IPixelShader>& psToUse);
		CBPostProcess makeTonemapConstants(const RenderScene& scene, const RenderView& view,
			const TonemapInputFlags& flags);
		void unbindTonemapInputs();
		void passFXAA(const RenderScene& scene, const TexturePtr& source, const TexturePtr& destination);
		void passTAA(const RenderScene& scene, const RenderView& view);
		void passPostProcess(const RenderScene& scene, const RenderView& view);
		void updateClusters(const RenderScene& scene, const RenderView& view);

	public:
		static float halton(uint32_t index, uint32_t base);
		void loadBakedProbe(const std::string& bakedPath);
		std::shared_ptr<rhi::IGpuTexture> uploadOrmTexture(const std::string& cacheKey,
			const DirectX::ScratchImage& finalScratch);
		void loadGraphicsShaders();
		void createVolumeAndProbeTextures();
		void createDebugAndInstanceBuffers();
		void createDefaultTextures();
		void seedBuiltinMeshes();
		void createBloomAndExposureChains(uint32_t width, uint32_t height);
		void bindFrameSamplers();
		void updateFrameConstants();
		math::Matrix updateViewConstants(const RenderScene& scene, const RenderView& view);
		uint32_t updatePassConstants(const RenderScene& scene);
		void updateLightsBuffer(const RenderScene& scene, uint32_t lightCount);
		void recordFrameStats();
		void setTAAEnabled(bool enabled) noexcept { m_temporal.enableTAA = enabled; }
		[[nodiscard]] bool isTAAEnabled() const noexcept { return m_temporal.enableTAA; }
		[[nodiscard]] TexturePtr getVelocityTexture() const noexcept { return m_targets.velocityTexture; }
		[[nodiscard]] BufferPtr getClusterGridBuffer() const noexcept { return m_lighting.clusterGrid; }
		[[nodiscard]] BufferPtr getClusterLightIndicesBuffer() const noexcept { return m_lighting.clusterLightIndices; }

	private:
		GpuMesh createGpuMesh(const MeshData& meshData);
		void cacheTextureAverageAlbedo(const std::string& texturePath, const void* scratchImage, bool sRGB);
		TexturePtr uploadCompressedTexture(const std::string& texturePath, const std::string& cacheKey,
			const DirectX::ScratchImage& scratchImage, const DirectX::TexMetadata& metadata, rhi::PixelFormat format,
			bool sRGB);
		[[nodiscard]] math::Vector3 getTextureAverageAlbedo(const std::string& texturePath) const;
		void buildGpuMeshDDGIBVH(const MeshData& meshData, GpuMesh& gpu);
	};
}
