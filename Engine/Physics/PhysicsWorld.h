#pragma once

#include "Engine/Physics/IPhysicsWorld.h"
#include "Engine/Core/Random.h"
#include <set>
#include <vector>
#include <map>
#include <array>
#include <span>
#include <memory_resource>

namespace Physics
{
	struct ContactPoint
	{
		Vector3 position = Vector3(0.0f, 0.0f, 0.0f);
		Vector3 normal = Vector3(0.0f, 1.0f, 0.0f);
		Vector3 localPointA = Vector3(0.0f, 0.0f, 0.0f);
		Vector3 localPointB = Vector3(0.0f, 0.0f, 0.0f);
		float penetration = 0.0f;
		float normalImpulse = 0.0f;
		float tangentImpulse = 0.0f;
		uint32_t age = 0;
	};

	struct ContactManifold
	{
		uint64_t entityA = 0;
		uint64_t entityB = 0;
		uint8_t numPoints = 0;
		std::array<ContactPoint, 4> points{};
	};

	class DF_API PhysicsWorld : public IPhysicsWorld
	{
	public:
		PhysicsWorld();
		~PhysicsWorld() override = default;

		void init(const Vector3& gravity, float fixedTimeStep) override;
		void step(Core::Scene& scene, float fixedTimeStep) override;

		bool raycast(
			Core::Scene& scene,
			const Vector3& origin,
			const Vector3& dir,
			float maxDist,
			RaycastHit& outHit,
			uint16_t layerMask = 0xFFFF,
			QueryTriggerInteraction triggerInteraction = QueryTriggerInteraction::Collide
		) override;

		bool sphereCast(
			Core::Scene& scene,
			const Vector3& origin,
			float radius,
			const Vector3& dir,
			float maxDist,
			SweepHit& outHit,
			uint16_t layerMask = 0xFFFF,
			QueryTriggerInteraction triggerInteraction = QueryTriggerInteraction::Collide
		) override;

		bool boxCast(
			Core::Scene& scene,
			const Vector3& origin,
			const Vector3& halfExtents,
			const Quaternion& orientation,
			const Vector3& dir,
			float maxDist,
			SweepHit& outHit,
			uint16_t layerMask = 0xFFFF,
			QueryTriggerInteraction triggerInteraction = QueryTriggerInteraction::Collide
		) override;

		void raycastAll(
			Core::Scene& scene,
			const Vector3& origin,
			const Vector3& dir,
			float maxDist,
			std::vector<RaycastHit>& outHits,
			uint16_t layerMask = 0xFFFF,
			QueryTriggerInteraction triggerInteraction = QueryTriggerInteraction::Collide,
			uint32_t maxHits = 64
		) override;

		void overlapSphere(
			Core::Scene& scene,
			const Vector3& center,
			float radius,
			std::vector<Core::Entity>& outEntities,
			uint16_t layerMask = 0xFFFF,
			QueryTriggerInteraction triggerInteraction = QueryTriggerInteraction::Collide,
			uint32_t maxHits = 64
		) override;

		void setCollisionMatrix(const std::array<uint16_t, 16>& matrix) override { m_collisionMatrix = matrix; }
		const std::array<uint16_t, 16>& getCollisionMatrix() const override { return m_collisionMatrix; }

		void setGravity(const Vector3& gravity) override { m_gravity = gravity; }
		Vector3 getGravity() const override { return m_gravity; }

		void setSimulationSeed(uint64_t seed) override;
		Core::Random& getSimulationRng() noexcept { return m_simRng; }
		uint64_t getTickIndex() const noexcept override { return m_tickIndex; }
		PhysicsStateSnapshot captureState(Core::Scene& scene) const override;
		void applyState(Core::Scene& scene, const PhysicsStateSnapshot& snapshot) override;
		uint64_t computeStateHash(Core::Scene& scene) const override;

		uint32_t addJoint(const JointConstraint& joint) override;
		bool removeJoint(uint32_t jointId) override;
		void clearJoints() override;
		const std::vector<JointConstraint>& getJoints() const noexcept override { return m_joints; }

		uint32_t getLastStepBroadphasePairs() const noexcept { return m_lastStepBroadphasePairs; }
		uint32_t getLastStepActiveBodies() const noexcept { return m_lastStepActiveBodies; }

	private:
		bool canCollide(uint8_t layerA, uint8_t layerB) const noexcept;
		void dispatchEvents(
			Core::Scene& scene,
			std::span<const std::pair<uint64_t, uint64_t>> currentCollisions,
			std::span<const std::pair<uint64_t, uint64_t>> currentTriggers
		);
		void executeBroadphase(
			Core::Scene& scene,
			std::pmr::vector<entt::entity>& outColliderEntities,
			std::pmr::vector<std::pair<size_t, size_t>>& outCandidatePairs
		);
		void solveConstraints(
			Core::Scene& scene,
			float fixedTimeStep,
			int iter,
			std::span<const entt::entity> colliderEntities,
			std::span<const std::pair<size_t, size_t>> candidatePairs,
			std::pmr::vector<std::pair<uint64_t, uint64_t>>& currentCollisions,
			std::pmr::vector<std::pair<uint64_t, uint64_t>>& currentTriggers
		);
		void solveJointConstraints(
			Core::Scene& scene,
			float fixedTimeStep,
			int iter,
			int solverIterations,
			std::span<const JointConstraint> sortedJoints
		);

		Vector3 m_gravity = Vector3(0.0f, -9.81f, 0.0f);
		float m_fixedTimeStep = 1.0f / 60.0f;
		std::array<uint16_t, 16> m_collisionMatrix{};

		Core::Random m_simRng{ 0x5EED1234ULL };
		uint64_t m_simSeed = 0x5EED1234ULL;
		uint64_t m_tickIndex = 0;
		uint32_t m_lastStepBroadphasePairs = 0;
		uint32_t m_lastStepActiveBodies = 0;

		std::vector<std::pair<uint64_t, uint64_t>> m_activeCollisions;
		std::vector<std::pair<uint64_t, uint64_t>> m_activeTriggers;
		std::map<std::pair<uint64_t, uint64_t>, ContactManifold> m_manifolds;
		std::vector<JointConstraint> m_joints;
		uint32_t m_nextJointId = 1;
	};
}
