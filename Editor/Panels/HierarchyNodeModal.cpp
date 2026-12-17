#include "Editor/Panels/HierarchyPanel.h"
#include "Editor/Commands/EntityCommands.h"
#include "Engine/Core/Scene/Components.h"
#include <imgui.h>
#include <algorithm>

namespace Editor
{
	void HierarchyPanel::drawAddNodeModal()
	{
		if (m_showAddNodeModal)
		{
			ImGui::OpenPopup("Create New Node");
		}

		if (ImGui::BeginPopupModal("Create New Node", &m_showAddNodeModal, ImGuiWindowFlags_AlwaysAutoResize))
		{
			ImGui::Text("Select a node type to create:");
			ImGui::SetNextItemWidth(350.0f);
			ImGui::InputTextWithHint("##FilterNodes", "Search node types...", m_addNodeFilter, sizeof(m_addNodeFilter));
			ImGui::Separator();

			struct NodeOption
			{
				const char* name;
				const char* category;
				const char* desc;
			};

			static const NodeOption kOptions[] = {{"Node3D", "3D", "Empty 3D spatial node with transform"},
				{"MeshInstance3D (Cube)", "3D", "Cube mesh renderer with material"},
				{"MeshInstance3D (Sphere)", "3D", "Sphere mesh renderer with material"},
				{"MeshInstance3D (Plane)", "3D", "Ground plane mesh renderer"},
				{"Camera3D", "3D", "Perspective 3D camera"},
				{"DirectionalLight3D", "Lighting", "Sun/Directional light"},
				{"PointLight3D", "Lighting", "Omni-directional point light"},
				{"SpotLight3D", "Lighting", "Cone spot light"},
				{"RigidBody3D", "Physics", "Physics rigid body with gravity & restitution"},
				{"BoxCollider3D", "Physics", "Box collision shape"},
				{"SphereCollider3D", "Physics", "Sphere collision shape"},
				{"ScriptableNode3D", "Scripting", "Node with game script component"},
				{"Procedural Island Terrain", "Nature", "Procedural island heightfield terrain"},
				{"Ocean / Water Body", "Nature", "Dynamic FFT / Gerstner water plane"},
				{"Instanced Grass Field", "Nature", "Instanced foliage grass blades"},
				{"3D Audio Source", "Audio", "Spatialized 3D audio emitter"}};

			ImGui::BeginChild("NodeListChild", ImVec2(350.0f, 220.0f), true);
			std::string filterStr = m_addNodeFilter;
			std::transform(filterStr.begin(), filterStr.end(), filterStr.begin(), ::tolower);

			bool createTriggered = false;
			for (int i = 0; i < static_cast<int>(std::size(kOptions)); ++i)
			{
				std::string optName = kOptions[i].name;
				std::string optLower = optName;
				std::transform(optLower.begin(), optLower.end(), optLower.begin(), ::tolower);

				if (!filterStr.empty() && optLower.find(filterStr) == std::string::npos)
				{
					continue;
				}

				bool isSel = (m_selectedNodeType == i);
				if (ImGui::Selectable(kOptions[i].name, isSel))
				{
					m_selectedNodeType = i;
				}
				if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0))
				{
					m_selectedNodeType = i;
					createTriggered = true;
				}
			}
			ImGui::EndChild();

			ImGui::TextDisabled("%s", kOptions[m_selectedNodeType].desc);
			ImGui::Separator();

			if (ImGui::Button("Create", ImVec2(120, 0)) || createTriggered)
			{
				auto parentEnt = getSelectedEntity();
				Core::Entity newEnt;

				switch (m_selectedNodeType)
				{
					case 0: // Node3D
						newEnt = m_scene->createEntity("Node3D");
						break;
					case 1: // Cube
						newEnt = m_scene->createEntity("Cube");
						{
							auto& m = newEnt.addComponent<Core::MeshRendererComponent>();
							m.meshPath = "builtin:cube";
							m.materialPath = "/engine/Content/Default.mat";
							auto& c = newEnt.addComponent<Core::ColliderComponent>();
							c.shape = Core::ColliderShape::Box;
							c.size = Core::Vector3(1.0f, 1.0f, 1.0f);
						}
						break;
					case 2: // Sphere
						newEnt = m_scene->createEntity("Sphere");
						{
							auto& m = newEnt.addComponent<Core::MeshRendererComponent>();
							m.meshPath = "builtin:sphere";
							m.materialPath = "/engine/Content/Default.mat";
							auto& c = newEnt.addComponent<Core::ColliderComponent>();
							c.shape = Core::ColliderShape::Sphere;
							c.radius = 0.5f;
						}
						break;
					case 3: // Plane
						newEnt = m_scene->createEntity("Plane");
						{
							auto& m = newEnt.addComponent<Core::MeshRendererComponent>();
							m.meshPath = "builtin:plane";
							m.materialPath = "/engine/Content/Default.mat";
							newEnt.getComponent<Core::TransformComponent>().scale = Core::Vector3(10.0f, 1.0f, 10.0f);
						}
						break;
					case 4: // Camera3D
						newEnt = m_scene->createEntity("Camera3D");
						newEnt.addComponent<Core::CameraComponent>();
						break;
					case 5: // DirectionalLight3D
						newEnt = m_scene->createEntity("DirectionalLight3D");
						{
							auto& l = newEnt.addComponent<Core::LightComponent>();
							l.type = Core::LightType::Directional;
						}
						break;
					case 6: // PointLight3D
						newEnt = m_scene->createEntity("PointLight3D");
						{
							auto& l = newEnt.addComponent<Core::LightComponent>();
							l.type = Core::LightType::Point;
						}
						break;
					case 7: // SpotLight3D
						newEnt = m_scene->createEntity("SpotLight3D");
						{
							auto& l = newEnt.addComponent<Core::LightComponent>();
							l.type = Core::LightType::Spot;
						}
						break;
					case 8: // RigidBody3D
						newEnt = m_scene->createEntity("RigidBody3D");
						newEnt.addComponent<Core::RigidbodyComponent>();
						break;
					case 9: // BoxCollider3D
						newEnt = m_scene->createEntity("BoxCollider3D");
						{
							auto& c = newEnt.addComponent<Core::ColliderComponent>();
							c.shape = Core::ColliderShape::Box;
						}
						break;
					case 10: // SphereCollider3D
						newEnt = m_scene->createEntity("SphereCollider3D");
						{
							auto& c = newEnt.addComponent<Core::ColliderComponent>();
							c.shape = Core::ColliderShape::Sphere;
						}
						break;
					case 11: // ScriptableNode3D
						newEnt = m_scene->createEntity("ScriptNode");
						newEnt.addComponent<Core::ScriptsComponent>();
						break;
					case 12: // Procedural Island Terrain
						newEnt = m_scene->createEntity("IslandTerrain");
						newEnt.addComponent<Core::TerrainComponent>();
						break;
					case 13: // Ocean / Water Body
						newEnt = m_scene->createEntity("OceanWater");
						newEnt.addComponent<Core::WaterComponent>();
						break;
					case 14: // Instanced Grass Field
						newEnt = m_scene->createEntity("GrassField");
						newEnt.addComponent<Core::FoliageComponent>();
						break;
					case 15: // 3D Audio Source
						newEnt = m_scene->createEntity("AudioSource3D");
						newEnt.addComponent<Core::AudioSourceComponent>();
						break;
					default:
						newEnt = m_scene->createEntity("Node3D");
						break;
				}

				if (parentEnt.isValid())
				{
					newEnt.setParent(parentEnt);
				}

				if (m_history)
				{
					m_history->execute(std::make_unique<CreateEntityCommand>(m_scene.get(), newEnt));
				}

				if (m_selection)
				{
					m_selection->select(newEnt, false);
				}

				m_showAddNodeModal = false;
				ImGui::CloseCurrentPopup();
			}

			ImGui::SameLine();
			if (ImGui::Button("Cancel", ImVec2(120, 0)))
			{
				m_showAddNodeModal = false;
				ImGui::CloseCurrentPopup();
			}

			ImGui::EndPopup();
		}
	}
}
