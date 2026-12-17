#include "Templates/GraphicsTest3D/Source/BenchmarkController.h"
#include "Engine/Runtime/Application.h"
#include "Engine/Runtime/SceneRuntimeLayer.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Entity.h"
#include "Engine/Core/Serialization/SceneSerializer.h"
#include "Engine/Core/VFS/AssetPathResolver.h"
#include "Engine/Platform/Input.h"
#include "Engine/Platform/KeyCodes.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/Profiling/Profiler.h"

#include <cmath>
#include <vector>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

namespace GraphicsTest3D
{
	using Core::Vector2;
	using Core::Vector3;

	void BenchmarkController::onCreate()
	{
	}

	void BenchmarkController::onStart()
	{
		Core::Log::get().info("BenchmarkController", "BenchmarkController initialized on entity '{}'",
			getEntity().getName());
		m_lastBannerText.reserve(512);
		if (m_scene)
		{
			Core::RHI::IRHIDevice* pDevice = nullptr;
			if (Runtime::Application::hasInstance())
			{
				pDevice = &Runtime::Application::get().getDevice();
			}
			m_milestones.init(*m_scene, pDevice);
		}

		snapToScreenshotCamera();
		readDemoLaunchOptions();
	}

	void BenchmarkController::readDemoLaunchOptions()
	{
		if (!Runtime::Application::hasInstance()) return;
		const auto& app = Runtime::Application::get();
		if (const auto pinned = app.getLaunchOption("demo.time"))
		{
			m_demoPinnedTime = std::strtof(pinned->c_str(), nullptr);
			Core::Log::get().info("BenchmarkController", "Demo camera pinned at t={:.2f}s of {:.1f}s.",
				*m_demoPinnedTime, m_demoPath.duration());
		}
		else if (const auto play = app.getLaunchOption("demo.play"); play && *play != "0")
		{
			m_demoPlaying = true;
			m_demoTime = 0.0f;
			Core::Log::get().info("BenchmarkController", "Demo fly-through started ({:.1f}s loop). Press P to pause.",
				m_demoPath.duration());
		}

		// Deterministic playback for frame-sequence captures: start at demo.start, advance demo.step seconds per frame.
		if (const auto step = app.getLaunchOption("demo.step"))
		{
			m_demoFixedStep = std::strtof(step->c_str(), nullptr);
			m_demoPinnedTime.reset();
			m_demoPlaying = true;
			const auto start = app.getLaunchOption("demo.start");
			m_demoTime = start ? std::strtof(start->c_str(), nullptr) : 0.0f;
		}

		// The reference still uses the scene's fixed exposure. A moving camera sees much brighter
		// (sky) and darker (arcade) views, so playback adapts within +/-1 stop of that exposure.
		const auto autoExp = app.getLaunchOption("demo.autoexposure");
		if (autoExp ? (*autoExp != "0") : m_demoPlaying)
		{
			const auto key = app.getLaunchOption("demo.exposurekey");
			enableDemoAutoExposure(key ? std::strtof(key->c_str(), nullptr) : kDemoExposureKey);
		}
	}

	void BenchmarkController::enableDemoAutoExposure(float exposureKey)
	{
		if (!m_scene || exposureKey <= 0.0f) return;
		auto ppView = m_scene->view<Core::PostProcessingComponent>();
		for (auto e : ppView)
		{
			auto& pp = ppView.get<Core::PostProcessingComponent>(e);
			const float fixedExposure = pp.exposure;
			// Final exposure = key * (0.18 / average scene luminance), clamped to [0.5x, 2x] the fixed exposure.
			pp.enableAutoExposure = true;
			pp.exposure = exposureKey;
			pp.autoExposureMinEV = -12.0f;
			pp.autoExposureMaxEV = 4.0f;
			pp.minExposure = fixedExposure * 0.5f / exposureKey;
			pp.maxExposure = fixedExposure * 2.0f / exposureKey;
		}
	}

	void BenchmarkController::updateDemoCamera(float deltaTime)
	{
		if (Platform::Input::isKeyJustPressed(Platform::KeyCode::P))
		{
			m_demoPlaying = !m_demoPlaying;
			m_demoPinnedTime.reset();
		}
		if (Platform::Input::isMouseButtonPressed(Platform::MouseCode::Right))
		{
			m_demoPlaying = false;
			m_demoPinnedTime.reset();
		}
		if (!m_demoPlaying && !m_demoPinnedTime) return;

		const float duration = std::max(m_demoPath.duration(), 0.001f);
		if (m_demoFixedStep > 0.0f) deltaTime = m_demoFixedStep;
		if (m_demoPlaying && deltaTime > 0.0f && deltaTime < 0.25f)
		{
			m_demoTime = std::fmod(m_demoTime + deltaTime, duration);
		}
		const float t = m_demoPinnedTime ? *m_demoPinnedTime : m_demoTime;
		const DemoCameraPose pose = m_demoPath.evaluate(t);
		auto& tr = transform();
		tr.position = pose.position;
		tr.setEulerDegrees(Vector3(pose.pitchDegrees, std::fmod(pose.yawDegrees, 360.0f), 0.0f));
		if (m_demoPinnedTime) tr.syncPreviousTransform();
	}

	void BenchmarkController::snapToScreenshotCamera()
	{
		auto& t = transform();
		t.teleport(Vector3(-12.70f, 1.42f, 0.356f));
		t.setEulerDegrees(Vector3(-9.2f, 90.0f, 0.0f));
		t.syncPreviousTransform();
		if (getEntity().hasComponent<Core::CameraComponent>())
		{
			getEntity().getComponent<Core::CameraComponent>().fov = 51.0f;
		}
		Core::Log::get().info("BenchmarkController", "Snapped camera to Classic Sponza screenshot pose.");
	}

	void BenchmarkController::onUpdate(float deltaTime)
	{
		DF_PROFILE_SCOPE("BenchmarkController::onUpdate");

		// Step All Milestones M0-M12
		if (m_scene)
		{
			m_milestones.update(*m_scene, deltaTime, transform().position);
		}

		// 1. Hotkey & InputActionMap Checks
		if (m_milestones.getInputMap().isActionJustPressed("SwitchScene") ||
			Platform::Input::isKeyJustPressed(Platform::KeyCode::F1))
		{
			loadSceneFile("Scenes/SponzaAtrium.scene");
			return;
		}

		if (Platform::Input::isKeyJustPressed(Platform::KeyCode::R))
		{
			m_demoPlaying = false;
			m_demoPinnedTime.reset();
			snapToScreenshotCamera();
		}

		// Post-processing debug view selection
		for (uint32_t i = 0; i <= 8; ++i)
		{
			auto kc = static_cast<Platform::KeyCode>(static_cast<uint32_t>(Platform::KeyCode::Num0) + i);
			if (Platform::Input::isKeyJustPressed(kc))
			{
				setDebugView(i);
			}
		}

		if (m_scene)
		{
			auto ppView = m_scene->view<Core::PostProcessingComponent>();
			for (auto e : ppView)
			{
				auto& pp = ppView.get<Core::PostProcessingComponent>(e);
				if (Platform::Input::isKeyJustPressed(Platform::KeyCode::F3)) pp.enableShadows = !pp.enableShadows;
				if (Platform::Input::isKeyJustPressed(Platform::KeyCode::F4)) pp.enableSSAO = !pp.enableSSAO;
				if (m_milestones.getInputMap().isActionJustPressed("ToggleRenderPath") ||
					Platform::Input::isKeyJustPressed(Platform::KeyCode::F5))
				{
					pp.renderPipeline = (pp.renderPipeline == 0) ? 1 : 0;
				}
				if (Platform::Input::isKeyJustPressed(Platform::KeyCode::F6)) pp.enablePCSS = !pp.enablePCSS;
				if (Platform::Input::isKeyJustPressed(Platform::KeyCode::F7))
					pp.enableTessellation = !pp.enableTessellation;
				if (Platform::Input::isKeyJustPressed(Platform::KeyCode::F8)) pp.enableBloom = !pp.enableBloom;
				if (m_milestones.getInputMap().isActionJustPressed("CycleEnvironment") ||
					Platform::Input::isKeyJustPressed(Platform::KeyCode::F9))
				{
					pp.enableSSR = !pp.enableSSR;
				}
				if (Platform::Input::isKeyJustPressed(Platform::KeyCode::F10))
					pp.enableTonemapping = !pp.enableTonemapping;
				if (Platform::Input::isKeyJustPressed(Platform::KeyCode::F11)) pp.enableFXAA = !pp.enableFXAA;
				if (Platform::Input::isKeyJustPressed(Platform::KeyCode::F12)) pp.enableTAA = !pp.enableTAA;

				if (Platform::Input::isKeyJustPressed(Platform::KeyCode::C)) pp.enableGpuCulling = !pp.enableGpuCulling;

				m_currentDebugView = pp.debugView;
			}
		}

		// 2. Camera: scripted demo path (if active), otherwise the manual flycam
		updateDemoCamera(deltaTime);
		updateFlycam(deltaTime);

		// 3. Rolling FPS & 1% Low FPS Tracking
		if (deltaTime > 0.0f && deltaTime < 0.5f)
		{
			m_frameTimes[m_frameIndex] = deltaTime;
			m_frameIndex = (m_frameIndex + 1) % m_frameTimes.size();
			if (m_frameCount < m_frameTimes.size())
			{
				m_frameCount++;
			}
		}

		m_uiUpdateTimer += deltaTime;
		if (m_uiUpdateTimer >= 0.15f && m_frameCount > 0)
		{
			m_uiUpdateTimer = 0.0f;

			for (size_t i = 0; i < m_frameCount; ++i)
			{
				m_sortedBuffer[i] = m_frameTimes[i];
			}
			std::sort(m_sortedBuffer.begin(), m_sortedBuffer.begin() + m_frameCount);

			float sum = 0.0f;
			for (size_t i = 0; i < m_frameCount; ++i) sum += m_sortedBuffer[i];
			float avgFt = sum / static_cast<float>(m_frameCount);
			float rollingFps = (avgFt > 0.0f) ? (1.0f / avgFt) : 0.0f;

			size_t p99Idx = static_cast<size_t>(static_cast<float>(m_frameCount) * 0.99f);
			if (p99Idx >= m_frameCount) p99Idx = m_frameCount - 1;
			float low1Fps = (m_sortedBuffer[p99Idx] > 0.0f) ? (1.0f / m_sortedBuffer[p99Idx]) : 0.0f;

			const char* sceneStr = "Crytek Sponza Atrium";

			char buf[384];
			std::snprintf(buf, sizeof(buf),
				"[%s] FPS: %.0f (1%% Low: %.0f) | %.2f ms | Stream: %zu KB | PhysHash: %llu | Grounded: %s", sceneStr,
				rollingFps, low1Fps, avgFt * 1000.0f, m_milestones.getActiveStreamBytes() / 1024,
				static_cast<unsigned long long>(m_milestones.getPhysicsStateHash()),
				m_milestones.isCharacterGrounded() ? "YES" : "NO");

			m_lastBannerText.assign(buf);

			if (m_scene)
			{
				auto hudView = m_scene->view<Core::HUDTelemetryComponent>();
				for (auto e : hudView)
				{
					auto& hud = hudView.get<Core::HUDTelemetryComponent>(e);
					hud.customBannerText = m_lastBannerText;
				}
			}
		}
	}

	void BenchmarkController::updateFlycam(float deltaTime)
	{
		auto& t = transform();

		if (Platform::Input::isMouseButtonPressed(Platform::MouseCode::Right))
		{
			Vector2 mouseDelta = Platform::Input::getMouseDelta();
			float sens = 0.15f;
			Vector3 degs = t.eulerDegrees;
			degs.x += mouseDelta.y * sens;
			degs.y += mouseDelta.x * sens;
			degs.x = std::clamp(degs.x, -88.0f, 88.0f);
			while (degs.y >= 360.0f) degs.y -= 360.0f;
			while (degs.y < 0.0f) degs.y += 360.0f;
			t.setEulerDegrees(degs);

			float speed = 12.0f;
			if (Platform::Input::isKeyPressed(Platform::KeyCode::LeftShift) ||
				Platform::Input::isKeyPressed(Platform::KeyCode::RightShift))
			{
				speed = 36.0f;
			}

			Vector3 fwd = t.getForward();
			Vector3 right = t.getRight();
			Vector3 up = Vector3(0.0f, 1.0f, 0.0f);

			Vector3 move(0.0f, 0.0f, 0.0f);
			Vector2 move2D = m_milestones.getInputMap().getComposite2DAxis("Move2D");
			if (move2D.LengthSquared() > 0.001f)
			{
				move += fwd * move2D.y;
				move += right * move2D.x;
			}
			else
			{
				if (Platform::Input::isKeyPressed(Platform::KeyCode::W)) move += fwd;
				if (Platform::Input::isKeyPressed(Platform::KeyCode::S)) move -= fwd;
				if (Platform::Input::isKeyPressed(Platform::KeyCode::D)) move += right;
				if (Platform::Input::isKeyPressed(Platform::KeyCode::A)) move -= right;
			}

			if (Platform::Input::isKeyPressed(Platform::KeyCode::E)) move += up;
			if (Platform::Input::isKeyPressed(Platform::KeyCode::Q)) move -= up;

			if (move.LengthSquared() > 0.0f)
			{
				move.Normalize();
				t.position += move * (speed * deltaTime);
			}
		}
	}

	void BenchmarkController::setDebugView(uint32_t viewIdx)
	{
		m_currentDebugView = viewIdx;
		if (!m_scene) return;
		auto ppView = m_scene->view<Core::PostProcessingComponent>();
		for (auto e : ppView)
		{
			auto& pp = ppView.get<Core::PostProcessingComponent>(e);
			pp.debugView = viewIdx;
		}
	}

	void BenchmarkController::loadSceneFile(const std::string& scenePath)
	{
		if (Runtime::Application::hasInstance())
		{
			for (auto& layer : Runtime::Application::get().getLayerStack())
			{
				auto sceneLayer = std::dynamic_pointer_cast<Runtime::SceneRuntimeLayer>(layer);
				if (sceneLayer && sceneLayer->loadScene(scenePath))
				{
					Core::Log::get().info("BenchmarkController", "Loaded scene via SceneRuntimeLayer: {}", scenePath);
					return;
				}
			}
		}

		if (m_scene)
		{
			auto textRes = Core::AssetPathResolver::readText(scenePath);
			if (textRes.isErr() || textRes.value().empty())
			{
				std::string filename = std::filesystem::path(scenePath).filename().string();
				textRes = Core::AssetPathResolver::readText("Scenes/" + filename);
			}

			if (textRes.isOk())
			{
				std::vector<Core::Entity> roots;
				for (auto [handle] : m_scene->getRegistry().storage<entt::entity>().each())
				{
					Core::Entity e(handle, m_scene);
					if (!e.getParent().isValid())
					{
						roots.push_back(e);
					}
				}
				for (auto& e : roots)
				{
					if (e.isValid()) m_scene->destroyEntity(e);
				}
				m_scene->getRegistry().clear();

				Core::SceneSerializer serializer(m_scene);
				serializer.deserializeFromString(textRes.value());
				Core::RHI::IRHIDevice* pDevice = nullptr;
				if (Runtime::Application::hasInstance())
				{
					pDevice = &Runtime::Application::get().getDevice();
				}
				m_milestones.init(*m_scene, pDevice);
			}
		}
	}
}
