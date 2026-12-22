#include "SceneSerializer.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Reflection/Reflection.h"
#include <nlohmann/json.hpp>
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/Serialization/SceneJsonValidation.h"
#include <fstream>
#include <vector>
#include <algorithm>

namespace df
{
	using detail::deserializeComponentSafe;
	using detail::readSchemaVersion;
	using detail::validateEntitiesArray;

	SceneSerializer::SceneSerializer(Scene* scene)
		: m_scene(scene)
	{
		DF_ASSERT(m_scene != nullptr, "Scene cannot be null in SceneSerializer!");
		ComponentRegistry::get().registerBuiltinTypes();
	}

	std::string SceneSerializer::serializeToString() const
	{
		nlohmann::ordered_json root;
		root["scene_version"] = 1;
		root["schemaVersion"] = kCurrentSceneSchemaVersion;

		// Collect all entities and sort deterministically by UUID
		std::vector<UUID> sortedUuids;
		sortedUuids.reserve(m_scene->m_entityMap.size());
		for (const auto& [uuid, handle] : m_scene->m_entityMap)
		{
			sortedUuids.push_back(uuid);
		}
		std::sort(sortedUuids.begin(), sortedUuids.end());

		nlohmann::ordered_json entitiesArray = nlohmann::ordered_json::array();
		const auto& registry = ComponentRegistry::get();
		const auto& allComponents = registry.getAll();

		for (UUID uuid : sortedUuids)
		{
			entt::entity handle = m_scene->m_entityMap.at(uuid);
			nlohmann::ordered_json entityNode;

			const auto& idComp = m_scene->m_registry.get<IdentityComponent>(handle);
			entityNode["uuid"] = idComp.id.value();
			entityNode["name"] = idComp.name;
			entityNode["tag"] = idComp.tag;
			entityNode["isActive"] = idComp.isActive;

			const auto& hComp = m_scene->m_registry.get<HierarchyComponent>(handle);
			if (hComp.parent != entt::null && m_scene->m_registry.valid(hComp.parent))
			{
				entityNode["parent"] = m_scene->m_registry.get<IdentityComponent>(hComp.parent).id.value();
			}
			else
			{
				entityNode["parent"] = 0;
			}

			nlohmann::ordered_json componentsNode = nlohmann::ordered_json::object();
			for (const auto& desc : allComponents)
			{
				// Skip IdentityComponent since it's already top-level; only authored components
				if (desc.isAuthored && desc.name != "IdentityComponent" && desc.hasComponent(*m_scene, handle))
				{
					nlohmann::ordered_json compNode;
					desc.serializeToJson(*m_scene, handle, &compNode);
					componentsNode[desc.name] = compNode;
				}
			}

			entityNode["components"] = componentsNode;
			entitiesArray.push_back(entityNode);
		}

		root["entities"] = entitiesArray;
		return root.dump(4);
	}

	bool SceneSerializer::serializeToFile(const std::filesystem::path& filepath) const
	{
		std::string jsonStr = serializeToString();
		std::filesystem::path tempPath = filepath;
		tempPath += ".tmp";

		std::error_code ec;
		if (filepath.has_parent_path())
		{
			std::filesystem::create_directories(filepath.parent_path(), ec);
			if (ec)
			{
				DF_LOG_ERROR("Scene", "Cannot create directory for {}: {}", filepath.string(), ec.message());
				return false;
			}
		}

		{
			std::ofstream out(tempPath, std::ios::out | std::ios::trunc);
			if (!out.is_open()) return false;
			out << jsonStr;
			out.flush();
			if (!out)
			{
				// Short write (e.g. disk full): never let a truncated temp file replace the scene.
				out.close();
				std::error_code removeEc;
				std::filesystem::remove(tempPath, removeEc);
				DF_LOG_ERROR("Scene", "Failed to write {}", tempPath.string());
				return false;
			}
		}

		std::filesystem::rename(tempPath, filepath, ec);
		if (ec)
		{
			std::error_code copyEc;
			std::filesystem::copy_file(tempPath, filepath, std::filesystem::copy_options::overwrite_existing, copyEc);
			std::error_code removeEc; // separate code: a successful remove must not hide a failed copy
			std::filesystem::remove(tempPath, removeEc);
			if (copyEc)
			{
				DF_LOG_ERROR("Scene", "Failed to save {}: {} ({})", filepath.string(), copyEc.message(), ec.message());
				return false;
			}
		}
		return true;
	}

	bool SceneSerializer::deserializeFromString(const std::string& jsonString)
	{
		nlohmann::ordered_json root = nlohmann::ordered_json::parse(jsonString, nullptr, false);
		if (root.is_discarded())
		{
			DF_LOG_ERROR("SceneSerializer", "Scene is not valid JSON");
			return false;
		}

		if (!root.contains("entities"))
		{
			return false;
		}

		uint32_t schemaVer = 1;
		const char* versionKey = root.contains("schemaVersion") ? "schemaVersion" : "scene_version";
		if (!readSchemaVersion(root, versionKey, schemaVer))
		{
			DF_LOG_ERROR("SceneSerializer", "Scene '{}' is not an unsigned number", versionKey);
			return false;
		}

		if (schemaVer == 0 || schemaVer > kCurrentSceneSchemaVersion)
		{
			DF_LOG_ERROR("SceneSerializer", "Unsupported scene schema version: {}", schemaVer);
			return false;
		}

		std::string shapeError;
		if (!validateEntitiesArray(root["entities"], shapeError))
		{
			// Validated before the current scene is cleared, so a bad file leaves it untouched.
			DF_LOG_ERROR("SceneSerializer", "Invalid scene data: {}", shapeError);
			return false;
		}

		m_lastLoadedSchemaVersion = schemaVer;

		// Clear existing scene
		m_scene->m_entityMap.clear();
		m_scene->m_registry.clear();

		const auto& registry = ComponentRegistry::get();
		const auto& entitiesArray = root["entities"];

		struct EntityParentPair
		{
			Entity entity;
			uint64_t parentUuid = 0;
		};
		std::vector<EntityParentPair> hierarchyPairs;
		hierarchyPairs.reserve(entitiesArray.size());

		// 1. First pass: create all entities with UUIDs, names, tags
		for (const auto& entityNode : entitiesArray)
		{
			uint64_t uuidVal = entityNode["uuid"].get<uint64_t>();
			std::string name = entityNode.value("name", std::string("Entity"));
			std::string tag = entityNode.value("tag", std::string("Default"));
			bool isActive = entityNode.value("isActive", true);

			Entity entity = m_scene->createEntityWithUUID(UUID(uuidVal), name);
			auto& idComp = entity.getComponent<IdentityComponent>();
			idComp.tag = tag;
			idComp.isActive = isActive;

			uint64_t parentUuid = entityNode.value("parent", (uint64_t)0);
			if (parentUuid != 0)
			{
				hierarchyPairs.push_back({entity, parentUuid});
			}

			// Deserialize components
			if (entityNode.contains("components"))
			{
				const auto& componentsNode = entityNode["components"];
				for (auto it = componentsNode.begin(); it != componentsNode.end(); ++it)
				{
					const std::string& compName = it.key();
					const auto* desc = registry.findByName(compName);
					if (desc && desc->deserializeFromJson)
					{
						deserializeComponentSafe(*desc, *m_scene, entity.getHandle(), it.value());
					}
				}
			}
		}

		// 2. Second pass: link hierarchy
		for (const auto& pair : hierarchyPairs)
		{
			Entity parent = m_scene->findEntityByUUID(UUID(pair.parentUuid));
			if (parent)
			{
				m_scene->reparent(pair.entity, parent, false);
			}
		}

		m_scene->updateTransforms();
		return true;
	}

	bool SceneSerializer::deserializeFromFile(const std::filesystem::path& filepath)
	{
		std::ifstream in(filepath);
		if (!in.is_open()) return false;

		std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		return deserializeFromString(content);
	}

	static nlohmann::ordered_json serializeSingleEntityNode(const Scene* scene, Entity entity)
	{
		nlohmann::ordered_json node;
		auto handle = entity.getHandle();
		const auto& idComp = entity.getComponent<IdentityComponent>();
		node["uuid"] = idComp.id.value();
		node["name"] = idComp.name;
		node["tag"] = idComp.tag;

		Entity parent = entity.getParent();
		if (parent.isValid())
		{
			node["parent"] = parent.getUUID().value();
		}
		else
		{
			node["parent"] = 0;
		}

		nlohmann::ordered_json componentsNode = nlohmann::ordered_json::object();
		const auto& registry = ComponentRegistry::get();
		for (const auto& desc : registry.getAll())
		{
			if (desc.isAuthored && desc.name != "IdentityComponent" && desc.hasComponent(*scene, handle))
			{
				nlohmann::ordered_json compNode;
				desc.serializeToJson(*scene, handle, &compNode);
				componentsNode[desc.name] = compNode;
			}
		}
		node["components"] = componentsNode;
		return node;
	}

	std::string SceneSerializer::serializeEntity(Entity entity) const
	{
		if (!entity.isValid()) return "";
		nlohmann::ordered_json node = serializeSingleEntityNode(m_scene, entity);
		return node.dump(4);
	}

	std::string SceneSerializer::serializeEntities(std::span<const Entity> entities) const
	{
		nlohmann::ordered_json root;
		root["version"] = 1;
		root["schemaVersion"] = kCurrentSceneSchemaVersion;
		nlohmann::ordered_json arr = nlohmann::ordered_json::array();
		for (auto e : entities)
		{
			if (e.isValid())
			{
				arr.push_back(serializeSingleEntityNode(m_scene, e));
			}
		}
		root["entities"] = arr;
		return root.dump(4);
	}

	std::vector<Entity> SceneSerializer::deserializeEntities(const std::string& jsonString, bool remapUuids,
		const Vector3& positionOffset, std::unordered_map<uint64_t, uint64_t>* outUuidRemap)
	{
		std::vector<Entity> result;
		nlohmann::ordered_json root = nlohmann::ordered_json::parse(jsonString, nullptr, false);
		if (root.is_discarded())
		{
			DF_LOG_ERROR("SceneSerializer", "Entity data is not valid JSON");
			return result;
		}

		nlohmann::ordered_json entitiesArray;
		uint32_t schemaVer = 1;
		const char* versionKey = (root.is_object() && root.contains("schemaVersion")) ? "schemaVersion" : "version";
		if (!readSchemaVersion(root, versionKey, schemaVer))
		{
			DF_LOG_ERROR("SceneSerializer", "Entities '{}' is not an unsigned number", versionKey);
			return result;
		}

		if (schemaVer == 0 || schemaVer > kCurrentSceneSchemaVersion)
		{
			DF_LOG_ERROR("SceneSerializer", "Unsupported entities schema version: {}", schemaVer);
			return result;
		}

		m_lastLoadedSchemaVersion = schemaVer;
		if (root.is_object() && root.contains("entities") && root["entities"].is_array())
		{
			entitiesArray = root["entities"];
		}
		else if (root.is_object() && root.contains("uuid"))
		{
			entitiesArray = nlohmann::ordered_json::array({root});
		}
		else
		{
			return result;
		}

		// Clipboard text and prefab files are untrusted: check the shape before creating anything.
		std::string shapeError;
		if (!validateEntitiesArray(entitiesArray, shapeError))
		{
			DF_LOG_ERROR("SceneSerializer", "Invalid entity data: {}", shapeError);
			return result;
		}

		std::unordered_map<uint64_t, uint64_t> uuidMap;
		if (remapUuids)
		{
			for (const auto& node : entitiesArray)
			{
				uint64_t oldUuid = node["uuid"].get<uint64_t>();
				uuidMap[oldUuid] = UUID().value();
			}
			if (outUuidRemap)
			{
				*outUuidRemap = uuidMap;
			}
		}

		const auto& registry = ComponentRegistry::get();
		struct HierPair
		{
			Entity ent;
			uint64_t parentUuid;
		};
		std::vector<HierPair> hierPairs;

		for (const auto& node : entitiesArray)
		{
			uint64_t origUuid = node["uuid"].get<uint64_t>();
			uint64_t actualUuid = remapUuids ? uuidMap[origUuid] : origUuid;
			std::string name = node.value("name", std::string("Entity"));
			std::string tag = node.value("tag", std::string("Default"));

			Entity ent = m_scene->createEntityWithUUID(UUID(actualUuid), name);
			ent.getComponent<IdentityComponent>().tag = tag;

			uint64_t parentVal = node.value("parent", (uint64_t)0);
			if (parentVal != 0)
			{
				if (remapUuids)
				{
					if (uuidMap.contains(parentVal))
					{
						hierPairs.push_back({ent, uuidMap[parentVal]});
					}
				}
				else
				{
					hierPairs.push_back({ent, parentVal});
				}
			}

			if (node.contains("components"))
			{
				const auto& compObj = node["components"];
				for (auto it = compObj.begin(); it != compObj.end(); ++it)
				{
					const auto* desc = registry.findByName(it.key());
					if (desc && desc->deserializeFromJson)
					{
						deserializeComponentSafe(*desc, *m_scene, ent.getHandle(), it.value());
					}
				}
			}

			if (remapUuids && (positionOffset.x != 0.0f || positionOffset.y != 0.0f || positionOffset.z != 0.0f))
			{
				if (ent.hasComponent<TransformComponent>())
				{
					ent.getTransform().position += positionOffset;
				}
			}

			result.push_back(ent);
		}

		for (const auto& hp : hierPairs)
		{
			Entity parent = m_scene->findEntityByUUID(UUID(hp.parentUuid));
			if (parent)
			{
				m_scene->reparent(hp.ent, parent, false);
			}
		}

		m_scene->updateTransforms();
		return result;
	}

	Entity SceneSerializer::deserializeEntity(const std::string& jsonString)
	{
		auto entities = deserializeEntities(jsonString, false);
		if (!entities.empty())
		{
			return entities[0];
		}
		return Entity{};
	}
}
