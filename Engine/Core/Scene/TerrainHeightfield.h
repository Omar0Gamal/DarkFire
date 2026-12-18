#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Core/Scene/Components.h"

namespace df
{
	// Height and normal of a TerrainComponent at a local (X, Z) position: the custom heightmap when present,
	// otherwise the procedural noise. Shared by the renderer (mesh generation, foliage placement) and physics
	// (terrain collision and raycasts).
	class DF_API TerrainHeightfield
	{
	public:
		// Sample procedural height at local (X, Z) coordinate
		[[nodiscard]] static float sampleHeight(const TerrainComponent& tc, float localX, float localZ) noexcept;

		// Sample analytical/finite-difference surface normal at local (X, Z)
		[[nodiscard]] static math::Vector3 sampleNormal(const TerrainComponent& tc, float localX,
			float localZ) noexcept;

	private:
		// Noise primitives
		static float hash21(float x, float z, uint32_t seed) noexcept;
		static float perlinNoise2D(float x, float z, uint32_t seed) noexcept;
		static float fbm(float x, float z, uint32_t seed, uint32_t octaves, float persistence,
			float lacunarity) noexcept;
		static float ridgedMultifractal(float x, float z, uint32_t seed, uint32_t octaves, float persistence,
			float lacunarity) noexcept;
	};
}
