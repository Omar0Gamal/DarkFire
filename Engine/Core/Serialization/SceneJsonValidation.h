#pragma once

#include "Engine/Core/Defines.h"
#include <entt/entt.hpp>
#include <nlohmann/json_fwd.hpp>
#include <cstdint>
#include <string>

namespace df
{
	class Scene;
	struct ComponentDesc;

	// Shape checks for untrusted scene / clipboard / prefab JSON, run before anything is created or cleared, so the
	// loaders never call get<>() or const operator[] on a node of the wrong type (type_error, or UB for a missing key).
	namespace detail
	{
		// Reads an optional unsigned version field; false when present with the wrong type.
		DF_API bool readSchemaVersion(const nlohmann::ordered_json& root, const char* key, uint32_t& out);

		// Every entity must be an object with a non-zero unsigned uuid; name/tag/isActive/parent/components, when
		// present, must have the expected types.
		DF_API bool validateEntitiesArray(const nlohmann::ordered_json& entities, std::string& error);

		// A malformed component is logged and skipped instead of aborting the load (or terminating the process).
		DF_API void deserializeComponentSafe(const ComponentDesc& desc, Scene& scene, entt::entity e,
			const nlohmann::ordered_json& node);
	}
}
