#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Core/Scene/Entity.h"
#include "Engine/Core/Scene/Components/PhysicsComponents.h"
#include <array>
#include <cstdint>
#include <vector>
#include <utility>

namespace Core
{
	class Scene;
}

namespace Physics
{
	using Core::Vector3;
	using Core::Quaternion;

	enum class QueryTriggerInteraction : uint8_t
	{
		UseGlobal = 0,
		Ignore = 1,
		Collide = 2
	};

	struct DF_API RaycastHit
	{
		bool hasHit = false;
		Core::Entity entity{};
		Vector3 point = Vector3(0.0f, 0.0f, 0.0f);
		Vector3 normal = Vector3(0.0f, 1.0f, 0.0f);
		float distance = 0.0f;
	};

	struct DF_API SweepHit
	{
		bool hasHit = false;
		bool startPenetrating = false;
		Core::Entity entity{};
		Vector3 point = Vector3(0.0f, 0.0f, 0.0f);
		Vector3 normal = Vector3(0.0f, 1.0f, 0.0f);
		float distance = 0.0f;
	};

	struct DF_API RigidBodyStateRecord
	{
		uint64_t entityUuid = 0;
		Vector3 position = Vector3(0.0f, 0.0f, 0.0f);
		Quaternion rotation = Quaternion(0.0f, 0.0f, 0.0f, 1.0f);
		Vector3 prevPosition = Vector3(0.0f, 0.0f, 0.0f);
		Quaternion prevRotation = Quaternion(0.0f, 0.0f, 0.0f, 1.0f);
		Vector3 linearVelocity = Vector3(0.0f, 0.0f, 0.0f);
		Vector3 angularVelocity = Vector3(0.0f, 0.0f, 0.0f);
		bool isSleeping = false;
		float sleepTimer = 0.0f;
	};

	struct DF_API PhysicsStateSnapshot
	{
		uint64_t tickIndex = 0;
		uint64_t rngSeedState = 0;
		std::vector<RigidBodyStateRecord> bodies;
		std::vector<std::pair<uint64_t, uint64_t>> activeCollisions;
		std::vector<std::pair<uint64_t, uint64_t>> activeTriggers;
		std::vector<JointConstraint> joints;
	};

	class DF_API IPhysicsWorld
	{
	public:
		virtual ~IPhysicsWorld() = default;

		virtual void init(const Vector3& gravity, float fixedTimeStep) = 0;
		virtual void step(Core::Scene& scene, float fixedTimeStep) = 0;

		virtual bool raycast(
			Core::Scene& scene,
			const Vector3& origin,
			const Vector3& dir,
			float maxDist,
			RaycastHit& outHit,
			uint16_t layerMask = 0xFFFF,
			QueryTriggerInteraction triggerInteraction = QueryTriggerInteraction::Collide
		) = 0;

		virtual bool sphereCast(
			Core::Scene& scene,
			const Vector3& origin,
			float radius,
			const Vector3& dir,
			float maxDist,
			SweepHit& outHit,
			uint16_t layerMask = 0xFFFF,
			QueryTriggerInteraction triggerInteraction = QueryTriggerInteraction::Collide
		) = 0;

		virtual bool boxCast(
			Core::Scene& scene,
			const Vector3& origin,
			const Vector3& halfExtents,
			const Quaternion& orientation,
			const Vector3& dir,
			float maxDist,
			SweepHit& outHit,
			uint16_t layerMask = 0xFFFF,
			QueryTriggerInteraction triggerInteraction = QueryTriggerInteraction::Collide
		) = 0;

		virtual void raycastAll(
			Core::Scene& scene,
			const Vector3& origin,
			const Vector3& dir,
			float maxDist,
			std::vector<RaycastHit>& outHits,
			uint16_t layerMask = 0xFFFF,
			QueryTriggerInteraction triggerInteraction = QueryTriggerInteraction::Collide,
			uint32_t maxHits = 64
		) = 0;

		virtual void overlapSphere(
			Core::Scene& scene,
			const Vector3& center,
			float radius,
			std::vector<Core::Entity>& outEntities,
			uint16_t layerMask = 0xFFFF,
			QueryTriggerInteraction triggerInteraction = QueryTriggerInteraction::Collide,
			uint32_t maxHits = 64
		) = 0;

		virtual void setCollisionMatrix(const std::array<uint16_t, 16>& matrix) = 0;
		virtual const std::array<uint16_t, 16>& getCollisionMatrix() const = 0;

		virtual void setGravity(const Vector3& gravity) = 0;
		virtual Vector3 getGravity() const = 0;

		virtual void setSimulationSeed(uint64_t seed) = 0;
		virtual uint64_t getTickIndex() const noexcept = 0;
		virtual PhysicsStateSnapshot captureState(Core::Scene& scene) const = 0;
		virtual void applyState(Core::Scene& scene, const PhysicsStateSnapshot& snapshot) = 0;
		virtual uint64_t computeStateHash(Core::Scene& scene) const = 0;

		virtual uint32_t addJoint(const JointConstraint& joint) = 0;
		virtual bool removeJoint(uint32_t jointId) = 0;
		virtual void clearJoints() = 0;
		virtual const std::vector<JointConstraint>& getJoints() const noexcept = 0;
	};
}
