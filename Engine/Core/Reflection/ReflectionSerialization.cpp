#include "Reflection.h"
#include "ReflectionJsonHelpers.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Scene/ScriptableEntityBase.h"
#include <nlohmann/json.hpp>

namespace df
{
	using TypeRegistry = ComponentRegistry;

	void registerWorldComponentSerializers(ComponentRegistry& registry);

	using namespace reflection;

	namespace
	{
		// Identity, transform and camera.
		void attachSceneSerializers(ComponentRegistry& registry)
		{
			// 1. IdentityComponent
			attachSerializer(
				registry, "IdentityComponent",
				[](const Scene& scene, entt::entity e, void* jsonNode)
				{
					auto& j = *static_cast<nlohmann::ordered_json*>(jsonNode);
					const auto& comp = scene.getRegistry().get<IdentityComponent>(e);
					j["id"] = comp.id.value();
					j["name"] = comp.name;
					j["tag"] = comp.tag;
				},
				[](Scene& scene, entt::entity e, const void* jsonNode)
				{
					const auto& j = *static_cast<const nlohmann::ordered_json*>(jsonNode);
					auto& comp = scene.getRegistry().get_or_emplace<IdentityComponent>(e);
					if (j.contains("id")) comp.id = UUID(j["id"].get<uint64_t>());
					if (j.contains("name")) comp.name = j["name"].get<std::string>();
					if (j.contains("tag")) comp.tag = j["tag"].get<std::string>();
				});

			// 2. TransformComponent
			attachSerializer(
				registry, "TransformComponent",
				[](const Scene& scene, entt::entity e, void* jsonNode)
				{
					auto& j = *static_cast<nlohmann::ordered_json*>(jsonNode);
					const auto& comp = scene.getRegistry().get<TransformComponent>(e);
					serializeVec3(j, "position", comp.position);
					j["rotation"] = {comp.rotation.x, comp.rotation.y, comp.rotation.z, comp.rotation.w};
					serializeVec3(j, "scale", comp.scale);
					serializeVec3(j, "eulerDegrees", comp.eulerDegrees);
					j["interpolate"] = comp.interpolate;
				},
				[](Scene& scene, entt::entity e, const void* jsonNode)
				{
					const auto& j = *static_cast<const nlohmann::ordered_json*>(jsonNode);
					auto& comp = scene.getRegistry().get_or_emplace<TransformComponent>(e);
					deserializeVec3(j, "position", comp.position);
					if (j.contains("rotation") && j["rotation"].is_array() && j["rotation"].size() == 4)
					{
						comp.rotation =
							Quaternion(j["rotation"][0], j["rotation"][1], j["rotation"][2], j["rotation"][3]);
					}
					deserializeVec3(j, "scale", comp.scale);
					deserializeVec3(j, "eulerDegrees", comp.eulerDegrees);
					if (j.contains("interpolate")) comp.interpolate = j["interpolate"].get<bool>();
				});

			// 3. CameraComponent
			attachSerializer(
				registry, "CameraComponent",
				[](const Scene& scene, entt::entity e, void* jsonNode)
				{
					auto& j = *static_cast<nlohmann::ordered_json*>(jsonNode);
					const auto& comp = scene.getRegistry().get<CameraComponent>(e);
					j["fov"] = comp.fov;
					j["nearZ"] = comp.nearZ;
					j["farZ"] = comp.farZ;
					j["isPrimary"] = comp.isPrimary;
					j["isOrthographic"] = comp.isOrthographic;
					j["orthoWidth"] = comp.orthoWidth;
					j["orthoHeight"] = comp.orthoHeight;
					j["interpolate"] = comp.interpolate;
				},
				[](Scene& scene, entt::entity e, const void* jsonNode)
				{
					const auto& j = *static_cast<const nlohmann::ordered_json*>(jsonNode);
					auto& comp = scene.getRegistry().get_or_emplace<CameraComponent>(e);
					if (j.contains("fov")) comp.fov = j["fov"].get<float>();
					if (j.contains("nearZ")) comp.nearZ = j["nearZ"].get<float>();
					if (j.contains("farZ")) comp.farZ = j["farZ"].get<float>();
					if (j.contains("isPrimary")) comp.isPrimary = j["isPrimary"].get<bool>();
					if (j.contains("isOrthographic")) comp.isOrthographic = j["isOrthographic"].get<bool>();
					if (j.contains("orthoWidth")) comp.orthoWidth = j["orthoWidth"].get<float>();
					if (j.contains("orthoHeight")) comp.orthoHeight = j["orthoHeight"].get<float>();
					if (j.contains("interpolate")) comp.interpolate = j["interpolate"].get<bool>();
				});
		}

		// Mesh renderer and light.
		void attachRenderSerializers(ComponentRegistry& registry)
		{
			// 4. MeshRendererComponent
			attachSerializer(
				registry, "MeshRendererComponent",
				[](const Scene& scene, entt::entity e, void* jsonNode)
				{
					auto& j = *static_cast<nlohmann::ordered_json*>(jsonNode);
					const auto& comp = scene.getRegistry().get<MeshRendererComponent>(e);
					j["meshPath"] = comp.meshPath;
					j["materialPath"] = comp.materialPath;
					j["castShadows"] = comp.castShadows;
					j["receiveShadows"] = comp.receiveShadows;
				},
				[](Scene& scene, entt::entity e, const void* jsonNode)
				{
					const auto& j = *static_cast<const nlohmann::ordered_json*>(jsonNode);
					auto& comp = scene.getRegistry().get_or_emplace<MeshRendererComponent>(e);
					if (j.contains("meshPath")) comp.meshPath = j["meshPath"].get<std::string>();
					if (j.contains("materialPath")) comp.materialPath = j["materialPath"].get<std::string>();
					if (j.contains("castShadows")) comp.castShadows = j["castShadows"].get<bool>();
					if (j.contains("receiveShadows")) comp.receiveShadows = j["receiveShadows"].get<bool>();
				});

			// 5. LightComponent
			attachSerializer(
				registry, "LightComponent",
				[](const Scene& scene, entt::entity e, void* jsonNode)
				{
					auto& j = *static_cast<nlohmann::ordered_json*>(jsonNode);
					const auto& comp = scene.getRegistry().get<LightComponent>(e);
					j["type"] = static_cast<uint8_t>(comp.type);
					serializeColor(j, "color", comp.color);
					j["intensity"] = comp.intensity;
					j["range"] = comp.range;
					j["spotInnerAngle"] = comp.spotInnerAngle;
					j["spotOuterAngle"] = comp.spotOuterAngle;
					j["castShadows"] = comp.castShadows;
					j["shadowBias"] = comp.shadowBias;
					j["shadowNormalBias"] = comp.shadowNormalBias;
					j["shadowSoftness"] = comp.shadowSoftness;
					j["shadowDistance"] = comp.shadowDistance;
				},
				[](Scene& scene, entt::entity e, const void* jsonNode)
				{
					const auto& j = *static_cast<const nlohmann::ordered_json*>(jsonNode);
					auto& comp = scene.getRegistry().get_or_emplace<LightComponent>(e);
					if (j.contains("type")) comp.type = static_cast<LightType>(j["type"].get<uint8_t>());
					deserializeColor(j, "color", comp.color);
					if (j.contains("intensity")) comp.intensity = j["intensity"].get<float>();
					if (j.contains("range")) comp.range = j["range"].get<float>();
					if (j.contains("spotInnerAngle")) comp.spotInnerAngle = j["spotInnerAngle"].get<float>();
					if (j.contains("spotOuterAngle")) comp.spotOuterAngle = j["spotOuterAngle"].get<float>();
					if (j.contains("castShadows")) comp.castShadows = j["castShadows"].get<bool>();
					if (j.contains("shadowBias")) comp.shadowBias = j["shadowBias"].get<float>();
					if (j.contains("shadowNormalBias")) comp.shadowNormalBias = j["shadowNormalBias"].get<float>();
					if (j.contains("shadowSoftness")) comp.shadowSoftness = j["shadowSoftness"].get<float>();
					if (j.contains("shadowDistance")) comp.shadowDistance = j["shadowDistance"].get<float>();
				});
		}

		// Scripts and prefab instances.
		void attachScriptAndPrefabSerializers(ComponentRegistry& registry)
		{
			// 9. ScriptsComponent
			attachSerializer(
				registry, "ScriptsComponent",
				[](const Scene& scene, entt::entity e, void* jsonNode)
				{
					auto& j = *static_cast<nlohmann::ordered_json*>(jsonNode);
					const auto& comp = scene.getRegistry().get<ScriptsComponent>(e);
					auto scriptsArray = nlohmann::ordered_json::array();
					for (const auto& scr : comp.scripts)
					{
						nlohmann::ordered_json item;
						item["name"] = scr.scriptName;
						item["enabled"] = scr.isEnabled;
						if (scr.instance)
						{
							std::string fields = scr.instance->serializeExposedFields();
							if (!fields.empty() && fields != "{}")
							{
								item["fields"] = fields;
							}
						}
						else if (!scr.serializedFieldsJson.empty())
						{
							item["fields"] = scr.serializedFieldsJson;
						}
						scriptsArray.push_back(item);
					}
					j["scripts"] = scriptsArray;

					if (!comp.missingScripts.empty())
					{
						auto missingArray = nlohmann::ordered_json::array();
						for (const auto& ms : comp.missingScripts)
						{
							nlohmann::ordered_json mItem;
							mItem["name"] = ms.scriptName;
							mItem["rawJson"] = ms.rawJson;
							missingArray.push_back(mItem);
						}
						j["missingScripts"] = missingArray;
					}
				},
				[](Scene& scene, entt::entity e, const void* jsonNode)
				{
					const auto& j = *static_cast<const nlohmann::ordered_json*>(jsonNode);
					auto& comp = scene.getRegistry().get_or_emplace<ScriptsComponent>(e);
					comp.scripts.clear();
					comp.missingScripts.clear();
					if (j.contains("scripts") && j["scripts"].is_array())
					{
						for (const auto& item : j["scripts"])
						{
							if (!item.is_object() || !item.contains("name") || !item["name"].is_string())
							{
								DF_LOG_WARN("Serialization", "Skipping script entry without a name");
								continue;
							}
							std::string name = item["name"].get<std::string>();
							bool enabled = item.value("enabled", true);
							std::string fields = item.value("fields", std::string());
							comp.scripts.push_back(ScriptInstance{name, nullptr, enabled, false, fields});
						}
					}

					if (j.contains("missingScripts") && j["missingScripts"].is_array())
					{
						for (const auto& item : j["missingScripts"])
						{
							if (!item.is_object() || !item.contains("name") || !item["name"].is_string())
							{
								continue;
							}
							MissingScriptData mData;
							mData.scriptName = item["name"].get<std::string>();
							mData.rawJson = item.value("rawJson", "");
							comp.missingScripts.push_back(std::move(mData));
						}
					}
				});

			// 10. PrefabInstanceComponent
			attachSerializer(
				registry, "PrefabInstanceComponent",
				[](const Scene& scene, entt::entity e, void* jsonNode)
				{
					auto& j = *static_cast<nlohmann::ordered_json*>(jsonNode);
					const auto& comp = scene.getRegistry().get<PrefabInstanceComponent>(e);
					j["prefabGuid"] = comp.prefabGuid;
					j["prefabPath"] = comp.prefabPath;
				},
				[](Scene& scene, entt::entity e, const void* jsonNode)
				{
					const auto& j = *static_cast<const nlohmann::ordered_json*>(jsonNode);
					auto& comp = scene.getRegistry().get_or_emplace<PrefabInstanceComponent>(e);
					if (j.contains("prefabGuid")) comp.prefabGuid = j["prefabGuid"].get<uint64_t>();
					if (j.contains("prefabPath")) comp.prefabPath = j["prefabPath"].get<std::string>();
				});
		}

		// Audio source, audio listener and HUD telemetry.
		void attachAudioAndHudSerializers(ComponentRegistry& registry)
		{
			// 18. AudioSourceComponent
			attachSerializer(
				registry, "AudioSourceComponent",
				[](const Scene& scene, entt::entity e, void* jsonNode)
				{
					auto& j = *static_cast<nlohmann::ordered_json*>(jsonNode);
					const auto& comp = scene.getRegistry().get<AudioSourceComponent>(e);
					j["clipPath"] = comp.clipPath;
					j["volume"] = comp.volume;
					j["pitch"] = comp.pitch;
					j["loop"] = comp.loop;
					j["spatialize3D"] = comp.spatialize3D;
					j["minDistance"] = comp.minDistance;
					j["maxDistance"] = comp.maxDistance;
					j["playOnStart"] = comp.playOnStart;
				},
				[](Scene& scene, entt::entity e, const void* jsonNode)
				{
					const auto& j = *static_cast<const nlohmann::ordered_json*>(jsonNode);
					auto& comp = scene.getRegistry().get_or_emplace<AudioSourceComponent>(e);
					if (j.contains("clipPath")) comp.clipPath = j["clipPath"].get<std::string>();
					if (j.contains("volume")) comp.volume = j["volume"].get<float>();
					if (j.contains("pitch")) comp.pitch = j["pitch"].get<float>();
					if (j.contains("loop")) comp.loop = j["loop"].get<bool>();
					if (j.contains("spatialize3D")) comp.spatialize3D = j["spatialize3D"].get<bool>();
					if (j.contains("minDistance")) comp.minDistance = j["minDistance"].get<float>();
					if (j.contains("maxDistance")) comp.maxDistance = j["maxDistance"].get<float>();
					if (j.contains("playOnStart")) comp.playOnStart = j["playOnStart"].get<bool>();
				});

			// 19. AudioListenerComponent
			attachSerializer(
				registry, "AudioListenerComponent",
				[](const Scene& scene, entt::entity e, void* jsonNode)
				{
					auto& j = *static_cast<nlohmann::ordered_json*>(jsonNode);
					const auto& comp = scene.getRegistry().get<AudioListenerComponent>(e);
					j["active"] = comp.active;
					j["masterVolume"] = comp.masterVolume;
				},
				[](Scene& scene, entt::entity e, const void* jsonNode)
				{
					const auto& j = *static_cast<const nlohmann::ordered_json*>(jsonNode);
					auto& comp = scene.getRegistry().get_or_emplace<AudioListenerComponent>(e);
					if (j.contains("active")) comp.active = j["active"].get<bool>();
					if (j.contains("masterVolume")) comp.masterVolume = j["masterVolume"].get<float>();
				});

			// 20. HUDTelemetryComponent
			attachSerializer(
				registry, "HUDTelemetryComponent",
				[](const Scene& scene, entt::entity e, void* jsonNode)
				{
					auto& j = *static_cast<nlohmann::ordered_json*>(jsonNode);
					const auto& comp = scene.getRegistry().get<HUDTelemetryComponent>(e);
					j["showOverlay"] = comp.showOverlay;
					j["showHotkeys"] = comp.showHotkeys;
					j["customBannerText"] = comp.customBannerText;
				},
				[](Scene& scene, entt::entity e, const void* jsonNode)
				{
					const auto& j = *static_cast<const nlohmann::ordered_json*>(jsonNode);
					auto& comp = scene.getRegistry().get_or_emplace<HUDTelemetryComponent>(e);
					if (j.contains("showOverlay")) comp.showOverlay = j["showOverlay"].get<bool>();
					if (j.contains("showHotkeys")) comp.showHotkeys = j["showHotkeys"].get<bool>();
					if (j.contains("customBannerText"))
						comp.customBannerText = j["customBannerText"].get<std::string>();
				});
		}

		// Decals.
		void attachDecalSerializers(ComponentRegistry& registry)
		{
			// 22. DecalComponent
			attachSerializer(
				registry, "DecalComponent",
				[](const Scene& scene, entt::entity e, void* jsonNode)
				{
					auto& j = *static_cast<nlohmann::ordered_json*>(jsonNode);
					const auto& comp = scene.getRegistry().get<DecalComponent>(e);
					j["albedoTexturePath"] = comp.albedoTexturePath;
					j["normalTexturePath"] = comp.normalTexturePath;
					serializeColor(j, "color", comp.color);
					j["normalStrength"] = comp.normalStrength;
					j["roughness"] = comp.roughness;
					j["fadeDistance"] = comp.fadeDistance;
					serializeVec3(j, "extents", comp.extents);
				},
				[](Scene& scene, entt::entity e, const void* jsonNode)
				{
					const auto& j = *static_cast<const nlohmann::ordered_json*>(jsonNode);
					auto& comp = scene.getRegistry().get_or_emplace<DecalComponent>(e);
					if (j.contains("albedoTexturePath"))
						comp.albedoTexturePath = j["albedoTexturePath"].get<std::string>();
					if (j.contains("normalTexturePath"))
						comp.normalTexturePath = j["normalTexturePath"].get<std::string>();
					deserializeColor(j, "color", comp.color);
					if (j.contains("normalStrength")) comp.normalStrength = j["normalStrength"].get<float>();
					if (j.contains("roughness")) comp.roughness = j["roughness"].get<float>();
					if (j.contains("fadeDistance")) comp.fadeDistance = j["fadeDistance"].get<float>();
					deserializeVec3(j, "extents", comp.extents);
				});
		}
	}

	void registerComponentSerializers(TypeRegistry& registry)
	{
		attachSceneSerializers(registry);
		attachRenderSerializers(registry);
		attachScriptAndPrefabSerializers(registry);
		attachAudioAndHudSerializers(registry);
		attachDecalSerializers(registry);
		registerWorldComponentSerializers(registry);
	}
}
