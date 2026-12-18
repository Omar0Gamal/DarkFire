#include "Engine/Core/Log/Log.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Entity.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Renderer/SceneExtraction.h"
#include "Engine/Core/Serialization/SceneSerializer.h"
#include "Engine/Platform/InputActionMap.h"
#include "Engine/Renderer/TextureStreamer.h"
#include "Engine/Renderer/Animation/Skeleton.h"
#include "Engine/Renderer/Animation/AnimationClip.h"
#include "Engine/Renderer/Animation/AnimationStateMachine.h"
#include "Engine/Physics/PhysicsWorld.h"
#include "Engine/Physics/CharacterController.h"
#include "Engine/Renderer/GpuParticleSimulator.h"
#include "Engine/UI/UICanvas.h"
#include "Engine/UI/UIBatcher.h"
#include "Engine/UI/UIFocusNavigator.h"
#include "Engine/Core/Profiling/Profiler.h"
#include "Engine/RHI/D3D11/D3D11RHI.h"
#include "Engine/RHI/Null/NullRHI.h"
#include "Engine/RHI/RHIFactory.h"
#include "Engine/Renderer/RenderScene.h"
#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Renderer/RenderPipeline.h"

#include <chrono>
#include <vector>
#include <numeric>
#include <algorithm>
#include <iostream>
#include <iomanip>
#include <map>
#include <d3d11.h>

#ifdef _MSC_VER
#pragma warning(disable : 5285)
#endif
#include "doctest/doctest.h"

using namespace df;
using namespace df::rhi;
using namespace df::renderer;

struct BenchmarkResults
{
	std::string sceneName;
	std::string pipelineName;
	std::string deviceBackend;
	uint32_t drawCalls = 0;
	uint32_t batchCount = 0;
	uint32_t instanceCount = 0;
	uint32_t stateChanges = 0;
	uint32_t redundantBindsSkipped = 0;
	size_t uploadRingBytes = 0;
	double avgFrameTimeMs = 0.0;
	double minFrameTimeMs = 0.0;
	double maxFrameTimeMs = 0.0;
	double p99FrameTimeMs = 0.0;
	double avgFps = 0.0;
	double low1Fps = 0.0;
	double extractionTimeMs = 0.0;
	std::map<std::string, double> passTimings;
};

static void printBenchmarkReport(const std::vector<BenchmarkResults>& reports)
{
	std::cout << "\n=========================================================================================\n";
	std::cout << "                 DARKFIRE ENGINE FULL PROFILING & BOTTLENECK REPORT                      \n";
	std::cout << "=========================================================================================\n";

	for (const auto& r : reports)
	{
		std::cout << "\n-----------------------------------------------------------------------------------------"
				  << std::endl;
		std::cout << " Scene:    " << r.sceneName << " [" << r.pipelineName << "] on " << r.deviceBackend << std::endl;
		std::cout << "-----------------------------------------------------------------------------------------"
				  << std::endl;
		std::cout << "  Frame Performance:" << std::endl;
		std::cout << "    Average FPS:       " << std::fixed << std::setprecision(1) << r.avgFps << " FPS ("
				  << std::setprecision(2) << r.avgFrameTimeMs << " ms)" << std::endl;
		std::cout << "    1% Low FPS:        " << std::fixed << std::setprecision(1) << r.low1Fps
				  << " FPS (P99: " << std::setprecision(2) << r.p99FrameTimeMs << " ms)" << std::endl;
		std::cout << "    Min / Max Time:    " << std::fixed << std::setprecision(2) << r.minFrameTimeMs << " ms / "
				  << std::setprecision(2) << r.maxFrameTimeMs << " ms" << std::endl;
		std::cout << "    Scene Extraction:  " << std::fixed << std::setprecision(3) << r.extractionTimeMs << " ms"
				  << std::endl;
		std::cout << "  Renderer Telemetry:" << std::endl;
		std::cout << "    Draw Calls:        " << r.drawCalls << std::endl;
		std::cout << "    Batches:           " << r.batchCount << std::endl;
		std::cout << "    Instances:         " << r.instanceCount << std::endl;
		std::cout << "    RHI State Changes: " << r.stateChanges << std::endl;
		std::cout << "    Redundant Binds:   " << r.redundantBindsSkipped << std::endl;
		std::cout << "    UploadRing Alloc:  " << std::fixed << std::setprecision(2)
				  << (static_cast<double>(r.uploadRingBytes) / 1024.0) << " KB" << std::endl;
	}
	std::cout << "=========================================================================================\n"
			  << std::endl;
}

namespace
{
	// Gameplay-side systems ticked alongside each benchmark frame so the profile shows a realistic CPU load.
	struct BenchSubsystems
	{
		df::platform::InputActionMap inputMap;
		df::renderer::TextureStreamer textureStreamer;
		df::renderer::Skeleton skeleton;
		df::renderer::AnimationStateMachine asmController;
		std::vector<Matrix4x4> bonePalette;
		df::physics::PhysicsWorld physics;
		df::physics::KinematicCharacterController kcc;
		df::Entity charEnt;
		ShaderLibrary shaderLib;
		GpuParticleSimulator gpuParticles;
		GpuParticleParams particleParams{};
		std::vector<Vector3> trailPts = {Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 1.0f)};
		std::vector<RibbonVertex> ribbonVerts;
		std::vector<uint32_t> ribbonIdx;
		df::ui::UICanvas uiCanvas;
		df::ui::RectTransform uiRect{};
		df::ui::ComputedRect parentRect;
		df::ui::UIBatcher uiBatcher;
		df::ui::UIFocusNavigator uiNavigator;
		df::ui::NineSliceBorder uiBorder{8.0f, 8.0f, 8.0f, 8.0f};
		uint32_t m_width;
		uint32_t m_height;

		BenchSubsystems(IRHIDevice& device, Scene& scene, uint32_t width, uint32_t height)
			: textureStreamer(device, 1024 * 1024)
			, shaderLib(device)
			, gpuParticles(device, shaderLib, 1024)
			, parentRect{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height)}
			, uiBatcher(device, shaderLib)
			, m_width(width)
			, m_height(height)
		{
			df::platform::ActionBindingDesc jumpDesc{};
			jumpDesc.key = df::platform::KeyCode::Space;
			inputMap.addAction("Jump", jumpDesc);
			df::platform::AxisBindingDesc fwdDesc{};
			fwdDesc.positiveKey = df::platform::KeyCode::W;
			fwdDesc.negativeKey = df::platform::KeyCode::S;
			inputMap.addAxis("MoveForward", fwdDesc);

			textureStreamer.requestMipResidency("Assets/Models/Sponza/Lion_Albedo.dds", 0, 10.0f,
				Vector3(0.0f, 0.0f, 0.0f), 256 * 1024);

			uint32_t rBone = skeleton.addBone("Root", -1, Matrix4x4::CreateTranslation(0.0f, 0.0f, 0.0f));
			(void)skeleton.addBone("Spine", static_cast<int32_t>(rBone),
				Matrix4x4::CreateTranslation(0.0f, 1.0f, 0.0f));
			auto idleClip = std::make_shared<df::renderer::AnimationClip>("Idle", 2.0f);
			idleClip->addPositionKey(0, 0.0f, Vector3(0.0f, 0.0f, 0.0f));
			idleClip->addPositionKey(0, 2.0f, Vector3(0.0f, 0.0f, 0.0f));
			asmController.addState({"Idle", idleClip, true, 1.0f});
			asmController.setState("Idle", 0.0f);
			bonePalette.assign(skeleton.getBoneCount(), Matrix4x4());

			physics.init(Vector3(0.0f, -9.81f, 0.0f), 1.0f / 60.0f);
			charEnt = scene.createEntity("BenchChar");
			charEnt.getTransform().position = Vector3(0.0f, 1.0f, 0.0f);

			particleParams.maxParticles = 1024;
			particleParams.emissionRate = 200.0f;

			uiCanvas.setReferenceResolution(width, height);
			uiRect.sizeDelta = Vector2(300.0f, 100.0f);
			uiNavigator.registerWidget(df::ui::FocusWidget{1, df::ui::ComputedRect{10.0f, 10.0f, 100.0f, 50.0f}, true});
		}

		void tick(Scene& scene, const std::shared_ptr<IDeviceContext>& ctx, const std::shared_ptr<IGpuTexture>& target)
		{
			(void)inputMap.isActionPressed("Jump");
			(void)inputMap.getAxis("MoveForward");
			textureStreamer.update(Vector3(0.0f, 1.0f, 0.0f), 0.016f);
			asmController.update(0.016f, bonePalette, skeleton);
			kcc.move(scene, physics, charEnt, Vector3(0.0f, -0.05f, 0.0f), 0.016f);
			gpuParticles.simulateStepCPU(0.016f, particleParams);
			GpuParticleSimulator::generateRibbonStrip(trailPts, Vector3(0.0f, 1.0f, 0.0f), 0.2f, ribbonVerts,
				ribbonIdx);
			(void)uiCanvas.solveRect(uiRect, parentRect);
			(void)uiNavigator.navigate(df::ui::NavDirection::Down);
			uiBatcher.begin(m_width, m_height);
			uiBatcher.drawNineSlice(df::ui::ComputedRect{10.0f, 10.0f, 200.0f, 60.0f}, target, uiBorder,
				Color(1, 1, 1, 1), 64, 64);
			uiBatcher.drawSprite(df::ui::ComputedRect{20.0f, 20.0f, 40.0f, 40.0f}, target, Color(1, 1, 1, 1));
			if (ctx) uiBatcher.end(*ctx);
		}
	};

	// Average, min, max and 1%-low frame times plus renderer and context counters for one scene/pipeline run.
	BenchmarkResults summarizeRun(const std::vector<double>& frameTimesMs, const std::string& sceneLabel,
		uint8_t pipelineMode, IRHIDevice& device, SceneRenderer& renderer, const std::shared_ptr<IDeviceContext>& ctx,
		double extTimeMs)
	{
		std::vector<double> sorted = frameTimesMs;
		std::sort(sorted.begin(), sorted.end());

		double sum = std::accumulate(sorted.begin(), sorted.end(), 0.0);
		double avg = sum / static_cast<double>(sorted.size());
		size_t p99Idx = static_cast<size_t>(static_cast<double>(sorted.size()) * 0.99);
		if (p99Idx >= sorted.size()) p99Idx = sorted.size() - 1;

		auto ctxStats = ctx ? ctx->getStats() : ContextStats{};

		BenchmarkResults res{};
		res.sceneName = sceneLabel;
		res.pipelineName = (pipelineMode == 1) ? "Deferred PBR" : "Forward+";
		res.deviceBackend = device.getBackendName();
		res.drawCalls = renderer.getDrawCallCount();
		res.batchCount = renderer.getBatchCount();
		res.instanceCount = renderer.getInstanceCount();
		res.stateChanges = ctxStats.stateChanges;
		res.redundantBindsSkipped = ctxStats.redundantBindsSkipped;
		res.uploadRingBytes = renderer.getUploadRing().getAllocatedBytes();
		res.avgFrameTimeMs = avg;
		res.minFrameTimeMs = sorted.front();
		res.maxFrameTimeMs = sorted.back();
		res.p99FrameTimeMs = sorted[p99Idx];
		res.avgFps = (avg > 0.0) ? (1000.0 / avg) : 0.0;
		res.low1Fps = (res.p99FrameTimeMs > 0.0) ? (1000.0 / res.p99FrameTimeMs) : 0.0;
		res.extractionTimeMs = extTimeMs;
		return res;
	}

}

TEST_SUITE("Full Engine Profiling & Bottleneck Analysis" * doctest::skip())
{
	TEST_CASE("Profile: Playground3D and GraphicsTest3D Sponza Atrium under Real Workloads")
	{
		df::Profiler::waitForConnection(1500);
		df::Profiler::setThreadName("MainRenderThread");

		auto device = createRHIDevice(BackendType::D3D11, false);
		if (!device)
		{
			DF_LOG_WARN("Profiler", "Live D3D11 device not available; falling back to NullRHIDevice.");
			device = createRHIDevice(BackendType::Null, false);
		}

		REQUIRE(device != nullptr);

		SceneRenderer renderer(*device);
		const uint32_t kWidth = 1920;
		const uint32_t kHeight = 1080;
		renderer.resize(kWidth, kHeight);

		GpuTextureDesc targetDesc{};
		targetDesc.width = kWidth;
		targetDesc.height = kHeight;
		targetDesc.format = PixelFormat::R8G8B8A8_UNORM;
		targetDesc.bindFlags = BufferBindFlags::RenderTarget | BufferBindFlags::ShaderResource;
		auto targetRes = device->createTexture(targetDesc);
		REQUIRE(targetRes.isOk());

		RenderView view{};
		view.width = kWidth;
		view.height = kHeight;
		view.targetTexture = *targetRes;
		view.isEditorView = false;

		std::vector<BenchmarkResults> allReports;

		auto runSceneBenchmark = [&](const std::string& scenePath, const std::string& sceneLabel, uint8_t pipelineMode)
		{
			DF_PROFILE_SCOPE_COLOR(sceneLabel.c_str(), 0x2288FF);

			Scene scene;
			SceneSerializer serializer(&scene);
			bool loaded = false;
			{
				DF_PROFILE_SCOPE("SceneSerializer::Deserialize");
				loaded = serializer.deserializeFromFile(scenePath);
			}
			if (!loaded)
			{
				DF_LOG_ERROR("Profiler", "Failed to load scene: {}", scenePath);
				return;
			}
			scene.updateTransforms();

			// Measure extraction time
			auto tExtStart = std::chrono::high_resolution_clock::now();
			RenderScene renderScene;
			extractRenderScene(scene, renderScene, static_cast<float>(kWidth) / static_cast<float>(kHeight));
			auto tExtEnd = std::chrono::high_resolution_clock::now();
			double extTimeMs = std::chrono::duration<double, std::milli>(tExtEnd - tExtStart).count();

			renderScene.environment.renderPipeline = pipelineMode;

			auto ctx = device->getImmediate();

			BenchSubsystems subsystems(*device, scene, kWidth, kHeight);

			// Warmup (5 frames + GPU flush so initial asset uploads don't stall timed frames)
			for (int w = 0; w < 5; ++w)
			{
				DF_PROFILE_FRAME("MainFrame");
				DF_PROFILE_SCOPE("WarmupFrame");
				renderer.render(renderScene, view);
			}
			if (auto* nativeCtx = static_cast<ID3D11DeviceContext*>(device->getNativeContext()))
			{
				nativeCtx->Flush();
			}

			// Profile full benchmark frames
			const int kFrames = 30;
			std::vector<double> frameTimesMs(kFrames);

			for (int f = 0; f < kFrames; ++f)
			{
				DF_PROFILE_FRAME("MainFrame");
				DF_PROFILE_SCOPE_COLOR((sceneLabel + (pipelineMode == 1 ? " [Deferred]" : " [Forward+]")).c_str(),
					0x44FF88);

				subsystems.tick(scene, ctx, *targetRes);

				auto tStart = std::chrono::high_resolution_clock::now();
				renderer.render(renderScene, view);
				auto tEnd = std::chrono::high_resolution_clock::now();
				std::chrono::duration<double, std::milli> diff = tEnd - tStart;
				frameTimesMs[f] = diff.count();
				DF_PROFILE_PLOT_FLOAT("FrameTimeMs", frameTimesMs[f]);
			}

			allReports.push_back(
				summarizeRun(frameTimesMs, sceneLabel, pipelineMode, *device, renderer, ctx, extTimeMs));
		};

		// 1. Benchmark Playground3D (Forward+ and Deferred)
		runSceneBenchmark("Templates/Playground3D/Scenes/Playground.scene", "Playground3D", 0);
		runSceneBenchmark("Templates/Playground3D/Scenes/Playground.scene", "Playground3D", 1);

		// 2. Benchmark GraphicsTest3D Sponza Atrium (Forward+ and Deferred)
		runSceneBenchmark("Templates/GraphicsTest3D/Scenes/SponzaAtrium.scene", "Crytek Sponza Atrium", 0);
		runSceneBenchmark("Templates/GraphicsTest3D/Scenes/SponzaAtrium.scene", "Crytek Sponza Atrium", 1);

		printBenchmarkReport(allReports);

		CHECK(!allReports.empty());
	}
}
