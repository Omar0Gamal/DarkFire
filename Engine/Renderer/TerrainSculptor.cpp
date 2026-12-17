#include "Engine/Renderer/TerrainSculptor.h"
#include <algorithm>
#include <cmath>

namespace Core::Renderer
{
	float TerrainSculptor::computeBrushFactor(float dist, float radius, float falloff) noexcept
	{
		if (dist >= radius || radius <= 1e-4f)
		{
			return 0.0f;
		}

		const float normDist = dist / radius; // [0, 1]

		// Blend between sharp step and smooth cubic Hermite falloff
		const float smoothFalloff = (1.0f - normDist) * (1.0f - normDist) * (3.0f - 2.0f * normDist);
		const float sharpFalloff = 1.0f - normDist;

		const float clampedFalloff = std::clamp(falloff, 0.0f, 1.0f);
		return (1.0f - clampedFalloff) * sharpFalloff + clampedFalloff * smoothFalloff;
	}

	void TerrainSculptor::applyBrush(TerrainComponent& terrain, const Vector3& worldHitPoint,
		const TerrainBrushSettings& settings, float dt)
	{
		(void)worldHitPoint;
		// Procedural terrain parameter modification fallback
		if (settings.mode == TerrainBrushMode::Raise)
		{
			terrain.maxHeight += settings.strength * dt;
		}
		else if (settings.mode == TerrainBrushMode::Lower)
		{
			terrain.maxHeight = (std::max)(1.0f, terrain.maxHeight - settings.strength * dt);
		}
	}

	void TerrainSculptor::applyBrush(std::vector<float>& heights, uint32_t width, uint32_t depth, float cellSize,
		const Vector3& worldHitPoint, const TerrainBrushSettings& settings, float dt)
	{
		if (heights.size() != static_cast<size_t>(width * depth) || width == 0 || depth == 0 || cellSize <= 1e-4f)
		{
			return;
		}

		const float halfW = static_cast<float>(width - 1) * cellSize * 0.5f;
		const float halfD = static_cast<float>(depth - 1) * cellSize * 0.5f;

		// Compute grid bounding box within brush radius
		const float minX = worldHitPoint.x - settings.radius;
		const float maxX = worldHitPoint.x + settings.radius;
		const float minZ = worldHitPoint.z - settings.radius;
		const float maxZ = worldHitPoint.z + settings.radius;

		const int gridMinX =
			std::clamp(static_cast<int>(std::floor((minX + halfW) / cellSize)), 0, static_cast<int>(width - 1));
		const int gridMaxX =
			std::clamp(static_cast<int>(std::ceil((maxX + halfW) / cellSize)), 0, static_cast<int>(width - 1));
		const int gridMinZ =
			std::clamp(static_cast<int>(std::floor((minZ + halfD) / cellSize)), 0, static_cast<int>(depth - 1));
		const int gridMaxZ =
			std::clamp(static_cast<int>(std::ceil((maxZ + halfD) / cellSize)), 0, static_cast<int>(depth - 1));

		for (int z = gridMinZ; z <= gridMaxZ; ++z)
		{
			const float worldZ = static_cast<float>(z) * cellSize - halfD;

			for (int x = gridMinX; x <= gridMaxX; ++x)
			{
				const float worldX = static_cast<float>(x) * cellSize - halfW;
				const float dist = std::hypot(worldX - worldHitPoint.x, worldZ - worldHitPoint.z);

				if (dist > settings.radius)
				{
					continue;
				}

				const float factor = computeBrushFactor(dist, settings.radius, settings.falloff);
				const float delta = settings.strength * factor * dt;
				const size_t index = static_cast<size_t>(z * width + x);

				switch (settings.mode)
				{
					case TerrainBrushMode::Raise:
						heights[index] += delta;
						break;

					case TerrainBrushMode::Lower:
						heights[index] -= delta;
						break;

					case TerrainBrushMode::Flatten:
					{
						const float alpha = std::clamp(factor * settings.strength * dt, 0.0f, 1.0f);
						heights[index] = std::lerp(heights[index], settings.targetHeight, alpha);
					}
					break;

					case TerrainBrushMode::Smooth:
					{
						float sum = heights[index];
						int count = 1;

						if (x > 0)
						{
							sum += heights[z * width + (x - 1)];
							++count;
						}
						if (x + 1 < static_cast<int>(width))
						{
							sum += heights[z * width + (x + 1)];
							++count;
						}
						if (z > 0)
						{
							sum += heights[(z - 1) * width + x];
							++count;
						}
						if (z + 1 < static_cast<int>(depth))
						{
							sum += heights[(z + 1) * width + x];
							++count;
						}

						const float avg = sum / static_cast<float>(count);
						const float alpha = std::clamp(factor * settings.strength * dt, 0.0f, 1.0f);
						heights[index] = std::lerp(heights[index], avg, alpha);
					}
					break;

					case TerrainBrushMode::Noise:
					{
						const float pseudoRand = std::sin(static_cast<float>(x * 127 + z * 311)) * 43758.5453f;
						const float nVal = (pseudoRand - std::floor(pseudoRand)) * 2.0f - 1.0f;
						heights[index] += nVal * delta;
					}
					break;
				}
			}
		}
	}
}
