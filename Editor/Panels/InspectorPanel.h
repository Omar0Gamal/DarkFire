#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Entity.h"
#include "Editor/Commands/CommandHistory.h"
#include <memory>

namespace df
{
	struct DF_API ComponentDesc;
	struct DF_API PrefabComponent;
	struct DF_API ScriptsComponent;
}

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
		void drawIdentityFields(df::Entity entity);
		void drawTransformSection(df::Entity entity, df::PrefabComponent* prefabComp, int treeNodeFlags);
		void drawScriptsComponent(df::Entity entity);
		void drawScriptEntry(df::Entity entity, df::ScriptsComponent& sc, size_t i, int& scriptToDelete);
		void drawReflectedComponentFields(df::Entity entity, const df::ComponentDesc& desc);

		CommandHistory* m_history = nullptr;
		std::shared_ptr<df::Scene> m_scene;
		df::TransformComponent m_dragInitialTransform{};
		bool m_isDraggingTransform = false;
		bool m_uniformScale = false;
		int m_selectedTab = 0; // 0 = Inspector, 1 = Environment, 2 = History
	};
}
