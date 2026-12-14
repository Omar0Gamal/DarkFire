#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Shaders/Shared/Bindings.h"
#include <cstdint>
#include <span>
#include <vector>

namespace Core::Renderer::Detail
{
	DF_API std::vector<Math::Vector4> ComputeDDGIProbeOffsets(
		const Math::Vector3& origin,
		uint32_t countX,
		uint32_t countY,
		uint32_t countZ,
		float spacing,
		std::span<const DDGIScenePrimitive> primitives,
		const std::vector<DDGIBVHNode>& bvhNodes,
		const std::vector<DDGITriangle>& bvhTris,
		uint32_t maxProbes);
}
