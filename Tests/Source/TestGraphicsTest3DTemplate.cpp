#include "Engine/Core/Log/Log.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Entity.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Scene/SceneRendererBridge.h"
#include "Engine/Core/Serialization/SceneSerializer.h"
#include "Engine/Runtime/Module.h"
#include "Engine/Core/Scripting/ScriptRegistry.h"
#include "Engine/Core/Memory/MemoryTracker.h"
#include "Engine/Core/Profiling/Profiler.h"
#include "Engine/RHI/Null/NullRHI.h"
#include "Engine/Renderer/RenderScene.h"
#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Renderer/ShaderLibrary.h"
#include <filesystem>
#include <windows.h>

#ifdef _MSC_VER
#pragma warning(disable : 5285)
#endif
#include "doctest/doctest.h"

using namespace Core;
using namespace Core::RHI;
using namespace Core::Renderer;

TEST_SUITE("Phase 9: GraphicsTest3D Dual Showcase Benchmark Scenes")
{
	TEST_CASE("Phase 9.1: SponzaAtrium.scene Deserialization & NullRHI Pipeline Render")
	{
		Scene scene;
		SceneSerializer serializer(&scene);
		bool deserialized = serializer.deserializeFromFile("Templates/GraphicsTest3D/Scenes/SponzaAtrium.scene");
		REQUIRE(deserialized);

		// Verify key authored entities
		auto envEntity = scene.findEntityByName("World Environment");
		REQUIRE(envEntity.isValid());
		auto* envComp = envEntity.tryGetComponent<EnvironmentComponent>();
		REQUIRE(envComp != nullptr);
		CHECK(envComp->enableFog == false);
		CHECK(envComp->fogDensity == doctest::Approx(0.0015f));
		CHECK(envComp->skyType == Core::SkyType::SkyboxTexture);
		CHECK(envComp->skyboxTexturePath == "Assets/Textures/05-18_Day_D.dds");

		auto* ppComp = envEntity.tryGetComponent<PostProcessingComponent>();
		REQUIRE(ppComp != nullptr);
		CHECK(ppComp->enableShadows == true);
		CHECK(ppComp->enableTonemapping == true);
		CHECK(ppComp->enableFXAA == false);
		CHECK(ppComp->enableTAA == true);
		CHECK(ppComp->enableSSAO == true);
		CHECK(ppComp->enableBloom == true);
		CHECK(ppComp->enablePCSS == true);
		CHECK(ppComp->enableContactShadows == true);
		CHECK(ppComp->enableBoxProjectedIBL == true);
		// Lighting calibration is guarded by the image gate (Scripts/CaptureSponza.bat --gate), not literals.
		CHECK(ppComp->exposure > 0.0f);
		CHECK(ppComp->tonemapper == Core::TonemapperType::AgX);

		auto* hudComp = envEntity.tryGetComponent<HUDTelemetryComponent>();
		REQUIRE(hudComp != nullptr);
		CHECK(hudComp->showOverlay == true);

		auto camEntity = scene.findEntityByName("Main Camera");
		REQUIRE(camEntity.isValid());
		auto* camComp = camEntity.tryGetComponent<CameraComponent>();
		REQUIRE(camComp != nullptr);
		CHECK(camComp->isPrimary == true);
		CHECK(camComp->fov == doctest::Approx(51.0f));

		auto probeEntity = scene.findEntityByName("Sponza Central Reflection Probe");
		if (!probeEntity.isValid())
		{
			probeEntity = scene.findEntityByName("Atrium Reflection Probe");
		}
		REQUIRE(probeEntity.isValid());
		auto* probeComp = probeEntity.tryGetComponent<ReflectionProbeComponent>();
		REQUIRE(probeComp != nullptr);
		CHECK(probeComp->boxProjection == true);
		CHECK(probeComp->intensity > 0.0f);

		auto sunEntity = scene.findEntityByName("Daylight Sun (5500K)");
		REQUIRE(sunEntity.isValid());
		auto* sunLight = sunEntity.tryGetComponent<LightComponent>();
		REQUIRE(sunLight != nullptr);
		CHECK(sunLight->intensity > 0.0f);

		auto* ddgiComp = envEntity.tryGetComponent<DDGIProbeVolumeComponent>();
		REQUIRE(ddgiComp != nullptr);
		CHECK(ddgiComp->albedoBoost == doctest::Approx(1.0f)); // physical bounce: no albedo exaggeration
		CHECK(ddgiComp->unoccludedSkyFraction ==
			  doctest::Approx(0.0f)); // physical: sky light only through DDGI visibility

		auto sponzaEntity = scene.findEntityByName("Sponza Atrium Architecture");
		REQUIRE(sponzaEntity.isValid());
		auto* meshComp = sponzaEntity.tryGetComponent<MeshRendererComponent>();
		REQUIRE(meshComp != nullptr);
		CHECK(meshComp->meshPath == "Assets/Models/Sponza/Sponza.fbx");

		auto basinEntity = scene.findEntityByName("Central Reflecting Marble Basin");
		REQUIRE(basinEntity.isValid());
		auto* basinMesh = basinEntity.tryGetComponent<MeshRendererComponent>();
		REQUIRE(basinMesh != nullptr);
		CHECK(basinMesh->materialPath == "Assets/Materials/PolishedMarble.mat");

		auto astrolabeEntity = scene.findEntityByName("Kinetic Astrolabe Outer Ring");
		REQUIRE(astrolabeEntity.isValid());
		auto* scriptsComp = astrolabeEntity.tryGetComponent<ScriptsComponent>();
		REQUIRE(scriptsComp != nullptr);
		CHECK(!scriptsComp->scripts.empty());
		CHECK(scriptsComp->scripts[0].scriptName == "AstrolabeRotator");

		scene.updateTransforms();

		// Extract to RenderScene and verify multi-light & mesh extraction
		RenderScene renderScene;
		ExtractRenderScene(scene, renderScene);

		CHECK(!renderScene.meshes.empty());
		CHECK(renderScene.lights.size() >= 1); // 1 directional sun (fake arcade lights purged to match Unity reference)
		CHECK(renderScene.environment.enableShadows == true);
		CHECK(renderScene.environment.enableTonemapping == true);
		CHECK(renderScene.environment.enableFXAA == false);
		CHECK(renderScene.environment.enableTAA == true);
		CHECK(renderScene.environment.enableFog == false);
		CHECK(renderScene.environment.enableSSAO == true);
		CHECK(renderScene.environment.enableBloom == true);
		CHECK(renderScene.environment.enableBoxProjectedIBL == true);

		// Execute full render pass suite with NullRHI
		NullRHIDevice device;
		SceneRenderer renderer(device);
		RenderView view{};
		view.width = 1600;
		view.height = 900;
		renderer.render(renderScene, view);

		CHECK(renderer.getDrawCallCount() > 0);
	}

	TEST_CASE("Phase 9.3: Pipeline Shaders Verification (GBufferPS, DeferredLightingPS, StandardHS, StandardDS)")
	{
		NullRHIDevice device;
		ShaderLibrary shaderLib(device);

		auto gbufferPS = shaderLib.getOrCreatePixelShader("GBufferPS.hlsl");
		CHECK(gbufferPS.isOk());
		CHECK(*gbufferPS != nullptr);

		auto defLightingPS = shaderLib.getOrCreatePixelShader("DeferredLightingPS.hlsl");
		CHECK(defLightingPS.isOk());
		CHECK(*defLightingPS != nullptr);

		auto standardHS = shaderLib.getOrCreateHullShader("StandardHS.hlsl");
		CHECK(standardHS.isOk());
		CHECK(*standardHS != nullptr);

		auto standardDS = shaderLib.getOrCreateDomainShader("StandardDS.hlsl");
		CHECK(standardDS.isOk());
		CHECK(*standardDS != nullptr);
	}

	TEST_CASE("Phase 9.4: GraphicsTest3D Dynamic Module Loading & All Milestones M0-M12 Verification")
	{
		// Load the module built with the same configuration as this test binary
		// (bin/<config>/Tests/Tests.exe -> bin/<config>/Templates/...). A hard-coded Debug path made the
		// Debug-ASan run load the non-ASan Debug module and trip AddressSanitizer container checks.
		wchar_t exePath[MAX_PATH] = {};
		REQUIRE(GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0);
		const std::filesystem::path modPath = std::filesystem::path(exePath).parent_path().parent_path() / "Templates" /
											  "GraphicsTest3D" / "GraphicsTest3D.dll";
		HMODULE hMod = LoadLibraryW(modPath.c_str());
		REQUIRE(hMod != nullptr);

		auto pfnGetInfo = reinterpret_cast<PFN_DF_GetModuleInfo>(GetProcAddress(hMod, "DF_GetModuleInfo"));
		auto pfnRegister = reinterpret_cast<PFN_DF_RegisterTypes>(GetProcAddress(hMod, "DF_RegisterTypes"));
		auto pfnOnLoad = reinterpret_cast<PFN_DF_OnLoad>(GetProcAddress(hMod, "DF_OnLoad"));
		auto pfnOnUnload = reinterpret_cast<PFN_DF_OnUnload>(GetProcAddress(hMod, "DF_OnUnload"));

		REQUIRE(pfnGetInfo != nullptr);
		REQUIRE(pfnRegister != nullptr);
		REQUIRE(pfnOnLoad != nullptr);

		auto info = pfnGetInfo();
		CHECK(std::string(info.name) == "GraphicsTest3D");
		CHECK(info.apiVersion == Core::DARKFIRE_API_VERSION);

		pfnRegister(Core::EngineContext::Get());
		pfnOnLoad(Core::EngineContext::Get());

		{
			auto benchScript = Core::ScriptRegistry::Get().instantiate("BenchmarkController");
			REQUIRE(benchScript != nullptr);

			Scene scene;
			auto ctrlEnt = scene.createEntity("TestControllerEntity");
			benchScript->bind(ctrlEnt, &scene);
			benchScript->onCreate();
			benchScript->onStart();

			// Warmup
			for (int i = 0; i < 5; ++i)
			{
				benchScript->onUpdate(0.016f);
			}

			// Steady-state zero heap allocation verification across all milestones M0-M12
#if !defined(DF_DEBUG)
			for (int frame = 0; frame < 10; ++frame)
			{
				Core::ScopedZeroHeapScope zeroHeap(false);
				benchScript->onUpdate(0.016f);
				CHECK_MESSAGE(zeroHeap.getAllocationDelta() == 0,
					"BenchmarkController::onUpdate allocated heap memory in steady state!");
				CHECK_FALSE(zeroHeap.hasAllocations());
			}
#else
			for (int frame = 0; frame < 10; ++frame)
			{
				benchScript->onUpdate(0.016f);
			}
#endif

			benchScript->onDestroy();
		}

		if (pfnOnUnload)
		{
			pfnOnUnload();
		}

		FreeLibrary(hMod);
	}
}
