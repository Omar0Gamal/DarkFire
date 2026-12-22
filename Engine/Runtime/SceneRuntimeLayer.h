#pragma once

#include "Engine/Runtime/Layer.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Renderer/RenderScene.h"
#include "Engine/Scripting/ScriptRegistry.h"
#include <memory>
#include <filesystem>

namespace df
{
	struct DF_API EnvironmentComponent;
	struct DF_API PostProcessingComponent;
}

namespace df::audio
{
	class AudioSystem;
}

namespace df::runtime
{
	class DF_API SceneRuntimeLayer : public Layer
	{
	public:
		explicit SceneRuntimeLayer(std::shared_ptr<df::Scene> scene = nullptr);
		~SceneRuntimeLayer() override;

		void onAttach() override;
		void onDetach() override;
		void onFixedUpdate(float fixedDeltaTime) override;
		void onUpdate(float deltaTime) override;
		void onImGuiRender() override;

		bool loadScene(const std::filesystem::path& scenePath);
		void setScene(std::shared_ptr<df::Scene> scene);
		std::shared_ptr<df::Scene> getScene() const noexcept { return m_scene; }

	private:
		void startPendingScripts();
		void stopActiveScripts();
		bool loadSceneImmediate(const std::filesystem::path& scenePath);
		void applyPendingSceneLoad();

		struct FrameCallbackGuard
		{
			explicit FrameCallbackGuard(uint32_t& depth) noexcept
				: m_depth(depth)
			{
				++m_depth;
			}
			~FrameCallbackGuard() { --m_depth; }
			FrameCallbackGuard(const FrameCallbackGuard&) = delete;
			FrameCallbackGuard& operator=(const FrameCallbackGuard&) = delete;
			uint32_t& m_depth;
		};
		void drawQualityPresetButtons(df::PostProcessingComponent* pp, df::EnvironmentComponent* env);
		void drawGameSettingsControls(df::PostProcessingComponent* pp, df::EnvironmentComponent* env);
		void handleDebugHotkeys();
		void drawHudTelemetry();
		void drawGraphicsOptionsWindow();
		void drawValidationOverlay();
		void drawScreenshotToast();

		std::shared_ptr<df::Scene> m_scene;
		df::renderer::RenderScene m_renderScene;
		std::unique_ptr<df::audio::AudioSystem> m_audioSystem;
		uint32_t m_frameCallbackDepth = 0; // > 0 while scripts, physics events or ImGui callbacks run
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
