#include "Engine/Core/Scene/NestedPrefabSystem.h"
#include "Engine/Core/Serialization/SceneSerializer.h"
#include "Engine/Core/Reflection/Reflection.h"
#include "Engine/Core/Assets/AssetManager.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <sstream>
#include <vector>
#include "Engine/Core/Log/Log.h"

namespace df
{
	std::unordered_map<AssetGuid, std::string> NestedPrefabSystem::s_prefabTemplates;
	std::unordered_map<AssetGuid, std::unordered_set<AssetGuid>> NestedPrefabSystem::s_dependencies;

	bool PrefabOverrideMap::hasOverride(const UUID& uuid, std::string_view comp, std::string_view prop) const
	{
		PropertyOverrideKey key{uuid, std::string(comp), std::string(prop)};
		return overrides.find(key) != overrides.end();
	}

	void PrefabOverrideMap::setOverride(const UUID& uuid, std::string_view comp, std::string_view prop,
		std::string_view jsonValue)
	{
		PropertyOverrideKey key{uuid, std::string(comp), std::string(prop)};
		overrides[key] = PropertyOverrideValue{std::string(jsonValue)};
	}

	void PrefabOverrideMap::removeOverride(const UUID& uuid, std::string_view comp, std::string_view prop)
	{
		PropertyOverrideKey key{uuid, std::string(comp), std::string(prop)};
		overrides.erase(key);
	}

	void NestedPrefabSystem::registerPrefabTemplate(AssetGuid guid, std::string serializedSceneJson)
	{
		s_prefabTemplates[guid] = std::move(serializedSceneJson);
	}

	void NestedPrefabSystem::registerPrefabTemplate(AssetGuid guid, const std::filesystem::path& path)
	{
		std::ifstream file(path);
		if (file.is_open())
		{
			std::stringstream ss;
			ss << file.rdbuf();
			s_prefabTemplates[guid] = ss.str();
		}
	}

	bool NestedPrefabSystem::hasPrefabTemplate(AssetGuid guid)
	{
		if (s_prefabTemplates.find(guid) != s_prefabTemplates.end()) return true;
		auto path = resolvePrefabPath(guid, "");
		return !path.empty() && std::filesystem::exists(path);
	}

	const std::string* NestedPrefabSystem::getPrefabTemplate(AssetGuid guid)
	{
		auto it = s_prefabTemplates.find(guid);
		if (it != s_prefabTemplates.end())
		{
			return &it->second;
		}
		return nullptr;
	}

	void NestedPrefabSystem::clearPrefabTemplates()
	{
		s_prefabTemplates.clear();
	}

	void NestedPrefabSystem::registerNestedDependency(AssetGuid parentPrefab, AssetGuid childPrefab)
	{
		if (parentPrefab.isValid() && childPrefab.isValid())
		{
			s_dependencies[parentPrefab].insert(childPrefab);
		}
	}

	void NestedPrefabSystem::clearDependencies()
	{
		s_dependencies.clear();
	}

	bool NestedPrefabSystem::wouldCreateCycle(AssetGuid basePrefabGuid, AssetGuid candidateChildGuid)
	{
		if (!basePrefabGuid.isValid() || !candidateChildGuid.isValid())
		{
			return false;
		}
		if (basePrefabGuid == candidateChildGuid)
		{
			return true;
		}

		std::unordered_set<AssetGuid> visited;
		std::vector<AssetGuid> queue = {candidateChildGuid};
		visited.insert(candidateChildGuid);

		while (!queue.empty())
		{
			AssetGuid current = queue.back();
			queue.pop_back();

			if (current == basePrefabGuid)
			{
				return true;
			}

			auto it = s_dependencies.find(current);
			if (it != s_dependencies.end())
			{
				for (AssetGuid next : it->second)
				{
					if (next == basePrefabGuid)
					{
						return true;
					}
					if (visited.insert(next).second)
					{
						queue.push_back(next);
					}
				}
			}
		}
		return false;
	}

	Result<Entity, std::string> NestedPrefabSystem::instantiatePrefab(Scene& scene, AssetGuid prefabGuid,
		const PrefabOverrideMap* overrides, Entity parent)
	{
		std::string jsonStr;
		const std::string* inMemory = getPrefabTemplate(prefabGuid);
		if (inMemory)
		{
			jsonStr = *inMemory;
		}
		else
		{
			auto path = resolvePrefabPath(prefabGuid, "");
			if (!path.empty() && std::filesystem::exists(path))
			{
				std::ifstream file(path);
				if (file.is_open())
				{
					std::stringstream ss;
					ss << file.rdbuf();
					jsonStr = ss.str();
				}
			}
		}

		if (jsonStr.empty())
		{
			return Result<Entity, std::string>::error("Prefab template not found for GUID: " + prefabGuid.toString());
		}

		SceneSerializer serializer(&scene);
		// Fresh UUIDs per instance: reusing the template's would collide with any earlier instance (the entity map
		// silently overwritten, the first instance unreachable, destroying one unmapping the other).
		std::unordered_map<uint64_t, uint64_t> uuidRemap;
		auto entities = serializer.deserializeEntities(jsonStr, true, Vector3(0.0f, 0.0f, 0.0f), &uuidRemap);
		if (entities.empty())
		{
			return Result<Entity, std::string>::error("Failed to deserialize prefab entities");
		}

		Entity rootEntity = entities.front();
		for (auto e : entities)
		{
			if (!e.getParent().isValid())
			{
				rootEntity = e;
				break;
			}
		}

		if (!rootEntity.hasComponent<PrefabComponent>())
		{
			rootEntity.addComponent<PrefabComponent>();
		}
		auto& prefabComp = rootEntity.getComponent<PrefabComponent>();
		prefabComp.prefabGuid = prefabGuid;
		prefabComp.instanceUuidByTemplateUuid.clear();
		for (const auto& [templateUuid, instanceUuid] : uuidRemap)
		{
			prefabComp.instanceUuidByTemplateUuid[UUID(templateUuid)] = UUID(instanceUuid);
		}

		if (overrides)
		{
			prefabComp.overrides = *overrides;
			applyOverrides(scene, rootEntity, *overrides);
		}

		if (parent.isValid())
		{
			scene.reparent(rootEntity, parent, false);
		}

		return Result<Entity, std::string>::ok(rootEntity);
	}

	void NestedPrefabSystem::applyOverrides(Scene& scene, Entity prefabRoot, const PrefabOverrideMap& overrides)
	{
		const auto* prefabComp = prefabRoot.isValid() ? prefabRoot.tryGetComponent<PrefabComponent>() : nullptr;
		for (const auto& [key, val] : overrides.overrides)
		{
			// Keys use template UUIDs: translate to this instance's entity.
			Entity target;
			if (prefabComp)
			{
				auto it = prefabComp->instanceUuidByTemplateUuid.find(key.targetEntityUuid);
				if (it != prefabComp->instanceUuidByTemplateUuid.end())
				{
					target = scene.findEntityByUUID(it->second);
				}
			}
			if (!target.isValid())
			{
				target = scene.findEntityByUUID(key.targetEntityUuid);
			}
			if (!target.isValid() && prefabRoot.isValid() && prefabRoot.getUUID() == key.targetEntityUuid)
			{
				target = prefabRoot;
			}
			if (!target.isValid()) continue;

			if (key.componentName == "TransformComponent" && target.hasComponent<TransformComponent>())
			{
				auto& t = target.getTransform();
				try
				{
					auto j = nlohmann::json::parse(val.serializedValueJson);
					if (key.propertyName == "position")
					{
						t.position = Vector3(j[0].get<float>(), j[1].get<float>(), j[2].get<float>());
					}
					else if (key.propertyName == "rotation")
					{
						t.rotation =
							Quaternion(j[0].get<float>(), j[1].get<float>(), j[2].get<float>(), j[3].get<float>());
					}
					else if (key.propertyName == "scale")
					{
						t.scale = Vector3(j[0].get<float>(), j[1].get<float>(), j[2].get<float>());
					}
				}
				catch (const nlohmann::json::exception& e)
				{
					DF_LOG_WARN("Prefab", "Ignoring invalid transform override '{}': {}", key.propertyName, e.what());
				}
			}
			else
			{
				const auto* desc = ComponentRegistry::get().findByName(key.componentName);
				if (desc && desc->hasComponent(scene, target.getHandle()))
				{
					try
					{
						// Must be ordered_json: the component serializers read and write that type.
						nlohmann::ordered_json node;
						if (desc->serializeToJson)
						{
							desc->serializeToJson(scene, target.getHandle(), &node);
							node[key.propertyName] = nlohmann::ordered_json::parse(val.serializedValueJson);
							if (desc->deserializeFromJson)
							{
								desc->deserializeFromJson(scene, target.getHandle(), &node);
							}
						}
					}
					catch (const nlohmann::json::exception& e)
					{
						DF_LOG_WARN("Prefab", "Ignoring invalid property override '{}': {}", key.propertyName,
							e.what());
					}
				}
			}
		}
	}

	PrefabOverrideMap NestedPrefabSystem::extractOverrides(Scene& scene, Entity prefabRoot, AssetGuid basePrefabGuid)
	{
		(void)basePrefabGuid;
		(void)scene;
		PrefabOverrideMap result;
		if (prefabRoot.isValid() && prefabRoot.hasComponent<PrefabComponent>())
		{
			result = prefabRoot.getComponent<PrefabComponent>().overrides;
		}
		return result;
	}

	bool NestedPrefabSystem::propagatePrefabChanges(Scene& scene, AssetGuid prefabGuid)
	{
		auto view = scene.view<PrefabComponent>();
		for (auto entityHandle : view)
		{
			Entity entity(entityHandle, &scene);
			auto& comp = entity.getComponent<PrefabComponent>();
			if (comp.prefabGuid == prefabGuid)
			{
				PrefabOverrideMap saved = comp.overrides;
				applyOverrides(scene, entity, saved);
			}
		}
		return true;
	}

	bool NestedPrefabSystem::repairMovedAssetReference(AssetGuid guid, const std::filesystem::path& oldPath,
		const std::filesystem::path& newPath)
	{
		(void)guid;
		return AssetManager::get().renameAsset(oldPath, newPath);
	}

	std::filesystem::path NestedPrefabSystem::resolvePrefabPath(AssetGuid guid, std::string_view fallbackPath)
	{
		auto path = AssetManager::get().getPathFromGuid(guid);
		if (!path.empty() && std::filesystem::exists(path))
		{
			return path;
		}
		return std::filesystem::path(fallbackPath);
	}
}
