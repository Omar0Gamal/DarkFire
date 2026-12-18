#include "Editor/Panels/HierarchyPanel.h"
#include "Editor/Commands/EntityCommands.h"
#include "Editor/UI/EditorIcons.h"
#include "Editor/UI/DockLayout.h"
#include "Editor/FileDialogs.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Scene/NestedPrefabSystem.h"
#include <imgui.h>
#include <algorithm>

namespace df::editor
{
	HierarchyPanel::HierarchyPanel(std::shared_ptr<df::Scene> scene, SelectionContext* selection,
		CommandHistory* history)
		: m_scene(std::move(scene))
		, m_selection(selection)
		, m_history(history)
	{
		m_traversalCache.reserve(256);
	}

	void HierarchyPanel::setContext(std::shared_ptr<df::Scene> scene, SelectionContext* selection,
		CommandHistory* history)
	{
		m_scene = std::move(scene);
		m_selection = selection;
		m_history = history;
		m_traversalCache.clear();
		m_lastClickedEntity = df::Entity{};
	}

	void HierarchyPanel::setScene(std::shared_ptr<df::Scene> scene)
	{
		m_scene = std::move(scene);
		if (m_selection)
		{
			m_selection->clear();
		}
		m_traversalCache.clear();
		m_lastClickedEntity = df::Entity{};
	}

	void HierarchyPanel::onImGuiRender(bool* p_open)
	{
		ImGui::Begin(ui::PanelNames::Scene, p_open);

		if (!m_scene)
		{
			ImGui::TextDisabled("No active scene loaded.");
			ImGui::End();
			return;
		}

		if (m_selection)
		{
			m_selection->removeInvalidEntities();
		}

		// Keyboard shortcut: Ctrl+G grouping
		if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
		{
			if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_G, false))
			{
				groupSelectedEntities();
			}
		}

		// Top Action Bar
		if (ImGui::Button("+ Add Node"))
		{
			m_showAddNodeModal = true;
			m_addNodeFilter[0] = '\0';
		}
		ImGui::SameLine();
		if (ImGui::Button("Instantiate Prefab"))
		{
			std::string prefabPath = FileDialogs::openFile("DarkFire Prefab (*.prefab)\0*.prefab\0\0");
			if (!prefabPath.empty())
			{
				auto ent = m_scene->createEntity(generateUniqueName("Prefab Instance"));
				auto& pComp = ent.addComponent<df::PrefabInstanceComponent>();
				pComp.prefabGuid = ent.getUUID().value();
				pComp.prefabPath = prefabPath;
				if (m_history)
				{
					m_history->execute(std::make_unique<CreateEntityCommand>(m_scene.get(), ent));
				}
				if (m_selection)
				{
					m_selection->select(ent, false);
				}
			}
		}

		// Search Filter
		ImGui::SetNextItemWidth(-1.0f);
		ImGui::InputTextWithHint("##Search", "Filter nodes...", m_searchFilter, sizeof(m_searchFilter));
		ImGui::Separator();

		drawAddNodeModal();

		// Context menu on empty space
		if (ImGui::BeginPopupContextWindow("HierarchyContextMenu",
				ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems))
		{
			drawPanelContextMenu();
			ImGui::EndPopup();
		}

		// Handle drag-and-drop of assets onto empty hierarchy space
		handlePanelDragDrop();

		// Cache entity traversal to avoid per-frame allocations and support range selection
		m_traversalCache.clear();

		// Iterate root entities
		auto view = m_scene->view<df::IdentityComponent, df::HierarchyComponent>();
		for (auto handle : view)
		{
			const auto& hier = view.get<df::HierarchyComponent>(handle);
			if (hier.parent == entt::null || !m_scene->getRegistry().valid(hier.parent))
			{
				drawEntityNode(df::Entity(handle, m_scene.get()));
			}
		}

		// Click on empty space clears selection
		if (ImGui::IsMouseClicked(0) && ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered())
		{
			if (m_selection && !ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyShift)
			{
				m_selection->clear();
				m_lastClickedEntity = df::Entity{};
			}
		}

		ImGui::End();
	}

	void HierarchyPanel::drawEntityNode(df::Entity entity)
	{
		if (!entity.isValid())
		{
			return;
		}

		const auto& name = entity.getName();

		// Filter
		if (m_searchFilter[0] != '\0')
		{
			std::string lowerName = name;
			std::string lowerFilter = m_searchFilter;
			std::transform(lowerName.begin(), lowerName.end(), lowerName.begin(), ::tolower);
			std::transform(lowerFilter.begin(), lowerFilter.end(), lowerFilter.begin(), ::tolower);
			if (lowerName.find(lowerFilter) == std::string::npos)
			{
				return;
			}
		}

		// Append to cached tree order traversal for Shift-range selection
		m_traversalCache.push_back(entity);

		auto children = entity.getChildren();
		bool hasChildren = !children.empty();

		bool isSelected = m_selection && m_selection->isSelected(entity);
		ImGuiTreeNodeFlags flags = (isSelected ? ImGuiTreeNodeFlags_Selected : 0);
		flags |= ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
		if (!hasChildren)
		{
			flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
		}

		bool isPrefab =
			entity.hasComponent<df::PrefabInstanceComponent>() || entity.hasComponent<df::PrefabComponent>();
		if (isPrefab)
		{
			// Unity/Unreal Prefab Cyan-Blue (#4CC2FF)
			ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.3f, 0.76f, 1.0f, 1.0f));
		}

		bool isVisible = m_selection ? m_selection->isVisible(entity) : true;
		bool isLocked = m_selection ? m_selection->isLocked(entity) : false;

		if (!isVisible)
		{
			ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.5f, 0.5f, 0.5f, 0.6f));
		}

		bool opened = ImGui::TreeNodeEx((void*)(uint64_t)entity.getUUID().value(), flags, "%s", name.c_str());

		if (!isVisible)
		{
			ImGui::PopStyleColor();
		}
		if (isPrefab)
		{
			ImGui::PopStyleColor();
		}

		drawEntityRowControls(entity, isVisible, isLocked);

		// Multi-selection with Shift/Ctrl
		if (ImGui::IsItemClicked())
		{
			handleEntityClick(entity);
		}

		// Context Menu
		if (ImGui::BeginPopupContextItem())
		{
			drawContextMenu(entity);
			ImGui::EndPopup();
		}

		// Drag & Drop Source
		if (ImGui::BeginDragDropSource())
		{
			entt::entity handle = entity.getHandle();
			ImGui::SetDragDropPayload("DARKFIRE_ENTITY", &handle, sizeof(entt::entity));
			ImGui::Text("Reparent %s", name.c_str());
			ImGui::EndDragDropSource();
		}

		// Drag & Drop Targets (Entity reparenting and typed assets)
		handleEntityDragDrop(entity);

		// Draw children
		if (opened && hasChildren)
		{
			for (auto child : children)
			{
				drawEntityNode(child);
			}
			ImGui::TreePop();
		}
	}

	// Visibility and lock toggles plus the type badge, right-aligned when the row is wide enough.
	void HierarchyPanel::drawEntityRowControls(df::Entity entity, bool isVisible, bool isLocked)
	{
		const char* typeName = getEntityTypeName(entity);
		float typeWidth = ImGui::CalcTextSize(typeName).x + 16.0f;
		float totalRightWidth = typeWidth + 60.0f;
		float availX = ImGui::GetContentRegionAvail().x;
		if (availX > totalRightWidth)
		{
			ImGui::SameLine(ImGui::GetWindowWidth() - totalRightWidth - 15.0f);
			ImGui::PushID(static_cast<int>(entity.getUUID().value() & 0xFFFFFFFF));

			// Visibility icon button
			if (ImGui::SmallButton(isVisible ? "V" : "H"))
			{
				if (m_selection)
				{
					m_selection->setVisible(entity, !isVisible);
				}
			}
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip(isVisible ? "Visible (Click to hide)" : "Hidden (Click to show)");
			}

			// Lock icon button
			ImGui::SameLine();
			if (isLocked) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.75f, 0.2f, 1.0f));
			if (ImGui::SmallButton(isLocked ? "L" : "U"))
			{
				if (m_selection)
				{
					m_selection->setLocked(entity, !isLocked);
				}
			}
			if (isLocked) ImGui::PopStyleColor();
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip(isLocked ? "Locked (Click to unlock)" : "Unlocked (Click to lock)");
			}

			// Type Badge
			ImGui::SameLine();
			ImGui::TextDisabled("[%s]", typeName);
			ImGui::PopID();
		}
	}

	// Shift extends the selection over the tree order from the last clicked entity, Ctrl toggles, a plain click
	// selects only this entity.
	void HierarchyPanel::handleEntityClick(df::Entity entity)
	{
		bool ctrlHeld = ImGui::GetIO().KeyCtrl;
		bool shiftHeld = ImGui::GetIO().KeyShift;

		if (shiftHeld && m_lastClickedEntity.isValid() && m_selection)
		{
			auto it1 = std::find(m_traversalCache.begin(), m_traversalCache.end(), m_lastClickedEntity);
			auto it2 = std::find(m_traversalCache.begin(), m_traversalCache.end(), entity);
			if (it1 != m_traversalCache.end() && it2 != m_traversalCache.end())
			{
				size_t idx1 = std::distance(m_traversalCache.begin(), it1);
				size_t idx2 = std::distance(m_traversalCache.begin(), it2);
				if (idx1 > idx2) std::swap(idx1, idx2);
				std::vector<df::Entity> range(m_traversalCache.begin() + idx1, m_traversalCache.begin() + idx2 + 1);
				m_selection->selectRange(range);
			}
		}
		else if (ctrlHeld)
		{
			if (m_selection)
			{
				m_selection->toggleSelection(entity);
				m_lastClickedEntity = entity;
			}
		}
		else
		{
			if (m_selection)
			{
				m_selection->select(entity, false);
				m_lastClickedEntity = entity;
			}
		}
	}

	const char* HierarchyPanel::getEntityTypeName(df::Entity entity)
	{
		if (entity.hasComponent<df::PrefabInstanceComponent>() || entity.hasComponent<df::PrefabComponent>())
			return "Prefab";
		if (entity.hasComponent<df::MeshRendererComponent>()) return "Mesh";
		if (entity.hasComponent<df::LightComponent>()) return "Light";
		if (entity.hasComponent<df::CameraComponent>()) return "Camera";
		if (entity.hasComponent<df::TerrainComponent>()) return "Terrain";
		if (entity.hasComponent<df::WaterComponent>()) return "Water";
		if (entity.hasComponent<df::FoliageComponent>()) return "Foliage";
		if (entity.hasComponent<df::AudioSourceComponent>()) return "Audio";
		if (entity.hasComponent<df::AudioListenerComponent>()) return "Listener";
		if (entity.hasComponent<df::HUDTelemetryComponent>()) return "HUD";
		if (entity.hasComponent<df::EnvironmentComponent>()) return "World";
		if (entity.hasComponent<df::PostProcessingComponent>()) return "PostProcess";
		if (entity.hasComponent<df::ParticleEmitterComponent>()) return "Particles";
		if (entity.hasComponent<df::RigidbodyComponent>()) return "Physics";
		return "Actor";
	}
}
