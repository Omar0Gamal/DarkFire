#include "Reflection.h"
#include "ReflectionJsonHelpers.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include <nlohmann/json.hpp>

namespace df
{
	using namespace reflection;

	// Terrain, foliage, water, probes, splines and DDGI volumes. Called from registerWorldComponentSerializers.
	namespace
	{
		// Terrain and foliage.
		void attachTerrainAndFoliageSerializers(ComponentRegistry& registry)
		{
			// 15. TerrainComponent
			attachSerializer(
				registry, "TerrainComponent",
				[](const Scene& scene, entt::entity e, void* jsonNode)
				{
					auto& j = *static_cast<nlohmann::ordered_json*>(jsonNode);
					const auto& comp = scene.getRegistry().get<TerrainComponent>(e);
					j["resolution"] = comp.resolution;
					j["worldSize"] = comp.worldSize;
					j["maxHeight"] = comp.maxHeight;
					j["seed"] = comp.seed;
					j["octaves"] = comp.octaves;
					j["frequency"] = comp.frequency;
					j["persistence"] = comp.persistence;
					j["lacunarity"] = comp.lacunarity;
					j["ridgeWeight"] = comp.ridgeWeight;
					j["isIsland"] = comp.isIsland;
					j["islandRadius"] = comp.islandRadius;
					j["coastlineFalloff"] = comp.coastlineFalloff;
					j["seaFloorDepth"] = comp.seaFloorDepth;
					j["sandHeight"] = comp.sandHeight;
					j["cliffSlopeThreshold"] = comp.cliffSlopeThreshold;
					j["snowHeight"] = comp.snowHeight;
				},
				[](Scene& scene, entt::entity e, const void* jsonNode)
				{
					const auto& j = *static_cast<const nlohmann::ordered_json*>(jsonNode);
					auto& comp = scene.getRegistry().get_or_emplace<TerrainComponent>(e);
					if (j.contains("resolution")) comp.resolution = j["resolution"].get<uint32_t>();
					if (j.contains("worldSize")) comp.worldSize = j["worldSize"].get<float>();
					if (j.contains("maxHeight")) comp.maxHeight = j["maxHeight"].get<float>();
					if (j.contains("seed")) comp.seed = j["seed"].get<uint32_t>();
					if (j.contains("octaves")) comp.octaves = j["octaves"].get<uint32_t>();
					if (j.contains("frequency")) comp.frequency = j["frequency"].get<float>();
					if (j.contains("persistence")) comp.persistence = j["persistence"].get<float>();
					if (j.contains("lacunarity")) comp.lacunarity = j["lacunarity"].get<float>();
					if (j.contains("ridgeWeight")) comp.ridgeWeight = j["ridgeWeight"].get<float>();
					if (j.contains("isIsland")) comp.isIsland = j["isIsland"].get<bool>();
					if (j.contains("islandRadius")) comp.islandRadius = j["islandRadius"].get<float>();
					if (j.contains("coastlineFalloff")) comp.coastlineFalloff = j["coastlineFalloff"].get<float>();
					if (j.contains("seaFloorDepth")) comp.seaFloorDepth = j["seaFloorDepth"].get<float>();
					if (j.contains("sandHeight")) comp.sandHeight = j["sandHeight"].get<float>();
					if (j.contains("cliffSlopeThreshold"))
						comp.cliffSlopeThreshold = j["cliffSlopeThreshold"].get<float>();
					if (j.contains("snowHeight")) comp.snowHeight = j["snowHeight"].get<float>();
				});

			// 16. FoliageComponent
			attachSerializer(
				registry, "FoliageComponent",
				[](const Scene& scene, entt::entity e, void* jsonNode)
				{
					auto& j = *static_cast<nlohmann::ordered_json*>(jsonNode);
					const auto& comp = scene.getRegistry().get<FoliageComponent>(e);
					j["bladeCount"] = comp.bladeCount;
					serializeVec2(j, "patchDimensions", comp.patchDimensions);
					j["bladeHeightMin"] = comp.bladeHeightMin;
					j["bladeHeightMax"] = comp.bladeHeightMax;
					j["bladeWidth"] = comp.bladeWidth;
					j["windSpeed"] = comp.windSpeed;
					j["windStrength"] = comp.windStrength;
					j["windFrequency"] = comp.windFrequency;
					j["maxDrawDistance"] = comp.maxDrawDistance;
					serializeColor(j, "rootColor", comp.rootColor);
					serializeColor(j, "tipColor", comp.tipColor);
					j["snapToTerrain"] = comp.snapToTerrain;
					j["minAltitude"] = comp.minAltitude;
					j["maxAltitude"] = comp.maxAltitude;
					j["maxSlope"] = comp.maxSlope;
				},
				[](Scene& scene, entt::entity e, const void* jsonNode)
				{
					const auto& j = *static_cast<const nlohmann::ordered_json*>(jsonNode);
					auto& comp = scene.getRegistry().get_or_emplace<FoliageComponent>(e);
					if (j.contains("bladeCount")) comp.bladeCount = j["bladeCount"].get<uint32_t>();
					deserializeVec2(j, "patchDimensions", comp.patchDimensions);
					if (j.contains("bladeHeightMin")) comp.bladeHeightMin = j["bladeHeightMin"].get<float>();
					if (j.contains("bladeHeightMax")) comp.bladeHeightMax = j["bladeHeightMax"].get<float>();
					if (j.contains("bladeWidth")) comp.bladeWidth = j["bladeWidth"].get<float>();
					if (j.contains("windSpeed")) comp.windSpeed = j["windSpeed"].get<float>();
					if (j.contains("windStrength")) comp.windStrength = j["windStrength"].get<float>();
					if (j.contains("windFrequency")) comp.windFrequency = j["windFrequency"].get<float>();
					if (j.contains("maxDrawDistance")) comp.maxDrawDistance = j["maxDrawDistance"].get<float>();
					deserializeColor(j, "rootColor", comp.rootColor);
					deserializeColor(j, "tipColor", comp.tipColor);
					if (j.contains("snapToTerrain")) comp.snapToTerrain = j["snapToTerrain"].get<bool>();
					if (j.contains("minAltitude")) comp.minAltitude = j["minAltitude"].get<float>();
					if (j.contains("maxAltitude")) comp.maxAltitude = j["maxAltitude"].get<float>();
					if (j.contains("maxSlope")) comp.maxSlope = j["maxSlope"].get<float>();
				});
		}

		// Water and reflection probes.
		void attachWaterAndProbeSerializers(ComponentRegistry& registry)
		{
			// 17. WaterComponent
			attachSerializer(
				registry, "WaterComponent",
				[](const Scene& scene, entt::entity e, void* jsonNode)
				{
					auto& j = *static_cast<nlohmann::ordered_json*>(jsonNode);
					const auto& comp = scene.getRegistry().get<WaterComponent>(e);
					j["waterLevel"] = comp.waterLevel;
					j["planeSize"] = comp.planeSize;
					j["gridResolution"] = comp.gridResolution;
					j["waveAmplitude"] = comp.waveAmplitude;
					j["waveFrequency"] = comp.waveFrequency;
					j["waveSpeed"] = comp.waveSpeed;
					j["waveSteepness"] = comp.waveSteepness;
					serializeColor(j, "shallowColor", comp.shallowColor);
					serializeColor(j, "deepColor", comp.deepColor);
					serializeColor(j, "foamColor", comp.foamColor);
					j["depthAbsorption"] = comp.depthAbsorption;
					j["foamDepthThreshold"] = comp.foamDepthThreshold;
					j["refractionStrength"] = comp.refractionStrength;
					j["causticsIntensity"] = comp.causticsIntensity;
					j["buoyancyDensity"] = comp.buoyancyDensity;
					j["fluidDrag"] = comp.fluidDrag;
				},
				[](Scene& scene, entt::entity e, const void* jsonNode)
				{
					const auto& j = *static_cast<const nlohmann::ordered_json*>(jsonNode);
					auto& comp = scene.getRegistry().get_or_emplace<WaterComponent>(e);
					if (j.contains("waterLevel")) comp.waterLevel = j["waterLevel"].get<float>();
					if (j.contains("planeSize")) comp.planeSize = j["planeSize"].get<float>();
					if (j.contains("gridResolution")) comp.gridResolution = j["gridResolution"].get<uint32_t>();
					if (j.contains("waveAmplitude")) comp.waveAmplitude = j["waveAmplitude"].get<float>();
					if (j.contains("waveFrequency")) comp.waveFrequency = j["waveFrequency"].get<float>();
					if (j.contains("waveSpeed")) comp.waveSpeed = j["waveSpeed"].get<float>();
					if (j.contains("waveSteepness")) comp.waveSteepness = j["waveSteepness"].get<float>();
					deserializeColor(j, "shallowColor", comp.shallowColor);
					deserializeColor(j, "deepColor", comp.deepColor);
					deserializeColor(j, "foamColor", comp.foamColor);
					if (j.contains("depthAbsorption")) comp.depthAbsorption = j["depthAbsorption"].get<float>();
					if (j.contains("foamDepthThreshold"))
						comp.foamDepthThreshold = j["foamDepthThreshold"].get<float>();
					if (j.contains("refractionStrength"))
						comp.refractionStrength = j["refractionStrength"].get<float>();
					if (j.contains("causticsIntensity")) comp.causticsIntensity = j["causticsIntensity"].get<float>();
					if (j.contains("buoyancyDensity")) comp.buoyancyDensity = j["buoyancyDensity"].get<float>();
					if (j.contains("fluidDrag")) comp.fluidDrag = j["fluidDrag"].get<float>();
				});

			// 21. ReflectionProbeComponent
			attachSerializer(
				registry, "ReflectionProbeComponent",
				[](const Scene& scene, entt::entity e, void* jsonNode)
				{
					auto& j = *static_cast<nlohmann::ordered_json*>(jsonNode);
					const auto& comp = scene.getRegistry().get<ReflectionProbeComponent>(e);
					serializeVec3(j, "boxExtents", comp.boxExtents);
					j["intensity"] = comp.intensity;
					j["boxProjection"] = comp.boxProjection;
					j["captureSceneGeometry"] = comp.captureSceneGeometry;
					j["resolution"] = comp.resolution;
					j["bakedCubemapPath"] = comp.bakedCubemapPath;
				},
				[](Scene& scene, entt::entity e, const void* jsonNode)
				{
					const auto& j = *static_cast<const nlohmann::ordered_json*>(jsonNode);
					auto& comp = scene.getRegistry().get_or_emplace<ReflectionProbeComponent>(e);
					deserializeVec3(j, "boxExtents", comp.boxExtents);
					if (j.contains("intensity")) comp.intensity = j["intensity"].get<float>();
					if (j.contains("boxProjection")) comp.boxProjection = j["boxProjection"].get<bool>();
					if (j.contains("captureSceneGeometry"))
						comp.captureSceneGeometry = j["captureSceneGeometry"].get<bool>();
					if (j.contains("resolution")) comp.resolution = j["resolution"].get<uint32_t>();
					if (j.contains("bakedCubemapPath"))
						comp.bakedCubemapPath = j["bakedCubemapPath"].get<std::string>();
				});
		}

		// Splines and DDGI probe volumes.
		void attachSplineAndDdgiSerializers(ComponentRegistry& registry)
		{
			// 23. SplineComponent
			attachSerializer(
				registry, "SplineComponent",
				[](const Scene& scene, entt::entity e, void* jsonNode)
				{
					auto& j = *static_cast<nlohmann::ordered_json*>(jsonNode);
					const auto& comp = scene.getRegistry().get<SplineComponent>(e);
					auto pts = nlohmann::ordered_json::array();
					for (const auto& pt : comp.controlPoints) pts.push_back({pt.x, pt.y, pt.z});
					j["controlPoints"] = pts;
					j["isClosedLoop"] = comp.isClosedLoop;
				},
				[](Scene& scene, entt::entity e, const void* jsonNode)
				{
					const auto& j = *static_cast<const nlohmann::ordered_json*>(jsonNode);
					auto& comp = scene.getRegistry().get_or_emplace<SplineComponent>(e);
					if (j.contains("controlPoints") && j["controlPoints"].is_array())
					{
						comp.controlPoints.clear();
						for (const auto& item : j["controlPoints"])
							if (item.is_array() && item.size() == 3)
								comp.controlPoints.emplace_back(item[0].get<float>(), item[1].get<float>(),
									item[2].get<float>());
					}
					if (j.contains("isClosedLoop")) comp.isClosedLoop = j["isClosedLoop"].get<bool>();
				});

			// 24. DDGIProbeVolumeComponent
			attachSerializer(
				registry, "DDGIProbeVolumeComponent",
				[](const Scene& scene, entt::entity e, void* jsonNode)
				{
					auto& j = *static_cast<nlohmann::ordered_json*>(jsonNode);
					const auto& comp = scene.getRegistry().get<DDGIProbeVolumeComponent>(e);
					j["enabled"] = comp.enabled;
					serializeVec3(j, "origin", comp.origin);
					serializeVec3(j, "probeCounts", comp.probeCounts);
					j["probeSpacing"] = comp.probeSpacing;
					j["normalBias"] = comp.normalBias;
					j["hysteresis"] = comp.hysteresis;
					j["intensity"] = comp.intensity;
					j["energyPreservation"] = comp.energyPreservation;
					j["albedoBoost"] = comp.albedoBoost;
					j["unoccludedSkyFraction"] = comp.unoccludedSkyFraction;
				},
				[](Scene& scene, entt::entity e, const void* jsonNode)
				{
					const auto& j = *static_cast<const nlohmann::ordered_json*>(jsonNode);
					auto& comp = scene.getRegistry().get_or_emplace<DDGIProbeVolumeComponent>(e);
					if (j.contains("enabled")) comp.enabled = j["enabled"].get<bool>();
					deserializeVec3(j, "origin", comp.origin);
					deserializeVec3(j, "probeCounts", comp.probeCounts);
					if (j.contains("probeSpacing")) comp.probeSpacing = j["probeSpacing"].get<float>();
					if (j.contains("normalBias")) comp.normalBias = j["normalBias"].get<float>();
					if (j.contains("hysteresis")) comp.hysteresis = j["hysteresis"].get<float>();
					if (j.contains("intensity")) comp.intensity = j["intensity"].get<float>();
					if (j.contains("energyPreservation"))
						comp.energyPreservation = j["energyPreservation"].get<float>();
					if (j.contains("albedoBoost")) comp.albedoBoost = j["albedoBoost"].get<float>();
					if (j.contains("unoccludedSkyFraction"))
						comp.unoccludedSkyFraction = j["unoccludedSkyFraction"].get<float>();
				});
		}
	}

	void registerEnvironmentComponentSerializers(ComponentRegistry& registry)
	{
		attachTerrainAndFoliageSerializers(registry);
		attachWaterAndProbeSerializers(registry);
		attachSplineAndDdgiSerializers(registry);
	}
}
