#pragma once

#include "Reflection.h"
#include "Engine/Core/Scene/Scene.h"
#include <nlohmann/json.hpp>
#include <functional>
#include <string>
#include <string_view>

// JSON helpers shared by the component serializer registration files (ReflectionSerialization*.cpp).
namespace Core::ReflectionJson
{
	inline void SerializeVec3(nlohmann::ordered_json& j, const std::string& key, const Vector3& v)
	{
		j[key] = { v.x, v.y, v.z };
	}

	inline void DeserializeVec3(const nlohmann::ordered_json& j, const std::string& key, Vector3& v)
	{
		if (j.contains(key) && j[key].is_array() && j[key].size() == 3)
		{
			v = Vector3(j[key][0].get<float>(), j[key][1].get<float>(), j[key][2].get<float>());
		}
	}

	inline void SerializeColor(nlohmann::ordered_json& j, const std::string& key, const Color& c)
	{
		j[key] = { c.R(), c.G(), c.B(), c.A() };
	}

	inline void DeserializeColor(const nlohmann::ordered_json& j, const std::string& key, Color& c)
	{
		if (j.contains(key) && j[key].is_array() && j[key].size() == 4)
		{
			c = Color(j[key][0].get<float>(), j[key][1].get<float>(), j[key][2].get<float>(), j[key][3].get<float>());
		}
	}

	inline void SerializeVec2(nlohmann::ordered_json& j, const std::string& key, const Vector2& v)
	{
		j[key] = { v.x, v.y };
	}

	inline void DeserializeVec2(const nlohmann::ordered_json& j, const std::string& key, Vector2& v)
	{
		if (j.contains(key) && j[key].is_array() && j[key].size() == 2)
		{
			v = Vector2(j[key][0].get<float>(), j[key][1].get<float>());
		}
	}

	inline void attachSerializer(ComponentRegistry& registry, std::string_view name,
		std::function<void(const Scene&, entt::entity, void*)> ser,
		std::function<void(Scene&, entt::entity, const void*)> deser)
	{
		if (const auto* constDesc = registry.findByName(name))
		{
			auto* desc = const_cast<ComponentDesc*>(constDesc);
			desc->serializeToJson = std::move(ser);
			desc->deserializeFromJson = std::move(deser);
		}
	}
}
