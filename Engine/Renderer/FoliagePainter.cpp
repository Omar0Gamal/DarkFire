#include "Engine/Renderer/FoliagePainter.h"
#include <cmath>
#include <algorithm>

namespace Core::Renderer
{
	std::vector<FoliageInstance> FoliagePainter::paintInstances(
		const Vector3& brushCenter,
		const FoliagePaintSettings& settings,
		const std::function<bool(const Vector3& testPos, Vector3& outSurfacePoint, Vector3& outNormal)>& surfaceQuery)
	{
		std::vector<FoliageInstance> instances;
		if (settings.radius <= 1e-4f || settings.density <= 0.0f || !surfaceQuery)
		{
			return instances;
		}

		const float area = Math::PI * settings.radius * settings.radius;
		const uint32_t candidateCount = std::clamp(static_cast<uint32_t>(area * settings.density), 1u, 4096u);
		instances.reserve(candidateCount);

		uint32_t rng = (settings.seed != 0) ? settings.seed : 1337u;
		auto nextFloat = [&rng]() noexcept -> float {
			rng = rng * 1664525u + 1013904223u;
			return static_cast<float>(rng & 0x00FFFFFF) / static_cast<float>(0x01000000);
		};

		const float maxSlopeRad = Math::toRadians(settings.maxSlopeAngleDeg);

		for (uint32_t i = 0; i < candidateCount; ++i)
		{
			const float r = settings.radius * std::sqrt(nextFloat());
			const float theta = nextFloat() * Math::TWO_PI;

			const Vector3 testPos = brushCenter + Vector3(r * std::cos(theta), 0.0f, r * std::sin(theta));

			Vector3 surfacePoint;
			Vector3 surfaceNormal;
			if (!surfaceQuery(testPos, surfacePoint, surfaceNormal))
			{
				continue;
			}

			// Elevation filtering
			if (surfacePoint.y < settings.minElevation || surfacePoint.y > settings.maxElevation)
			{
				continue;
			}

			// Slope angle filtering
			if (surfaceNormal.LengthSquared() > 1e-6f)
			{
				surfaceNormal.Normalize();
			}
			else
			{
				surfaceNormal = Vector3::Up;
			}

			const float cosSlope = std::clamp(surfaceNormal.Dot(Vector3::Up), -1.0f, 1.0f);
			const float slopeAngleRad = std::acos(cosSlope);
			if (slopeAngleRad > maxSlopeRad)
			{
				continue;
			}

			// Random scale and yaw rotation
			const float s = std::lerp(settings.minScale, settings.maxScale, nextFloat());
			const float yaw = nextFloat() * Math::TWO_PI;
			const Quaternion rot = Quaternion::CreateFromAxisAngle(surfaceNormal, yaw);

			instances.push_back({ surfacePoint, rot, Vector3(s, s, s) });
		}

		return instances;
	}

	BoundingBox FoliagePainter::computeClusterBounds(std::span<const FoliageInstance> instances) noexcept
	{
		if (instances.empty())
		{
			return BoundingBox(Vector3::Zero, Vector3::Zero);
		}

		Vector3 minPoint(1e30f, 1e30f, 1e30f);
		Vector3 maxPoint(-1e30f, -1e30f, -1e30f);

		for (const auto& inst : instances)
		{
			const float maxDim = (std::max)({ inst.scale.x, inst.scale.y, inst.scale.z });
			const Vector3 extents(maxDim, maxDim, maxDim);

			minPoint = Vector3::Min(minPoint, inst.position - extents);
			maxPoint = Vector3::Max(maxPoint, inst.position + extents);
		}

		const Vector3 center = (minPoint + maxPoint) * 0.5f;
		const Vector3 extents = (maxPoint - minPoint) * 0.5f;
		return BoundingBox(center, extents);
	}
}
