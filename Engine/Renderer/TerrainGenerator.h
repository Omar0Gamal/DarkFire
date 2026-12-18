#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Renderer/MeshPrimitives.h"

namespace df::renderer
{
	class DF_API TerrainGenerator
	{
	public:
		// Generate vertex and index buffers for terrain grid
		[[nodiscard]] static MeshData generateTerrainMesh(const TerrainComponent& tc);
	};
}
