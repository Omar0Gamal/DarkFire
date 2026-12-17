#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include <vector>

namespace df::renderer
{
	struct DebugVertex
	{
		math::Vector3 pos;
		math::Vector4 color;
	};

	class DF_API DebugRenderer
	{
	public:
		static void drawLine(const math::Vector3& p0, const math::Vector3& p1, const math::Vector4& color);
		static void drawBox(const math::Vector3& center, const math::Vector3& size, const math::Quaternion& rotation,
			const math::Vector4& color);
		static void drawSphere(const math::Vector3& center, float radius, const math::Vector4& color,
			uint32_t segments = 16);
		static void clear();
		static const std::vector<DebugVertex>& getVertices();
	};
}
