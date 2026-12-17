#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Scene/Scene.h"

namespace Core::Systems
{
	class DF_API ParticleSystem
	{
	public:
		static void tick(Scene& scene, float dt);
		static void reset(Scene& scene);
	};
}
