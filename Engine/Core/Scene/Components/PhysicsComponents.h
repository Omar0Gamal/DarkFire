#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include <vector>
#include <string>
#include <memory>
#include <cstdint>

namespace df::physics
{
	class BVH;
	using df::Vector3;

	enum class JointType : uint8_t
	{
		Distance = 0,
		BallSocket,
		Hinge,
		Fixed
	};

	struct DF_API JointConstraint
	{
		uint32_t jointId = 0;
		JointType type = JointType::Distance;
		uint64_t entityAUuid = 0;
		uint64_t entityBUuid = 0; // Can be 0 if anchored to static world point localAnchorB
		Vector3 localAnchorA = Vector3(0.0f, 0.0f, 0.0f);
		Vector3 localAnchorB = Vector3(0.0f, 0.0f, 0.0f);
		Vector3 localAxisA = Vector3(1.0f, 0.0f, 0.0f); // For Hinge
		Vector3 localAxisB = Vector3(1.0f, 0.0f, 0.0f);
		float minDistance = 0.0f;
		float maxDistance = 1.0f;
		float springStiffness = 0.0f; // 0 = rigid distance constraint within [minDistance, maxDistance]
		float springDamping = 0.0f;
		bool enableAngularLimits = false;
		float minAngleRad = -1.570796f;
		float maxAngleRad = 1.570796f;
		bool enableMotor = false;
		float targetMotorVelocity = 0.0f;
		float maxMotorTorque = 100.0f;
	};
}

namespace df
{
	struct DF_API RigidbodyRuntimeState
	{
		Vector3 linearVelocity = Vector3(0.0f, 0.0f, 0.0f);
		Vector3 angularVelocity = Vector3(0.0f, 0.0f, 0.0f);
		Vector3 forceAccumulator = Vector3(0.0f, 0.0f, 0.0f);
		Vector3 torqueAccumulator = Vector3(0.0f, 0.0f, 0.0f);
		bool isSleeping = false;
		float sleepTimer = 0.0f;

		void wakeUp() noexcept
		{
			isSleeping = false;
			sleepTimer = 0.0f;
		}
	};

	struct DF_API RigidbodyComponent
	{
		float mass = 1.0f;
		float drag = 0.05f;
		float angularDrag = 0.05f;
		bool isKinematic = false;
		bool useGravity = true;
		float restitution = 0.2f;
		float friction = 0.5f;
		bool useCCD = false;
		bool canSleep = true;
	};

	struct DF_API CollisionTriangle
	{
		Vector3 v0 = Vector3(0.0f, 0.0f, 0.0f);
		Vector3 v1 = Vector3(0.0f, 0.0f, 0.0f);
		Vector3 v2 = Vector3(0.0f, 0.0f, 0.0f);
		Vector3 normal = Vector3(0.0f, 1.0f, 0.0f);
	};

	struct DF_API CollisionMesh
	{
		std::vector<Vector3> vertices;
		std::vector<uint32_t> indices;
		std::vector<CollisionTriangle> triangles;
		std::shared_ptr<df::physics::BVH> bvh;
		Vector3 boundsMin = Vector3(-0.5f, -0.5f, -0.5f);
		Vector3 boundsMax = Vector3(0.5f, 0.5f, 0.5f);
	};

	enum class ColliderShape : uint8_t
	{
		Box = 0,
		Sphere,
		Capsule,
		TriangleMesh,
		ConvexMesh
	};

	struct DF_API ColliderComponent
	{
		ColliderShape shape = ColliderShape::Box;
		Vector3 size = Vector3(1.0f, 1.0f, 1.0f);
		float radius = 0.5f;
		float height = 1.0f;
		bool isTrigger = false;
		uint8_t layer = 0; // Layer index 0..15 for collision filtering
		std::string meshPath;
		std::shared_ptr<CollisionMesh> collisionMesh;
	};

	struct DF_API JointComponent
	{
		df::physics::JointConstraint joint;
	};
}
