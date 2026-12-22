#pragma once
#include <unordered_map>

#include "Engine/Core/Defines.h"
#include "Engine/Core/Scene/Entity.h"
#include <string>
#include <vector>
#include <span>
#include <filesystem>

namespace df
{
	class Scene;

	class DF_API SceneSerializer
	{
	public:
		static constexpr uint32_t kCurrentSceneSchemaVersion = 2;

		explicit SceneSerializer(Scene* scene);

		// Serialize to JSON string or atomic file write
		std::string serializeToString() const;
		bool serializeToFile(const std::filesystem::path& filepath) const;

		// Deserialize from JSON string or file
		bool deserializeFromString(const std::string& jsonString);
		bool deserializeFromFile(const std::filesystem::path& filepath);

		// Entity-level serialization for commands, undo/redo, and clipboard
		std::string serializeEntity(Entity entity) const;
		Entity deserializeEntity(const std::string& jsonString);

		std::string serializeEntities(std::span<const Entity> entities) const;
		// With remapUuids every entity gets a fresh UUID; outUuidRemap (optional) receives original -> new.
		std::vector<Entity> deserializeEntities(const std::string& jsonString, bool remapUuids = false,
			const Vector3& positionOffset = Vector3(0.0f, 0.0f, 0.0f),
			std::unordered_map<uint64_t, uint64_t>* outUuidRemap = nullptr);

		uint32_t getLastLoadedSchemaVersion() const noexcept { return m_lastLoadedSchemaVersion; }

	private:
		Scene* m_scene = nullptr;
		uint32_t m_lastLoadedSchemaVersion = kCurrentSceneSchemaVersion;
	};
}
