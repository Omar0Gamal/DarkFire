#include <doctest/doctest.h>

#include "Engine/Core/Defines.h"
#include "Engine/Core/Memory/MemoryTracker.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Scene/NestedPrefabSystem.h"
#include "Engine/Platform/InputActionMap.h"
#include "Engine/Physics/PhysicsWorld.h"
#include "Engine/Physics/CharacterController.h"
#include "Engine/Renderer/TextureStreamer.h"
#include "Engine/Renderer/Animation/Skeleton.h"
#include "Engine/Renderer/Animation/AnimationClip.h"
#include "Engine/Renderer/Animation/AnimationStateMachine.h"
#include "Engine/Renderer/GpuParticleSimulator.h"
#include "Engine/Renderer/ShaderLibrary.h"
#include "Engine/UI/UICanvas.h"
#include "Engine/UI/UIBatcher.h"
#include "Engine/UI/MsdfFont.h"
#include "Engine/UI/LocalizationTable.h"
#include "Engine/UI/UIFocusNavigator.h"
#include "Engine/RHI/Null/NullRHI.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <unordered_set>
#include <memory>

namespace
{
	std::filesystem::path resolveRepoRoot()
	{
		std::filesystem::path curr = std::filesystem::current_path();
		for (int i = 0; i < 5; ++i)
		{
			if (std::filesystem::exists(curr / "Engine") && std::filesystem::exists(curr / ".gitignore"))
			{
				return curr;
			}
			if (!curr.has_parent_path() || curr.parent_path() == curr)
			{
				break;
			}
			curr = curr.parent_path();
		}
		return std::filesystem::current_path();
	}

	size_t countFileLines(const std::filesystem::path& path)
	{
		std::ifstream file(path);
		if (!file.is_open()) return 0;
		size_t lines = 0;
		std::string line;
		while (std::getline(file, line))
		{
			++lines;
		}
		return lines;
	}
}

TEST_SUITE("Milestone 12 - Efficiency and Repository Audit")
{
	TEST_CASE("M12.1: Monolithic Modularization Integrity")
	{
		const std::filesystem::path repoRoot = resolveRepoRoot();
		REQUIRE_MESSAGE(std::filesystem::exists(repoRoot / "Engine"),
			"Repository root directory could not be resolved");

		const std::vector<std::string> decomposedUnits = {"PhysicsWorldSolver.cpp", "PhysicsWorldBroadphase.cpp",
			"PhysicsWorldReplay.cpp", "NetworkBitStream.cpp", "NetworkFragmentation.cpp", "NetworkSecurity.cpp",
			"NetworkSessionGuard.cpp", "AudioBusManager.cpp", "AudioSpatializer.cpp", "AudioVoiceManager.cpp",
			"D3D11Resources.cpp", "D3D11ShadersAndPipelines.cpp", "ShaderPermutations.cpp", "ShaderFallbacks.cpp",
			"D3D11ContextBindings.cpp", "D3D11ContextCommands.cpp", "SceneRendererStates.cpp",
			"SceneRendererVisibility.cpp", "SceneRendererPicking.cpp", "NetworkClockSync.cpp",
			"ClientPredictionEngine.cpp", "SnapshotDeltaCompressor.cpp", "InterestManager.cpp",
			"RemoteEntityInterpolator.cpp", "PhysicsWorldRaycasts.cpp", "PhysicsWorldSweeps.cpp",
			"PhysicsWorldOverlaps.cpp", "HierarchyContextMenu.cpp", "HierarchyNodeModal.cpp", "TriangleCollision.cpp",
			"MeshNarrowphaseBVH.cpp", "ConvexSATCollision.cpp", "FbxAnimationLoader.cpp", "TextureMips.cpp",
			"BinaryMeshSerializer.cpp", "PostProcessBloom.cpp", "CookBrdfLut.cpp", "InspectorEnvironment.cpp",
			"BVHSerialization.cpp", "ShadowCache.cpp", "NatureTerrainPass.cpp", "DDGIPass.cpp",
			"DDGIProbeRelocation.cpp", "CookPak.cpp"};

		std::unordered_set<std::string> foundFiles;
		const std::filesystem::path scanDirs[] = {repoRoot / "Engine", repoRoot / "Editor", repoRoot / "Tools",
			repoRoot / "Tests" / "Source"};

		for (const auto& dir : scanDirs)
		{
			if (!std::filesystem::exists(dir)) continue;
			for (const auto& entry : std::filesystem::recursive_directory_iterator(dir))
			{
				if (entry.is_regular_file())
				{
					foundFiles.insert(entry.path().filename().string());

					// Exempt self-contained visual GPU validation harness from production file size limit
					if (entry.path().generic_string().find("/Engine/Renderer/Validation/") != std::string::npos)
					{
						continue;
					}

					const auto ext = entry.path().extension().string();
					if (ext == ".cpp" || ext == ".h")
					{
						const size_t lines = countFileLines(entry.path());
						CHECK_MESSAGE(lines <= 500,
							(entry.path().filename().string() + " exceeds 500 lines: " + std::to_string(lines)));
					}
				}
			}
		}

		for (const auto& unitName : decomposedUnits)
		{
			CHECK_MESSAGE(foundFiles.find(unitName) != foundFiles.end(), (unitName + " must exist on disk"));
		}
	}

	TEST_CASE("M12.2: Repository & Clutter Cleanliness")
	{
		const std::filesystem::path repoRoot = resolveRepoRoot();

		// Verify absence of DarkFire.log and imgui.ini in repository root
		CHECK_FALSE_MESSAGE(std::filesystem::exists(repoRoot / "DarkFire.log"),
			"DarkFire.log should not exist in repo root");
		CHECK_FALSE_MESSAGE(std::filesystem::exists(repoRoot / "imgui.ini"), "imgui.ini should not exist in repo root");

		// Verify absence of *.tracy files in repository root
		if (std::filesystem::exists(repoRoot))
		{
			for (const auto& entry : std::filesystem::directory_iterator(repoRoot))
			{
				if (entry.is_regular_file() && entry.path().extension() == ".tracy")
				{
					std::string staleMsg = "Found stale .tracy file in repo root: " + entry.path().filename().string();
					CHECK_MESSAGE(false, staleMsg.c_str());
				}
			}
		}

		// Verify .gitignore exists and contains required rules
		const std::filesystem::path gitignorePath = repoRoot / ".gitignore";
		REQUIRE_MESSAGE(std::filesystem::exists(gitignorePath), ".gitignore must exist in repo root");

		std::ifstream file(gitignorePath);
		REQUIRE(file.is_open());
		const std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

		CHECK(content.find("*.tracy") != std::string::npos);
		CHECK(content.find("*.log") != std::string::npos);
		CHECK(content.find("*.dmp") != std::string::npos);
		CHECK(content.find("DarkFire.log") != std::string::npos);
		CHECK(content.find("/imgui.ini") != std::string::npos);
	}

	TEST_CASE("M12.3: Zero Steady-State Allocations")
	{
		df::rhi::NullRHIDevice nullDevice;
		df::renderer::ShaderLibrary shaderLib(nullDevice);

		// 1. Input Action Map
		df::platform::InputActionMap inputMap;
		df::platform::ActionBindingDesc jumpBinding{};
		jumpBinding.key = df::platform::KeyCode::Space;
		inputMap.addAction("Jump", jumpBinding);
		df::platform::AxisBindingDesc moveBinding{};
		moveBinding.positiveKey = df::platform::KeyCode::W;
		moveBinding.negativeKey = df::platform::KeyCode::S;
		inputMap.addAxis("MoveForward", moveBinding);

		// 2. Texture Streamer
		df::renderer::TextureStreamer streamer(nullDevice, 4 * 1024 * 1024);
		streamer.requestMipResidency("Textures/Audit.dds", 1, 5.0f, df::Vector3(0.0f, 0.0f, 5.0f), 1024);

		// 3. Animation State Machine & Skeleton
		df::renderer::Skeleton skeleton;
		skeleton.addBone("Root", -1, df::Matrix4x4::Identity);
		auto clip = std::make_shared<df::renderer::AnimationClip>("Idle", 1.0f);
		clip->addPositionKey(0, 0.0f, df::Vector3::Zero);
		clip->addPositionKey(0, 1.0f, df::Vector3::Zero);
		df::renderer::AnimationStateMachine animSm;
		animSm.addState({"Idle", clip, true, 1.0f});
		animSm.setState("Idle", 0.0f);
		std::vector<df::Matrix4x4> palette(skeleton.getBoneCount());

		// 4. Kinematic Character Controller & Scene
		df::physics::PhysicsWorld physics;
		physics.init(df::Vector3(0.0f, -9.81f, 0.0f), 1.0f / 60.0f);
		df::Scene scene;
		auto charEntity = scene.createEntity("KCC_ZeroAlloc");
		auto& trans = charEntity.getComponent<df::TransformComponent>();
		trans.position = df::Vector3(0.0f, 1.0f, 0.0f);
		df::physics::CharacterControllerParams kccParams;
		df::physics::KinematicCharacterController kcc(kccParams);

		// 5. GPU Particle Simulator (CPU reference simulation)
		df::renderer::GpuParticleSimulator particles(nullDevice, shaderLib, 512);
		df::renderer::GpuParticleParams partParams{};
		partParams.emissionRate = 50.0f;
		partParams.lifetime = 1.0f;

		// 6. UI Canvas
		df::ui::UICanvas canvas;
		df::ui::RectTransform rectTransform{};
		rectTransform.anchorMin = df::Vector2(0.5f, 0.5f);
		rectTransform.anchorMax = df::Vector2(0.5f, 0.5f);
		rectTransform.sizeDelta = df::Vector2(100.0f, 50.0f);
		const df::ui::ComputedRect parentRect{0.0f, 0.0f, 1920.0f, 1080.0f};

		// 7. UI Batcher
		df::ui::UIBatcher batcher(nullDevice, shaderLib);
		df::rhi::GpuTextureDesc texDesc{};
		texDesc.width = 64;
		texDesc.height = 64;
		texDesc.format = df::rhi::PixelFormat::R8G8B8A8_UNORM;
		texDesc.bindFlags = df::rhi::BufferBindFlags::ShaderResource;
		auto dummyTex = *nullDevice.createTexture(texDesc);
		const df::ui::NineSliceBorder border{4.0f, 4.0f, 4.0f, 4.0f};

		// 8. UI Focus Navigator
		df::ui::UIFocusNavigator focusNav;
		df::ui::FocusWidget w1{1, df::ui::ComputedRect{0.0f, 0.0f, 50.0f, 50.0f}, true, {}};
		df::ui::FocusWidget w2{2, df::ui::ComputedRect{0.0f, 60.0f, 50.0f, 50.0f}, true, {}};
		focusNav.registerWidget(w1);
		focusNav.registerWidget(w2);
		focusNav.setFocusedWidget(1);

		// Warm-up iterations (initialize state, queues, palettes, and buffers)
		for (int i = 0; i < 5; ++i)
		{
			(void)inputMap.isActionPressed("Jump");
			(void)inputMap.getAxis("MoveForward");
			streamer.update(df::Vector3::Zero, 0.016f);
			animSm.update(0.016f, palette, skeleton);
			kcc.move(scene, physics, charEntity, df::Vector3(0.01f, 0.0f, 0.0f), 1.0f / 60.0f);
			particles.simulateStepCPU(0.016f, partParams);
			(void)canvas.solveRect(rectTransform, parentRect);
			batcher.begin(1920, 1080);
			batcher.drawSprite(df::ui::ComputedRect{0.0f, 0.0f, 100.0f, 100.0f}, dummyTex);
			batcher.pushClipRect(df::ui::ComputedRect{10.0f, 10.0f, 80.0f, 80.0f});
			batcher.drawNineSlice(df::ui::ComputedRect{15.0f, 15.0f, 50.0f, 50.0f}, dummyTex, border);
			batcher.popClipRect();
			focusNav.navigate(df::ui::NavDirection::Down);
			focusNav.navigate(df::ui::NavDirection::Up);
		}

		// 10-consecutive-frame steady-state loop guarded by ScopedZeroHeapScope
		{
			df::ScopedZeroHeapScope totalZeroLoop(false);

			for (int frame = 0; frame < 10; ++frame)
			{
				df::ScopedZeroHeapScope frameZeroHeap(false);

				CHECK_FALSE(inputMap.isActionPressed("Jump"));
				CHECK(inputMap.getAxis("MoveForward") == doctest::Approx(0.0f));

				streamer.update(df::Vector3::Zero, 0.016f);
				animSm.update(0.016f, palette, skeleton);
				kcc.move(scene, physics, charEntity, df::Vector3(0.01f, 0.0f, 0.0f), 1.0f / 60.0f);
				particles.simulateStepCPU(0.016f, partParams);

				const df::ui::ComputedRect solved = canvas.solveRect(rectTransform, parentRect);
				CHECK(solved.width == doctest::Approx(100.0f));

				batcher.begin(1920, 1080);
				batcher.drawSprite(df::ui::ComputedRect{0.0f, 0.0f, 100.0f, 100.0f}, dummyTex);
				batcher.pushClipRect(df::ui::ComputedRect{10.0f, 10.0f, 80.0f, 80.0f});
				batcher.drawNineSlice(df::ui::ComputedRect{15.0f, 15.0f, 50.0f, 50.0f}, dummyTex, border);
				batcher.popClipRect();

				focusNav.navigate(df::ui::NavDirection::Down);
				focusNav.navigate(df::ui::NavDirection::Up);

				CHECK_MESSAGE(frameZeroHeap.getAllocationDelta() == 0, "Per-frame heap allocation detected");
				CHECK_MESSAGE(frameZeroHeap.getByteDelta() == 0, "Per-frame bytes allocated");
				CHECK_FALSE(frameZeroHeap.hasAllocations());
			}

			CHECK_MESSAGE(totalZeroLoop.getAllocationDelta() == 0, "Allocations across 10-frame steady-state loop");
			CHECK_MESSAGE(totalZeroLoop.getByteDelta() == 0, "Bytes across 10-frame steady-state loop");
			CHECK_FALSE(totalZeroLoop.hasAllocations());
		}
	}

	TEST_CASE("M12.4: 100% Leak-Free Lifecycle Audit")
	{
		// Pre-warm pass to initialize one-time static or process-level data
		{
			df::rhi::NullRHIDevice primeDevice;
			df::renderer::ShaderLibrary primeShaderLib(primeDevice);
			df::platform::InputActionMap primeInput;
			df::ui::LocalizationTable primeLoc;
			primeLoc.setEntry("en-US", "Prime", "Val");
			primeLoc.clear();
		}

		const size_t startAllocs = df::MemoryTracker::getActiveAllocationCount();
		const size_t startBytes = df::MemoryTracker::getActiveBytes();

		{
			df::rhi::NullRHIDevice device;
			df::renderer::ShaderLibrary shaderLib(device);

			// 1. NestedPrefabSystem
			{
				df::AssetGuid pA(5001);
				df::AssetGuid pB(5002);
				df::NestedPrefabSystem::registerPrefabTemplate(pA, std::string("{}"));
				df::NestedPrefabSystem::registerPrefabTemplate(pB, std::string("{}"));
				df::NestedPrefabSystem::registerNestedDependency(pA, pB);
				CHECK_FALSE(df::NestedPrefabSystem::wouldCreateCycle(pA, pB));
				CHECK(df::NestedPrefabSystem::wouldCreateCycle(pB, pA));
				df::NestedPrefabSystem::clearDependencies();
				df::NestedPrefabSystem::clearPrefabTemplates();
			}

			// 2. InputActionMap
			{
				df::platform::InputActionMap inputMap;
				df::platform::ActionBindingDesc act{};
				act.key = df::platform::KeyCode::E;
				inputMap.addAction("Interact", act);
				CHECK_FALSE(inputMap.isActionPressed("Interact"));
				inputMap.clear();
			}

			// 3. TextureStreamer
			{
				df::renderer::TextureStreamer streamer(device);
				streamer.requestMipResidency("Textures/AuditLeak.dds", 0, 1.0f);
				streamer.update(df::Vector3::Zero, 0.016f);
				streamer.cancelPendingRequests();
			}

			// 4. Skeleton, AnimationClip, AnimationStateMachine
			{
				df::renderer::Skeleton skeleton;
				skeleton.addBone("Hips", -1, df::Matrix4x4::Identity);
				skeleton.computeGlobalBindPoses();

				auto clip = std::make_shared<df::renderer::AnimationClip>("Run", 1.0f);
				clip->addPositionKey(0, 0.0f, df::Vector3(0.0f, 0.0f, 0.0f));
				clip->addPositionKey(0, 1.0f, df::Vector3(0.0f, 0.0f, 1.0f));

				df::renderer::AnimationStateMachine animSm;
				animSm.addState({"Run", clip, true, 1.0f});
				animSm.setState("Run", 0.0f);
				std::vector<df::Matrix4x4> palette(skeleton.getBoneCount());
				animSm.update(0.016f, palette, skeleton);
			}

			// 5. KinematicCharacterController & Physics
			{
				df::physics::PhysicsWorld physics;
				physics.init(df::Vector3(0.0f, -9.81f, 0.0f), 1.0f / 60.0f);
				df::Scene scene;
				auto entity = scene.createEntity("KCC_Audit");
				df::physics::KinematicCharacterController kcc;
				kcc.move(scene, physics, entity, df::Vector3(0.05f, 0.0f, 0.0f), 1.0f / 60.0f);
			}

			// 6. GpuParticleSimulator
			{
				df::renderer::GpuParticleSimulator particles(device, shaderLib, 64);
				df::renderer::GpuParticleParams pParams{};
				pParams.emissionRate = 20.0f;
				pParams.lifetime = 1.0f;
				particles.simulateStepCPU(0.016f, pParams);
			}

			// 7. UICanvas
			{
				df::ui::UICanvas canvas;
				canvas.setReferenceResolution(1920, 1080);
				df::ui::RectTransform rt{};
				df::ui::ComputedRect pr{0.0f, 0.0f, 1920.0f, 1080.0f};
				(void)canvas.solveRect(rt, pr);
			}

			// 8. UIBatcher
			{
				df::ui::UIBatcher batcher(device, shaderLib);
				batcher.begin(1920, 1080);
				auto ctx = device.getImmediate();
				if (ctx)
				{
					batcher.end(*ctx);
				}
			}

			// 9. MsdfFont
			{
				auto font = std::make_shared<df::ui::MsdfFont>();
				df::ui::GlyphMetric gm{};
				gm.codepoint = 65;
				font->registerGlyph(gm);
				CHECK(font->getGlyph(65) != nullptr);
			}

			// 10. LocalizationTable
			{
				df::ui::LocalizationTable loc;
				loc.setEntry("en-US", "Title", "DarkFire Engine");
				CHECK(loc.getString("Title") == "DarkFire Engine");
				loc.clear();
			}

			// 11. UIFocusNavigator
			{
				df::ui::UIFocusNavigator nav;
				df::ui::FocusWidget fw{1, df::ui::ComputedRect{0.0f, 0.0f, 10.0f, 10.0f}, true, {}};
				nav.registerWidget(fw);
				(void)nav.navigate(df::ui::NavDirection::Down);
				nav.clearWidgets();
			}
		}

		const size_t endAllocs = df::MemoryTracker::getActiveAllocationCount();
		const size_t endBytes = df::MemoryTracker::getActiveBytes();

		CHECK_MESSAGE(endAllocs == startAllocs, "Active allocation count leaked memory after teardown!");
		CHECK_MESSAGE(endBytes == startBytes, "Active bytes leaked memory after teardown!");
		CHECK(df::MemoryTracker::dumpLeaks() == 0);
	}
}
