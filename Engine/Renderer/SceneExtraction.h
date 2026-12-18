#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Renderer/RenderScene.h"

namespace df::renderer
{
	DF_API void extractRenderScene(const Scene& scene, RenderScene& outRenderScene, float targetAspect = 16.0f / 9.0f,
		float alpha = 1.0f);
}
