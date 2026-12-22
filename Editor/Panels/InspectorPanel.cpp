#include "Editor/Panels/InspectorPanel.h"
#include "Editor/Commands/EntityCommands.h"
#include "Editor/UI/DockLayout.h"
#include "Editor/FileDialogs.h"
#include "Editor/Inspector/FieldDrawers.h"
#include "Editor/UI/AssetDragDropValidator.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Scene/NestedPrefabSystem.h"
#include "Engine/Core/Reflection/Reflection.h"
#include "Engine/Scripting/ScriptRegistry.h"
#include "Engine/Scripting/ScriptableEntity.h"
#include "Engine/Renderer/Material.h"
#include "Engine/Renderer/PBRTextureImporter.h"
#include <imgui.h>
#include <string>
#include <vector>

namespace df::editor
{
	void InspectorPanel::onImGuiRender(df::Entity selectedEntity, bool* p_open)
	{
		ImGui::Begin(ui::PanelNames::Inspector, p_open);

		// Top Tab Bar
		if (ImGui::BeginTabBar("InspectorTabBar"))
		{
			if (ImGui::BeginTabItem("Inspector"))
			{
				m_selectedTab = 0;
				ImGui::EndTabItem();
			}
			if (ImGui::BeginTabItem("Environment"))
			{
				m_selectedTab = 1;
				ImGui::EndTabItem();
			}
			if (ImGui::BeginTabItem("History"))
			{
				m_selectedTab = 2;
				ImGui::EndTabItem();
			}
			ImGui::EndTabBar();
		}
		ImGui::Separator();

		if (m_selectedTab == 1)
		{
			drawEnvironmentTab();
			ImGui::End();
			return;
		}
		if (m_selectedTab == 2)
		{
			drawHistoryTab();
			ImGui::End();
			return;
		}

		if (!selectedEntity.isValid())
		{
			ImGui::TextDisabled("Select an entity to view its components.");
			ImGui::End();
			return;
		}

		drawComponents(selectedEntity);
		ImGui::End();
	}

	void InspectorPanel::drawPrefabHeader(df::Entity entity)
	{
		bool hasPrefabComp = entity.hasComponent<df::PrefabComponent>();
		bool hasPrefabInstance = entity.hasComponent<df::PrefabInstanceComponent>();
		if (!hasPrefabComp && !hasPrefabInstance) return;

		ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.15f, 0.35f, 0.55f, 0.8f));
		if (hasPrefabComp)
		{
			auto& pComp = entity.getComponent<df::PrefabComponent>();
			size_t overrideCount = pComp.overrides.size();
			ImGui::TextColored(ImVec4(0.3f, 0.76f, 1.0f, 1.0f), "Prefab Instance");
			ImGui::SameLine();
			ImGui::TextDisabled("(%zu overrides)", overrideCount);

			if (overrideCount > 0)
			{
				if (ImGui::SmallButton("Revert All Overrides"))
				{
					pComp.overrides.clear();
					df::NestedPrefabSystem::applyOverrides(*entity.getScene(), entity, pComp.overrides);
				}
				ImGui::SameLine();
				if (ImGui::SmallButton("Apply to Base Prefab"))
				{
					df::NestedPrefabSystem::propagatePrefabChanges(*entity.getScene(), pComp.prefabGuid);
				}
			}
			ImGui::SameLine();
			if (ImGui::SmallButton("Unpack")) entity.removeComponent<df::PrefabComponent>();
		}
		else if (hasPrefabInstance)
		{
			auto& pComp = entity.getComponent<df::PrefabInstanceComponent>();
			ImGui::TextColored(ImVec4(0.3f, 0.76f, 1.0f, 1.0f), "Prefab Instance: %s", pComp.prefabPath.c_str());
			ImGui::SameLine();
			if (ImGui::SmallButton("Unpack")) entity.removeComponent<df::PrefabInstanceComponent>();
		}
		ImGui::PopStyleColor();
		ImGui::Separator();
	}

	void InspectorPanel::drawComponents(df::Entity entity)
	{
		drawPrefabHeader(entity);

		drawIdentityFields(entity);

		const ImGuiTreeNodeFlags treeNodeFlags = ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_Framed |
												 ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_AllowOverlap |
												 ImGuiTreeNodeFlags_FramePadding;

		df::PrefabComponent* prefabComp =
			entity.hasComponent<df::PrefabComponent>() ? &entity.getComponent<df::PrefabComponent>() : nullptr;

		drawTransformSection(entity, prefabComp, treeNodeFlags);
		const df::UUID overrideKey = prefabComp ? prefabComp->overrideKeyFor(entity.getUUID()) : entity.getUUID();

		// 3. Dynamic Reflection-Driven Components
		std::string compToRemove;
		const auto& registeredComps = df::ComponentRegistry::get().getAll();

		for (const auto& desc : registeredComps)
		{
			if (!desc.isAuthored) continue;
			if (desc.name == "IdentityComponent" || desc.name == "TransformComponent") continue;
			if (!desc.hasComponent(*entity.getScene(), entity.getHandle())) continue;

			bool hasCompOverride = false;
			if (prefabComp)
			{
				for (const auto& field : desc.fields)
				{
					if (prefabComp->overrides.hasOverride(overrideKey, desc.name, field.name))
					{
						hasCompOverride = true;
						break;
					}
				}
			}

			std::string displayName = formatDisplayName(desc.name);
			if (hasCompOverride)
			{
				displayName += " [Override]";
				ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.4f, 0.8f, 1.0f, 1.0f));
			}

			ImGui::PushID(desc.name.c_str());
			bool open = ImGui::TreeNodeEx((void*)(uintptr_t)desc.typeId, treeNodeFlags, "%s", displayName.c_str());
			if (hasCompOverride) ImGui::PopStyleColor();

			if (ImGui::BeginPopupContextItem())
			{
				if (hasCompOverride && ImGui::MenuItem("Revert Component Overrides"))
				{
					for (const auto& field : desc.fields)
						prefabComp->overrides.removeOverride(overrideKey, desc.name, field.name);
				}
				if (ImGui::MenuItem("Remove Component")) compToRemove = desc.name;
				ImGui::EndPopup();
			}

			if (open)
			{
				if (desc.name == "ScriptsComponent")
				{
					drawScriptsComponent(entity);
				}
				else
				{
					drawReflectedComponentFields(entity, desc);
				}
				ImGui::TreePop();
			}
			ImGui::PopID();
		}

		if (!compToRemove.empty())
		{
			if (const auto* toRemove = df::ComponentRegistry::get().findByName(compToRemove))
			{
				toRemove->removeComponent(*entity.getScene(), entity.getHandle());
			}
		}

		// 4. Dynamic "Add Component" Menu (Auto-populated from reflection registry)
		ImGui::Spacing();
		if (ImGui::Button("Add Component...", ImVec2{ImGui::GetContentRegionAvail().x, 0.0f}))
			ImGui::OpenPopup("AddComponentPopup");

		if (ImGui::BeginPopup("AddComponentPopup"))
		{
			for (const auto& desc : registeredComps)
			{
				if (!desc.isAuthored) continue;
				if (desc.name == "IdentityComponent" || desc.name == "TransformComponent") continue;
				if (!desc.hasComponent(*entity.getScene(), entity.getHandle()))
				{
					std::string itemLabel = formatDisplayName(desc.name);
					if (ImGui::MenuItem(itemLabel.c_str()))
					{
						desc.addDefaultComponent(*entity.getScene(), entity.getHandle());
						ImGui::CloseCurrentPopup();
					}
				}
			}
			ImGui::EndPopup();
		}
	}

	void InspectorPanel::drawIdentityFields(df::Entity entity)
	{
		// 1. Identity Component
		auto& id = entity.getComponent<df::IdentityComponent>();
		char buffer[256]{};
		strncpy_s(buffer, id.name.c_str(), sizeof(buffer) - 1);
		if (ImGui::InputText("##Name", buffer, sizeof(buffer))) id.name = buffer;
		ImGui::SameLine();
		ImGui::TextDisabled("ID: %llu", id.id.value());

		char tagBuffer[64]{};
		strncpy_s(tagBuffer, id.tag.c_str(), sizeof(tagBuffer) - 1);
		if (ImGui::InputText("Tag", tagBuffer, sizeof(tagBuffer))) id.tag = tagBuffer;
		ImGui::Separator();
	}

	void InspectorPanel::drawTransformSection(df::Entity entity, df::PrefabComponent* prefabComp, int treeNodeFlags)
	{
		// 2. Transform Component (Dedicated XYZ handles & undo/redo tracking)
		if (entity.hasComponent<df::TransformComponent>())
		{
			const df::UUID overrideKey = prefabComp ? prefabComp->overrideKeyFor(entity.getUUID()) : entity.getUUID();
			bool hasTransformOverride =
				prefabComp &&
				(prefabComp->overrides.hasOverride(overrideKey, "TransformComponent", "position") ||
					prefabComp->overrides.hasOverride(overrideKey, "TransformComponent", "rotation") ||
					prefabComp->overrides.hasOverride(overrideKey, "TransformComponent", "scale"));

			std::string transformTitle = hasTransformOverride ? "Transform [Override]" : "Transform";
			if (hasTransformOverride) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.4f, 0.8f, 1.0f, 1.0f));
			bool open = ImGui::TreeNodeEx((void*)typeid(df::TransformComponent).hash_code(), treeNodeFlags, "%s",
				transformTitle.c_str());
			if (hasTransformOverride) ImGui::PopStyleColor();

			if (ImGui::BeginPopupContextItem())
			{
				if (hasTransformOverride && ImGui::MenuItem("Revert Transform Overrides"))
				{
					prefabComp->overrides.removeOverride(overrideKey, "TransformComponent", "position");
					prefabComp->overrides.removeOverride(overrideKey, "TransformComponent", "rotation");
					prefabComp->overrides.removeOverride(overrideKey, "TransformComponent", "scale");
				}
				ImGui::EndPopup();
			}

			if (open)
			{
				auto& tc = entity.getComponent<df::TransformComponent>();
				bool activated = false;
				bool deactivated = false;
				drawVec3Control("Position", tc.position, 0.0f, 100.0f, &activated, &deactivated);
				df::Vector3 euler = tc.eulerDegrees;
				if (drawVec3Control("Rotation", euler, 0.0f, 100.0f, &activated, &deactivated))
					tc.setEulerDegrees(euler);
				drawVec3Control("Scale", tc.scale, 1.0f, 100.0f, &activated, &deactivated, true, m_uniformScale);
				ImGui::Checkbox("Uniform Scale (🔗)", &m_uniformScale);

				if (activated && !m_isDraggingTransform)
				{
					m_dragInitialTransform = tc;
					m_isDraggingTransform = true;
				}
				if (deactivated)
				{
					if (m_history)
					{
						m_history->execute(std::make_unique<ModifyTransformCommand>(entity.getScene(), entity.getUUID(),
							m_dragInitialTransform, tc, false));
					}
					m_isDraggingTransform = false;
				}
				ImGui::TreePop();
			}
		}
	}

	void InspectorPanel::drawReflectedComponentFields(df::Entity entity, const df::ComponentDesc& desc)
	{
		void* compData = desc.getComponentRaw ? desc.getComponentRaw(*entity.getScene(), entity.getHandle()) : nullptr;
		if (compData)
		{
			for (const auto& field : desc.fields) drawField(field, compData);

			// Component-specific editor helpers with AssetDragDropValidator
			if (desc.name == "MeshRendererComponent")
			{
				auto* mr = static_cast<df::MeshRendererComponent*>(compData);
				ImGui::TextDisabled("Primitives:");
				ImGui::SameLine();
				if (ImGui::SmallButton("Cube")) mr->meshPath = "builtin:cube";
				ImGui::SameLine();
				if (ImGui::SmallButton("Sphere")) mr->meshPath = "builtin:sphere";
				ImGui::SameLine();
				if (ImGui::SmallButton("Plane")) mr->meshPath = "builtin:plane";

				// Typed asset drop targets for Mesh and Material
				df::AssetGuid dropGuid;
				std::string dropPath;
				if (AssetDragDropValidator::acceptDrop(df::AssetType::Mesh, dropGuid, dropPath))
					mr->meshPath = dropPath;
				if (AssetDragDropValidator::acceptDrop(df::AssetType::Material, dropGuid, dropPath))
					mr->materialPath = dropPath;

				ImGui::Spacing();
				if (ImGui::Button("Import PBR Texture Folder (Substance)..."))
				{
					std::string folder = FileDialogs::selectFolder();
					if (!folder.empty())
					{
						std::string matPath = folder + "/Material.mat";
						auto mat = df::renderer::PBRTextureImporter::importFromDirectory(folder, matPath, true);
						if (mat) mr->materialPath = matPath;
					}
				}
			}
			else if (desc.name == "TerrainComponent")
			{
				auto* terrain = static_cast<df::TerrainComponent*>(compData);
				ImGui::Spacing();
				if (ImGui::Button("Randomize Island Seed")) terrain->seed = static_cast<uint32_t>(rand() % 99999 + 1);
			}
			else if (desc.name == "AudioSourceComponent")
			{
				auto* audio = static_cast<df::AudioSourceComponent*>(compData);
				ImGui::Spacing();
				ImGui::TextDisabled("Builtin Presets:");
				ImGui::SameLine();
				if (ImGui::SmallButton("Ocean Waves")) audio->clipPath = "builtin:ocean_waves";
				ImGui::SameLine();
				if (ImGui::SmallButton("Wind Gusts")) audio->clipPath = "builtin:wind";

				// Typed asset drop target for Audio
				df::AssetGuid dropGuid;
				std::string dropPath;
				if (AssetDragDropValidator::acceptDrop(df::AssetType::Audio, dropGuid, dropPath))
					audio->clipPath = dropPath;
			}
		}
	}
}
