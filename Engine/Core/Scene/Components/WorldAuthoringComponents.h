#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Physics/CharacterController.h"
#include "Engine/Renderer/FoliagePainter.h"
#include <string>
#include <vector>

namespace Core
{
	struct DF_API CharacterControllerComponent
	{
		Physics::CharacterControllerParams params{};
		bool isGrounded = false;
		Vector3 groundNormal{ 0.0f, 1.0f, 0.0f };
		Vector3 velocity{ 0.0f, 0.0f, 0.0f };
	};

	struct DF_API FoliageGroupComponent
	{
		std::string meshPath;
		std::string materialPath;
		std::vector<Renderer::FoliageInstance> instances;
		float cullDistance = 100.0f;
		float lodDistance = 50.0f;
		BoundingBox bounds{};
	};

	struct DF_API SkeletalMeshComponent
	{
		std::string meshPath;
		std::string skeletonPath;
		std::string currentAnimState;
		float playbackSpeed = 1.0f;
		std::vector<Matrix4x4> bonePalette;
		bool castShadows = true;
		bool receiveShadows = true;
	};
}
