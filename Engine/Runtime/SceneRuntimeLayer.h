#pragma once

#include "Engine/Runtime/Layer.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Renderer/RenderScene.h"
#include "Engine/Core/Scripting/ScriptRegistry.h"
#include <memory>
#include <filesystem>

namespace Audio
{
	class AudioSystem;
}

namespace Runtime
{
	class DF_API SceneRuntimeLayer : public Layer
	{
	public:
		explicit SceneRuntimeLayer(std::shared_ptr<Core::Scene> scene = nullptr);
		~SceneRuntimeLayer() override;

		void onAttach() override;
		void onDetach() override;
		void onFixedUpdate(float fixedDeltaTime) override;
		void onUpdate(float deltaTime) override;
		void onImGuiRender() override;

		bool loadScene(const std::filesystem::path& scenePath);
		void setScene(std::shared_ptr<Core::Scene> scene);
		std::shared_ptr<Core::Scene> getScene() const noexcept { return m_scene; }

	private:
		void startPendingScripts();
		void stopActiveScripts();
		bool loadSceneImmediate(const std::filesystem::path& scenePath);

		std::shared_ptr<Core::Scene> m_scene;
		Core::Renderer::RenderScene m_renderScene;
		std::unique_ptr<Audio::AudioSystem> m_audioSystem;
		bool m_isUpdatingScripts = false;
		bool m_showEffectsMenu = false;
		bool m_showDDGIProbesGizmo = false;
		bool m_showReflectionProbeGizmo = false;
		int m_activeValidationTestId = 0;
		uint32_t m_validationDebugView = 0;
		bool m_validationSceneDirty = false;
		float m_validationBuiltAspect = 0.0f;
		std::filesystem::path m_pendingScenePath;
	};
}
