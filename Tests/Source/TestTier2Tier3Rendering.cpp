#include <doctest/doctest.h>
#include "Engine/Core/Math/Math.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Serialization/SceneSerializer.h"
#include "Engine/Core/Scene/SceneRendererBridge.h"
#include "Engine/RHI/Null/NullRHI.h"
#include "Engine/Renderer/Material.h"
#include "Engine/Renderer/Passes/DDGIBVHBuilder.h"
#include "Engine/Renderer/Passes/DDGIInternal.h"
#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Shaders/Shared/Bindings.h"
#include <cmath>
#include <algorithm>

using namespace Core;
using namespace Core::Renderer;

namespace
{
	// Canonical Octahedral encoding & decoding test helpers
	Vector2 OctEncode(const Vector3& n)
	{
		float invL1 = 1.0f / (std::abs(n.x) + std::abs(n.y) + std::abs(n.z));
		Vector2 oct;
		if (n.z >= 0.0f)
		{
			oct = Vector2(n.x * invL1, n.y * invL1);
		}
		else
		{
			float signX = (n.x >= 0.0f) ? 1.0f : -1.0f;
			float signY = (n.y >= 0.0f) ? 1.0f : -1.0f;
			oct = Vector2((1.0f - std::abs(n.y * invL1)) * signX,
			              (1.0f - std::abs(n.x * invL1)) * signY);
		}
		return Vector2(oct.x * 0.5f + 0.5f, oct.y * 0.5f + 0.5f);
	}

	Vector3 OctDecode(const Vector2& uv)
	{
		Vector2 f(uv.x * 2.0f - 1.0f, uv.y * 2.0f - 1.0f);
		Vector3 n(f.x, f.y, 1.0f - std::abs(f.x) - std::abs(f.y));
		float t = std::clamp(-n.z, 0.0f, 1.0f);
		n.x += (n.x >= 0.0f ? -t : t);
		n.y += (n.y >= 0.0f ? -t : t);
		n.Normalize();
		return n;
	}

	// Chebyshev Upper Bound visibility test
	float ChebyshevVisibility(float mean, float meanSq, float dist)
	{
		float variance = std::max(meanSq - mean * mean, 0.0001f);
		float d = dist - mean;
		if (d <= 0.0f) return 1.0f; // Receiver is in front of blocker
		float pMax = variance / (variance + d * d);
		return pMax * pMax * pMax; // Cubic curve sharpens contact shadows
	}

	// Anisotropic GGX NDF
	float DistributionAnisotropicGGX(float NdotH, float HdotT, float HdotB, float at, float ab)
	{
		constexpr float kPI = 3.14159265359f;
		float term1 = HdotT / at;
		float term2 = HdotB / ab;
		float d = term1 * term1 + term2 * term2 + NdotH * NdotH;
		return 1.0f / (kPI * at * ab * d * d);
	}
}

TEST_SUITE("Tier2Tier3Rendering")
{
	TEST_CASE("DDGI: Octahedral Projection Roundtrip")
	{
		const Vector3 testDirections[] = {
			Vector3(0.0f, 1.0f, 0.0f),
			Vector3(0.0f, -1.0f, 0.0f),
			Vector3(1.0f, 0.0f, 0.0f),
			Vector3(-1.0f, 0.0f, 0.0f),
			Vector3(0.0f, 0.0f, 1.0f),
			Vector3(0.0f, 0.0f, -1.0f),
			Vector3(0.577f, 0.577f, 0.577f),
			Vector3(-0.707f, 0.0f, 0.707f)
		};

		for (const auto& originalDir : testDirections)
		{
			Vector3 dir = originalDir;
			dir.Normalize();

			Vector2 uv = OctEncode(dir);
			CHECK(uv.x >= 0.0f);
			CHECK(uv.x <= 1.0f);
			CHECK(uv.y >= 0.0f);
			CHECK(uv.y <= 1.0f);

			Vector3 reconstructed = OctDecode(uv);
			float dotProduct = dir.Dot(reconstructed);
			CHECK(dotProduct > 0.999f); // Excellent angular fidelity
		}
	}

	TEST_CASE("DDGI: Chebyshev Upper Bound Visibility")
	{
		// Test case A: Point is closer than blocker mean depth -> full visibility
		float visClose = ChebyshevVisibility(10.0f, 105.0f, 8.0f);
		CHECK(visClose == 1.0f);

		// Test case B: Point is behind blocker mean depth -> rapid falloff
		float visFar = ChebyshevVisibility(10.0f, 105.0f, 15.0f);
		CHECK(visFar < 0.1f);

		// Test case C: Point at exact mean depth -> boundary
		float visBoundary = ChebyshevVisibility(10.0f, 105.0f, 10.0f);
		CHECK(visBoundary == 1.0f);
	}

	TEST_CASE("DDGI: Probe Volume Component Serialization & Bridge")
	{
		Scene scene;
		auto entity = scene.createEntity("DDGIProbeVolume");

		auto& ddgi = entity.addComponent<DDGIProbeVolumeComponent>();
		ddgi.enabled = true;
		ddgi.origin = Vector3(0.0f, 5.0f, 0.0f);
		ddgi.probeCounts = Vector3(16.0f, 8.0f, 16.0f);
		ddgi.probeSpacing = 2.5f;
		ddgi.normalBias = 0.20f;
		ddgi.hysteresis = 0.96f;
		ddgi.intensity = 1.25f;
		ddgi.energyPreservation = 0.88f;

		SceneSerializer serializer(&scene);
		std::string jsonStr = serializer.serializeToString();
		CHECK(jsonStr.find("DDGIProbeVolumeComponent") != std::string::npos);
		CHECK(jsonStr.find("\"probeSpacing\": 2.5") != std::string::npos);

		Scene loadedScene;
		SceneSerializer deserializer(&loadedScene);
		CHECK(deserializer.deserializeFromString(jsonStr));

		auto loadedEntity = loadedScene.findEntityByName("DDGIProbeVolume");
		REQUIRE(loadedEntity.isValid());
		CHECK(loadedEntity.hasComponent<DDGIProbeVolumeComponent>());

		const auto& loadedDDGI = loadedEntity.getComponent<DDGIProbeVolumeComponent>();
		CHECK(loadedDDGI.enabled == true);
		CHECK(loadedDDGI.origin.y == doctest::Approx(5.0f));
		CHECK(loadedDDGI.probeSpacing == doctest::Approx(2.5f));
		CHECK(loadedDDGI.intensity == doctest::Approx(1.25f));
		CHECK(loadedDDGI.hysteresis == doctest::Approx(0.96f));
	}

	TEST_CASE("Hi-Z SSR: Settings & PostProcessing Component")
	{
		Scene scene;
		auto entity = scene.createEntity("PostProcessingSettings");

		auto& pp = entity.addComponent<PostProcessingComponent>();
		pp.enableSSR = true;
		pp.ssrMaxDistance = 35.0f;
		pp.ssrThickness = 0.75f;
		pp.ssrRoughnessCutoff = 0.60f;
		pp.ssrIntensity = 1.2f;
		pp.ssrStepCount = 48;

		SceneSerializer serializer(&scene);
		std::string jsonStr = serializer.serializeToString();
		CHECK(jsonStr.find("enableSSR") != std::string::npos);
		CHECK(jsonStr.find("\"ssrMaxDistance\": 35.0") != std::string::npos);

		Scene loadedScene;
		SceneSerializer deserializer(&loadedScene);
		CHECK(deserializer.deserializeFromString(jsonStr));

		auto loadedEntity = loadedScene.findEntityByName("PostProcessingSettings");
		REQUIRE(loadedEntity.isValid());
		const auto& loadedPP = loadedEntity.getComponent<PostProcessingComponent>();
		CHECK(loadedPP.enableSSR == true);
		CHECK(loadedPP.ssrMaxDistance == doctest::Approx(35.0f));
		CHECK(loadedPP.ssrThickness == doctest::Approx(0.75f));
		CHECK(loadedPP.ssrRoughnessCutoff == doctest::Approx(0.60f));
		CHECK(loadedPP.ssrStepCount == 48);
	}

	TEST_CASE("Material: Dual-Lobe Clearcoat & Brushed Anisotropy")
	{
		Material mat("CarPaint");
		mat.setClearcoatFactor(0.90f);
		mat.setClearcoatRoughness(0.04f);
		mat.setAnisotropyFactor(0.75f);
		mat.setAnisotropyRotation(0.35f);

		CHECK(mat.getClearcoatFactor() == doctest::Approx(0.90f));
		CHECK(mat.getClearcoatRoughness() == doctest::Approx(0.04f));
		CHECK(mat.getAnisotropyFactor() == doctest::Approx(0.75f));
		CHECK(mat.getAnisotropyRotation() == doctest::Approx(0.35f));
		CHECK(mat.hasFlag(DF_MAT_FLAG_CLEAR_COAT));
		CHECK(mat.hasFlag(DF_MAT_FLAG_ANISOTROPY));

		// Verify constant buffer alignment and values
		CBPerMaterial cbData = mat.getBufferData();
		CHECK(cbData.extraMaterialParams.x == doctest::Approx(0.90f));
		CHECK(cbData.extraMaterialParams.y == doctest::Approx(0.04f));
		CHECK(cbData.extraMaterialParams.z == doctest::Approx(0.75f));
		CHECK(cbData.extraMaterialParams.w == doctest::Approx(0.35f));
		CHECK((cbData.materialFlags & DF_MAT_FLAG_CLEAR_COAT) != 0);
		CHECK((cbData.materialFlags & DF_MAT_FLAG_ANISOTROPY) != 0);

		// Verify JSON serialization roundtrip
		std::string jsonStr = mat.toJson();
		Material loadedMat("CarPaintLoaded");
		CHECK(loadedMat.loadFromJson(jsonStr));

		CHECK(loadedMat.getClearcoatFactor() == doctest::Approx(0.90f));
		CHECK(loadedMat.getClearcoatRoughness() == doctest::Approx(0.04f));
		CHECK(loadedMat.getAnisotropyFactor() == doctest::Approx(0.75f));
		CHECK(loadedMat.getAnisotropyRotation() == doctest::Approx(0.35f));
	}

	TEST_CASE("BRDF: Anisotropic GGX NDF Evaluation")
	{
		float roughness = 0.5f;
		float aniso = 0.8f;
		float at = std::max(roughness * roughness * (1.0f + aniso), 0.001f);
		float ab = std::max(roughness * roughness * (1.0f - aniso), 0.001f);

		// Along tangent vs along bitangent
		float ndfTangent = DistributionAnisotropicGGX(0.8f, 0.6f, 0.0f, at, ab);
		float ndfBitangent = DistributionAnisotropicGGX(0.8f, 0.0f, 0.6f, at, ab);

		CHECK(ndfTangent > 0.0f);
		CHECK(ndfBitangent > 0.0f);
		// With positive anisotropy (+0.8), highlight is stretched along bitangent, so NDF along bitangent is distinct
		CHECK(ndfTangent != doctest::Approx(ndfBitangent));
	}

	TEST_CASE("SSS: Subsurface Scattering Profile & Weights")
	{
		// 7-tap Gaussian kernel weights sum to 1.0 (center + 3 symmetrical pairs)
		const float weights[4] = { 0.382928f, 0.241732f, 0.060598f, 0.005977f };
		float totalWeight = weights[0] + 2.0f * (weights[1] + weights[2] + weights[3]);
		CHECK(totalWeight == doctest::Approx(1.0f).epsilon(0.001f));

		Scene scene;
		auto entity = scene.createEntity("SubsurfaceSettings");
		auto& pp = entity.addComponent<PostProcessingComponent>();
		pp.enableSSS = true;
		pp.sssRadius = 2.0f;
		pp.sssMaxDepthDiff = 0.15f;

		SceneSerializer serializer(&scene);
		std::string jsonStr = serializer.serializeToString();
		CHECK(jsonStr.find("enableSSS") != std::string::npos);

		Scene loadedScene;
		SceneSerializer deserializer(&loadedScene);
		CHECK(deserializer.deserializeFromString(jsonStr));

		auto loadedEntity = loadedScene.findEntityByName("SubsurfaceSettings");
		REQUIRE(loadedEntity.isValid());
		const auto& loadedPP = loadedEntity.getComponent<PostProcessingComponent>();
		CHECK(loadedPP.enableSSS == true);
		CHECK(loadedPP.sssRadius == doctest::Approx(2.0f));
		CHECK(loadedPP.sssMaxDepthDiff == doctest::Approx(0.15f));
	}

	TEST_CASE("DDGI: Per-Submesh Decomposition, Hollow-Container Guard & Min-Size Filter")
	{
		CHECK(SceneRenderer::kMaxDDGIPrimitives >= 1024);

		RHI::NullRHIDevice device;
		SceneRenderer renderer(device);

		RenderScene renderScene;
		renderScene.environment.enableDDGI = true;
		renderScene.environment.ddgiOrigin = Vector3(0.0f, 5.0f, 0.0f);
		renderScene.environment.ddgiProbeCounts = Vector3(4.0f, 4.0f, 4.0f);
		renderScene.environment.ddgiProbeSpacing = 2.0f;

		auto makeCubeInst = [](const Vector3& pos, const Vector3& scale) {
			RenderMeshInstance m{};
			m.meshPath = "builtin:cube";
			m.world = Matrix::CreateScale(scale) * Matrix::CreateTranslation(pos);
			m.prevWorld = m.world;
			m.material = std::make_shared<Material>("TestMat");
			return m;
		};

		// 1. Hollow parent container spanning entire scene bounds (>60% scene volume) -> skipped
		renderScene.meshes.push_back(makeCubeInst(Vector3(0.0f, 5.0f, 0.0f), Vector3(12.0f, 10.0f, 12.0f)));
		// 2. Tiny decorative mesh (max extent < 0.15m) -> skipped
		renderScene.meshes.push_back(makeCubeInst(Vector3(0.0f, 1.0f, 0.0f), Vector3(0.08f, 0.08f, 0.08f)));
		// 3. Valid structural walls -> retained
		renderScene.meshes.push_back(makeCubeInst(Vector3(-4.0f, 2.0f, 0.0f), Vector3(0.5f, 4.0f, 8.0f)));
		renderScene.meshes.push_back(makeCubeInst(Vector3(4.0f, 2.0f, 0.0f), Vector3(0.5f, 4.0f, 8.0f)));

		RenderView view{};
		view.width = 640;
		view.height = 360;
		renderer.render(renderScene, view);

		const auto& filteredPrims = renderer.getCachedDDGIPrimitives();
		CHECK(filteredPrims.size() == 2);

		// 4. Verify SponzaAtrium.scene reflection probe tightening & multi-submesh decomposition
		Scene sponzaScene;
		SceneSerializer serializer(&sponzaScene);
		REQUIRE(serializer.deserializeFromFile("Templates/GraphicsTest3D/Scenes/SponzaAtrium.scene"));

		auto probeEntity = sponzaScene.findEntityByName("Sponza Central Reflection Probe");
		REQUIRE(probeEntity.isValid());
		const auto& probe = probeEntity.getComponent<ReflectionProbeComponent>();
		CHECK(probe.boxExtents.x == doctest::Approx(15.5f));
		CHECK(probe.boxExtents.y == doctest::Approx(7.5f));
		CHECK(probe.boxExtents.z == doctest::Approx(5.2f));
		CHECK(probe.intensity == doctest::Approx(0.16f));

		RenderScene sponzaRender;
		ExtractRenderScene(sponzaScene, sponzaRender);
		renderer.render(sponzaRender, view);

		const auto& sponzaPrims = renderer.getCachedDDGIPrimitives();
		CHECK(sponzaPrims.size() > 1);
		CHECK(sponzaPrims.size() <= SceneRenderer::kMaxDDGIPrimitives);
	}

	TEST_CASE("DDGI: Sponza Triangle BVH Open Courtyard & Relocation")
	{
		RHI::NullRHIDevice device;
		SceneRenderer renderer(device);

		const GpuMesh& sponzaGpu = renderer.getOrCreateMesh("Assets/Models/Sponza/Sponza.fbx");
		REQUIRE(!sponzaGpu.ddgiTriangles.empty());
		REQUIRE(!sponzaGpu.ddgiBvhNodes.empty());

		// Open atrium sky ray straight up must miss all triangles (previously blocked by solid roof1/ceiling1 AABBs)
		float skyHitT = 0.0f;
		Vector3 skyHitN(0.0f, 1.0f, 0.0f);
		bool skyBack = false;
		const bool hitSkyCeiling = Detail::TraceDDGIBVHRay(
			sponzaGpu.ddgiBvhNodes, sponzaGpu.ddgiTriangles,
			Vector3(0.0f, 3.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f), 100.0f,
			skyHitT, skyHitN, skyBack);
		CHECK_FALSE(hitSkyCeiling);

		// Downward courtyard floor ray must hit near y=0 with upward front-face normal
		float floorT = 0.0f;
		Vector3 floorN(0.0f, 0.0f, 0.0f);
		bool floorBack = false;
		const bool hitFloor = Detail::TraceDDGIBVHRay(
			sponzaGpu.ddgiBvhNodes, sponzaGpu.ddgiTriangles,
			Vector3(0.0f, 3.0f, 0.0f), Vector3(0.0f, -1.0f, 0.0f), 20.0f,
			floorT, floorN, floorBack);
		REQUIRE(hitFloor);
		CHECK(floorT == doctest::Approx(3.0f).epsilon(0.15f));
		CHECK(floorN.y > 0.9f);
		CHECK_FALSE(floorBack);

		// Builtin primitives must NOT build triangle BVHs (preserves Validation Tests 1-6 fallback)
		const GpuMesh& cubeGpu = renderer.getOrCreateMesh("builtin:cube");
		CHECK(cubeGpu.ddgiBvhNodes.empty());
		CHECK(cubeGpu.ddgiTriangles.empty());

		// Probe relocation with BVH keeps open atrium probes active instead of deactivating all interior probes
		auto offsets = Detail::ComputeDDGIProbeOffsets(
			Vector3(-0.5f, 5.5f, 0.0f), 16u, 8u, 8u, 2.0f,
			{}, sponzaGpu.ddgiBvhNodes, sponzaGpu.ddgiTriangles, 1024u);
		uint32_t activeProbes = 0u;
		for (uint32_t i = 0; i < 16u * 8u * 8u; ++i)
		{
			if (offsets[i].w > 0.5f) ++activeProbes;
		}
		CHECK(activeProbes > 100u);
	}
}
