#pragma once

#include "Engine/Core/Math/Math.h"
#include "Engine/Core/Math/Mat4x4.h"

namespace Core
{
	using Matrix4x4 = DirectX::SimpleMath::Matrix;

	namespace Math
	{
		using Matrix4x4 = Core::Matrix4x4;
	}
}
