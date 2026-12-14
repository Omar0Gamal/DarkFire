#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Result.h"
#include "Engine/Core/Assets/AssetGuid.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Entity.h"
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <filesystem>

namespace Core
{
	struct PropertyOverrideKey
	{
		UUID targetEntityUuid;
		std::string componentName;
		std::string propertyName;

		bool operator==(const PropertyOverrideKey& other) const noexcept
		{
			return targetEntityUuid == other.targetEntityUuid &&
			       componentName == other.componentName &&
			       propertyName == other.propertyName;
		}
	};
}

namespace std
{
	template<>
	struct hash<Core::PropertyOverrideKey>
	{
		size_t operator()(const Core::PropertyOverrideKey& k) const noexcept
		{
			size_t h1 = std::hash<Core::UUID>{}(k.targetEntityUuid);
			size_t h2 = std::hash<std::string>{}(k.componentName);
			size_t h3 = std::hash<std::string>{}(k.propertyName);
			return h1 ^ (h2 << 1) ^ (h3 << 2);
		}
	};
}

namespace Core
{
	struct PropertyOverrideValue
	{
		std::string serializedValueJson;
	};

	struct DF_API PrefabOverrideMap
	{
		std::unordered_map<PropertyOverrideKey, PropertyOverrideValue> overrides;

		bool hasOverride(const UUID& uuid, std::string_view comp, std::string_view prop) const;
		void setOverride(const UUID& uuid, std::string_view comp, std::string_view prop, std::string_view jsonValue);
		void removeOverride(const UUID& uuid, std::string_view comp, std::string_view prop);
		void clear() noexcept { overrides.clear(); }
		size_t size() const noexcept { return overrides.size(); }
		bool empty() const noexcept { return overrides.empty(); }
	};

	struct DF_API PrefabComponent
	{
		AssetGuid prefabGuid = AssetGuid::Empty;
		PrefabOverrideMap overrides;
	};

	class DF_API NestedPrefabSystem
	{
	public:
		static Result<Entity, std::string> instantiatePrefab(
			Scene& scene,
			AssetGuid prefabGuid,
			const PrefabOverrideMap* overrides = nullptr,
			Entity parent = Entity{}
		);

		// Template registry (supports in-memory test prefabs and disk prefabs)
		static void registerPrefabTemplate(AssetGuid guid, std::string serializedSceneJson);
		static void registerPrefabTemplate(AssetGuid guid, const std::filesystem::path& path);
		static bool hasPrefabTemplate(AssetGuid guid);
		static const std::string* getPrefabTemplate(AssetGuid guid);
		static void clearPrefabTemplates();

		// Directed Acyclic Graph (DAG) cycle validator
		static bool wouldCreateCycle(AssetGuid basePrefabGuid, AssetGuid candidateChildGuid);
		static void registerNestedDependency(AssetGuid parentPrefab, AssetGuid childPrefab);
		static void clearDependencies();

		// Override management
		static void applyOverrides(Scene& scene, Entity prefabRoot, const PrefabOverrideMap& overrides);
		static PrefabOverrideMap extractOverrides(Scene& scene, Entity prefabRoot, AssetGuid basePrefabGuid);
		static bool propagatePrefabChanges(Scene& scene, AssetGuid prefabGuid);

		// Asset reference repair and resolution
		static bool repairMovedAssetReference(AssetGuid guid, const std::filesystem::path& oldPath, const std::filesystem::path& newPath);
		static std::filesystem::path resolvePrefabPath(AssetGuid guid, std::string_view fallbackPath);

	private:
		static std::unordered_map<AssetGuid, std::string> s_prefabTemplates;
		static std::unordered_map<AssetGuid, std::unordered_set<AssetGuid>> s_dependencies;
	};
}
