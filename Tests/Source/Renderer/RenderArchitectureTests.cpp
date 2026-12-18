#include <doctest/doctest.h>
#include "Engine/Core/Math/Math.h"
#include "Engine/RHI/Null/NullRHI.h"
#include "Engine/Renderer/RenderGraph.h"
#include "Engine/Renderer/ShaderLibrary.h"
#include "Engine/Renderer/SceneRenderer.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>

using namespace df;
using namespace df::rhi;
using namespace df::renderer;

TEST_SUITE("Phase D — Milestone 7: Profile-Driven Render Architecture, Specialization, and Visibility")
{
	namespace
	{
		struct FrameTextures
		{
			RGTextureHandle hShadow;
			RGTextureHandle hAlbedo;
			RGTextureHandle hNormal;
			RGTextureHandle hDepth;
			RGTextureHandle hDebug;
			RGTextureHandle hSSAO;
			RGTextureHandle hHDR;
			RGTextureHandle hTAAResolved;
			RGTextureHandle hTAAHistory;
			RGTextureHandle hBackBuffer;
			std::shared_ptr<IGpuTexture> taaHistoryTex;
		};

		// Eight transient targets of a deferred frame plus imported TAA history and back buffer. TAAResolved has the
		// same desc as GBufferNormal so the pool can alias them.
		FrameTextures declareFrameTextures(RenderGraph& graph, NullRHIDevice& device)
		{
			FrameTextures h;
			// 1. Declare transient texture descriptors
			GpuTextureDesc shadowDesc{};
			shadowDesc.width = 2048;
			shadowDesc.height = 2048;
			shadowDesc.format = PixelFormat::D32_FLOAT;
			shadowDesc.bindFlags = BufferBindFlags::DepthStencil | BufferBindFlags::ShaderResource;
			h.hShadow = graph.declareTransientTexture("ShadowMap", shadowDesc);

			GpuTextureDesc gbufferDesc{};
			gbufferDesc.width = 1920;
			gbufferDesc.height = 1080;
			gbufferDesc.format = PixelFormat::R8G8B8A8_UNORM;
			gbufferDesc.bindFlags = BufferBindFlags::RenderTarget | BufferBindFlags::ShaderResource;
			h.hAlbedo = graph.declareTransientTexture("GBufferAlbedo", gbufferDesc);

			GpuTextureDesc normalDesc{};
			normalDesc.width = 1920;
			normalDesc.height = 1080;
			normalDesc.format = PixelFormat::R16G16B16A16_FLOAT;
			normalDesc.bindFlags = BufferBindFlags::RenderTarget | BufferBindFlags::ShaderResource;
			h.hNormal = graph.declareTransientTexture("GBufferNormal", normalDesc);

			GpuTextureDesc depthDesc{};
			depthDesc.width = 1920;
			depthDesc.height = 1080;
			depthDesc.format = PixelFormat::D32_FLOAT;
			depthDesc.bindFlags = BufferBindFlags::DepthStencil | BufferBindFlags::ShaderResource;
			h.hDepth = graph.declareTransientTexture("GBufferDepth", depthDesc);

			GpuTextureDesc debugDesc = gbufferDesc;
			h.hDebug = graph.declareTransientTexture("DebugTexture", debugDesc);

			GpuTextureDesc ssaoDesc{};
			ssaoDesc.width = 960;
			ssaoDesc.height = 540;
			ssaoDesc.format = PixelFormat::R8_UNORM;
			ssaoDesc.bindFlags = BufferBindFlags::RenderTarget | BufferBindFlags::ShaderResource;
			h.hSSAO = graph.declareTransientTexture("SSAOTexture", ssaoDesc);

			GpuTextureDesc hdrDesc{};
			hdrDesc.width = 1920;
			hdrDesc.height = 1080;
			hdrDesc.format = PixelFormat::R16G16B16A16_FLOAT;
			hdrDesc.bindFlags = BufferBindFlags::RenderTarget | BufferBindFlags::ShaderResource;
			h.hHDR = graph.declareTransientTexture("HDRTarget", hdrDesc);

			// Notice hTAAResolved has identical desc to hNormal (1920x1080 R16G16B16A16_FLOAT)
			GpuTextureDesc taaResDesc = hdrDesc;
			h.hTAAResolved = graph.declareTransientTexture("TAAResolved", taaResDesc);

			// Import external textures: TAA history (temporal history = true) and BackBuffer (swapchain target)
			h.taaHistoryTex = *device.createTexture(hdrDesc);
			h.hTAAHistory = graph.importExternalTexture("TAAHistory", h.taaHistoryTex, true);

			auto backBufferTex = *device.createTexture(gbufferDesc);
			h.hBackBuffer = graph.importExternalTexture("BackBuffer", backBufferTex, false);
			return h;
		}

		void addFramePasses(RenderGraph& graph, const FrameTextures& h)
		{
			// 2. Add Passes: ShadowPass -> GBufferPass -> UnusedDebugPass -> SSAOPass -> DeferredLightingPass ->
			// TAAPass -> TonemapPass
			graph.addPass(
				"ShadowPass", false, [&h](RGPassBuilder& builder)
				{ builder.writeTexture(h.hShadow, RGResourceAccess::DSV); }, [](RGPassContext&) {});

			graph.addPass(
				"GBufferPass", false,
				[&h](RGPassBuilder& builder)
				{
					builder.writeTexture(h.hAlbedo, RGResourceAccess::RTV);
					builder.writeTexture(h.hNormal, RGResourceAccess::RTV);
					builder.writeTexture(h.hDepth, RGResourceAccess::DSV);
				},
				[](RGPassContext&) {});

			// UnusedDebugPass: writes to DebugTexture, which is never read by downstream passes
			graph.addPass(
				"UnusedDebugPass", false,
				[&h](RGPassBuilder& builder)
				{
					builder.readTexture(h.hAlbedo);
					builder.writeTexture(h.hDebug, RGResourceAccess::RTV);
				},
				[](RGPassContext&) {});

			graph.addPass(
				"SSAOPass", false,
				[&h](RGPassBuilder& builder)
				{
					builder.readTexture(h.hDepth);
					builder.readTexture(h.hNormal);
					builder.writeTexture(h.hSSAO, RGResourceAccess::RTV);
				},
				[](RGPassContext&) {});

			graph.addPass(
				"DeferredLightingPass", false,
				[&h](RGPassBuilder& builder)
				{
					builder.readTexture(h.hAlbedo);
					builder.readTexture(h.hNormal);
					builder.readTexture(h.hDepth);
					builder.readTexture(h.hShadow);
					builder.readTexture(h.hSSAO);
					builder.writeTexture(h.hHDR, RGResourceAccess::RTV);
				},
				[](RGPassContext&) {});

			graph.addPass(
				"TAAPass", false,
				[&h](RGPassBuilder& builder)
				{
					builder.readTexture(h.hHDR);
					builder.readTexture(h.hTAAHistory);
					builder.writeTexture(h.hTAAResolved, RGResourceAccess::RTV);
				},
				[](RGPassContext&) {});

			graph.addPass(
				"TonemapPass", false,
				[&h](RGPassBuilder& builder)
				{
					builder.readTexture(h.hTAAResolved);
					builder.writeTexture(h.hBackBuffer, RGResourceAccess::RTV);
				},
				[](RGPassContext&) {});
		}

		void checkPassOrder(const RenderGraph& graph)
		{
			// Verify topological execution schedule
			const auto& order = graph.getCompiledPassOrder();
			REQUIRE(order.size() == 6);

			auto getPassIndex = [&](const std::string& name) -> int
			{
				for (size_t i = 0; i < order.size(); ++i)
				{
					if (order[i] == name) return static_cast<int>(i);
				}
				return -1;
			};

			const int idxShadow = getPassIndex("ShadowPass");
			const int idxGBuffer = getPassIndex("GBufferPass");
			const int idxSSAO = getPassIndex("SSAOPass");
			const int idxDeferred = getPassIndex("DeferredLightingPass");
			const int idxTAA = getPassIndex("TAAPass");
			const int idxTonemap = getPassIndex("TonemapPass");

			CHECK(idxShadow != -1);
			CHECK(idxGBuffer != -1);
			CHECK(idxSSAO != -1);
			CHECK(idxDeferred != -1);
			CHECK(idxTAA != -1);
			CHECK(idxTonemap != -1);

			CHECK(idxShadow < idxDeferred);
			CHECK(idxGBuffer < idxSSAO);
			CHECK(idxGBuffer < idxDeferred);
			CHECK(idxSSAO < idxDeferred);
			CHECK(idxDeferred < idxTAA);
			CHECK(idxTAA < idxTonemap);
		}
	}

	TEST_CASE("Milestone 7.1: RenderGraph DAG Scheduling, Dead-Pass Culling & Transient Resource Pooling")
	{
		NullRHIDevice device;
		RenderGraph graph(device);
		auto context = device.getImmediate();
		REQUIRE(context.get() != nullptr);

		const FrameTextures h = declareFrameTextures(graph, device);
		CHECK(graph.getTransientTextureCount() == 8);

		addFramePasses(graph, h);

		// 3. Compile DAG
		const bool compileOk = graph.compile();
		REQUIRE(compileOk);

		// Verify dead-pass culling: UnusedDebugPass is culled!
		CHECK(graph.getCulledPassCount() == 1);
		CHECK(graph.getActivePassCount() == 6);

		checkPassOrder(graph);

		// 4. Verify Transient Resource Pooling:
		// h.hNormal lifetime is [1, 3], h.hTAAResolved lifetime is [4, 5] -> non-overlapping with identical desc!
		// They share the same physical IGpuTexture allocation!
		auto physicalNormal = graph.getPhysicalTexture(h.hNormal);
		auto physicalTAAResolved = graph.getPhysicalTexture(h.hTAAResolved);
		REQUIRE(physicalNormal != nullptr);
		REQUIRE(physicalTAAResolved != nullptr);
		CHECK(physicalNormal.get() == physicalTAAResolved.get());

		// Total allocated pool textures must be strictly less than total declared transient textures
		CHECK(graph.getPhysicalAllocatedTextureCount() < graph.getTransientTextureCount());

		// 5. Strict Temporal History Protection:
		// h.hTAAHistory (isTemporalHistory = true) is NEVER pooled or aliased!
		auto physicalHistory = graph.getPhysicalTexture(h.hTAAHistory);
		CHECK(physicalHistory.get() == h.taaHistoryTex.get());
		CHECK(physicalHistory.get() != physicalNormal.get());
		CHECK(physicalHistory.get() != graph.getPhysicalTexture(h.hHDR).get());
		CHECK(physicalHistory.get() != graph.getPhysicalTexture(h.hAlbedo).get());

		// 6. Execute and verify SRV/RTV hazard resolution:
		// GBufferPass writes h.hNormal as RTV; SSAOPass & DeferredLightingPass read h.hNormal as SRV.
		graph.execute(*context);
		CHECK(graph.getResolvedHazardCount() > 0);
	}

	TEST_CASE("Milestone 7.2: Shader Permutation Key Canonicalization, Stripping & Cooking")
	{
		// 1. Raw permutation flags for an advanced surface material
		const uint32_t surfaceFlags = static_cast<uint32_t>(ShaderPermutationFlags::HasAlbedoMap) |
									  static_cast<uint32_t>(ShaderPermutationFlags::HasNormalMap) |
									  static_cast<uint32_t>(ShaderPermutationFlags::HasOrmMap) |
									  static_cast<uint32_t>(ShaderPermutationFlags::Clearcoat) |
									  static_cast<uint32_t>(ShaderPermutationFlags::Anisotropy) |
									  static_cast<uint32_t>(ShaderPermutationFlags::Subsurface) |
									  static_cast<uint32_t>(ShaderPermutationFlags::AlphaCutout);

		// Verify ShadowCaster and DepthPrepass strip surface-only flags to the exact same canonical key
		const uint32_t depthKey =
			ShaderLibrary::canonicalizePermutationKey(surfaceFlags, ShaderPassStage::DepthPrepass);
		const uint32_t shadowKey =
			ShaderLibrary::canonicalizePermutationKey(surfaceFlags, ShaderPassStage::ShadowCaster);

		CHECK(depthKey == shadowKey);

		// Only AlphaCutout and HasAlbedoMap are preserved
		const uint32_t expectedDepthKey = static_cast<uint32_t>(ShaderPermutationFlags::AlphaCutout) |
										  static_cast<uint32_t>(ShaderPermutationFlags::HasAlbedoMap);
		CHECK(depthKey == expectedDepthKey);

		// Verify mutually exclusive shading model resolution (Subsurface vs Cloth)
		const uint32_t conflictingFlags = static_cast<uint32_t>(ShaderPermutationFlags::Subsurface) |
										  static_cast<uint32_t>(ShaderPermutationFlags::Cloth) |
										  static_cast<uint32_t>(ShaderPermutationFlags::HasAlbedoMap);
		const uint32_t resolvedSurfaceKey =
			ShaderLibrary::canonicalizePermutationKey(conflictingFlags, ShaderPassStage::SurfaceShading);
		CHECK((resolvedSurfaceKey & static_cast<uint32_t>(ShaderPermutationFlags::Subsurface)) != 0);
		CHECK((resolvedSurfaceKey & static_cast<uint32_t>(ShaderPermutationFlags::Cloth)) == 0);

		// 2. Permutation key to macro defines
		const auto defines = ShaderLibrary::permutationKeyToDefines(depthKey);
		CHECK(std::find(defines.begin(), defines.end(), "ALPHA_CUTOUT") != defines.end());
		CHECK(std::find(defines.begin(), defines.end(), "HAS_ALBEDO_MAP") != defines.end());
		CHECK(std::find(defines.begin(), defines.end(), "HAS_NORMAL_MAP") == defines.end());
		CHECK(std::find(defines.begin(), defines.end(), "CLEARCOAT") == defines.end());

		// 3. Permutation cooking and caching
		NullRHIDevice device;
		ShaderLibrary library(device);

		auto cookRes1 = library.cookMaterialPermutation("StandardPS.hlsl", surfaceFlags, ShaderPassStage::ShadowCaster);
		REQUIRE(cookRes1.isOk());
		CHECK(cookRes1->canonicalKey == shadowKey);
		CHECK(cookRes1->bytecodeSizeBytes > 0);
		CHECK(cookRes1->estimatedInstructionCount > 0);

		// Duplicate request should return identical cached result
		auto cookRes2 = library.cookMaterialPermutation("StandardPS.hlsl", surfaceFlags, ShaderPassStage::ShadowCaster);
		REQUIRE(cookRes2.isOk());
		CHECK(cookRes2->canonicalKey == cookRes1->canonicalKey);
		CHECK(cookRes2->bytecodeSizeBytes == cookRes1->bytecodeSizeBytes);
		CHECK(cookRes2->estimatedInstructionCount == cookRes1->estimatedInstructionCount);
		CHECK(cookRes2->compileTimeMs == cookRes1->compileTimeMs);
	}

	TEST_CASE("Milestone 7.3: Two-Phase Hi-Z Occlusion Culling vs CPU Reference & Camera-Cut Safety")
	{
		// 1. Construct 64x64 HiZPyramidCPU with a wall occluder in reversed-Z (depth = 0.8f, where 1.0 is near and 0.0
		// is far)
		HiZPyramidCPU hiZ{};
		hiZ.initialize(64, 64, 0.0f);

		// Place wall occluder in center UV footprint [0.25..0.75] x [0.25..0.75] = texels [16..47]
		for (uint32_t y = 16; y < 48; ++y)
		{
			for (uint32_t x = 16; x < 48; ++x)
			{
				hiZ.setDepth(x, y, 0.8f);
			}
		}
		hiZ.generateMips();

		// Set up 6-plane frustum bounding box [-10, 10]
		math::Vector4 frustumPlanes[6] = {
			math::Vector4(1.0f, 0.0f, 0.0f, 10.0f),  // Left
			math::Vector4(-1.0f, 0.0f, 0.0f, 10.0f), // Right
			math::Vector4(0.0f, 1.0f, 0.0f, 10.0f),  // Bottom
			math::Vector4(0.0f, -1.0f, 0.0f, 10.0f), // Top
			math::Vector4(0.0f, 0.0f, 1.0f, 10.0f),  // Near
			math::Vector4(0.0f, 0.0f, -1.0f, 10.0f)  // Far
		};

		// Identity prevViewProj: clipPos = (x, y, z, 1.0f) * I -> NDC = (x, y, z), UV = (0.5*x + 0.5, -0.5*y + 0.5)
		const math::Matrix prevViewProj = math::Matrix{};

		// 2. Test Object in front of wall (reversed-Z depth = 0.9f > 0.8f) -> Visible
		math::BoundingBox frontBox(math::Vector3(0.0f, 0.0f, 0.9f), math::Vector3(0.1f, 0.1f, 0.01f));
		const bool visFront = SceneRenderer::testInstanceVisibilityHiZ(frontBox, math::Matrix{}, frustumPlanes,
			prevViewProj, &hiZ, false);
		CHECK(visFront == true);

		// 3. Test Object behind wall (reversed-Z depth = 0.3f < 0.8f) -> Occluded
		math::BoundingBox behindBox(math::Vector3(0.0f, 0.0f, 0.3f), math::Vector3(0.1f, 0.1f, 0.01f));
		const bool visBehind = SceneRenderer::testInstanceVisibilityHiZ(behindBox, math::Matrix{}, frustumPlanes,
			prevViewProj, &hiZ, false);
		CHECK(visBehind == false);

		// 4. Test Camera-Cut safety: Same object behind wall with cameraCutOrDisoccluded = true -> Conservatively
		// Visible
		const bool visCameraCut = SceneRenderer::testInstanceVisibilityHiZ(behindBox, math::Matrix{}, frustumPlanes,
			prevViewProj, &hiZ, true);
		CHECK(visCameraCut == true);

		// 5. Test Object straddling near plane (w <= 0.001f or corners crossing near plane) -> Conservatively Visible
		math::BoundingBox straddleBox(math::Vector3(0.0f, 0.0f, 0.0f), math::Vector3(0.1f, 0.1f, 0.05f));
		const bool visStraddle = SceneRenderer::testInstanceVisibilityHiZ(straddleBox, math::Matrix{}, frustumPlanes,
			prevViewProj, &hiZ, false);
		CHECK(visStraddle == true);
	}

	TEST_CASE("Milestone 7.4: LOD Selection Hysteresis & 4x4 Bayer Dithered Cross-Fade")
	{
		constexpr uint32_t kAvailableLodCount = 3;
		constexpr float kHysteresisRatio = 0.10f; // 10% hysteresis band
		constexpr float kCrossFadeWidth = 3.0f;

		// 1. Oscillate camera distance between 24.5f and 25.5f around the 25.0f LOD0/LOD1 boundary
		// Verify evaluateLodWithHysteresis remains locked to active LOD0 without rapidly alternating
		uint32_t activeLod = 0;
		for (int frame = 0; frame < 20; ++frame)
		{
			const float distance = (frame % 2 == 0) ? 24.5f : 25.5f;
			auto res = SceneRenderer::evaluateLodWithHysteresis(kAvailableLodCount, distance, 0, activeLod,
				kHysteresisRatio, kCrossFadeWidth);
			CHECK(res.activeLodIndex == 0);
			activeLod = res.activeLodIndex;
		}

		// When starting at LOD1, it should also remain locked to LOD1 across the same oscillation
		activeLod = 1;
		for (int frame = 0; frame < 20; ++frame)
		{
			const float distance = (frame % 2 == 0) ? 25.5f : 24.5f;
			auto res = SceneRenderer::evaluateLodWithHysteresis(kAvailableLodCount, distance, 0, activeLod,
				kHysteresisRatio, kCrossFadeWidth);
			CHECK(res.activeLodIndex == 1);
			activeLod = res.activeLodIndex;
		}

		// 2. Verify crossFadeWeight ramps smoothly in [0.0f, 1.0f] across transition band
		// Using hysteresisRatio = 0.0f, transition threshold = 25.0f, crossFadeWidth = 3.0f (band = [22.0f, 25.0f])
		auto resStart = SceneRenderer::evaluateLodWithHysteresis(kAvailableLodCount, 22.0f, 0, 0, 0.0f, 3.0f);
		CHECK(resStart.crossFadeWeight == doctest::Approx(0.0f));

		auto resMid = SceneRenderer::evaluateLodWithHysteresis(kAvailableLodCount, 23.5f, 0, 0, 0.0f, 3.0f);
		CHECK(resMid.crossFadeWeight == doctest::Approx(0.5f));
		CHECK(resMid.isCrossFading == true);
		CHECK(resMid.nextLodIndex == 1);

		auto resEnd = SceneRenderer::evaluateLodWithHysteresis(kAvailableLodCount, 25.0f, 0, 0, 0.0f, 3.0f);
		CHECK(resEnd.crossFadeWeight == doctest::Approx(1.0f));

		// 3. Verify computeBayerDither4x4 produces all 16 distinct normalized threshold values in [0, 1)
		std::set<float> distinctThresholds;
		for (uint32_t y = 0; y < 4; ++y)
		{
			for (uint32_t x = 0; x < 4; ++x)
			{
				float val = SceneRenderer::computeBayerDither4x4(x, y);
				CHECK(val >= 0.0f);
				CHECK(val < 1.0f);
				distinctThresholds.insert(val);
			}
		}
		CHECK(distinctThresholds.size() == 16);
	}
}
