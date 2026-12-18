#pragma once
#include "Engine/Renderer/RenderScene.h"
#include <entt/entt.hpp>

// Per-component extract helpers shared by SceneExtraction.cpp and SceneExtractionWorld.cpp.
namespace df::renderer::detail
{
	void extractParticles(const entt::registry& registry, RenderScene& outRenderScene);
	void extractTerrain(const entt::registry& registry, RenderScene& outRenderScene);
	void extractFoliage(const entt::registry& registry, RenderScene& outRenderScene);
	void extractWater(const entt::registry& registry, RenderScene& outRenderScene);
	void extractDecals(const entt::registry& registry, RenderScene& outRenderScene);
}
