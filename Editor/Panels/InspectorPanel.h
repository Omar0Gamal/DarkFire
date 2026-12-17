#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Entity.h"
#include "Editor/Commands/CommandHistory.h"
#include <memory>

namespace df::editor
{
	class InspectorPanel
	{
	public:
		InspectorPanel() = default;

		void setHistory(CommandHistory* history) noexcept { m_history = history; }
		void setContext(std::shared_ptr<df::Scene> scene) noexcept { m_scene = std::move(scene); }
		void onImGuiRender(df::Entity selectedEntity, bool* p_open = nullptr);

	private:
		void drawComponents(df::Entity entity);
		void drawEnvironmentTab();
		void drawHistoryTab();
		void drawPrefabHeader(df::Entity entity);

		CommandHistory* m_history = nullptr;
		std::shared_ptr<df::Scene> m_scene;
		df::TransformComponent m_dragInitialTransform{};
		bool m_isDraggingTransform = false;
		bool m_uniformScale = false;
		int m_selectedTab = 0; // 0 = Inspector, 1 = Environment, 2 = History
	};
}
