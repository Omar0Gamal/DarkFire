#include "Engine/Physics/PhysicsWorldInternal.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Profiling/Profiler.h"
#include "Engine/Runtime/EngineContext.h"
#include <algorithm>
#include <cmath>
#include <memory_resource>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

namespace Physics
{
	PhysicsWorld::PhysicsWorld()
	{
		m_collisionMatrix.fill(0xFFFF);
	}

	void PhysicsWorld::init(const Vector3& gravity, float fixedTimeStep)
	{
		m_gravity = gravity;
		m_fixedTimeStep = fixedTimeStep;
		m_activeCollisions.clear();
		m_activeTriggers.clear();
		m_manifolds.clear();
		m_tickIndex = 0;
	}

	void PhysicsWorld::setSimulationSeed(uint64_t seed)
	{
		m_simSeed = seed;
		m_simRng.seed(seed);
	}

	uint32_t PhysicsWorld::addJoint(const JointConstraint& joint)
	{
		JointConstraint j = joint;
		if (j.jointId == 0)
		{
			j.jointId = m_nextJointId++;
		}
		else
		{
			m_nextJointId = std::max(m_nextJointId, j.jointId + 1);
		}
		m_joints.push_back(j);
		return j.jointId;
	}

	bool PhysicsWorld::removeJoint(uint32_t jointId)
	{
		auto it = std::remove_if(m_joints.begin(), m_joints.end(),
			[jointId](const JointConstraint& j) { return j.jointId == jointId; });
		if (it != m_joints.end())
		{
			m_joints.erase(it, m_joints.end());
			return true;
		}
		return false;
	}

	void PhysicsWorld::clearJoints()
	{
		m_joints.clear();
	}

	bool PhysicsWorld::canCollide(uint8_t layerA, uint8_t layerB) const noexcept
	{
		if (layerA >= 16 || layerB >= 16)
		{
			return true;
		}
		return (m_collisionMatrix[layerA] & (1 << layerB)) != 0;
	}

	void PhysicsWorld::step(Core::Scene& scene, float fixedTimeStep)
	{
		DF_PROFILE_SCOPE("PhysicsWorld::Step");
		++m_tickIndex;

		auto& reg = scene.getRegistry();

		// Sync previous transforms for all explicitly interpolated entities
		auto interpView = reg.view<Core::TransformComponent>();
		for (auto entity : interpView)
		{
			auto& tc = interpView.get<Core::TransformComponent>(entity);
			if (tc.interpolate)
			{
				tc.syncPreviousTransform();
			}
		}

		// 1. Integrate dynamic rigidbodies (sorted deterministically by canonical UUID)
		std::pmr::vector<entt::entity> rbEntities(Core::EngineContext::Get().frameArena.resource());
		auto rbView = reg.view<Core::RigidbodyComponent, Core::TransformComponent>();
		for (auto entity : rbView)
		{
			rbEntities.push_back(entity);
		}
		std::sort(rbEntities.begin(), rbEntities.end(), [&](entt::entity a, entt::entity b)
			{ return GetEntityCanonicalUUID(reg, a) < GetEntityCanonicalUUID(reg, b); });

		uint32_t activeBodiesCount = 0;

		for (auto entity : rbEntities)
		{
			auto& rb = reg.get<Core::RigidbodyComponent>(entity);
			auto& transform = reg.get<Core::TransformComponent>(entity);
			auto& state = reg.get_or_emplace<Core::RigidbodyRuntimeState>(entity);

			transform.syncPreviousTransform();

			if (rb.isKinematic)
			{
				continue;
			}

			// Sleeping check
			if (rb.canSleep)
			{
				if (state.linearVelocity.LengthSquared() < kSleepLinearVelSq &&
					state.angularVelocity.LengthSquared() < kSleepAngularVelSq)
				{
					state.sleepTimer += fixedTimeStep;
					if (state.sleepTimer >= kSleepTimeThreshold)
					{
						state.isSleeping = true;
						state.linearVelocity = Vector3(0.0f, 0.0f, 0.0f);
						state.angularVelocity = Vector3(0.0f, 0.0f, 0.0f);
					}
				}
				else
				{
					state.sleepTimer = 0.0f;
					state.isSleeping = false;
				}
			}
			else
			{
				state.isSleeping = false;
				state.sleepTimer = 0.0f;
			}

			// Wake up if external forces or torques were applied
			if (state.forceAccumulator.LengthSquared() > 1e-6f || state.torqueAccumulator.LengthSquared() > 1e-6f)
			{
				state.wakeUp();
			}

			if (state.isSleeping)
			{
				continue;
			}

			++activeBodiesCount;

			float invMass = (rb.mass > 0.0f) ? (1.0f / rb.mass) : 0.0f;

			if (rb.useGravity)
			{
				state.linearVelocity += m_gravity * fixedTimeStep;
			}

			// Apply force accumulator
			if (state.forceAccumulator.LengthSquared() > 1e-8f && invMass > 0.0f)
			{
				state.linearVelocity += (state.forceAccumulator * invMass) * fixedTimeStep;
			}

			// Collider dimensions
			auto* col = reg.try_get<Core::ColliderComponent>(entity);
			float colliderRadius = 0.5f;
			float minExtent = 0.5f;
			if (col)
			{
				if (col->shape == Core::ColliderShape::Sphere)
				{
					colliderRadius = col->radius;
					minExtent = col->radius;
				}
				else if (col->shape == Core::ColliderShape::Box)
				{
					colliderRadius = col->size.y * 0.5f;
					minExtent = 0.5f * std::min(col->size.x, std::min(col->size.y, col->size.z));
				}
				else if (col->shape == Core::ColliderShape::Capsule)
				{
					colliderRadius = col->height * 0.5f;
					minExtent = col->radius;
				}
			}

			// Water Archimedes Buoyancy & Fluid Drag
			auto waterView = reg.view<Core::WaterComponent>();
			for (auto waterEntity : waterView)
			{
				const auto& water = waterView.get<Core::WaterComponent>(waterEntity);
				float surfaceY = water.waterLevel +
								 std::sin(transform.position.x * water.waveFrequency) * water.waveAmplitude * 0.5f;

				if (transform.position.y < surfaceY + colliderRadius)
				{
					float submerged = std::clamp(
						(surfaceY + colliderRadius - transform.position.y) / (2.0f * colliderRadius), 0.0f, 1.0f);
					state.linearVelocity.y += (9.81f * water.buoyancyDensity * submerged) * fixedTimeStep;
					state.linearVelocity *= std::max(0.0f, 1.0f - water.fluidDrag * submerged * fixedTimeStep);
				}
			}

			state.linearVelocity *= std::max(0.0f, 1.0f - rb.drag * fixedTimeStep);
			state.angularVelocity *= std::max(0.0f, 1.0f - rb.angularDrag * fixedTimeStep);

			// Apply torque accumulator
			if (state.torqueAccumulator.LengthSquared() > 1e-8f && invMass > 0.0f)
			{
				Vector3 invInertiaLocal = ComputeInverseInertiaLocal(col, rb.mass);
				Vector3 angularAcc = ApplyInverseInertia(state.torqueAccumulator, transform.rotation, invInertiaLocal);
				state.angularVelocity += angularAcc * fixedTimeStep;
			}

			// Angular velocity integration
			if (state.angularVelocity.LengthSquared() > 1e-8f)
			{
				Quaternion omegaQ(state.angularVelocity.x, state.angularVelocity.y, state.angularVelocity.z, 0.0f);
				Quaternion dq = omegaQ * transform.rotation;
				transform.rotation.x += 0.5f * dq.x * fixedTimeStep;
				transform.rotation.y += 0.5f * dq.y * fixedTimeStep;
				transform.rotation.z += 0.5f * dq.z * fixedTimeStep;
				transform.rotation.w += 0.5f * dq.w * fixedTimeStep;
				transform.rotation.Normalize();
			}

			// Linear integration with Continuous Collision Detection (CCD)
			float speed = state.linearVelocity.Length();
			float displacement = speed * fixedTimeStep;

			bool ccdOccurred = false;
			if (displacement > 1e-6f && (rb.useCCD || displacement > minExtent) && col)
			{
				Vector3 sweepDir = state.linearVelocity / speed;
				float safeDist = displacement;
				Vector3 ccdNormal(0.0f, 1.0f, 0.0f);
				bool hitObstacle = false;

				Core::ColliderComponent sweepCol = *col;
				Core::TransformComponent sweepTrans = transform;
				float stepSize = std::max(0.02f, minExtent * 0.25f);

				auto staticColView = reg.view<Core::ColliderComponent, Core::TransformComponent>();
				for (auto obstacleEnt : staticColView)
				{
					if (obstacleEnt == entity) continue;
					const auto& obstacleCol = staticColView.get<Core::ColliderComponent>(obstacleEnt);
					if (obstacleCol.isTrigger) continue;

					auto* obstacleRb = reg.try_get<Core::RigidbodyComponent>(obstacleEnt);
					if (obstacleRb && !obstacleRb->isKinematic) continue;

					const auto& obstacleTrans = staticColView.get<Core::TransformComponent>(obstacleEnt);

					float currentT = 0.0f;
					while (currentT <= safeDist)
					{
						sweepTrans.position = transform.position + sweepDir * currentT;
						Vector3 norm;
						float pen = 0.0f;

						if (TestColliderPair(sweepCol, sweepTrans, obstacleCol, obstacleTrans, norm, pen))
						{
							float tLo = std::max(0.0f, currentT - stepSize);
							float tHi = currentT;
							for (int b = 0; b < 6; ++b)
							{
								float tMid = (tLo + tHi) * 0.5f;
								sweepTrans.position = transform.position + sweepDir * tMid;
								Vector3 midNorm;
								float midPen = 0.0f;
								if (TestColliderPair(sweepCol, sweepTrans, obstacleCol, obstacleTrans, midNorm, midPen))
								{
									tHi = tMid;
									norm = midNorm;
								}
								else
								{
									tLo = tMid;
								}
							}

							if (tHi < safeDist)
							{
								safeDist = tHi;
								hitObstacle = true;
								if (norm.Dot(sweepDir) > 0.0f) norm = -norm;
								ccdNormal = norm;
							}
							break;
						}
						currentT += stepSize;
					}
				}

				if (hitObstacle)
				{
					ccdOccurred = true;
					float advanceDist = std::max(0.0f, safeDist - 0.002f);
					transform.position += sweepDir * advanceDist;

					float normVel = state.linearVelocity.Dot(ccdNormal);
					if (normVel < 0.0f)
					{
						state.linearVelocity -= ccdNormal * ((1.0f + rb.restitution) * normVel);
					}
				}
			}

			if (!ccdOccurred)
			{
				transform.position += state.linearVelocity * fixedTimeStep;
			}
		}

		m_lastStepActiveBodies = activeBodiesCount;

		// 2. Collision detection & resolution (Multi-iteration constraint solver with 3D Spatial-Hash Grid Broadphase)
		auto* arenaResource = Core::EngineContext::Get().frameArena.resource();
		std::pmr::vector<entt::entity> colliderEntities(arenaResource);
		std::pmr::vector<std::pair<size_t, size_t>> candidatePairs(arenaResource);

		executeBroadphase(scene, colliderEntities, candidatePairs);

		std::pmr::vector<std::pair<uint64_t, uint64_t>> currentCollisions(arenaResource);
		std::pmr::vector<std::pair<uint64_t, uint64_t>> currentTriggers(arenaResource);

		std::pmr::vector<JointConstraint> sortedJoints(arenaResource);
		if (!m_joints.empty())
		{
			sortedJoints.reserve(m_joints.size());
			sortedJoints.assign(m_joints.begin(), m_joints.end());
			std::sort(sortedJoints.begin(), sortedJoints.end(),
				[](const JointConstraint& a, const JointConstraint& b)
				{
					if (a.entityAUuid != b.entityAUuid) return a.entityAUuid < b.entityAUuid;
					if (a.entityBUuid != b.entityBUuid) return a.entityBUuid < b.entityBUuid;
					return a.jointId < b.jointId;
				});
		}

		size_t numColliders = colliderEntities.size();
		if (numColliders > 0 || !sortedJoints.empty())
		{
			constexpr int kSolverIterations = 8;
			for (int iter = 0; iter < kSolverIterations; ++iter)
			{
				if (numColliders > 0)
				{
					solveConstraints(scene, fixedTimeStep, iter, colliderEntities, candidatePairs, currentCollisions,
						currentTriggers);
				}
				if (!sortedJoints.empty())
				{
					solveJointConstraints(scene, fixedTimeStep, iter, kSolverIterations, sortedJoints);
				}
			}
		}

		std::sort(currentCollisions.begin(), currentCollisions.end());
		currentCollisions.erase(std::unique(currentCollisions.begin(), currentCollisions.end()),
			currentCollisions.end());

		std::sort(currentTriggers.begin(), currentTriggers.end());
		currentTriggers.erase(std::unique(currentTriggers.begin(), currentTriggers.end()), currentTriggers.end());

		// Prune obsolete contact manifolds
		for (auto it = m_manifolds.begin(); it != m_manifolds.end();)
		{
			if (!std::binary_search(currentCollisions.begin(), currentCollisions.end(), it->first))
			{
				it = m_manifolds.erase(it);
			}
			else
			{
				++it;
			}
		}

		// Clear forces and torques at end of step
		for (auto entity : rbEntities)
		{
			auto* state = reg.try_get<Core::RigidbodyRuntimeState>(entity);
			if (state)
			{
				state->forceAccumulator = Vector3(0.0f, 0.0f, 0.0f);
				state->torqueAccumulator = Vector3(0.0f, 0.0f, 0.0f);
			}
		}

		// 3. Dispatch trigger and collision events
		dispatchEvents(scene, currentCollisions, currentTriggers);

		m_activeCollisions.assign(currentCollisions.begin(), currentCollisions.end());
		m_activeTriggers.assign(currentTriggers.begin(), currentTriggers.end());
	}
}
