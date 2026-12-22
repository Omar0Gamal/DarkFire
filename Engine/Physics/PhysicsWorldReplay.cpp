#include "Engine/Physics/PhysicsWorldInternal.h"
#include "Engine/Core/Scene/ScriptableEntityBase.h"
#include "Engine/Core/EngineContext.h"
#include <algorithm>
#include <cmath>
#include <memory_resource>
#include <span>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

namespace df::physics
{
	void PhysicsWorld::dispatchEvents(df::Scene& scene,
		std::span<const std::pair<uint64_t, uint64_t>> currentCollisions,
		std::span<const std::pair<uint64_t, uint64_t>> currentTriggers)
	{
		// Destroys requested by callbacks are deferred until every event of this step has been dispatched.
		df::Scene::ScriptDispatchScope dispatchScope(scene);

		auto dispatchScriptPair = [&](uint64_t uuid1, uint64_t uuid2, bool isCollision, bool isEnter)
		{
			df::Entity entity1 = findEntityByCanonicalUUID(scene, uuid1);
			df::Entity entity2 = findEntityByCanonicalUUID(scene, uuid2);

			auto alive = [&scene](const df::Entity& e)
			{ return e.isValid() && !scene.isPendingDestroy(e.getHandle()); };

			auto invokeScripts = [&](df::Entity self, df::Entity other)
			{
				// Re-validated per call: an earlier callback may have destroyed either entity.
				if (!alive(self) || !alive(other))
				{
					return;
				}
				scene.forEachScriptOn(self.getHandle(),
					[&](entt::entity, df::ScriptInstance& s)
					{
						if (!s.isEnabled || !s.instance)
						{
							return;
						}
						if (isCollision)
						{
							if (isEnter) s.instance->onCollisionEnter(other);
							else s.instance->onCollisionExit(other);
						}
						else
						{
							if (isEnter) s.instance->onTriggerEnter(other);
							else s.instance->onTriggerExit(other);
						}
					});
			};

			invokeScripts(entity1, entity2);
			invokeScripts(entity2, entity1);
		};

		// 1. Collision Enter
		for (const auto& pair : currentCollisions)
		{
			if (!std::binary_search(m_activeCollisions.begin(), m_activeCollisions.end(), pair))
			{
				dispatchScriptPair(pair.first, pair.second, true, true);
			}
		}

		// 2. Collision Exit
		for (const auto& pair : m_activeCollisions)
		{
			if (!std::binary_search(currentCollisions.begin(), currentCollisions.end(), pair))
			{
				dispatchScriptPair(pair.first, pair.second, true, false);
			}
		}

		// 3. Trigger Enter
		for (const auto& pair : currentTriggers)
		{
			if (!std::binary_search(m_activeTriggers.begin(), m_activeTriggers.end(), pair))
			{
				dispatchScriptPair(pair.first, pair.second, false, true);
			}
		}

		// 4. Trigger Exit
		for (const auto& pair : m_activeTriggers)
		{
			if (!std::binary_search(currentTriggers.begin(), currentTriggers.end(), pair))
			{
				dispatchScriptPair(pair.first, pair.second, false, false);
			}
		}
	}

	PhysicsStateSnapshot PhysicsWorld::captureState(df::Scene& scene) const
	{
		PhysicsStateSnapshot snapshot;
		snapshot.tickIndex = m_tickIndex;
		snapshot.rngSeedState = m_simSeed;

		auto& reg = scene.getRegistry();
		auto* arenaRes = df::EngineContext::get().frameArena.resource();
		std::pmr::vector<entt::entity> bodies(arenaRes);
		auto rbView = reg.view<df::RigidbodyComponent, df::TransformComponent>();
		for (auto entity : rbView)
		{
			bodies.push_back(entity);
		}

		std::sort(bodies.begin(), bodies.end(), [&](entt::entity a, entt::entity b)
			{ return getEntityCanonicalUUID(reg, a) < getEntityCanonicalUUID(reg, b); });

		snapshot.bodies.reserve(bodies.size());
		for (auto entity : bodies)
		{
			RigidBodyStateRecord record;
			record.entityUuid = getEntityCanonicalUUID(reg, entity);

			const auto& trans = reg.get<df::TransformComponent>(entity);
			record.position = trans.position;
			record.rotation = trans.rotation;
			record.prevPosition = trans.prevPosition;
			record.prevRotation = trans.prevRotation;

			const auto* state = reg.try_get<df::RigidbodyRuntimeState>(entity);
			if (state)
			{
				record.linearVelocity = state->linearVelocity;
				record.angularVelocity = state->angularVelocity;
				record.isSleeping = state->isSleeping;
				record.sleepTimer = state->sleepTimer;
			}

			snapshot.bodies.push_back(record);
		}

		snapshot.activeCollisions.assign(m_activeCollisions.begin(), m_activeCollisions.end());
		snapshot.activeTriggers.assign(m_activeTriggers.begin(), m_activeTriggers.end());
		snapshot.joints = m_joints;

		return snapshot;
	}

	void PhysicsWorld::applyState(df::Scene& scene, const PhysicsStateSnapshot& snapshot)
	{
		m_tickIndex = snapshot.tickIndex;
		setSimulationSeed(snapshot.rngSeedState);

		auto& reg = scene.getRegistry();

		for (const auto& record : snapshot.bodies)
		{
			df::Entity ent = findEntityByCanonicalUUID(scene, record.entityUuid);

			if (ent.isValid())
			{
				auto handle = ent.getHandle();
				if (reg.all_of<df::TransformComponent>(handle))
				{
					auto& trans = reg.get<df::TransformComponent>(handle);
					trans.position = record.position;
					trans.rotation = record.rotation;
					trans.prevPosition = record.prevPosition;
					trans.prevRotation = record.prevRotation;
				}

				auto& state = reg.get_or_emplace<df::RigidbodyRuntimeState>(handle);
				state.linearVelocity = record.linearVelocity;
				state.angularVelocity = record.angularVelocity;
				state.isSleeping = record.isSleeping;
				state.sleepTimer = record.sleepTimer;
				state.forceAccumulator = Vector3(0.0f, 0.0f, 0.0f);
				state.torqueAccumulator = Vector3(0.0f, 0.0f, 0.0f);
			}
		}

		m_activeCollisions = snapshot.activeCollisions;
		std::sort(m_activeCollisions.begin(), m_activeCollisions.end());

		m_activeTriggers = snapshot.activeTriggers;
		std::sort(m_activeTriggers.begin(), m_activeTriggers.end());

		m_joints = snapshot.joints;
		m_nextJointId = 1;
		for (const auto& j : m_joints)
		{
			m_nextJointId = std::max(m_nextJointId, j.jointId + 1);
		}

		m_manifolds.clear();
	}

	namespace
	{
		// 64-bit FNV-1a over the raw bytes of each value. Floats below 1e-7 hash as +0 so -0 and denormal noise
		// don't change the hash.
		struct StateHasher
		{
			static constexpr uint64_t kOffsetBasis = 14695981039346656037ULL;
			static constexpr uint64_t kPrime = 1099511628211ULL;
			uint64_t hash = kOffsetBasis;

			void bytes(const void* data, size_t size)
			{
				const uint8_t* ptr = static_cast<const uint8_t*>(data);
				for (size_t i = 0; i < size; ++i)
				{
					hash ^= ptr[i];
					hash *= kPrime;
				}
			}
			void f32(float val)
			{
				if (std::abs(val) < 1e-7f) val = 0.0f;
				bytes(&val, sizeof(float));
			}
			void u64(uint64_t val) { bytes(&val, sizeof(uint64_t)); }
			void u8(uint8_t val) { bytes(&val, sizeof(uint8_t)); }
			void vec3(const Vector3& v)
			{
				f32(v.x);
				f32(v.y);
				f32(v.z);
			}
		};

		void hashBody(StateHasher& h, entt::registry& reg, entt::entity entity)
		{
			h.u64(getEntityCanonicalUUID(reg, entity));

			const auto& trans = reg.get<df::TransformComponent>(entity);
			h.vec3(trans.position);
			h.f32(trans.rotation.x);
			h.f32(trans.rotation.y);
			h.f32(trans.rotation.z);
			h.f32(trans.rotation.w);

			const auto* state = reg.try_get<df::RigidbodyRuntimeState>(entity);
			if (state)
			{
				h.vec3(state->linearVelocity);
				h.vec3(state->angularVelocity);
				h.u8(state->isSleeping ? 1 : 0);
				h.f32(state->sleepTimer);
			}
		}

		void hashJoint(StateHasher& h, const JointConstraint& j)
		{
			h.u64(j.jointId);
			h.u8(static_cast<uint8_t>(j.type));
			h.u64(j.entityAUuid);
			h.u64(j.entityBUuid);

			h.vec3(j.localAnchorA);
			h.vec3(j.localAnchorB);
			h.vec3(j.localAxisA);
			h.vec3(j.localAxisB);

			h.f32(j.minDistance);
			h.f32(j.maxDistance);
			h.f32(j.springStiffness);
			h.f32(j.springDamping);

			h.u8(j.enableAngularLimits ? 1 : 0);
			h.f32(j.minAngleRad);
			h.f32(j.maxAngleRad);

			h.u8(j.enableMotor ? 1 : 0);
			h.f32(j.targetMotorVelocity);
			h.f32(j.maxMotorTorque);
		}
	}

	uint64_t PhysicsWorld::computeStateHash(df::Scene& scene) const
	{
		StateHasher h;
		h.u64(m_tickIndex);

		auto& reg = scene.getRegistry();
		auto* arenaRes = df::EngineContext::get().frameArena.resource();
		std::pmr::vector<entt::entity> bodies(arenaRes);
		auto rbView = reg.view<df::RigidbodyComponent, df::TransformComponent>();
		for (auto entity : rbView)
		{
			bodies.push_back(entity);
		}

		std::sort(bodies.begin(), bodies.end(), [&](entt::entity a, entt::entity b)
			{ return getEntityCanonicalUUID(reg, a) < getEntityCanonicalUUID(reg, b); });

		for (auto entity : bodies)
		{
			hashBody(h, reg, entity);
		}

		std::pmr::vector<JointConstraint> sortedJoints(arenaRes);
		sortedJoints.reserve(m_joints.size());
		sortedJoints.assign(m_joints.begin(), m_joints.end());
		std::sort(sortedJoints.begin(), sortedJoints.end(),
			[](const JointConstraint& a, const JointConstraint& b)
			{
				if (a.entityAUuid != b.entityAUuid) return a.entityAUuid < b.entityAUuid;
				if (a.entityBUuid != b.entityBUuid) return a.entityBUuid < b.entityBUuid;
				return a.jointId < b.jointId;
			});

		for (const auto& j : sortedJoints)
		{
			hashJoint(h, j);
		}

		return h.hash;
	}
}
