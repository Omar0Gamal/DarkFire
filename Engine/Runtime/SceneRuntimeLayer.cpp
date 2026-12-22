#include "Engine/Runtime/SceneRuntimeLayer.h"
#include "Engine/Runtime/Application.h"
#include "Engine/Renderer/Validation/GraphicsValidationSuite.h"
#include "Engine/Renderer/SceneExtraction.h"
#include "Engine/Core/Serialization/SceneSerializer.h"
#include "Engine/Scripting/ScriptableEntity.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Core/Scene/Systems/ParticleSystem.h"
#include "Engine/Audio/AudioSystem.h"

namespace df::runtime
{
	SceneRuntimeLayer::SceneRuntimeLayer(std::shared_ptr<df::Scene> scene)
		: Layer("SceneRuntimeLayer")
		, m_scene(std::move(scene))
		, m_audioSystem(std::make_unique<df::audio::AudioSystem>())
	{
		if (!m_scene)
		{
			m_scene = std::make_shared<df::Scene>();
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
			m_scene->forEachScript(
				[](entt::entity, df::ScriptInstance& s)
				{
					if (s.isStarted && s.instance)
					{
						s.isStarted = false;
						s.instance->onDestroy();
					}
				});
		}
	}

	void SceneRuntimeLayer::setScene(std::shared_ptr<df::Scene> scene)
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
		// Replacing m_scene frees the registry and the scripts of the running scene, so any request made from a
		// frame callback (script hooks, physics events, ImGui) is applied at the start of the next update instead.
		if (m_frameCallbackDepth > 0 || (m_scene && m_scene->isDispatchingScripts()))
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
			Application::hasInstance() && !Application::get().getConfig().headless && Application::get().hasWindow();
		const float baseProg = (hasApp && Application::get().getLoadingScreen().isActive()) ? 0.65f : 0.0f;
		if (hasApp)
		{
			Application::get().beginLoadingScreen(Application::get().getConfig().name);
			Application::get().updateLoadingProgress(baseProg, "Scene & Scripts", sceneFile.c_str(), true);
		}

		auto finishPreload = [&]()
		{
			if (!hasApp || !m_scene)
			{
				return;
			}
			auto& app = Application::get();
			app.updateLoadingProgress(std::max(baseProg, 0.68f), "Scene & Scripts", "Scripts initialized");
			m_scene->updateTransforms();
			const float aspect = app.getWindow().getAspectRatio();
			df::renderer::extractRenderScene(*m_scene, m_renderScene, aspect, 1.0f);
			const float assetStart = (baseProg > 0.0f) ? 0.70f : 0.10f;
			const float assetSpan = 0.99f - assetStart;
			app.getRenderer().preloadSceneAssets(m_renderScene, [&](float frac, const char* stage, const char* detail)
				{ app.updateLoadingProgress(assetStart + frac * assetSpan, stage, detail); });
			app.updateLoadingProgress(1.0f, "Ready", sceneFile.c_str(), true);
			app.finishLoadingScreen();
		};

		auto newScene = std::make_shared<df::Scene>();
		df::SceneSerializer serializer(newScene.get());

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
		auto& vfs = df::EngineContext::get().vfs;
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
			Application::get().finishLoadingScreen();
		}
		df::Log::get().error("Runtime", "Failed to deserialize scene from: {}", scenePath.string());
		return false;
	}

	void SceneRuntimeLayer::startPendingScripts()
	{
		if (!m_scene)
		{
			return;
		}

		FrameCallbackGuard guard(m_frameCallbackDepth);
		auto keepScene = m_scene;
		df::Scene* scene = keepScene.get();
		scene->forEachScript(
			[scene](entt::entity entityHandle, df::ScriptInstance& s)
			{
				if (!s.instance)
				{
					s.instance = df::ScriptRegistry::get().instantiate(s.scriptName);
					if (s.instance)
					{
						s.instance->bind(df::Entity(entityHandle, scene), scene);
					}
				}

				if (s.instance && !s.isStarted)
				{
					// Copy what the hooks need first: they may add scripts and reallocate the slot vector.
					s.isStarted = true;
					const bool enabled = s.isEnabled;
					const std::string fields = s.serializedFieldsJson;
					std::shared_ptr<df::ScriptableEntityBase> inst = s.instance;
					inst->onCreate();
					if (!fields.empty() && fields != "{}")
					{
						inst->deserializeExposedFields(fields);
					}
					if (enabled)
					{
						inst->onStart();
					}
				}
			});
	}

	void SceneRuntimeLayer::applyPendingSceneLoad()
	{
		if (m_pendingScenePath.empty())
		{
			return;
		}
		std::filesystem::path nextScene = std::move(m_pendingScenePath);
		m_pendingScenePath.clear();
		loadSceneImmediate(nextScene);
	}

	void SceneRuntimeLayer::onFixedUpdate(float fixedDeltaTime)
	{
		applyPendingSceneLoad();
		if (!m_scene)
		{
			return;
		}

		startPendingScripts();

		FrameCallbackGuard guard(m_frameCallbackDepth);
		auto keepScene = m_scene;
		df::Scene::ScriptDispatchScope dispatch(*keepScene);

		// 1. Physics Step (collision/trigger callbacks run inside it)
		Application::get().getPhysicsWorld().step(*keepScene, fixedDeltaTime);

		// 2. FixedUpdate scripts
		keepScene->forEachScript(
			[fixedDeltaTime](entt::entity, df::ScriptInstance& s)
			{
				if (s.isEnabled && s.isStarted && s.instance)
				{
					s.instance->onFixedUpdate(fixedDeltaTime);
				}
			});
	}

	void SceneRuntimeLayer::onUpdate(float deltaTime)
	{
		if (!m_scene)
		{
			return;
		}

		if (!m_pendingScenePath.empty())
		{
			applyPendingSceneLoad();
			return;
		}

		startPendingScripts();

		{
			FrameCallbackGuard guard(m_frameCallbackDepth);
			auto keepScene = m_scene;
			df::Scene::ScriptDispatchScope dispatch(*keepScene);

			// 1. Script onUpdate
			keepScene->forEachScript(
				[deltaTime](entt::entity, df::ScriptInstance& s)
				{
					if (s.isEnabled && s.isStarted && s.instance)
					{
						s.instance->onUpdate(deltaTime);
					}
				});

			// 2. Script onLateUpdate
			keepScene->forEachScript(
				[deltaTime](entt::entity, df::ScriptInstance& s)
				{
					if (s.isEnabled && s.isStarted && s.instance)
					{
						s.instance->onLateUpdate(deltaTime);
					}
				});
		}
		if (!m_scene)
		{
			return;
		}

		// 3. Update transforms, audio, and particle simulation
		m_scene->updateTransforms();
		if (m_audioSystem)
		{
			m_audioSystem->update(*m_scene, deltaTime);
		}
		df::systems::ParticleSystem::tick(*m_scene, deltaTime);

		// 4. In headless server mode, skip rendering snapshot extraction and pass submission
		if (Application::get().getConfig().headless || !Application::get().hasWindow())
		{
			return;
		}

		// Render Snapshot & Extraction with window aspect
		float aspect = Application::get().getWindow().getAspectRatio();
		float alpha = Application::get().getFrameAlpha();
		uint32_t vpW = Application::get().getWindow().getWidth();
		uint32_t vpH = Application::get().getWindow().getHeight();
		if (m_activeValidationTestId >= 1 && m_activeValidationTestId <= 6)
		{
			if (m_validationSceneDirty || std::abs(m_validationBuiltAspect - aspect) > 0.01f)
			{
				df::renderer::validation::GraphicsValidationSuite::buildTestScene(
					static_cast<uint32_t>(m_activeValidationTestId), Application::get().getRenderer(), m_renderScene,
					vpW, vpH);
				Application::get().getRenderer().resetDDGIHistory();
				m_validationSceneDirty = false;
				m_validationBuiltAspect = aspect;
			}
			m_renderScene.environment.debugView = m_validationDebugView;
		}
		else
		{
			df::renderer::extractRenderScene(*m_scene, m_renderScene, aspect, alpha);
			m_renderScene.camera.aspect = aspect;
			m_renderScene.camera.projMatrix = (m_renderScene.camera.isOrthographic)
												  ? df::math::orthographicLHReversedZ(10.0f, 10.0f / aspect,
														m_renderScene.camera.nearZ, m_renderScene.camera.farZ)
												  : df::math::perspectiveFovLHReversedZ(m_renderScene.camera.fov,
														aspect, m_renderScene.camera.nearZ, m_renderScene.camera.farZ);
			m_renderScene.camera.viewProjMatrix = m_renderScene.camera.viewMatrix * m_renderScene.camera.projMatrix;
			m_renderScene.camera.invProjMatrix = m_renderScene.camera.projMatrix.Invert();
			m_renderScene.camera.invViewProjMatrix = m_renderScene.camera.viewProjMatrix.Invert();
		}

		df::renderer::RenderView renderView;
		renderView.width = vpW;
		renderView.height = vpH;
		renderView.swapChain = Application::get().getSwapChainShared();
		renderView.isEditorView = false;

		Application::get().getRenderer().render(m_renderScene, renderView);
	}
}
