#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include <vector>
#include <functional>
#include <span>
#include <cstdint>

namespace Core::Renderer
{
	struct DF_API FoliagePaintSettings
	{
		float radius = 10.0f;
		float density = 1.0f; // Instances per square unit
		float minScale = 0.8f;
		float maxScale = 1.2f;
		float maxSlopeAngleDeg = 35.0f;
		float minElevation = -100.0f;
		float maxElevation = 1000.0f;
		uint32_t seed = 42;
	};

	struct DF_API FoliageInstance
	{
		Vector3 position = Vector3::Zero;
		Quaternion rotation = Quaternion::Identity;
		Vector3 scale{ 1.0f, 1.0f, 1.0f };
	};

	class DF_API FoliagePainter
	{
	public:
		static std::vector<FoliageInstance> paintInstances(
			const Vector3& brushCenter,
			const FoliagePaintSettings& settings,
			const std::function<bool(const Vector3& testPos, Vector3& outSurfacePoint, Vector3& outNormal)>& surfaceQuery);

		static BoundingBox computeClusterBounds(std::span<const FoliageInstance> instances) noexcept;
	};
}
