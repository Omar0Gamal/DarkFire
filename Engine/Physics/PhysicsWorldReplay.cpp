#include "Engine/Physics/PhysicsWorldInternal.h"
#include "Engine/Core/Scripting/ScriptableEntity.h"
#include "Engine/Runtime/EngineContext.h"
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

namespace Physics
{
	void PhysicsWorld::dispatchEvents(Core::Scene& scene,
		std::span<const std::pair<uint64_t, uint64_t>> currentCollisions,
		std::span<const std::pair<uint64_t, uint64_t>> currentTriggers)
	{
		auto dispatchScriptPair = [&](uint64_t uuid1, uint64_t uuid2, bool isCollision, bool isEnter)
		{
			Core::Entity entity1 = FindEntityByCanonicalUUID(scene, uuid1);
			Core::Entity entity2 = FindEntityByCanonicalUUID(scene, uuid2);

			if (!entity1.isValid() || !entity2.isValid())
			{
				return;
			}

			auto invokeScripts = [&](Core::Entity self, Core::Entity other)
			{
				auto* sc = self.tryGetComponent<Core::ScriptsComponent>();
				if (sc)
				{
					for (auto& s : sc->scripts)
					{
						if (s.isEnabled && s.instance)
						{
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
						}
					}
				}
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

	PhysicsStateSnapshot PhysicsWorld::captureState(Core::Scene& scene) const
	{
		PhysicsStateSnapshot snapshot;
		snapshot.tickIndex = m_tickIndex;
		snapshot.rngSeedState = m_simSeed;

		auto& reg = scene.getRegistry();
		auto* arenaRes = Core::EngineContext::Get().frameArena.resource();
		std::pmr::vector<entt::entity> bodies(arenaRes);
		auto rbView = reg.view<Core::RigidbodyComponent, Core::TransformComponent>();
		for (auto entity : rbView)
		{
			bodies.push_back(entity);
		}

		std::sort(bodies.begin(), bodies.end(), [&](entt::entity a, entt::entity b)
			{ return GetEntityCanonicalUUID(reg, a) < GetEntityCanonicalUUID(reg, b); });

		snapshot.bodies.reserve(bodies.size());
		for (auto entity : bodies)
		{
			RigidBodyStateRecord record;
			record.entityUuid = GetEntityCanonicalUUID(reg, entity);

			const auto& trans = reg.get<Core::TransformComponent>(entity);
			record.position = trans.position;
			record.rotation = trans.rotation;
			record.prevPosition = trans.prevPosition;
			record.prevRotation = trans.prevRotation;

			const auto* state = reg.try_get<Core::RigidbodyRuntimeState>(entity);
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

	void PhysicsWorld::applyState(Core::Scene& scene, const PhysicsStateSnapshot& snapshot)
	{
		m_tickIndex = snapshot.tickIndex;
		setSimulationSeed(snapshot.rngSeedState);

		auto& reg = scene.getRegistry();

		for (const auto& record : snapshot.bodies)
		{
			Core::Entity ent = FindEntityByCanonicalUUID(scene, record.entityUuid);

			if (ent.isValid())
			{
				auto handle = ent.getHandle();
				if (reg.all_of<Core::TransformComponent>(handle))
				{
					auto& trans = reg.get<Core::TransformComponent>(handle);
					trans.position = record.position;
					trans.rotation = record.rotation;
					trans.prevPosition = record.prevPosition;
					trans.prevRotation = record.prevRotation;
				}

				auto& state = reg.get_or_emplace<Core::RigidbodyRuntimeState>(handle);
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

	uint64_t PhysicsWorld::computeStateHash(Core::Scene& scene) const
	{
		constexpr uint64_t FNV_OFFSET_BASIS = 14695981039346656037ULL;
		constexpr uint64_t FNV_PRIME = 1099511628211ULL;

		auto hashBytes = [](uint64_t hash, const void* data, size_t size) -> uint64_t
		{
			const uint8_t* ptr = static_cast<const uint8_t*>(data);
			for (size_t i = 0; i < size; ++i)
			{
				hash ^= ptr[i];
				hash *= FNV_PRIME;
			}
			return hash;
		};

		auto hashFloat = [&](uint64_t hash, float val) -> uint64_t
		{
			if (std::abs(val) < 1e-7f) val = 0.0f;
			return hashBytes(hash, &val, sizeof(float));
		};

		auto hashU64 = [&](uint64_t hash, uint64_t val) -> uint64_t { return hashBytes(hash, &val, sizeof(uint64_t)); };

		uint64_t hash = FNV_OFFSET_BASIS;
		hash = hashU64(hash, m_tickIndex);

		auto& reg = scene.getRegistry();
		auto* arenaRes = Core::EngineContext::Get().frameArena.resource();
		std::pmr::vector<entt::entity> bodies(arenaRes);
		auto rbView = reg.view<Core::RigidbodyComponent, Core::TransformComponent>();
		for (auto entity : rbView)
		{
			bodies.push_back(entity);
		}

		std::sort(bodies.begin(), bodies.end(), [&](entt::entity a, entt::entity b)
			{ return GetEntityCanonicalUUID(reg, a) < GetEntityCanonicalUUID(reg, b); });

		for (auto entity : bodies)
		{
			uint64_t uuid = GetEntityCanonicalUUID(reg, entity);
			hash = hashU64(hash, uuid);

			const auto& trans = reg.get<Core::TransformComponent>(entity);
			hash = hashFloat(hash, trans.position.x);
			hash = hashFloat(hash, trans.position.y);
			hash = hashFloat(hash, trans.position.z);

			hash = hashFloat(hash, trans.rotation.x);
			hash = hashFloat(hash, trans.rotation.y);
			hash = hashFloat(hash, trans.rotation.z);
			hash = hashFloat(hash, trans.rotation.w);

			const auto* state = reg.try_get<Core::RigidbodyRuntimeState>(entity);
			if (state)
			{
				hash = hashFloat(hash, state->linearVelocity.x);
				hash = hashFloat(hash, state->linearVelocity.y);
				hash = hashFloat(hash, state->linearVelocity.z);

				hash = hashFloat(hash, state->angularVelocity.x);
				hash = hashFloat(hash, state->angularVelocity.y);
				hash = hashFloat(hash, state->angularVelocity.z);

				uint8_t sleeping = state->isSleeping ? 1 : 0;
				hash = hashBytes(hash, &sleeping, sizeof(uint8_t));
				hash = hashFloat(hash, state->sleepTimer);
			}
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
			hash = hashU64(hash, j.jointId);
			uint8_t typeVal = static_cast<uint8_t>(j.type);
			hash = hashBytes(hash, &typeVal, sizeof(uint8_t));
			hash = hashU64(hash, j.entityAUuid);
			hash = hashU64(hash, j.entityBUuid);

			hash = hashFloat(hash, j.localAnchorA.x);
			hash = hashFloat(hash, j.localAnchorA.y);
			hash = hashFloat(hash, j.localAnchorA.z);

			hash = hashFloat(hash, j.localAnchorB.x);
			hash = hashFloat(hash, j.localAnchorB.y);
			hash = hashFloat(hash, j.localAnchorB.z);

			hash = hashFloat(hash, j.localAxisA.x);
			hash = hashFloat(hash, j.localAxisA.y);
			hash = hashFloat(hash, j.localAxisA.z);

			hash = hashFloat(hash, j.localAxisB.x);
			hash = hashFloat(hash, j.localAxisB.y);
			hash = hashFloat(hash, j.localAxisB.z);

			hash = hashFloat(hash, j.minDistance);
			hash = hashFloat(hash, j.maxDistance);
			hash = hashFloat(hash, j.springStiffness);
			hash = hashFloat(hash, j.springDamping);

			uint8_t angLim = j.enableAngularLimits ? 1 : 0;
			hash = hashBytes(hash, &angLim, sizeof(uint8_t));
			hash = hashFloat(hash, j.minAngleRad);
			hash = hashFloat(hash, j.maxAngleRad);

			uint8_t motor = j.enableMotor ? 1 : 0;
			hash = hashBytes(hash, &motor, sizeof(uint8_t));
			hash = hashFloat(hash, j.targetMotorVelocity);
			hash = hashFloat(hash, j.maxMotorTorque);
		}

		return hash;
	}
}
