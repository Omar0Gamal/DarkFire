#include "Engine/Runtime/SceneRuntimeLayer.h"
#include "Engine/Runtime/Application.h"
#include "Engine/Renderer/Validation/GraphicsValidationSuite.h"
#include "Engine/Core/Scene/SceneRendererBridge.h"
#include "Engine/Core/Serialization/SceneSerializer.h"
#include "Engine/Core/Scripting/ScriptableEntity.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Core/Scene/Systems/ParticleSystem.h"
#include "Engine/Audio/AudioSystem.h"

namespace Runtime
{
	SceneRuntimeLayer::SceneRuntimeLayer(std::shared_ptr<Core::Scene> scene)
		: Layer("SceneRuntimeLayer")
		, m_scene(std::move(scene))
		, m_audioSystem(std::make_unique<Audio::AudioSystem>())
	{
		if (!m_scene)
		{
			m_scene = std::make_shared<Core::Scene>();
		}
	}

	SceneRuntimeLayer::~SceneRuntimeLayer()
	{
		onDetach();
	}

	void SceneRuntimeLayer::onAttach()
	{
		if (m_audioSystem)
		{
			m_audioSystem->init();
		}
		startPendingScripts();
	}

	void SceneRuntimeLayer::onDetach()
	{
		if (m_audioSystem)
		{
			m_audioSystem->shutdown();
		}
		stopActiveScripts();
	}

	void SceneRuntimeLayer::stopActiveScripts()
	{
		if (m_scene)
		{
			auto view = m_scene->view<Core::ScriptsComponent>();
			for (auto entity : view)
			{
				auto& sc = view.get<Core::ScriptsComponent>(entity);
				for (auto& s : sc.scripts)
				{
					if (s.isStarted && s.instance)
					{
						s.instance->onDestroy();
						s.isStarted = false;
					}
				}
			}
		}
	}

	void SceneRuntimeLayer::setScene(std::shared_ptr<Core::Scene> scene)
	{
		stopActiveScripts();
		m_scene = std::move(scene);
		if (m_scene)
		{
			startPendingScripts();
		}
	}

	bool SceneRuntimeLayer::loadScene(const std::filesystem::path& scenePath)
	{
		if (m_isUpdatingScripts)
		{
			m_pendingScenePath = scenePath;
			return true;
		}
		return loadSceneImmediate(scenePath);
	}

	bool SceneRuntimeLayer::loadSceneImmediate(const std::filesystem::path& scenePath)
	{
		const std::string sceneFile = scenePath.filename().string();
		const bool hasApp =
			Application::HasInstance() && !Application::Get().getConfig().headless && Application::Get().hasWindow();
		const float baseProg = (hasApp && Application::Get().getLoadingScreen().isActive()) ? 0.65f : 0.0f;
		if (hasApp)
		{
			Application::Get().beginLoadingScreen(Application::Get().getConfig().name);
			Application::Get().updateLoadingProgress(baseProg, "Scene & Scripts", sceneFile.c_str(), true);
		}

		auto finishPreload = [&]()
		{
			if (!hasApp || !m_scene)
			{
				return;
			}
			auto& app = Application::Get();
			app.updateLoadingProgress(std::max(baseProg, 0.68f), "Scene & Scripts", "Scripts initialized");
			m_scene->updateTransforms();
			const float aspect = app.getWindow().getAspectRatio();
			Core::ExtractRenderScene(*m_scene, m_renderScene, aspect, 1.0f);
			const float assetStart = (baseProg > 0.0f) ? 0.70f : 0.10f;
			const float assetSpan = 0.99f - assetStart;
			app.getRenderer().preloadSceneAssets(m_renderScene, [&](float frac, const char* stage, const char* detail)
				{ app.updateLoadingProgress(assetStart + frac * assetSpan, stage, detail); });
			app.updateLoadingProgress(1.0f, "Ready", sceneFile.c_str(), true);
			app.finishLoadingScreen();
		};

		auto newScene = std::make_shared<Core::Scene>();
		Core::SceneSerializer serializer(newScene.get());

		// 1. Try loading from physical disk
		if (std::filesystem::exists(scenePath))
		{
			if (serializer.deserializeFromFile(scenePath))
			{
				setScene(std::move(newScene));
				finishPreload();
				return true;
			}
		}

		// 2. Try loading from VFS / Pak
		auto& vfs = Core::EngineContext::Get().vfs;
		std::string vpath = scenePath.string();
		std::replace(vpath.begin(), vpath.end(), '\\', '/');
		if (!vpath.empty() && vpath.front() != '/')
		{
			vpath = "/" + vpath;
		}

		auto textRes = vfs.readTextFile(vpath);
		if (textRes.isErr())
		{
			textRes = vfs.readTextFile("/Scenes/" + scenePath.filename().string());
		}

		if (textRes.isOk())
		{
			if (serializer.deserializeFromString(textRes.value()))
			{
				setScene(std::move(newScene));
				finishPreload();
				return true;
			}
		}

		if (hasApp)
		{
			Application::Get().finishLoadingScreen();
		}
		Core::Log::Get().error("Runtime", "Failed to deserialize scene from: {}", scenePath.string());
		return false;
	}

	void SceneRuntimeLayer::startPendingScripts()
	{
		if (!m_scene)
		{
			return;
		}

		auto view = m_scene->view<Core::ScriptsComponent>();
		for (auto entityHandle : view)
		{
			Core::Entity entity(entityHandle, m_scene.get());
			auto& sc = view.get<Core::ScriptsComponent>(entityHandle);
			for (auto& s : sc.scripts)
			{
				if (!s.instance)
				{
					s.instance = Core::ScriptRegistry::Get().instantiate(s.scriptName);
					if (s.instance)
					{
						s.instance->bind(entity, m_scene.get());
					}
				}

				if (s.instance && !s.isStarted)
				{
					s.instance->onCreate();
					if (s.isEnabled)
					{
						s.instance->onStart();
					}
					s.isStarted = true;
				}
			}
		}
	}

	void SceneRuntimeLayer::onFixedUpdate(float fixedDeltaTime)
	{
		if (!m_scene)
		{
			return;
		}

		startPendingScripts();

		// 1. Physics Step
		Application::Get().getPhysicsWorld().step(*m_scene, fixedDeltaTime);

		// 2. FixedUpdate scripts
		m_isUpdatingScripts = true;
		auto view = m_scene->view<Core::ScriptsComponent>();
		for (auto entityHandle : view)
		{
			auto& sc = view.get<Core::ScriptsComponent>(entityHandle);
			for (auto& s : sc.scripts)
			{
				if (s.isEnabled && s.isStarted && s.instance)
				{
					s.instance->onFixedUpdate(fixedDeltaTime);
				}
			}
		}
		m_isUpdatingScripts = false;
	}

	void SceneRuntimeLayer::onUpdate(float deltaTime)
	{
		if (!m_scene)
		{
			return;
		}

		if (!m_pendingScenePath.empty())
		{
			std::filesystem::path nextScene = std::move(m_pendingScenePath);
			m_pendingScenePath.clear();
			loadSceneImmediate(nextScene);
			return;
		}

		startPendingScripts();

		// 1. Script onUpdate
		m_isUpdatingScripts = true;
		auto view = m_scene->view<Core::ScriptsComponent>();
		for (auto entityHandle : view)
		{
			auto& sc = view.get<Core::ScriptsComponent>(entityHandle);
			for (auto& s : sc.scripts)
			{
				if (s.isEnabled && s.isStarted && s.instance)
				{
					s.instance->onUpdate(deltaTime);
				}
			}
		}

		// 2. Script onLateUpdate
		for (auto entityHandle : view)
		{
			auto& sc = view.get<Core::ScriptsComponent>(entityHandle);
			for (auto& s : sc.scripts)
			{
				if (s.isEnabled && s.isStarted && s.instance)
				{
					s.instance->onLateUpdate(deltaTime);
				}
			}
		}
		m_isUpdatingScripts = false;

		// 3. Update transforms, audio, and particle simulation
		m_scene->updateTransforms();
		if (m_audioSystem)
		{
			m_audioSystem->update(*m_scene, deltaTime);
		}
		Core::Systems::ParticleSystem::Tick(*m_scene, deltaTime);

		// 4. In headless server mode, skip rendering snapshot extraction and pass submission
		if (Application::Get().getConfig().headless || !Application::Get().hasWindow())
		{
			return;
		}

		// Render Snapshot & Extraction with window aspect
		float aspect = Application::Get().getWindow().getAspectRatio();
		float alpha = Application::Get().getFrameAlpha();
		uint32_t vpW = Application::Get().getWindow().getWidth();
		uint32_t vpH = Application::Get().getWindow().getHeight();
		if (m_activeValidationTestId >= 1 && m_activeValidationTestId <= 6)
		{
			if (m_validationSceneDirty || std::abs(m_validationBuiltAspect - aspect) > 0.01f)
			{
				Core::Renderer::Validation::GraphicsValidationSuite::BuildTestScene(
					static_cast<uint32_t>(m_activeValidationTestId), Application::Get().getRenderer(), m_renderScene,
					vpW, vpH);
				Application::Get().getRenderer().resetDDGIHistory();
				m_validationSceneDirty = false;
				m_validationBuiltAspect = aspect;
			}
			m_renderScene.environment.debugView = m_validationDebugView;
		}
		else
		{
			Core::ExtractRenderScene(*m_scene, m_renderScene, aspect, alpha);
			m_renderScene.camera.aspect = aspect;
			m_renderScene.camera.projMatrix = (m_renderScene.camera.isOrthographic)
												  ? Core::Math::orthographicLH_ReversedZ(10.0f, 10.0f / aspect,
														m_renderScene.camera.nearZ, m_renderScene.camera.farZ)
												  : Core::Math::perspectiveFovLH_ReversedZ(m_renderScene.camera.fov,
														aspect, m_renderScene.camera.nearZ, m_renderScene.camera.farZ);
			m_renderScene.camera.viewProjMatrix = m_renderScene.camera.viewMatrix * m_renderScene.camera.projMatrix;
			m_renderScene.camera.invProjMatrix = m_renderScene.camera.projMatrix.Invert();
			m_renderScene.camera.invViewProjMatrix = m_renderScene.camera.viewProjMatrix.Invert();
		}

		Core::Renderer::RenderView renderView;
		renderView.width = vpW;
		renderView.height = vpH;
		renderView.swapChain = Application::Get().getSwapChainShared();
		renderView.isEditorView = false;

		Application::Get().getRenderer().render(m_renderScene, renderView);
	}
}
