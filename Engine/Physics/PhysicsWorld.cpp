#include "Engine/Physics/PhysicsWorldInternal.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Profiling/Profiler.h"
#include "Engine/Core/EngineContext.h"
#include <algorithm>
#include <cmath>
#include <memory_resource>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

namespace df::physics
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

	namespace
	{
		struct ColliderExtents
		{
			float radius = 0.5f;    // centre to bottom, used for buoyancy
			float minExtent = 0.5f; // smallest half extent, used to decide when CCD is needed
		};

		ColliderExtents colliderExtents(const df::ColliderComponent* col)
		{
			ColliderExtents e;
			if (col)
			{
				if (col->shape == df::ColliderShape::Sphere)
				{
					e.radius = col->radius;
					e.minExtent = col->radius;
				}
				else if (col->shape == df::ColliderShape::Box)
				{
					e.radius = col->size.y * 0.5f;
					e.minExtent = 0.5f * std::min(col->size.x, std::min(col->size.y, col->size.z));
				}
				else if (col->shape == df::ColliderShape::Capsule)
				{
					e.radius = col->height * 0.5f;
					e.minExtent = col->radius;
				}
			}
			return e;
		}

		// Puts slow bodies to sleep after kSleepTimeThreshold and wakes them when a force or torque is applied.
		// Returns true when the body sleeps through this step.
		bool updateSleepState(const df::RigidbodyComponent& rb, df::RigidbodyRuntimeState& state, float fixedTimeStep)
		{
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
			return state.isSleeping;
		}

		// Archimedes buoyancy and fluid drag from every water volume the body is in.
		void applyWaterForces(entt::registry& reg, const df::TransformComponent& transform,
			df::RigidbodyRuntimeState& state, float colliderRadius, float fixedTimeStep)
		{
			auto waterView = reg.view<df::WaterComponent>();
			for (auto waterEntity : waterView)
			{
				const auto& water = waterView.get<df::WaterComponent>(waterEntity);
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
		}

		void integrateRotation(const df::RigidbodyRuntimeState& state, df::TransformComponent& transform,
			float fixedTimeStep)
		{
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
		}

		// Sweeps the collider along sweepDir against static and kinematic colliders, in steps refined by bisection.
		// Shortens safeDist to the first hit and returns true with the hit normal facing against the sweep.
		bool sweepForObstacle(entt::registry& reg, entt::entity entity, const df::ColliderComponent& col,
			const df::TransformComponent& transform, const Vector3& sweepDir, float minExtent, float& safeDist,
			Vector3& ccdNormal)
		{
			bool hitObstacle = false;
			df::ColliderComponent sweepCol = col;
			df::TransformComponent sweepTrans = transform;
			float stepSize = std::max(0.02f, minExtent * 0.25f);

			auto staticColView = reg.view<df::ColliderComponent, df::TransformComponent>();
			for (auto obstacleEnt : staticColView)
			{
				if (obstacleEnt == entity) continue;
				const auto& obstacleCol = staticColView.get<df::ColliderComponent>(obstacleEnt);
				if (obstacleCol.isTrigger) continue;

				auto* obstacleRb = reg.try_get<df::RigidbodyComponent>(obstacleEnt);
				if (obstacleRb && !obstacleRb->isKinematic) continue;

				const auto& obstacleTrans = staticColView.get<df::TransformComponent>(obstacleEnt);

				float currentT = 0.0f;
				while (currentT <= safeDist)
				{
					sweepTrans.position = transform.position + sweepDir * currentT;
					Vector3 norm;
					float pen = 0.0f;

					if (testColliderPair(sweepCol, sweepTrans, obstacleCol, obstacleTrans, norm, pen))
					{
						float tLo = std::max(0.0f, currentT - stepSize);
						float tHi = currentT;
						for (int b = 0; b < 6; ++b)
						{
							float tMid = (tLo + tHi) * 0.5f;
							sweepTrans.position = transform.position + sweepDir * tMid;
							Vector3 midNorm;
							float midPen = 0.0f;
							if (testColliderPair(sweepCol, sweepTrans, obstacleCol, obstacleTrans, midNorm, midPen))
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
			return hitObstacle;
		}

		// Moves the body by its velocity, stopping short of the first obstacle when a sweep is needed (CCD on, or a
		// step longer than the collider's smallest half extent).
		void integratePosition(entt::registry& reg, entt::entity entity, const df::RigidbodyComponent& rb,
			const df::ColliderComponent* col, df::TransformComponent& transform, df::RigidbodyRuntimeState& state,
			float minExtent, float fixedTimeStep)
		{
			float speed = state.linearVelocity.Length();
			float displacement = speed * fixedTimeStep;

			if (displacement > 1e-6f && (rb.useCCD || displacement > minExtent) && col)
			{
				Vector3 sweepDir = state.linearVelocity / speed;
				float safeDist = displacement;
				Vector3 ccdNormal(0.0f, 1.0f, 0.0f);
				if (sweepForObstacle(reg, entity, *col, transform, sweepDir, minExtent, safeDist, ccdNormal))
				{
					float advanceDist = std::max(0.0f, safeDist - 0.002f);
					transform.position += sweepDir * advanceDist;

					float normVel = state.linearVelocity.Dot(ccdNormal);
					if (normVel < 0.0f)
					{
						state.linearVelocity -= ccdNormal * ((1.0f + rb.restitution) * normVel);
					}
					return;
				}
			}
			transform.position += state.linearVelocity * fixedTimeStep;
		}

		// Integrates one rigidbody over the step. Returns true when it was simulated (not kinematic, not asleep).
		bool integrateBody(entt::registry& reg, entt::entity entity, const Vector3& gravity, float fixedTimeStep)
		{
			auto& rb = reg.get<df::RigidbodyComponent>(entity);
			auto& transform = reg.get<df::TransformComponent>(entity);
			auto& state = reg.get_or_emplace<df::RigidbodyRuntimeState>(entity);

			transform.syncPreviousTransform();

			if (rb.isKinematic || updateSleepState(rb, state, fixedTimeStep))
			{
				return false;
			}

			float invMass = (rb.mass > 0.0f) ? (1.0f / rb.mass) : 0.0f;

			if (rb.useGravity)
			{
				state.linearVelocity += gravity * fixedTimeStep;
			}

			// Apply force accumulator
			if (state.forceAccumulator.LengthSquared() > 1e-8f && invMass > 0.0f)
			{
				state.linearVelocity += (state.forceAccumulator * invMass) * fixedTimeStep;
			}

			auto* col = reg.try_get<df::ColliderComponent>(entity);
			const ColliderExtents extents = colliderExtents(col);
			applyWaterForces(reg, transform, state, extents.radius, fixedTimeStep);

			state.linearVelocity *= std::max(0.0f, 1.0f - rb.drag * fixedTimeStep);
			state.angularVelocity *= std::max(0.0f, 1.0f - rb.angularDrag * fixedTimeStep);

			// Apply torque accumulator
			if (state.torqueAccumulator.LengthSquared() > 1e-8f && invMass > 0.0f)
			{
				Vector3 invInertiaLocal = computeInverseInertiaLocal(col, rb.mass);
				Vector3 angularAcc = applyInverseInertia(state.torqueAccumulator, transform.rotation, invInertiaLocal);
				state.angularVelocity += angularAcc * fixedTimeStep;
			}

			integrateRotation(state, transform, fixedTimeStep);
			integratePosition(reg, entity, rb, col, transform, state, extents.minExtent, fixedTimeStep);
			return true;
		}

		template<typename Vec>
		void sortUnique(Vec& v)
		{
			std::sort(v.begin(), v.end());
			v.erase(std::unique(v.begin(), v.end()), v.end());
		}
	}

	void PhysicsWorld::step(df::Scene& scene, float fixedTimeStep)
	{
		DF_PROFILE_SCOPE("PhysicsWorld::Step");
		// step() runs several times per frame (substeps, rollback resimulation); give its scratch memory back on
		// exit so repeated steps do not accumulate in the frame arena. Declared first, so it rewinds after every
		// arena-backed local below has been destroyed.
		df::FrameArena::ScopedMark arenaMark(df::EngineContext::get().frameArena);
		++m_tickIndex;

		auto& reg = scene.getRegistry();

		// Sync previous transforms for all explicitly interpolated entities
		auto interpView = reg.view<df::TransformComponent>();
		for (auto entity : interpView)
		{
			auto& tc = interpView.get<df::TransformComponent>(entity);
			if (tc.interpolate)
			{
				tc.syncPreviousTransform();
			}
		}

		// 1. Integrate dynamic rigidbodies (sorted deterministically by canonical UUID)
		std::pmr::vector<entt::entity> rbEntities(df::EngineContext::get().frameArena.resource());
		auto rbView = reg.view<df::RigidbodyComponent, df::TransformComponent>();
		for (auto entity : rbView)
		{
			rbEntities.push_back(entity);
		}
		std::sort(rbEntities.begin(), rbEntities.end(), [&](entt::entity a, entt::entity b)
			{ return getEntityCanonicalUUID(reg, a) < getEntityCanonicalUUID(reg, b); });

		uint32_t activeBodiesCount = 0;
		for (auto entity : rbEntities)
		{
			if (integrateBody(reg, entity, m_gravity, fixedTimeStep))
			{
				++activeBodiesCount;
			}
		}
		m_lastStepActiveBodies = activeBodiesCount;

		// 2. Collision detection & resolution (Multi-iteration constraint solver with 3D Spatial-Hash Grid Broadphase)
		auto* arenaResource = df::EngineContext::get().frameArena.resource();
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

		sortUnique(currentCollisions);
		sortUnique(currentTriggers);

		// Prune obsolete contact manifolds
		std::erase_if(m_manifolds, [&currentCollisions](const auto& entry)
			{ return !std::binary_search(currentCollisions.begin(), currentCollisions.end(), entry.first); });

		// Clear forces and torques at end of step
		for (auto entity : rbEntities)
		{
			auto* state = reg.try_get<df::RigidbodyRuntimeState>(entity);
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
