#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Renderer/MeshPrimitives.h"
#include "Engine/Physics/BVH.h"
#include <vector>
#include <memory>
#include <cstdint>

namespace Core::Renderer
{
	struct DF_API SplineCrossSection
	{
		std::vector<Vector2> points; // 2D contour in local X-Y plane
		bool isClosed = true;

		static SplineCrossSection createCircle(float radius = 0.5f, uint32_t segments = 8);
		static SplineCrossSection createRectangle(float width = 1.0f, float height = 1.0f);
	};

	class DF_API SplineMeshExtruder
	{
	public:
		static MeshData extrude(const std::vector<Vector3>& splinePoints,
			const SplineCrossSection& crossSection,
			bool isClosedLoop,
			uint32_t segmentsPerCurve = 16,
			float textureVScale = 1.0f);

		static std::shared_ptr<Physics::BVH> generateCollision(const MeshData& meshData);
	};
}
