#include "Editor/Panels/HierarchyPanel.h"
#include "Editor/Clipboard.h"
#include "Editor/Commands/EntityCommands.h"
#include "Editor/FileDialogs.h"
#include "Editor/UI/AssetDragDropValidator.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Scene/NestedPrefabSystem.h"
#include <imgui.h>
#include <nlohmann/json.hpp>
#include <fstream>

namespace Editor
{
	void HierarchyPanel::groupSelectedEntities()
	{
		if (!m_selection || !m_scene || m_selection->isEmpty())
		{
			return;
		}

		const auto& selected = m_selection->getEntities();
		if (selected.empty())
		{
			return;
		}

		std::string groupName = generateUniqueName("Group");
		if (m_history)
		{
			auto cmd = std::make_unique<GroupEntitiesCommand>(m_scene.get(), selected, groupName);
			Core::Entity groupEnt = cmd->getGroupEntity();
			m_history->execute(std::move(cmd));
			if (groupEnt.isValid())
			{
				m_selection->select(groupEnt, false);
			}
		}
		else
		{
			auto groupEnt = m_scene->createEntity(groupName);
			for (auto e : selected)
			{
				if (e.isValid() && e != groupEnt)
				{
					e.setParent(groupEnt);
				}
			}
			m_selection->select(groupEnt, false);
		}
	}

	void HierarchyPanel::drawContextMenu(Core::Entity entity)
	{
		if (ImGui::MenuItem("Create Child Entity"))
		{
			auto child = m_scene->createEntity("Child");
			child.setParent(entity);
			if (m_history)
			{
				m_history->execute(std::make_unique<CreateEntityCommand>(m_scene.get(), child));
			}
			if (m_selection)
			{
				m_selection->select(child, false);
			}
		}

		if (ImGui::MenuItem("Duplicate", "Ctrl+D"))
		{
			if (m_history && m_selection)
			{
				auto duplicated = Clipboard::duplicate({entity}, m_scene.get(), *m_history);
				if (!duplicated.empty())
				{
					m_selection->select(duplicated[0], false);
				}
			}
		}

		if (m_selection && m_selection->getCount() > 1)
		{
			if (ImGui::MenuItem("Group Selection", "Ctrl+G"))
			{
				groupSelectedEntities();
			}
		}

		if (ImGui::MenuItem("Delete Entity", "Delete"))
		{
			if (m_selection)
			{
				m_selection->deselect(entity);
			}
			if (m_history)
			{
				m_history->execute(std::make_unique<DeleteEntityCommand>(m_scene.get(), entity));
			}
			else
			{
				entity.destroy();
			}
		}

		ImGui::Separator();

		if (entity.hasComponent<Core::PrefabInstanceComponent>())
		{
			if (ImGui::MenuItem("Unpack Prefab"))
			{
				entity.removeComponent<Core::PrefabInstanceComponent>();
			}
		}
		else if (entity.hasComponent<Core::PrefabComponent>())
		{
			if (ImGui::MenuItem("Unpack Prefab"))
			{
				entity.removeComponent<Core::PrefabComponent>();
			}
		}
		else
		{
			if (ImGui::MenuItem("Save as Prefab..."))
			{
				std::string savePath = FileDialogs::saveFile("DarkFire Prefab (*.prefab)\0*.prefab\0\0");
				if (!savePath.empty())
				{
					if (savePath.find(".prefab") == std::string::npos) savePath += ".prefab";
					auto& pComp = entity.addComponent<Core::PrefabInstanceComponent>();
					pComp.prefabGuid = entity.getUUID().value();
					pComp.prefabPath = savePath;

					nlohmann::ordered_json pj;
					pj["prefab_version"] = 1;
					pj["name"] = entity.getName();
					pj["guid"] = pComp.prefabGuid;
					std::ofstream out(savePath);
					if (out.is_open())
					{
						out << pj.dump(4);
					}
				}
			}
		}
	}

	void HierarchyPanel::drawPanelContextMenu()
	{
		auto registerNewEntity = [&](Core::Entity ent)
		{
			if (m_history)
			{
				m_history->execute(std::make_unique<CreateEntityCommand>(m_scene.get(), ent));
			}
			if (m_selection)
			{
				m_selection->select(ent, false);
			}
		};

		if (ImGui::MenuItem("Create Empty Entity"))
		{
			registerNewEntity(m_scene->createEntity(generateUniqueName("Empty Entity")));
		}

		if (m_selection && m_selection->getCount() > 1)
		{
			if (ImGui::MenuItem("Group Selection", "Ctrl+G"))
			{
				groupSelectedEntities();
			}
		}

		ImGui::Separator();

		if (ImGui::MenuItem("Camera"))
		{
			auto ent = m_scene->createEntity(generateUniqueName("Main Camera"));
			ent.getComponent<Core::TransformComponent>().position = Core::Vector3(0.0f, 2.0f, -5.0f);
			auto& cam = ent.addComponent<Core::CameraComponent>();
			cam.isPrimary = true;
			registerNewEntity(ent);
		}

		if (ImGui::BeginMenu("Light"))
		{
			if (ImGui::MenuItem("Directional Light"))
			{
				auto ent = m_scene->createEntity(generateUniqueName("Directional Light"));
				ent.getComponent<Core::TransformComponent>().position = Core::Vector3(0.0f, 10.0f, 0.0f);
				ent.getComponent<Core::TransformComponent>().setEulerDegrees(Core::Vector3(45.0f, 0.0f, 0.0f));
				auto& l = ent.addComponent<Core::LightComponent>();
				l.type = Core::LightType::Directional;
				l.color = Core::Color(1.0f, 0.95f, 0.8f, 1.0f);
				l.intensity = 1.0f;
				l.castShadows = true;
				registerNewEntity(ent);
			}
			if (ImGui::MenuItem("Point Light"))
			{
				auto ent = m_scene->createEntity(generateUniqueName("Point Light"));
				ent.getComponent<Core::TransformComponent>().position = Core::Vector3(0.0f, 3.0f, 0.0f);
				auto& l = ent.addComponent<Core::LightComponent>();
				l.type = Core::LightType::Point;
				l.color = Core::Color(1.0f, 1.0f, 1.0f, 1.0f);
				l.intensity = 2.0f;
				l.range = 10.0f;
				registerNewEntity(ent);
			}
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("3D Object"))
		{
			if (ImGui::MenuItem("Cube"))
			{
				auto ent = m_scene->createEntity(generateUniqueName("Cube"));
				ent.getComponent<Core::TransformComponent>().position = Core::Vector3(0.0f, 0.5f, 0.0f);
				auto& mesh = ent.addComponent<Core::MeshRendererComponent>();
				mesh.meshPath = "builtin:cube";
				mesh.materialPath = "/engine/Content/Default.mat";
				mesh.castShadows = true;
				mesh.receiveShadows = true;
				auto& col = ent.addComponent<Core::ColliderComponent>();
				col.shape = Core::ColliderShape::Box;
				col.size = Core::Vector3(1.0f, 1.0f, 1.0f);
				registerNewEntity(ent);
			}

			if (ImGui::MenuItem("Sphere"))
			{
				auto ent = m_scene->createEntity(generateUniqueName("Sphere"));
				ent.getComponent<Core::TransformComponent>().position = Core::Vector3(0.0f, 0.5f, 0.0f);
				auto& mesh = ent.addComponent<Core::MeshRendererComponent>();
				mesh.meshPath = "builtin:sphere";
				mesh.materialPath = "/engine/Content/Default.mat";
				mesh.castShadows = true;
				mesh.receiveShadows = true;
				auto& col = ent.addComponent<Core::ColliderComponent>();
				col.shape = Core::ColliderShape::Sphere;
				col.radius = 0.5f;
				registerNewEntity(ent);
			}

			if (ImGui::MenuItem("Plane"))
			{
				auto ent = m_scene->createEntity(generateUniqueName("Plane"));
				ent.getComponent<Core::TransformComponent>().position = Core::Vector3(0.0f, 0.0f, 0.0f);
				ent.getComponent<Core::TransformComponent>().scale = Core::Vector3(10.0f, 1.0f, 10.0f);
				auto& mesh = ent.addComponent<Core::MeshRendererComponent>();
				mesh.meshPath = "builtin:plane";
				mesh.materialPath = "/engine/Content/Default.mat";
				mesh.castShadows = false;
				mesh.receiveShadows = true;
				auto& col = ent.addComponent<Core::ColliderComponent>();
				col.shape = Core::ColliderShape::Box;
				col.size = Core::Vector3(10.0f, 0.1f, 10.0f);
				registerNewEntity(ent);
			}
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("Environment & Nature"))
		{
			if (ImGui::MenuItem("Procedural Island Terrain"))
			{
				auto ent = m_scene->createEntity(generateUniqueName("Island Terrain"));
				ent.getComponent<Core::TransformComponent>().position = Core::Vector3(0.0f, 0.0f, 0.0f);
				auto& tc = ent.addComponent<Core::TerrainComponent>();
				tc.isIsland = true;
				registerNewEntity(ent);
			}

			if (ImGui::MenuItem("Ocean / Water Body"))
			{
				auto ent = m_scene->createEntity(generateUniqueName("Ocean Water"));
				ent.getComponent<Core::TransformComponent>().position = Core::Vector3(0.0f, 0.0f, 0.0f);
				auto& wc = ent.addComponent<Core::WaterComponent>();
				wc.waterLevel = 0.0f;
				registerNewEntity(ent);
			}

			if (ImGui::MenuItem("Instanced Grass Field"))
			{
				auto ent = m_scene->createEntity(generateUniqueName("Instanced Grass Field"));
				ent.getComponent<Core::TransformComponent>().position = Core::Vector3(0.0f, 0.0f, 0.0f);
				auto& fc = ent.addComponent<Core::FoliageComponent>();
				fc.snapToTerrain = true;
				registerNewEntity(ent);
			}

			if (ImGui::MenuItem("3D Audio Source"))
			{
				auto ent = m_scene->createEntity(generateUniqueName("3D Audio Source"));
				ent.getComponent<Core::TransformComponent>().position = Core::Vector3(0.0f, 1.5f, 0.0f);
				auto& ac = ent.addComponent<Core::AudioSourceComponent>();
				ac.spatialize3D = true;
				ac.clipPath = "builtin:ocean_waves";
				registerNewEntity(ent);
			}
			ImGui::EndMenu();
		}
	}

	void HierarchyPanel::handleEntityDragDrop(Core::Entity entity)
	{
		if (ImGui::BeginDragDropTarget())
		{
			// 1. Entity Reparenting
			if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("DARKFIRE_ENTITY"))
			{
				entt::entity droppedHandle = *reinterpret_cast<const entt::entity*>(payload->Data);
				Core::Entity droppedEntity(droppedHandle, m_scene.get());
				if (droppedEntity.isValid() && droppedEntity != entity)
				{
					if (m_history)
					{
						Core::UUID oldParent =
							droppedEntity.getParent().isValid() ? droppedEntity.getParent().getUUID() : Core::UUID(0);
						m_history->execute(std::make_unique<ReparentCommand>(m_scene.get(), droppedEntity.getUUID(),
							oldParent, entity.getUUID()));
					}
					else
					{
						droppedEntity.setParent(entity);
					}
				}
			}

			// 2. Typed Asset Drag & Drop via AssetDragDropValidator
			Core::AssetGuid droppedGuid;
			std::string droppedPath;

			if (AssetDragDropValidator::acceptDrop(Core::AssetType::Prefab, droppedGuid, droppedPath))
			{
				auto child = m_scene->createEntity(generateUniqueName("Prefab"));
				child.setParent(entity);
				auto& pComp = child.addComponent<Core::PrefabInstanceComponent>();
				pComp.prefabGuid = child.getUUID().value();
				pComp.prefabPath = droppedPath;
				if (m_history)
				{
					m_history->execute(std::make_unique<CreateEntityCommand>(m_scene.get(), child));
				}
				if (m_selection)
				{
					m_selection->select(child, false);
				}
			}
			else if (AssetDragDropValidator::acceptDrop(Core::AssetType::Mesh, droppedGuid, droppedPath))
			{
				if (!entity.hasComponent<Core::MeshRendererComponent>())
				{
					entity.addComponent<Core::MeshRendererComponent>();
				}
				entity.getComponent<Core::MeshRendererComponent>().meshPath = droppedPath;
			}
			else if (AssetDragDropValidator::acceptDrop(Core::AssetType::Material, droppedGuid, droppedPath))
			{
				if (!entity.hasComponent<Core::MeshRendererComponent>())
				{
					entity.addComponent<Core::MeshRendererComponent>();
				}
				entity.getComponent<Core::MeshRendererComponent>().materialPath = droppedPath;
			}
			else if (AssetDragDropValidator::acceptDrop(Core::AssetType::Audio, droppedGuid, droppedPath))
			{
				if (!entity.hasComponent<Core::AudioSourceComponent>())
				{
					entity.addComponent<Core::AudioSourceComponent>();
				}
				entity.getComponent<Core::AudioSourceComponent>().clipPath = droppedPath;
			}

			ImGui::EndDragDropTarget();
		}
	}

	void HierarchyPanel::handlePanelDragDrop()
	{
		Core::AssetGuid droppedGuid;
		std::string droppedPath;

		if (AssetDragDropValidator::acceptDrop(Core::AssetType::Prefab, droppedGuid, droppedPath))
		{
			auto ent = m_scene->createEntity(generateUniqueName("Prefab"));
			auto& pComp = ent.addComponent<Core::PrefabInstanceComponent>();
			pComp.prefabGuid = ent.getUUID().value();
			pComp.prefabPath = droppedPath;
			if (m_history)
			{
				m_history->execute(std::make_unique<CreateEntityCommand>(m_scene.get(), ent));
			}
			if (m_selection)
			{
				m_selection->select(ent, false);
			}
		}
		else if (AssetDragDropValidator::acceptDrop(Core::AssetType::Mesh, droppedGuid, droppedPath))
		{
			auto ent = m_scene->createEntity(generateUniqueName("Static Mesh"));
			auto& mr = ent.addComponent<Core::MeshRendererComponent>();
			mr.meshPath = droppedPath;
			mr.materialPath = "/engine/Content/Default.mat";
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

	std::string HierarchyPanel::generateUniqueName(const std::string& baseName)
	{
		if (!m_scene) return baseName;
		std::string testName = baseName;
		int counter = 1;
		bool exists = true;
		while (exists)
		{
			exists = false;
			auto view = m_scene->view<Core::IdentityComponent>();
			for (auto h : view)
			{
				if (view.get<Core::IdentityComponent>(h).name == testName)
				{
					exists = true;
					testName = baseName + " (" + std::to_string(counter++) + ")";
					break;
				}
			}
		}
		return testName;
	}
}
