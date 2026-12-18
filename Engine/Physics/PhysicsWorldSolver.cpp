#include "Engine/Physics/PhysicsWorldInternal.h"
#include "Engine/Core/Scene/TerrainHeightfield.h"
#include <algorithm>
#include <cmath>
#include <vector>
#include <span>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

namespace df::physics
{
	namespace
	{
		using PairKey = std::pair<uint64_t, uint64_t>;

		// One side of a contact. rb and state are null for colliders without a rigidbody.
		struct ContactBody
		{
			const df::ColliderComponent& col;
			df::TransformComponent& trans;
			df::RigidbodyComponent* rb;
			df::RigidbodyRuntimeState* state;
			bool dynamic;
			float invMass;
		};

		// Velocities, lever arms and inverse inertia of both bodies at a contact point.
		struct ContactFrame
		{
			Vector3 velA, velB, omegaA, omegaB;
			Vector3 rA, rB;
			Vector3 invInertiaA, invInertiaB;
		};

		PairKey makePairKey(uint64_t uuidA, uint64_t uuidB)
		{
			return (uuidA < uuidB) ? std::make_pair(uuidA, uuidB) : std::make_pair(uuidB, uuidA);
		}

		// Wakes sleeping bodies hit fast enough by another dynamic or kinematic body.
		void wakeOnContact(ContactBody& a, ContactBody& b)
		{
			if (a.dynamic && a.state && b.dynamic && b.state)
			{
				Vector3 relVel = b.state->linearVelocity - a.state->linearVelocity;
				if (relVel.LengthSquared() > kSleepLinearVelSq)
				{
					if (a.state->isSleeping) a.state->wakeUp();
					if (b.state->isSleeping) b.state->wakeUp();
				}
			}
			else if (a.dynamic && a.state && b.rb && b.rb->isKinematic && b.state)
			{
				if (b.state->linearVelocity.LengthSquared() > kSleepLinearVelSq)
				{
					if (a.state->isSleeping) a.state->wakeUp();
				}
			}
			else if (b.dynamic && b.state && a.rb && a.rb->isKinematic && a.state)
			{
				if (a.state->linearVelocity.LengthSquared() > kSleepLinearVelSq)
				{
					if (b.state->isSleeping) b.state->wakeUp();
				}
			}
		}

		// Adds the contact point to the pair's cached manifold: refreshes a point within 5 cm, fills a free slot, or
		// replaces the oldest of four.
		void updateManifold(ContactManifold& manifold, const PairKey& pairKey, const Vector3& contactPt,
			const Vector3& normal, float penetration, int iter)
		{
			manifold.entityA = pairKey.first;
			manifold.entityB = pairKey.second;

			int matchIdx = -1;
			for (uint8_t p = 0; p < manifold.numPoints; ++p)
			{
				if ((manifold.points[p].position - contactPt).LengthSquared() < 0.05f * 0.05f)
				{
					matchIdx = p;
					break;
				}
			}

			if (matchIdx >= 0)
			{
				manifold.points[matchIdx].position = contactPt;
				manifold.points[matchIdx].normal = normal;
				manifold.points[matchIdx].penetration = penetration;
				if (iter == 0) manifold.points[matchIdx].age++;
			}
			else
			{
				if (manifold.numPoints < 4)
				{
					uint8_t p = manifold.numPoints++;
					manifold.points[p].position = contactPt;
					manifold.points[p].normal = normal;
					manifold.points[p].penetration = penetration;
					manifold.points[p].normalImpulse = 0.0f;
					manifold.points[p].tangentImpulse = 0.0f;
					manifold.points[p].age = 0;
				}
				else
				{
					uint8_t oldest = 0;
					for (uint8_t p = 1; p < 4; ++p)
					{
						if (manifold.points[p].age > manifold.points[oldest].age) oldest = p;
					}
					manifold.points[oldest].position = contactPt;
					manifold.points[oldest].normal = normal;
					manifold.points[oldest].penetration = penetration;
					manifold.points[oldest].normalImpulse = 0.0f;
					manifold.points[oldest].tangentImpulse = 0.0f;
					manifold.points[oldest].age = 0;
				}
			}
		}

		// Coulomb friction after the normal impulse, capped by friction * impulseMag.
		void applyContactFriction(ContactBody& a, ContactBody& b, const ContactFrame& f, const Vector3& normal,
			float totalInvMass, float impulseMag)
		{
			Vector3 updPointVelA = (a.state && a.dynamic ? a.state->linearVelocity : f.velA) +
								   (a.state && a.dynamic ? a.state->angularVelocity : f.omegaA).Cross(f.rA);
			Vector3 updPointVelB = (b.state && b.dynamic ? b.state->linearVelocity : f.velB) +
								   (b.state && b.dynamic ? b.state->angularVelocity : f.omegaB).Cross(f.rB);
			Vector3 updRelVel = updPointVelB - updPointVelA;
			Vector3 tangentVel = updRelVel - normal * updRelVel.Dot(normal);
			float tangentSpeed = tangentVel.Length();

			if (tangentSpeed > 0.0001f)
			{
				Vector3 tangent = tangentVel / tangentSpeed;
				Vector3 rAxT = f.rA.Cross(tangent);
				Vector3 rBxT = f.rB.Cross(tangent);
				float angTanA = a.dynamic ? rAxT.Dot(applyInverseInertia(rAxT, a.trans.rotation, f.invInertiaA)) : 0.0f;
				float angTanB = b.dynamic ? rBxT.Dot(applyInverseInertia(rBxT, b.trans.rotation, f.invInertiaB)) : 0.0f;
				float totalTanMass = totalInvMass + angTanA + angTanB;

				if (totalTanMass > 0.0f)
				{
					float fA = a.rb ? a.rb->friction : 0.5f;
					float fB = b.rb ? b.rb->friction : 0.5f;
					float friction = std::sqrt(fA * fB);
					float maxFrictionImpulse = friction * impulseMag;
					float dynamicFrictionImpulse = std::min(maxFrictionImpulse, tangentSpeed / totalTanMass);
					Vector3 fImpulse = tangent * dynamicFrictionImpulse;

					if (a.invMass > 0.0f && a.state)
					{
						a.state->linearVelocity += fImpulse * a.invMass;
						a.state->angularVelocity +=
							applyInverseInertia(f.rA.Cross(fImpulse), a.trans.rotation, f.invInertiaA);
					}
					if (b.invMass > 0.0f && b.state)
					{
						b.state->linearVelocity -= fImpulse * b.invMass;
						b.state->angularVelocity -=
							applyInverseInertia(f.rB.Cross(fImpulse), b.trans.rotation, f.invInertiaB);
					}
				}
			}
		}

		// Normal impulse with restitution and angular effects, then friction.
		void applyContactImpulse(ContactBody& a, ContactBody& b, const Vector3& contactPt, const Vector3& normal,
			float totalInvMass)
		{
			ContactFrame f{};
			f.velA = (a.state && a.dynamic) ? a.state->linearVelocity : Vector3(0.0f, 0.0f, 0.0f);
			f.velB = (b.state && b.dynamic) ? b.state->linearVelocity : Vector3(0.0f, 0.0f, 0.0f);
			f.omegaA = (a.state && a.dynamic) ? a.state->angularVelocity : Vector3(0.0f, 0.0f, 0.0f);
			f.omegaB = (b.state && b.dynamic) ? b.state->angularVelocity : Vector3(0.0f, 0.0f, 0.0f);

			f.rA = contactPt - a.trans.position;
			f.rB = contactPt - b.trans.position;

			Vector3 pointVelA = f.velA + f.omegaA.Cross(f.rA);
			Vector3 pointVelB = f.velB + f.omegaB.Cross(f.rB);
			Vector3 relVel = pointVelB - pointVelA;
			float normVel = relVel.Dot(normal);
			if (!(normVel < 0.0f))
			{
				return;
			}

			f.invInertiaA = a.dynamic ? computeInverseInertiaLocal(&a.col, a.rb->mass) : Vector3(0.0f, 0.0f, 0.0f);
			f.invInertiaB = b.dynamic ? computeInverseInertiaLocal(&b.col, b.rb->mass) : Vector3(0.0f, 0.0f, 0.0f);

			Vector3 rAxN = f.rA.Cross(normal);
			Vector3 rBxN = f.rB.Cross(normal);
			float angEffMassA = a.dynamic ? rAxN.Dot(applyInverseInertia(rAxN, a.trans.rotation, f.invInertiaA)) : 0.0f;
			float angEffMassB = b.dynamic ? rBxN.Dot(applyInverseInertia(rBxN, b.trans.rotation, f.invInertiaB)) : 0.0f;

			float totalEffMass = totalInvMass + angEffMassA + angEffMassB;
			if (!(totalEffMass > 0.0f))
			{
				return;
			}

			float restA = a.rb ? a.rb->restitution : 0.0f;
			float restB = b.rb ? b.rb->restitution : 0.0f;
			float restitution = std::max(restA, restB);
			if (std::abs(normVel) < 0.25f)
			{
				restitution = 0.0f;
			}

			float impulseMag = -(1.0f + restitution) * normVel / totalEffMass;
			Vector3 impulse = normal * impulseMag;

			if (a.invMass > 0.0f && a.state)
			{
				a.state->linearVelocity -= impulse * a.invMass;
				a.state->angularVelocity -= applyInverseInertia(f.rA.Cross(impulse), a.trans.rotation, f.invInertiaA);
			}
			if (b.invMass > 0.0f && b.state)
			{
				b.state->linearVelocity += impulse * b.invMass;
				b.state->angularVelocity += applyInverseInertia(f.rB.Cross(impulse), b.trans.rotation, f.invInertiaB);
			}

			applyContactFriction(a, b, f, normal, totalInvMass, impulseMag);
		}

		// Bounce and friction against a heightfield for a body whose contact point moves into the terrain.
		void applyTerrainImpulse(const df::RigidbodyComponent& rb, const df::ColliderComponent& col,
			const df::TransformComponent& trans, df::RigidbodyRuntimeState& state, const Vector3& r,
			const Vector3& terrainNormal, float normVel)
		{
			float invMass = (rb.mass > 0.0f) ? (1.0f / rb.mass) : 0.0f;
			Vector3 invInertia =
				(invMass > 0.0f) ? computeInverseInertiaLocal(&col, rb.mass) : Vector3(0.0f, 0.0f, 0.0f);
			Vector3 rxN = r.Cross(terrainNormal);
			float angEffMass = (invMass > 0.0f) ? rxN.Dot(applyInverseInertia(rxN, trans.rotation, invInertia)) : 0.0f;
			float totalEffMass = invMass + angEffMass;
			if (!(totalEffMass > 0.0f))
			{
				return;
			}

			float restitution = (std::abs(normVel) < 0.25f) ? 0.0f : rb.restitution;
			float impulseMag = -(1.0f + restitution) * normVel / totalEffMass;
			Vector3 impulse = terrainNormal * impulseMag;

			state.linearVelocity += impulse * invMass;
			state.angularVelocity += applyInverseInertia(r.Cross(impulse), trans.rotation, invInertia);

			if (rb.restitution == 0.0f && state.linearVelocity.y > 0.0f)
			{
				state.linearVelocity.y = 0.0f;
			}

			Vector3 updPointVel = state.linearVelocity + state.angularVelocity.Cross(r);
			Vector3 tangentVel = updPointVel - terrainNormal * updPointVel.Dot(terrainNormal);
			float tangentSpeed = tangentVel.Length();

			if (tangentSpeed > 0.0001f)
			{
				Vector3 tangent = tangentVel / tangentSpeed;
				Vector3 rxT = r.Cross(tangent);
				float angTan = (invMass > 0.0f) ? rxT.Dot(applyInverseInertia(rxT, trans.rotation, invInertia)) : 0.0f;
				float totalTanMass = invMass + angTan;

				if (totalTanMass > 0.0f)
				{
					float frictionImpulseMag = std::min(rb.friction * impulseMag, tangentSpeed / totalTanMass);
					Vector3 fImpulse = -tangent * frictionImpulseMag;
					state.linearVelocity += fImpulse * invMass;
					state.angularVelocity += applyInverseInertia(r.Cross(fImpulse), trans.rotation, invInertia);
				}
			}
		}

		// Pushes non-kinematic rigidbodies out of every heightfield terrain they sink into.
		void solveTerrainContacts(entt::registry& reg, std::span<const entt::entity> colliderEntities, int iter,
			std::pmr::vector<PairKey>& currentCollisions)
		{
			auto terrainView = reg.view<df::TerrainComponent, df::TransformComponent>();
			for (auto rbEntity : colliderEntities)
			{
				auto* rb = reg.try_get<df::RigidbodyComponent>(rbEntity);
				if (!rb || rb->isKinematic) continue;

				const auto& col = reg.get<df::ColliderComponent>(rbEntity);
				auto& trans = reg.get<df::TransformComponent>(rbEntity);
				auto& state = reg.get_or_emplace<df::RigidbodyRuntimeState>(rbEntity);

				float bottomOffset = col.radius;
				if (col.shape == df::ColliderShape::Box) bottomOffset = col.size.y * 0.5f;
				else if (col.shape == df::ColliderShape::Capsule) bottomOffset = col.height * 0.5f;

				float bottomY = trans.position.y - bottomOffset;

				for (auto terrainEntity : terrainView)
				{
					const auto& terrainComp = terrainView.get<df::TerrainComponent>(terrainEntity);
					const auto& terrainTrans = terrainView.get<df::TransformComponent>(terrainEntity);

					float localX = trans.position.x - terrainTrans.position.x;
					float localZ = trans.position.z - terrainTrans.position.z;

					float terrainHeight =
						df::TerrainHeightfield::sampleHeight(terrainComp, localX, localZ) + terrainTrans.position.y;
					Vector3 terrainNormal = df::TerrainHeightfield::sampleNormal(terrainComp, localX, localZ);

					if (!(bottomY < terrainHeight))
					{
						continue;
					}

					if (state.isSleeping) state.wakeUp();

					float penetration = terrainHeight - bottomY;
					trans.position += terrainNormal * penetration;

					if (iter == 0)
					{
						currentCollisions.push_back(makePairKey(getEntityCanonicalUUID(reg, rbEntity),
							getEntityCanonicalUUID(reg, terrainEntity)));
					}

					Vector3 contactPt = trans.position - Vector3(0.0f, bottomOffset, 0.0f);
					Vector3 r = contactPt - trans.position;
					Vector3 pointVel = state.linearVelocity + state.angularVelocity.Cross(r);
					float normVel = pointVel.Dot(terrainNormal);

					if (normVel < 0.0f)
					{
						applyTerrainImpulse(*rb, col, trans, state, r, terrainNormal, normVel);
					}
				}
			}
		}
	}

	void PhysicsWorld::solveConstraints(df::Scene& scene, float fixedTimeStep, int iter,
		std::span<const entt::entity> colliderEntities, std::span<const std::pair<size_t, size_t>> candidatePairs,
		std::pmr::vector<std::pair<uint64_t, uint64_t>>& currentCollisions,
		std::pmr::vector<std::pair<uint64_t, uint64_t>>& currentTriggers)
	{
		auto& reg = scene.getRegistry();

		for (const auto& [i, j] : candidatePairs)
		{
			auto entA = colliderEntities[i];
			auto entB = colliderEntities[j];
			const auto& colA = reg.get<df::ColliderComponent>(entA);
			auto& transA = reg.get<df::TransformComponent>(entA);
			const auto& colB = reg.get<df::ColliderComponent>(entB);
			auto& transB = reg.get<df::TransformComponent>(entB);

			Vector3 normal(0.0f, 1.0f, 0.0f);
			float penetration = 0.0f;

			if (!testColliderPair(colA, transA, colB, transB, normal, penetration))
			{
				continue;
			}

			const PairKey pairKey = makePairKey(getEntityCanonicalUUID(reg, entA), getEntityCanonicalUUID(reg, entB));

			if (colA.isTrigger || colB.isTrigger)
			{
				if (iter == 0)
				{
					currentTriggers.push_back(pairKey);
				}
				continue;
			}

			if (iter == 0)
			{
				currentCollisions.push_back(pairKey);
			}

			auto* rbA = reg.try_get<df::RigidbodyComponent>(entA);
			auto* rbB = reg.try_get<df::RigidbodyComponent>(entB);
			const bool dynamicA = (rbA && !rbA->isKinematic && rbA->mass > 0.0f);
			const bool dynamicB = (rbB && !rbB->isKinematic && rbB->mass > 0.0f);
			ContactBody a{colA, transA, rbA, reg.try_get<df::RigidbodyRuntimeState>(entA), dynamicA,
				dynamicA ? (1.0f / rbA->mass) : 0.0f};
			ContactBody b{colB, transB, rbB, reg.try_get<df::RigidbodyRuntimeState>(entB), dynamicB,
				dynamicB ? (1.0f / rbB->mass) : 0.0f};

			wakeOnContact(a, b);

			if ((!a.dynamic || (a.state && a.state->isSleeping)) && (!b.dynamic || (b.state && b.state->isSleeping)))
			{
				continue;
			}

			float totalInvMass = a.invMass + b.invMass;
			if (!(totalInvMass > 0.0f))
			{
				continue;
			}

			// Positional correction
			Vector3 posCorrection = normal * (penetration / totalInvMass);
			if (a.invMass > 0.0f) transA.position -= posCorrection * a.invMass;
			if (b.invMass > 0.0f) transB.position += posCorrection * b.invMass;

			Vector3 contactPt =
				computeContactPoint(colA, transA, dynamicA, colB, transB, dynamicB, normal, penetration);
			updateManifold(m_manifolds[pairKey], pairKey, contactPt, normal, penetration, iter);
			applyContactImpulse(a, b, contactPt, normal, totalInvMass);
		}

		solveTerrainContacts(reg, colliderEntities, iter, currentCollisions);
	}
}
