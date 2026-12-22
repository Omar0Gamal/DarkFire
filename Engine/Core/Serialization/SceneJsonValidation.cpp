#include "Engine/Core/Serialization/SceneJsonValidation.h"
#include "Engine/Core/Reflection/Reflection.h"
#include "Engine/Core/Log/Log.h"
#include <nlohmann/json.hpp>
#include <cstdint>
#include <string>

namespace df
{
	namespace detail
	{
		// Reads an optional unsigned version field; false when present with the wrong type.
		bool readSchemaVersion(const nlohmann::ordered_json& root, const char* key, uint32_t& out)
		{
			if (!root.is_object() || !root.contains(key))
			{
				return true;
			}
			const auto& v = root[key];
			if (!v.is_number_unsigned() || v.get<uint64_t>() > UINT32_MAX)
			{
				return false;
			}
			out = v.get<uint32_t>();
			return true;
		}

		// Validates the shape every loader relies on, so the loops below never call get<>/operator[] on a node of
		// the wrong type (type_error, or UB for const operator[] with a missing key).
		bool validateEntitiesArray(const nlohmann::ordered_json& entities, std::string& error)
		{
			if (!entities.is_array())
			{
				error = "'entities' is not an array";
				return false;
			}
			for (size_t i = 0; i < entities.size(); ++i)
			{
				const auto& node = entities[i];
				auto fail = [&](const char* what)
				{
					error = "entity " + std::to_string(i) + ": " + what;
					return false;
				};
				if (!node.is_object()) return fail("not an object");
				if (!node.contains("uuid") || !node["uuid"].is_number_unsigned() || node["uuid"].get<uint64_t>() == 0)
					return fail("missing or invalid 'uuid'");
				if (node.contains("name") && !node["name"].is_string()) return fail("'name' is not a string");
				if (node.contains("tag") && !node["tag"].is_string()) return fail("'tag' is not a string");
				if (node.contains("isActive") && !node["isActive"].is_boolean()) return fail("'isActive' is not a bool");
				if (node.contains("parent") && !node["parent"].is_number_unsigned())
					return fail("'parent' is not an unsigned number");
				if (node.contains("components") && !node["components"].is_object())
					return fail("'components' is not an object");
			}
			return true;
		}

		// A malformed component is logged and skipped instead of aborting the load (or terminating the process).
		void deserializeComponentSafe(const ComponentDesc& desc, Scene& scene, entt::entity e,
			const nlohmann::ordered_json& node)
		{
			try
			{
				desc.deserializeFromJson(scene, e, &node);
			}
			catch (const nlohmann::json::exception& ex)
			{
				DF_LOG_WARN("SceneSerializer", "Skipping malformed {} data: {}", desc.name, ex.what());
			}
		}
	}

}
