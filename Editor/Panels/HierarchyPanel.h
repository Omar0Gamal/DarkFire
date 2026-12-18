#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Entity.h"
#include "Editor/SelectionContext.h"
#include "Editor/Commands/CommandHistory.h"
#include <memory>
#include <string>
#include <vector>

namespace df::editor
{
	class HierarchyPanel
	{
	public:
		HierarchyPanel() = default;
		HierarchyPanel(std::shared_ptr<df::Scene> scene, SelectionContext* selection, CommandHistory* history);

		void setContext(std::shared_ptr<df::Scene> scene, SelectionContext* selection, CommandHistory* history);
		void setScene(std::shared_ptr<df::Scene> scene);

		void onImGuiRender(bool* p_open = nullptr);

		df::Entity getSelectedEntity() const noexcept { return m_selection ? m_selection->getPrimary() : df::Entity{}; }

		void setSelectedEntity(df::Entity entity) noexcept
		{
			if (m_selection)
			{
				m_selection->select(entity, false);
			}
		}

		void groupSelectedEntities();

	private:
		void drawEntityNode(df::Entity entity);
		void drawContextMenu(df::Entity entity);
		void drawPanelContextMenu();
		void registerNewEntity(df::Entity ent);
		void drawLightMenu();
		void draw3DObjectMenu();
		void drawEnvironmentMenu();
		bool drawNodeTypeList();
		void drawEntityRowControls(df::Entity entity, bool isVisible, bool isLocked);
		void handleEntityClick(df::Entity entity);
		void drawAddNodeModal();
		void handleEntityDragDrop(df::Entity entity);
		void handlePanelDragDrop();
		std::string generateUniqueName(const std::string& baseName);
		static const char* getEntityTypeName(df::Entity entity);

		std::shared_ptr<df::Scene> m_scene;
		SelectionContext* m_selection = nullptr;
		CommandHistory* m_history = nullptr;
		char m_searchFilter[128]{};

		bool m_showAddNodeModal = false;
		char m_addNodeFilter[64]{};
		int m_selectedNodeType = 0;

		// Traversal cache to avoid per-frame allocations and support Shift range selection
		std::vector<df::Entity> m_traversalCache;
		df::Entity m_lastClickedEntity{};
	};
}
