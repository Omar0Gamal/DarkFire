#include "Editor/Panels/InspectorPanel.h"
#include "Editor/Commands/EntityCommands.h"
#include "Editor/UI/DockLayout.h"
#include "Editor/FileDialogs.h"
#include "Editor/Inspector/FieldDrawers.h"
#include "Editor/UI/AssetDragDropValidator.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Scene/NestedPrefabSystem.h"
#include "Engine/Core/Reflection/Reflection.h"
#include "Engine/Core/Scripting/ScriptRegistry.h"
#include "Engine/Core/Scripting/ScriptableEntity.h"
#include "Engine/Renderer/Material.h"
#include "Engine/Renderer/PBRTextureImporter.h"
#include <imgui.h>
#include <string>
#include <vector>

namespace Editor
{
	void InspectorPanel::onImGuiRender(Core::Entity selectedEntity, bool* p_open)
	{
		ImGui::Begin(UI::PanelNames::Inspector, p_open);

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

	void InspectorPanel::drawPrefabHeader(Core::Entity entity)
	{
		bool hasPrefabComp = entity.hasComponent<Core::PrefabComponent>();
		bool hasPrefabInstance = entity.hasComponent<Core::PrefabInstanceComponent>();
		if (!hasPrefabComp && !hasPrefabInstance) return;

		ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.15f, 0.35f, 0.55f, 0.8f));
		if (hasPrefabComp)
		{
			auto& pComp = entity.getComponent<Core::PrefabComponent>();
			size_t overrideCount = pComp.overrides.size();
			ImGui::TextColored(ImVec4(0.3f, 0.76f, 1.0f, 1.0f), "Prefab Instance");
			ImGui::SameLine();
			ImGui::TextDisabled("(%zu overrides)", overrideCount);

			if (overrideCount > 0)
			{
				if (ImGui::SmallButton("Revert All Overrides"))
				{
					pComp.overrides.clear();
					Core::NestedPrefabSystem::applyOverrides(*entity.getScene(), entity, pComp.overrides);
				}
				ImGui::SameLine();
				if (ImGui::SmallButton("Apply to Base Prefab"))
				{
					Core::NestedPrefabSystem::propagatePrefabChanges(*entity.getScene(), pComp.prefabGuid);
				}
			}
			ImGui::SameLine();
			if (ImGui::SmallButton("Unpack")) entity.removeComponent<Core::PrefabComponent>();
		}
		else if (hasPrefabInstance)
		{
			auto& pComp = entity.getComponent<Core::PrefabInstanceComponent>();
			ImGui::TextColored(ImVec4(0.3f, 0.76f, 1.0f, 1.0f), "Prefab Instance: %s", pComp.prefabPath.c_str());
			ImGui::SameLine();
			if (ImGui::SmallButton("Unpack")) entity.removeComponent<Core::PrefabInstanceComponent>();
		}
		ImGui::PopStyleColor();
		ImGui::Separator();
	}

	void InspectorPanel::drawComponents(Core::Entity entity)
	{
		drawPrefabHeader(entity);

		// 1. Identity Component
		auto& id = entity.getComponent<Core::IdentityComponent>();
		char buffer[256]{};
		strncpy_s(buffer, id.name.c_str(), sizeof(buffer) - 1);
		if (ImGui::InputText("##Name", buffer, sizeof(buffer))) id.name = buffer;
		ImGui::SameLine();
		ImGui::TextDisabled("ID: %llu", id.id.value());

		char tagBuffer[64]{};
		strncpy_s(tagBuffer, id.tag.c_str(), sizeof(tagBuffer) - 1);
		if (ImGui::InputText("Tag", tagBuffer, sizeof(tagBuffer))) id.tag = tagBuffer;
		ImGui::Separator();

		const ImGuiTreeNodeFlags treeNodeFlags = ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_Framed |
												 ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_AllowOverlap |
												 ImGuiTreeNodeFlags_FramePadding;

		Core::PrefabComponent* prefabComp =
			entity.hasComponent<Core::PrefabComponent>() ? &entity.getComponent<Core::PrefabComponent>() : nullptr;

		// 2. Transform Component (Dedicated XYZ handles & undo/redo tracking)
		if (entity.hasComponent<Core::TransformComponent>())
		{
			bool hasTransformOverride =
				prefabComp &&
				(prefabComp->overrides.hasOverride(entity.getUUID(), "TransformComponent", "position") ||
					prefabComp->overrides.hasOverride(entity.getUUID(), "TransformComponent", "rotation") ||
					prefabComp->overrides.hasOverride(entity.getUUID(), "TransformComponent", "scale"));

			std::string transformTitle = hasTransformOverride ? "Transform [Override]" : "Transform";
			if (hasTransformOverride) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.4f, 0.8f, 1.0f, 1.0f));
			bool open = ImGui::TreeNodeEx((void*)typeid(Core::TransformComponent).hash_code(), treeNodeFlags, "%s",
				transformTitle.c_str());
			if (hasTransformOverride) ImGui::PopStyleColor();

			if (ImGui::BeginPopupContextItem())
			{
				if (hasTransformOverride && ImGui::MenuItem("Revert Transform Overrides"))
				{
					prefabComp->overrides.removeOverride(entity.getUUID(), "TransformComponent", "position");
					prefabComp->overrides.removeOverride(entity.getUUID(), "TransformComponent", "rotation");
					prefabComp->overrides.removeOverride(entity.getUUID(), "TransformComponent", "scale");
				}
				ImGui::EndPopup();
			}

			if (open)
			{
				auto& tc = entity.getComponent<Core::TransformComponent>();
				bool activated = false;
				bool deactivated = false;
				DrawVec3Control("Position", tc.position, 0.0f, 100.0f, &activated, &deactivated);
				Core::Vector3 euler = tc.eulerDegrees;
				if (DrawVec3Control("Rotation", euler, 0.0f, 100.0f, &activated, &deactivated))
					tc.setEulerDegrees(euler);
				DrawVec3Control("Scale", tc.scale, 1.0f, 100.0f, &activated, &deactivated, true, m_uniformScale);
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

		// 3. Dynamic Reflection-Driven Components
		std::string compToRemove;
		const auto& registeredComps = Core::ComponentRegistry::Get().getAll();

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
					if (prefabComp->overrides.hasOverride(entity.getUUID(), desc.name, field.name))
					{
						hasCompOverride = true;
						break;
					}
				}
			}

			std::string displayName = FormatDisplayName(desc.name);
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
						prefabComp->overrides.removeOverride(entity.getUUID(), desc.name, field.name);
				}
				if (ImGui::MenuItem("Remove Component")) compToRemove = desc.name;
				ImGui::EndPopup();
			}

			if (open)
			{
				if (desc.name == "ScriptsComponent")
				{
					auto& sc = entity.getComponent<Core::ScriptsComponent>();
					if (!sc.missingScripts.empty())
					{
						ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{1.0f, 0.8f, 0.2f, 1.0f});
						for (const auto& ms : sc.missingScripts)
							ImGui::Text("! Missing Script: %s", ms.scriptName.c_str());
						ImGui::PopStyleColor();
						ImGui::Separator();
					}

					int scriptToDelete = -1;
					for (size_t i = 0; i < sc.scripts.size(); ++i)
					{
						ImGui::PushID(static_cast<int>(i));
						auto& scr = sc.scripts[i];
						ImGui::Checkbox("##Enabled", &scr.isEnabled);
						ImGui::SameLine();
						ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), "%s", scr.scriptName.c_str());
						ImGui::SameLine();
						if (ImGui::SmallButton("X")) scriptToDelete = static_cast<int>(i);

						if (!scr.instance && !scr.scriptName.empty())
						{
							scr.instance = Core::ScriptRegistry::Get().instantiate(scr.scriptName);
							if (scr.instance)
							{
								scr.instance->bind(entity, entity.getScene());
								scr.instance->onCreate();
								if (!scr.serializedFieldsJson.empty())
									scr.instance->deserializeExposedFields(scr.serializedFieldsJson);
							}
						}

						if (scr.instance)
						{
							ImGui::Indent(16.0f);
							bool changed = false;
							for (auto& prop : scr.instance->getExposedProperties())
							{
								if (!prop.dataPtr) continue;
								ImGui::PushID(prop.name.c_str());
								switch (prop.type)
								{
									case Core::ScriptPropertyType::Float:
										if (ImGui::DragFloat(prop.name.c_str(), reinterpret_cast<float*>(prop.dataPtr),
												prop.speed, prop.minVal, prop.maxVal))
											changed = true;
										break;
									case Core::ScriptPropertyType::Int:
										if (ImGui::DragInt(prop.name.c_str(), reinterpret_cast<int*>(prop.dataPtr),
												prop.speed, static_cast<int>(prop.minVal),
												static_cast<int>(prop.maxVal)))
											changed = true;
										break;
									case Core::ScriptPropertyType::Bool:
										if (ImGui::Checkbox(prop.name.c_str(), reinterpret_cast<bool*>(prop.dataPtr)))
											changed = true;
										break;
									case Core::ScriptPropertyType::Vec2:
									{
										auto* v = reinterpret_cast<Core::Vector2*>(prop.dataPtr);
										float a[2] = {v->x, v->y};
										if (ImGui::DragFloat2(prop.name.c_str(), a, prop.speed))
										{
											v->x = a[0];
											v->y = a[1];
											changed = true;
										}
										break;
									}
									case Core::ScriptPropertyType::Vec3:
									{
										auto* v = reinterpret_cast<Core::Vector3*>(prop.dataPtr);
										float a[3] = {v->x, v->y, v->z};
										if (ImGui::DragFloat3(prop.name.c_str(), a, prop.speed))
										{
											v->x = a[0];
											v->y = a[1];
											v->z = a[2];
											changed = true;
										}
										break;
									}
									case Core::ScriptPropertyType::Color:
									{
										auto* c = reinterpret_cast<Core::Color*>(prop.dataPtr);
										float col[4] = {c->R(), c->G(), c->B(), c->A()};
										if (ImGui::ColorEdit4(prop.name.c_str(), col))
										{
											*c = Core::Color(col[0], col[1], col[2], col[3]);
											changed = true;
										}
										break;
									}
									case Core::ScriptPropertyType::String:
									{
										auto* s = reinterpret_cast<std::string*>(prop.dataPtr);
										char b[256]{};
										strncpy_s(b, s->c_str(), sizeof(b) - 1);
										if (ImGui::InputText(prop.name.c_str(), b, sizeof(b)))
										{
											*s = b;
											changed = true;
										}
										break;
									}
									default:
										break;
								}
								ImGui::PopID();
							}
							if (changed)
							{
								scr.serializedFieldsJson = scr.instance->serializeExposedFields();
								scr.instance->onValidate();
							}
							ImGui::Unindent(16.0f);
						}
						ImGui::PopID();
					}

					if (scriptToDelete >= 0) sc.scripts.erase(sc.scripts.begin() + scriptToDelete);

					if (ImGui::Button("+ Add Script...")) ImGui::OpenPopup("AddScriptPopup");

					// Typed asset drag & drop target for Script files
					Core::AssetGuid scriptDropGuid;
					std::string scriptDropPath;
					if (AssetDragDropValidator::acceptDrop(Core::AssetType::Script, scriptDropGuid, scriptDropPath))
						sc.addScript(scriptDropPath);

					if (ImGui::BeginPopup("AddScriptPopup"))
					{
						const auto& registeredNames = Core::ScriptRegistry::Get().getRegisteredNames();
						if (registeredNames.empty()) ImGui::TextDisabled("No scripts registered.");
						else
						{
							for (const auto& name : registeredNames)
							{
								if (ImGui::MenuItem(name.c_str())) sc.addScript(name);
							}
						}
						ImGui::EndPopup();
					}
				}
				else
				{
					void* compData =
						desc.getComponentRaw ? desc.getComponentRaw(*entity.getScene(), entity.getHandle()) : nullptr;
					if (compData)
					{
						for (const auto& field : desc.fields) DrawField(field, compData);

						// Component-specific editor helpers with AssetDragDropValidator
						if (desc.name == "MeshRendererComponent")
						{
							auto* mr = static_cast<Core::MeshRendererComponent*>(compData);
							ImGui::TextDisabled("Primitives:");
							ImGui::SameLine();
							if (ImGui::SmallButton("Cube")) mr->meshPath = "builtin:cube";
							ImGui::SameLine();
							if (ImGui::SmallButton("Sphere")) mr->meshPath = "builtin:sphere";
							ImGui::SameLine();
							if (ImGui::SmallButton("Plane")) mr->meshPath = "builtin:plane";

							// Typed asset drop targets for Mesh and Material
							Core::AssetGuid dropGuid;
							std::string dropPath;
							if (AssetDragDropValidator::acceptDrop(Core::AssetType::Mesh, dropGuid, dropPath))
								mr->meshPath = dropPath;
							if (AssetDragDropValidator::acceptDrop(Core::AssetType::Material, dropGuid, dropPath))
								mr->materialPath = dropPath;

							ImGui::Spacing();
							if (ImGui::Button("Import PBR Texture Folder (Substance)..."))
							{
								std::string folder = FileDialogs::SelectFolder();
								if (!folder.empty())
								{
									std::string matPath = folder + "/Material.mat";
									auto mat =
										Core::Renderer::PBRTextureImporter::importFromDirectory(folder, matPath, true);
									if (mat) mr->materialPath = matPath;
								}
							}
						}
						else if (desc.name == "TerrainComponent")
						{
							auto* terrain = static_cast<Core::TerrainComponent*>(compData);
							ImGui::Spacing();
							if (ImGui::Button("Randomize Island Seed"))
								terrain->seed = static_cast<uint32_t>(rand() % 99999 + 1);
						}
						else if (desc.name == "AudioSourceComponent")
						{
							auto* audio = static_cast<Core::AudioSourceComponent*>(compData);
							ImGui::Spacing();
							ImGui::TextDisabled("Builtin Presets:");
							ImGui::SameLine();
							if (ImGui::SmallButton("Ocean Waves")) audio->clipPath = "builtin:ocean_waves";
							ImGui::SameLine();
							if (ImGui::SmallButton("Wind Gusts")) audio->clipPath = "builtin:wind";

							// Typed asset drop target for Audio
							Core::AssetGuid dropGuid;
							std::string dropPath;
							if (AssetDragDropValidator::acceptDrop(Core::AssetType::Audio, dropGuid, dropPath))
								audio->clipPath = dropPath;
						}
					}
				}
				ImGui::TreePop();
			}
			ImGui::PopID();
		}

		if (!compToRemove.empty())
		{
			if (const auto* toRemove = Core::ComponentRegistry::Get().findByName(compToRemove))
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
					std::string itemLabel = FormatDisplayName(desc.name);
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
}
