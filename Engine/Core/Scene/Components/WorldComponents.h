#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include <vector>
#include <string>
#include <cstdint>

namespace Core
{
	struct DF_API Particle
	{
		Vector3 position = Vector3(0.0f, 0.0f, 0.0f);
		Vector3 velocity = Vector3(0.0f, 0.0f, 0.0f);
		Color color = Color(1.0f, 1.0f, 1.0f, 1.0f);
		float size = 0.1f;
		float age = 0.0f;
		float lifetime = 1.0f;
	};

	struct DF_API ParticleRuntimeState
	{
		int activeCount = 0;
		float emitAccumulator = 0.0f;
		uint32_t rngSeed = 1337;
		std::vector<Particle> particles;
	};

	enum class ParticleBlendMode : uint8_t
	{
		AlphaBlend = 0,
		Additive
	};

	enum class SimulationSpace : uint8_t
	{
		World = 0,
		Local
	};

	struct DF_API ParticleEmitterComponent
	{
		int maxParticles = 1000;
		float emissionRate = 50.0f;
		float lifetime = 2.0f;
		Vector3 startVelocity = Vector3(0.0f, 5.0f, 0.0f);
		float velocityRandomness = 1.0f;
		float gravityScale = 0.0f;
		float startSize = 0.2f;
		float endSize = 0.05f;
		Color startColor = Color(1.0f, 1.0f, 1.0f, 1.0f);
		Color endColor = Color(1.0f, 1.0f, 1.0f, 0.0f);
		ParticleBlendMode blendMode = ParticleBlendMode::AlphaBlend;
		SimulationSpace simulationSpace = SimulationSpace::World;
		bool looping = true;
		bool playOnStart = true;
		std::string texturePath;
	};

	struct DF_API SplineComponent
	{
		std::vector<Vector3> controlPoints = { Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 10.0f) };
		bool isClosedLoop = false;
	};

	// ==========================================
	// World, Nature & Environment Components (Phases 5-7)
	// ==========================================

	struct DF_API TerrainComponent
	{
		uint32_t resolution = 128;
		float worldSize = 200.0f;
		float maxHeight = 32.0f;
		uint32_t seed = 1337;
		uint32_t octaves = 6;
		float frequency = 0.015f;
		float persistence = 0.5f;
		float lacunarity = 2.0f;
		float ridgeWeight = 0.4f;
		bool isIsland = true;
		float islandRadius = 85.0f;
		float coastlineFalloff = 2.2f;
		float seaFloorDepth = -8.0f;
		float sandHeight = 2.5f;
		float cliffSlopeThreshold = 0.65f;
		float snowHeight = 22.0f;
		std::vector<float> customHeights;
	};

	struct DF_API FoliageComponent
	{
		uint32_t bladeCount = 32768;
		Vector2 patchDimensions = Vector2(120.0f, 120.0f);
		float bladeHeightMin = 0.4f;
		float bladeHeightMax = 0.85f;
		float bladeWidth = 0.05f;
		float windSpeed = 2.2f;
		float windStrength = 0.3f;
		float windFrequency = 0.7f;
		float maxDrawDistance = 85.0f;
		Color rootColor = Color(0.07f, 0.20f, 0.04f, 1.0f);
		Color tipColor = Color(0.34f, 0.60f, 0.15f, 1.0f);
		bool snapToTerrain = true;
		float minAltitude = 2.2f;
		float maxAltitude = 20.0f;
		float maxSlope = 0.32f;
	};

	struct DF_API WaterComponent
	{
		float waterLevel = 0.0f;
		float planeSize = 300.0f;
		uint32_t gridResolution = 128;
		float waveAmplitude = 0.35f;
		float waveFrequency = 0.18f;
		float waveSpeed = 1.4f;
		float waveSteepness = 0.6f;
		Color shallowColor = Color(0.08f, 0.58f, 0.62f, 1.0f);
		Color deepColor = Color(0.02f, 0.10f, 0.24f, 1.0f);
		Color foamColor = Color(0.92f, 0.96f, 1.0f, 1.0f);
		float depthAbsorption = 0.22f;
		float foamDepthThreshold = 1.2f;
		float refractionStrength = 0.03f;
		float causticsIntensity = 0.45f;
		float buoyancyDensity = 2.5f;
		float fluidDrag = 1.8f;
		float sssIntensity = 1.0f;
		float jacobianThreshold = 0.35f;
		Color sssColor = Color(0.05f, 0.65f, 0.55f, 1.0f);
		float windAngle = 0.785f;
	};
}
