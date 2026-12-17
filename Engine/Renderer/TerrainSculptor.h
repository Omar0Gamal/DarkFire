#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Core/Scene/Components/WorldComponents.h"
#include <vector>
#include <cstdint>

namespace Core::Renderer
{
	enum class TerrainBrushMode : uint8_t
	{
		Raise = 0,
		Lower,
		Smooth,
		Flatten,
		Noise
	};

	struct DF_API TerrainBrushSettings
	{
		TerrainBrushMode mode = TerrainBrushMode::Raise;
		float radius = 5.0f;
		float strength = 1.0f;
		float falloff = 0.5f;      // 0 = sharp, 1 = smooth cosine/cubic
		float targetHeight = 0.0f; // for Flatten
	};

	class DF_API TerrainSculptor
	{
	public:
		static void applyBrush(TerrainComponent& terrain, const Vector3& worldHitPoint,
			const TerrainBrushSettings& settings, float dt);

		static void applyBrush(std::vector<float>& heights, uint32_t width, uint32_t depth, float cellSize,
			const Vector3& worldHitPoint, const TerrainBrushSettings& settings, float dt);

	private:
		static float computeBrushFactor(float dist, float radius, float falloff) noexcept;
	};
}
