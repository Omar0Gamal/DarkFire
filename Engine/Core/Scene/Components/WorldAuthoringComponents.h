#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include <cstdint>
#include <string>
#include <vector>

namespace df
{
	// Authoring data for the kinematic character controller (df::physics::KinematicCharacterController).
	struct DF_API CharacterControllerParams
	{
		float height = 1.8f;
		float radius = 0.4f;
		float stepHeight = 0.35f;
		float maxSlopeAngleRad = 0.785398f; // 45 degrees
		float skinWidth = 0.015f;
		float gravity = 9.81f;
		float groundAdhesionDistance = 0.4f;
		uint32_t maxSlideIterations = 4;
		float depenetrationMax = 0.05f;
		uint16_t layerMask = 0x7FFF; // Collides with layers 0..14 by default (layer 15 reserved for character)
		uint8_t characterLayer = 15;
	};

	// One painted foliage instance (see df::renderer::FoliagePainter).
	struct DF_API FoliageInstance
	{
		Vector3 position = Vector3::Zero;
		Quaternion rotation = Quaternion::Identity;
		Vector3 scale{1.0f, 1.0f, 1.0f};
	};

	struct DF_API CharacterControllerComponent
	{
		CharacterControllerParams params{};
		bool isGrounded = false;
		Vector3 groundNormal{0.0f, 1.0f, 0.0f};
		Vector3 velocity{0.0f, 0.0f, 0.0f};
	};

	struct DF_API FoliageGroupComponent
	{
		std::string meshPath;
		std::string materialPath;
		std::vector<FoliageInstance> instances;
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
