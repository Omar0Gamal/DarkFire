#include "Reflection.h"
#include "ReflectionJsonHelpers.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include <nlohmann/json.hpp>

namespace df
{
	using TypeRegistry = ComponentRegistry;

	using namespace reflection;

	void registerEnvironmentComponentSerializers(ComponentRegistry& registry);

	namespace
	{
		// Rigidbody and collider.
		void attachPhysicsSerializers(ComponentRegistry& registry)
		{
			// 6. RigidbodyComponent
			attachSerializer(
				registry, "RigidbodyComponent",
				[](const Scene& scene, entt::entity e, void* jsonNode)
				{
					auto& j = *static_cast<nlohmann::ordered_json*>(jsonNode);
					const auto& comp = scene.getRegistry().get<RigidbodyComponent>(e);
					j["mass"] = comp.mass;
					j["drag"] = comp.drag;
					j["angularDrag"] = comp.angularDrag;
					j["isKinematic"] = comp.isKinematic;
					j["useGravity"] = comp.useGravity;
					j["restitution"] = comp.restitution;
					j["friction"] = comp.friction;
				},
				[](Scene& scene, entt::entity e, const void* jsonNode)
				{
					const auto& j = *static_cast<const nlohmann::ordered_json*>(jsonNode);
					auto& comp = scene.getRegistry().get_or_emplace<RigidbodyComponent>(e);
					if (j.contains("mass")) comp.mass = j["mass"].get<float>();
					if (j.contains("drag")) comp.drag = j["drag"].get<float>();
					if (j.contains("angularDrag")) comp.angularDrag = j["angularDrag"].get<float>();
					if (j.contains("isKinematic")) comp.isKinematic = j["isKinematic"].get<bool>();
					if (j.contains("useGravity")) comp.useGravity = j["useGravity"].get<bool>();
					if (j.contains("restitution")) comp.restitution = j["restitution"].get<float>();
					if (j.contains("friction")) comp.friction = j["friction"].get<float>();
				});

			// 7. ColliderComponent
			attachSerializer(
				registry, "ColliderComponent",
				[](const Scene& scene, entt::entity e, void* jsonNode)
				{
					auto& j = *static_cast<nlohmann::ordered_json*>(jsonNode);
					const auto& comp = scene.getRegistry().get<ColliderComponent>(e);
					j["shape"] = static_cast<uint8_t>(comp.shape);
					serializeVec3(j, "size", comp.size);
					j["radius"] = comp.radius;
					j["height"] = comp.height;
					j["isTrigger"] = comp.isTrigger;
					j["layer"] = comp.layer;
				},
				[](Scene& scene, entt::entity e, const void* jsonNode)
				{
					const auto& j = *static_cast<const nlohmann::ordered_json*>(jsonNode);
					auto& comp = scene.getRegistry().get_or_emplace<ColliderComponent>(e);
					if (j.contains("shape")) comp.shape = static_cast<ColliderShape>(j["shape"].get<uint8_t>());
					deserializeVec3(j, "size", comp.size);
					if (j.contains("radius")) comp.radius = j["radius"].get<float>();
					if (j.contains("height")) comp.height = j["height"].get<float>();
					if (j.contains("isTrigger")) comp.isTrigger = j["isTrigger"].get<bool>();
					if (j.contains("layer")) comp.layer = j["layer"].get<uint8_t>();
				});
		}

		// Particle emitter and environment.
		void attachParticleAndEnvironmentSerializers(ComponentRegistry& registry)
		{
			// 8. ParticleEmitterComponent
			attachSerializer(
				registry, "ParticleEmitterComponent",
				[](const Scene& scene, entt::entity e, void* jsonNode)
				{
					auto& j = *static_cast<nlohmann::ordered_json*>(jsonNode);
					const auto& comp = scene.getRegistry().get<ParticleEmitterComponent>(e);
					j["maxParticles"] = comp.maxParticles;
					j["emissionRate"] = comp.emissionRate;
					j["lifetime"] = comp.lifetime;
					serializeVec3(j, "startVelocity", comp.startVelocity);
					j["velocityRandomness"] = comp.velocityRandomness;
					j["gravityScale"] = comp.gravityScale;
					j["startSize"] = comp.startSize;
					j["endSize"] = comp.endSize;
					serializeColor(j, "startColor", comp.startColor);
					serializeColor(j, "endColor", comp.endColor);
					j["blendMode"] = static_cast<uint8_t>(comp.blendMode);
					j["simulationSpace"] = static_cast<uint8_t>(comp.simulationSpace);
					j["looping"] = comp.looping;
					j["playOnStart"] = comp.playOnStart;
					j["texturePath"] = comp.texturePath;
				},
				[](Scene& scene, entt::entity e, const void* jsonNode)
				{
					const auto& j = *static_cast<const nlohmann::ordered_json*>(jsonNode);
					auto& comp = scene.getRegistry().get_or_emplace<ParticleEmitterComponent>(e);
					if (j.contains("maxParticles")) comp.maxParticles = j["maxParticles"].get<int>();
					if (j.contains("emissionRate")) comp.emissionRate = j["emissionRate"].get<float>();
					if (j.contains("lifetime")) comp.lifetime = j["lifetime"].get<float>();
					deserializeVec3(j, "startVelocity", comp.startVelocity);
					if (j.contains("velocityRandomness"))
						comp.velocityRandomness = j["velocityRandomness"].get<float>();
					if (j.contains("gravityScale")) comp.gravityScale = j["gravityScale"].get<float>();
					if (j.contains("startSize")) comp.startSize = j["startSize"].get<float>();
					if (j.contains("endSize")) comp.endSize = j["endSize"].get<float>();
					deserializeColor(j, "startColor", comp.startColor);
					deserializeColor(j, "endColor", comp.endColor);
					if (j.contains("blendMode"))
						comp.blendMode = static_cast<ParticleBlendMode>(j["blendMode"].get<uint8_t>());
					if (j.contains("simulationSpace"))
						comp.simulationSpace = static_cast<SimulationSpace>(j["simulationSpace"].get<uint8_t>());
					if (j.contains("looping")) comp.looping = j["looping"].get<bool>();
					if (j.contains("playOnStart")) comp.playOnStart = j["playOnStart"].get<bool>();
					if (j.contains("texturePath")) comp.texturePath = j["texturePath"].get<std::string>();
				});

			// 13. EnvironmentComponent
			attachSerializer(
				registry, "EnvironmentComponent",
				[](const Scene& scene, entt::entity e, void* jsonNode)
				{
					auto& j = *static_cast<nlohmann::ordered_json*>(jsonNode);
					const auto& comp = scene.getRegistry().get<EnvironmentComponent>(e);
					j["skyType"] = static_cast<uint8_t>(comp.skyType);
					serializeColor(j, "skyColor", comp.skyColor);
					serializeColor(j, "horizonColor", comp.horizonColor);
					serializeColor(j, "groundColor", comp.groundColor);
					serializeColor(j, "ambientColor", comp.ambientColor);
					j["skyIntensity"] = comp.skyIntensity;
					j["skyLightingScale"] = comp.skyLightingScale;
					j["skyboxTexturePath"] = comp.skyboxTexturePath;
					j["enableFog"] = comp.enableFog;
					serializeColor(j, "fogColor", comp.fogColor);
					j["fogDensity"] = comp.fogDensity;
					j["fogHeightFalloff"] = comp.fogHeightFalloff;
					j["fogSunScattering"] = comp.fogSunScattering;
				},
				[](Scene& scene, entt::entity e, const void* jsonNode)
				{
					const auto& j = *static_cast<const nlohmann::ordered_json*>(jsonNode);
					auto& comp = scene.getRegistry().get_or_emplace<EnvironmentComponent>(e);
					if (j.contains("skyType")) comp.skyType = static_cast<SkyType>(j["skyType"].get<uint8_t>());
					deserializeColor(j, "skyColor", comp.skyColor);
					deserializeColor(j, "horizonColor", comp.horizonColor);
					deserializeColor(j, "groundColor", comp.groundColor);
					deserializeColor(j, "ambientColor", comp.ambientColor);
					if (j.contains("skyIntensity")) comp.skyIntensity = j["skyIntensity"].get<float>();
					else if (j.contains("ambientEnergy"))
						comp.skyIntensity = j["ambientEnergy"].get<float>(); // legacy key
					if (j.contains("skyLightingScale")) comp.skyLightingScale = j["skyLightingScale"].get<float>();
					if (j.contains("skyboxTexturePath"))
						comp.skyboxTexturePath = j["skyboxTexturePath"].get<std::string>();
					if (j.contains("enableFog")) comp.enableFog = j["enableFog"].get<bool>();
					deserializeColor(j, "fogColor", comp.fogColor);
					if (j.contains("fogDensity")) comp.fogDensity = j["fogDensity"].get<float>();
					if (j.contains("fogHeightFalloff")) comp.fogHeightFalloff = j["fogHeightFalloff"].get<float>();
					if (j.contains("fogSunScattering")) comp.fogSunScattering = j["fogSunScattering"].get<float>();
				});
		}

		// Post-processing.
		void attachPostProcessingSerializer(ComponentRegistry& registry)
		{
			// 14. PostProcessingComponent
			attachSerializer(
				registry, "PostProcessingComponent",
				[](const Scene& scene, entt::entity e, void* jsonNode)
				{
					auto& j = *static_cast<nlohmann::ordered_json*>(jsonNode);
					const auto& comp = scene.getRegistry().get<PostProcessingComponent>(e);
					j["renderPipeline"] = comp.renderPipeline;
					j["enableShadows"] = comp.enableShadows;
					j["enablePCSS"] = comp.enablePCSS;
					j["enableContactShadows"] = comp.enableContactShadows;
					j["enableTessellation"] = comp.enableTessellation;
					j["tessellationFactor"] = comp.tessellationFactor;
					j["meshLodBias"] = comp.meshLodBias;
					j["enableTonemapping"] = comp.enableTonemapping;
					j["tonemapper"] = static_cast<uint8_t>(comp.tonemapper);
					j["exposure"] = comp.exposure;
					j["gamma"] = comp.gamma;
					j["enableAutoExposure"] = comp.enableAutoExposure;
					j["autoExposureMinEV"] = comp.autoExposureMinEV;
					j["autoExposureMaxEV"] = comp.autoExposureMaxEV;
					j["exposureSpeed"] = comp.autoExposureSpeed;
					j["minExposure"] = comp.minExposure;
					j["maxExposure"] = comp.maxExposure;
					j["contrast"] = comp.contrast;
					j["saturation"] = comp.saturation;
					j["vignetteIntensity"] = comp.vignetteIntensity;
					j["colorTemperature"] = comp.colorTemperature;
					j["enableBoxProjectedIBL"] = comp.enableBoxProjectedIBL;
					serializeVec3(j, "iblBoxCenter", comp.iblBoxCenter);
					serializeVec3(j, "iblBoxExtents", comp.iblBoxExtents);
					j["enableFXAA"] = comp.enableFXAA;
					j["fxaaSubpix"] = comp.fxaaSubpix;
					j["fxaaEdgeThreshold"] = comp.fxaaEdgeThreshold;
					j["fxaaEdgeThresholdMin"] = comp.fxaaEdgeThresholdMin;
					j["casSharpening"] = comp.casSharpening;
					j["localExposure"] = comp.localExposure;
					j["enableSSAO"] = comp.enableSSAO;
					j["ssaoRadius"] = comp.ssaoRadius;
					j["ssaoBias"] = comp.ssaoBias;
					j["ssaoIntensity"] = comp.ssaoIntensity;
					j["ssaoDirectLightInfluence"] = comp.ssaoDirectLightInfluence;
					j["enableBloom"] = comp.enableBloom;
					j["bloomThreshold"] = comp.bloomThreshold;
					j["bloomIntensity"] = comp.bloomIntensity;
					j["enableSSR"] = comp.enableSSR;
					j["ssrMaxDistance"] = comp.ssrMaxDistance;
					j["ssrThickness"] = comp.ssrThickness;
					j["ssrRoughnessCutoff"] = comp.ssrRoughnessCutoff;
					j["ssrIntensity"] = comp.ssrIntensity;
					j["ssrStepCount"] = comp.ssrStepCount;
					j["enableSSS"] = comp.enableSSS;
					j["sssRadius"] = comp.sssRadius;
					j["sssMaxDepthDiff"] = comp.sssMaxDepthDiff;
				},
				[](Scene& scene, entt::entity e, const void* jsonNode)
				{
					const auto& j = *static_cast<const nlohmann::ordered_json*>(jsonNode);
					auto& comp = scene.getRegistry().get_or_emplace<PostProcessingComponent>(e);
					if (j.contains("renderPipeline")) comp.renderPipeline = j["renderPipeline"].get<uint8_t>();
					if (j.contains("enableShadows")) comp.enableShadows = j["enableShadows"].get<bool>();
					if (j.contains("enablePCSS")) comp.enablePCSS = j["enablePCSS"].get<bool>();
					if (j.contains("enableContactShadows"))
						comp.enableContactShadows = j["enableContactShadows"].get<bool>();
					if (j.contains("enableTessellation")) comp.enableTessellation = j["enableTessellation"].get<bool>();
					if (j.contains("tessellationFactor"))
						comp.tessellationFactor = j["tessellationFactor"].get<float>();
					if (j.contains("meshLodBias")) comp.meshLodBias = j["meshLodBias"].get<int32_t>();
					if (j.contains("enableTonemapping")) comp.enableTonemapping = j["enableTonemapping"].get<bool>();
					if (j.contains("tonemapper"))
						comp.tonemapper = static_cast<TonemapperType>(j["tonemapper"].get<uint8_t>());
					if (j.contains("exposure")) comp.exposure = j["exposure"].get<float>();
					if (j.contains("gamma")) comp.gamma = j["gamma"].get<float>();
					if (j.contains("enableAutoExposure")) comp.enableAutoExposure = j["enableAutoExposure"].get<bool>();
					if (j.contains("autoExposureMinEV")) comp.autoExposureMinEV = j["autoExposureMinEV"].get<float>();
					if (j.contains("autoExposureMaxEV")) comp.autoExposureMaxEV = j["autoExposureMaxEV"].get<float>();
					if (j.contains("autoExposureSpeed"))
						comp.autoExposureSpeed = comp.autoExposureSpeedUp = comp.autoExposureSpeedDown =
							j["autoExposureSpeed"].get<float>();
					if (j.contains("exposureSpeed"))
						comp.autoExposureSpeed = comp.autoExposureSpeedUp = comp.autoExposureSpeedDown =
							j["exposureSpeed"].get<float>();
					if (j.contains("minExposure")) comp.minExposure = j["minExposure"].get<float>();
					if (j.contains("maxExposure")) comp.maxExposure = j["maxExposure"].get<float>();
					if (j.contains("contrast")) comp.contrast = j["contrast"].get<float>();
					if (j.contains("saturation")) comp.saturation = j["saturation"].get<float>();
					if (j.contains("vignetteIntensity")) comp.vignetteIntensity = j["vignetteIntensity"].get<float>();
					if (j.contains("colorTemperature")) comp.colorTemperature = j["colorTemperature"].get<float>();
					if (j.contains("enableBoxProjectedIBL"))
						comp.enableBoxProjectedIBL = j["enableBoxProjectedIBL"].get<bool>();
					deserializeVec3(j, "iblBoxCenter", comp.iblBoxCenter);
					deserializeVec3(j, "iblBoxExtents", comp.iblBoxExtents);
					if (j.contains("enableFXAA")) comp.enableFXAA = j["enableFXAA"].get<bool>();
					if (j.contains("fxaaSubpix")) comp.fxaaSubpix = j["fxaaSubpix"].get<float>();
					if (j.contains("fxaaEdgeThreshold")) comp.fxaaEdgeThreshold = j["fxaaEdgeThreshold"].get<float>();
					if (j.contains("fxaaEdgeThresholdMin"))
						comp.fxaaEdgeThresholdMin = j["fxaaEdgeThresholdMin"].get<float>();
					if (j.contains("casSharpening")) comp.casSharpening = j["casSharpening"].get<float>();
					if (j.contains("localExposure")) comp.localExposure = j["localExposure"].get<float>();
					if (j.contains("enableSSAO")) comp.enableSSAO = j["enableSSAO"].get<bool>();
					if (j.contains("ssaoRadius")) comp.ssaoRadius = j["ssaoRadius"].get<float>();
					if (j.contains("ssaoBias")) comp.ssaoBias = j["ssaoBias"].get<float>();
					if (j.contains("ssaoIntensity")) comp.ssaoIntensity = j["ssaoIntensity"].get<float>();
					if (j.contains("ssaoDirectLightInfluence"))
						comp.ssaoDirectLightInfluence = j["ssaoDirectLightInfluence"].get<float>();
					if (j.contains("enableBloom")) comp.enableBloom = j["enableBloom"].get<bool>();
					if (j.contains("bloomThreshold")) comp.bloomThreshold = j["bloomThreshold"].get<float>();
					if (j.contains("bloomIntensity")) comp.bloomIntensity = j["bloomIntensity"].get<float>();
					if (j.contains("enableSSR")) comp.enableSSR = j["enableSSR"].get<bool>();
					if (j.contains("ssrMaxDistance")) comp.ssrMaxDistance = j["ssrMaxDistance"].get<float>();
					if (j.contains("ssrThickness")) comp.ssrThickness = j["ssrThickness"].get<float>();
					if (j.contains("ssrRoughnessCutoff"))
						comp.ssrRoughnessCutoff = j["ssrRoughnessCutoff"].get<float>();
					if (j.contains("ssrIntensity")) comp.ssrIntensity = j["ssrIntensity"].get<float>();
					if (j.contains("ssrStepCount")) comp.ssrStepCount = j["ssrStepCount"].get<uint32_t>();
					if (j.contains("enableSSS")) comp.enableSSS = j["enableSSS"].get<bool>();
					if (j.contains("sssRadius")) comp.sssRadius = j["sssRadius"].get<float>();
					if (j.contains("sssMaxDepthDiff")) comp.sssMaxDepthDiff = j["sssMaxDepthDiff"].get<float>();
				});
		}
	}

	void registerWorldComponentSerializers(ComponentRegistry& registry)
	{
		attachPhysicsSerializers(registry);
		attachParticleAndEnvironmentSerializers(registry);
		attachPostProcessingSerializer(registry);
		registerEnvironmentComponentSerializers(registry);
	}
}
