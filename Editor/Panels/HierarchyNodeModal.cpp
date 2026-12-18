#include "Editor/Panels/HierarchyPanel.h"
#include "Editor/Commands/EntityCommands.h"
#include "Engine/Core/Scene/Components.h"
#include <imgui.h>
#include <algorithm>

namespace df::editor
{
	namespace
	{
		struct NodeOption
		{
			const char* name;
			const char* category;
			const char* desc;
		};

		const NodeOption kOptions[] = {{"Node3D", "3D", "Empty 3D spatial node with transform"},
			{"MeshInstance3D (Cube)", "3D", "Cube mesh renderer with material"},
			{"MeshInstance3D (Sphere)", "3D", "Sphere mesh renderer with material"},
			{"MeshInstance3D (Plane)", "3D", "Ground plane mesh renderer"}, {"Camera3D", "3D", "Perspective 3D camera"},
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

		// Creates the entity for one entry of kOptions, with the components that node type implies.
		df::Entity createNodeOfType(df::Scene& scene, int nodeType)
		{
			df::Entity newEnt;
			switch (nodeType)
			{
				case 0: // Node3D
					newEnt = scene.createEntity("Node3D");
					break;
				case 1: // Cube
					newEnt = scene.createEntity("Cube");
					{
						auto& m = newEnt.addComponent<df::MeshRendererComponent>();
						m.meshPath = "builtin:cube";
						m.materialPath = "/engine/Content/Default.mat";
						auto& c = newEnt.addComponent<df::ColliderComponent>();
						c.shape = df::ColliderShape::Box;
						c.size = df::Vector3(1.0f, 1.0f, 1.0f);
					}
					break;
				case 2: // Sphere
					newEnt = scene.createEntity("Sphere");
					{
						auto& m = newEnt.addComponent<df::MeshRendererComponent>();
						m.meshPath = "builtin:sphere";
						m.materialPath = "/engine/Content/Default.mat";
						auto& c = newEnt.addComponent<df::ColliderComponent>();
						c.shape = df::ColliderShape::Sphere;
						c.radius = 0.5f;
					}
					break;
				case 3: // Plane
					newEnt = scene.createEntity("Plane");
					{
						auto& m = newEnt.addComponent<df::MeshRendererComponent>();
						m.meshPath = "builtin:plane";
						m.materialPath = "/engine/Content/Default.mat";
						newEnt.getComponent<df::TransformComponent>().scale = df::Vector3(10.0f, 1.0f, 10.0f);
					}
					break;
				case 4: // Camera3D
					newEnt = scene.createEntity("Camera3D");
					newEnt.addComponent<df::CameraComponent>();
					break;
				case 5: // DirectionalLight3D
					newEnt = scene.createEntity("DirectionalLight3D");
					{
						auto& l = newEnt.addComponent<df::LightComponent>();
						l.type = df::LightType::Directional;
					}
					break;
				case 6: // PointLight3D
					newEnt = scene.createEntity("PointLight3D");
					{
						auto& l = newEnt.addComponent<df::LightComponent>();
						l.type = df::LightType::Point;
					}
					break;
				case 7: // SpotLight3D
					newEnt = scene.createEntity("SpotLight3D");
					{
						auto& l = newEnt.addComponent<df::LightComponent>();
						l.type = df::LightType::Spot;
					}
					break;
				case 8: // RigidBody3D
					newEnt = scene.createEntity("RigidBody3D");
					newEnt.addComponent<df::RigidbodyComponent>();
					break;
				case 9: // BoxCollider3D
					newEnt = scene.createEntity("BoxCollider3D");
					{
						auto& c = newEnt.addComponent<df::ColliderComponent>();
						c.shape = df::ColliderShape::Box;
					}
					break;
				case 10: // SphereCollider3D
					newEnt = scene.createEntity("SphereCollider3D");
					{
						auto& c = newEnt.addComponent<df::ColliderComponent>();
						c.shape = df::ColliderShape::Sphere;
					}
					break;
				case 11: // ScriptableNode3D
					newEnt = scene.createEntity("ScriptNode");
					newEnt.addComponent<df::ScriptsComponent>();
					break;
				case 12: // Procedural Island Terrain
					newEnt = scene.createEntity("IslandTerrain");
					newEnt.addComponent<df::TerrainComponent>();
					break;
				case 13: // Ocean / Water Body
					newEnt = scene.createEntity("OceanWater");
					newEnt.addComponent<df::WaterComponent>();
					break;
				case 14: // Instanced Grass Field
					newEnt = scene.createEntity("GrassField");
					newEnt.addComponent<df::FoliageComponent>();
					break;
				case 15: // 3D Audio Source
					newEnt = scene.createEntity("AudioSource3D");
					newEnt.addComponent<df::AudioSourceComponent>();
					break;
				default:
					newEnt = scene.createEntity("Node3D");
					break;
			}
			return newEnt;
		}
	}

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

			const bool createTriggered = drawNodeTypeList();

			ImGui::TextDisabled("%s", kOptions[m_selectedNodeType].desc);
			ImGui::Separator();

			if (ImGui::Button("Create", ImVec2(120, 0)) || createTriggered)
			{
				auto parentEnt = getSelectedEntity();
				df::Entity newEnt = createNodeOfType(*m_scene, m_selectedNodeType);

				if (parentEnt.isValid())
				{
					newEnt.setParent(parentEnt);
				}

				registerNewEntity(newEnt);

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

	// The filtered node-type list; returns true when an entry was double-clicked.
	bool HierarchyPanel::drawNodeTypeList()
	{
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
		return createTriggered;
	}
}
