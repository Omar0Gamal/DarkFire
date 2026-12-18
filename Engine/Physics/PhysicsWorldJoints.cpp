#include "Engine/Physics/PhysicsWorldInternal.h"
#include "Engine/Physics/PhysicsJointSolvers.h"
#include <algorithm>
#include <cmath>
#include <span>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

namespace df::physics
{

	void PhysicsWorld::solveJointConstraints(df::Scene& scene, float fixedTimeStep, int iter, int solverIterations,
		std::span<const JointConstraint> sortedJoints)
	{
		auto& reg = scene.getRegistry();

		for (const auto& j : sortedJoints)
		{
			df::Entity entA = findEntityByCanonicalUUID(scene, j.entityAUuid);
			if (!entA.isValid()) continue;
			auto hA = entA.getHandle();
			if (!reg.all_of<df::TransformComponent>(hA)) continue;

			auto& transA = reg.get<df::TransformComponent>(hA);
			auto* rbA = reg.try_get<df::RigidbodyComponent>(hA);
			auto* stateA = reg.try_get<df::RigidbodyRuntimeState>(hA);
			bool dynamicA = (rbA && !rbA->isKinematic && rbA->mass > 0.0f);
			float invMassA = dynamicA ? (1.0f / rbA->mass) : 0.0f;
			Vector3 invInertiaA = dynamicA
									  ? computeInverseInertiaLocal(reg.try_get<df::ColliderComponent>(hA), rbA->mass)
									  : Vector3(0.0f, 0.0f, 0.0f);

			df::Entity entB;
			df::TransformComponent* transBPtr = nullptr;
			df::RigidbodyComponent* rbB = nullptr;
			df::RigidbodyRuntimeState* stateB = nullptr;
			bool dynamicB = false;
			float invMassB = 0.0f;
			Vector3 invInertiaB(0.0f, 0.0f, 0.0f);

			if (j.entityBUuid != 0)
			{
				entB = findEntityByCanonicalUUID(scene, j.entityBUuid);
				if (entB.isValid())
				{
					auto hB = entB.getHandle();
					if (reg.all_of<df::TransformComponent>(hB))
					{
						transBPtr = &reg.get<df::TransformComponent>(hB);
						rbB = reg.try_get<df::RigidbodyComponent>(hB);
						stateB = reg.try_get<df::RigidbodyRuntimeState>(hB);
						dynamicB = (rbB && !rbB->isKinematic && rbB->mass > 0.0f);
						invMassB = dynamicB ? (1.0f / rbB->mass) : 0.0f;
						invInertiaB =
							dynamicB ? computeInverseInertiaLocal(reg.try_get<df::ColliderComponent>(hB), rbB->mass)
									 : Vector3(0.0f, 0.0f, 0.0f);
					}
				}
			}

			float totalInvMass = invMassA + invMassB;
			if (totalInvMass <= 0.0f && !dynamicA && !dynamicB)
			{
				continue;
			}

			if (dynamicA && stateA && stateA->isSleeping) stateA->wakeUp();
			if (dynamicB && stateB && stateB->isSleeping) stateB->wakeUp();

			Vector3 worldAnchorA = transA.position + Vector3::Transform(j.localAnchorA, transA.rotation);
			Vector3 rA = worldAnchorA - transA.position;
			Vector3 velA = (dynamicA && stateA) ? stateA->linearVelocity : Vector3(0.0f, 0.0f, 0.0f);
			Vector3 omegaA = (dynamicA && stateA) ? stateA->angularVelocity : Vector3(0.0f, 0.0f, 0.0f);
			Vector3 pointVelA = velA + omegaA.Cross(rA);

			Vector3 worldAnchorB = transBPtr
									   ? (transBPtr->position + Vector3::Transform(j.localAnchorB, transBPtr->rotation))
									   : j.localAnchorB;
			Vector3 rB = transBPtr ? (worldAnchorB - transBPtr->position) : Vector3(0.0f, 0.0f, 0.0f);
			Vector3 velB = (dynamicB && stateB) ? stateB->linearVelocity : Vector3(0.0f, 0.0f, 0.0f);
			Vector3 omegaB = (dynamicB && stateB) ? stateB->angularVelocity : Vector3(0.0f, 0.0f, 0.0f);
			df::Quaternion rotB = transBPtr ? transBPtr->rotation : df::Quaternion(0.0f, 0.0f, 0.0f, 1.0f);
			Vector3 pointVelB = velB + omegaB.Cross(rB);

			const detail::JointBodies bodies{&transA, stateA, dynamicA, invMassA, invInertiaA, transBPtr, stateB,
				dynamicB, invMassB, invInertiaB, totalInvMass, worldAnchorA, rA, pointVelA, worldAnchorB, rB, pointVelB,
				rotB};
			if (j.type == JointType::Distance)
			{
				detail::solveDistanceJoint(j, bodies, fixedTimeStep, solverIterations);
			}
			else if (j.type == JointType::BallSocket || j.type == JointType::Hinge || j.type == JointType::Fixed)
			{
				detail::solveAnchoredJoint(j, bodies, fixedTimeStep, solverIterations);
			}
		}
	}
}
