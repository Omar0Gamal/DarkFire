#include "Engine/Physics/PhysicsWorldInternal.h"
#include "Engine/Renderer/TerrainGenerator.h"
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

namespace Physics
{
	void PhysicsWorld::solveConstraints(Core::Scene& scene, float fixedTimeStep, int iter,
		std::span<const entt::entity> colliderEntities, std::span<const std::pair<size_t, size_t>> candidatePairs,
		std::pmr::vector<std::pair<uint64_t, uint64_t>>& currentCollisions,
		std::pmr::vector<std::pair<uint64_t, uint64_t>>& currentTriggers)
	{
		auto& reg = scene.getRegistry();

		for (const auto& [i, j] : candidatePairs)
		{
			auto entA = colliderEntities[i];
			auto entB = colliderEntities[j];
			const auto& colA = reg.get<Core::ColliderComponent>(entA);
			auto& transA = reg.get<Core::TransformComponent>(entA);
			const auto& colB = reg.get<Core::ColliderComponent>(entB);
			auto& transB = reg.get<Core::TransformComponent>(entB);

			Vector3 normal(0.0f, 1.0f, 0.0f);
			float penetration = 0.0f;

			if (testColliderPair(colA, transA, colB, transB, normal, penetration))
			{
				uint64_t uuidA = getEntityCanonicalUUID(reg, entA);
				uint64_t uuidB = getEntityCanonicalUUID(reg, entB);
				auto pairKey = (uuidA < uuidB) ? std::make_pair(uuidA, uuidB) : std::make_pair(uuidB, uuidA);

				if (colA.isTrigger || colB.isTrigger)
				{
					if (iter == 0)
					{
						currentTriggers.push_back(pairKey);
					}
				}
				else
				{
					if (iter == 0)
					{
						currentCollisions.push_back(pairKey);
					}

					auto* rbA = reg.try_get<Core::RigidbodyComponent>(entA);
					auto* rbB = reg.try_get<Core::RigidbodyComponent>(entB);
					auto* stateA = reg.try_get<Core::RigidbodyRuntimeState>(entA);
					auto* stateB = reg.try_get<Core::RigidbodyRuntimeState>(entB);

					bool dynamicA = (rbA && !rbA->isKinematic && rbA->mass > 0.0f);
					bool dynamicB = (rbB && !rbB->isKinematic && rbB->mass > 0.0f);

					// Wake up sleeping bodies on relative velocity collision
					if (dynamicA && stateA && dynamicB && stateB)
					{
						Vector3 relVel = stateB->linearVelocity - stateA->linearVelocity;
						if (relVel.LengthSquared() > kSleepLinearVelSq)
						{
							if (stateA->isSleeping) stateA->wakeUp();
							if (stateB->isSleeping) stateB->wakeUp();
						}
					}
					else if (dynamicA && stateA && rbB && rbB->isKinematic && stateB)
					{
						if (stateB->linearVelocity.LengthSquared() > kSleepLinearVelSq)
						{
							if (stateA->isSleeping) stateA->wakeUp();
						}
					}
					else if (dynamicB && stateB && rbA && rbA->isKinematic && stateA)
					{
						if (stateA->linearVelocity.LengthSquared() > kSleepLinearVelSq)
						{
							if (stateB->isSleeping) stateB->wakeUp();
						}
					}

					if ((!dynamicA || (stateA && stateA->isSleeping)) && (!dynamicB || (stateB && stateB->isSleeping)))
					{
						continue;
					}

					float invMassA = dynamicA ? (1.0f / rbA->mass) : 0.0f;
					float invMassB = dynamicB ? (1.0f / rbB->mass) : 0.0f;
					float totalInvMass = invMassA + invMassB;

					if (totalInvMass > 0.0f)
					{
						// Positional correction
						Vector3 posCorrection = normal * (penetration / totalInvMass);
						if (invMassA > 0.0f) transA.position -= posCorrection * invMassA;
						if (invMassB > 0.0f) transB.position += posCorrection * invMassB;

						// Contact point calculation
						Vector3 contactPt =
							computeContactPoint(colA, transA, dynamicA, colB, transB, dynamicB, normal, penetration);

						// Contact Manifold caching
						auto& manifold = m_manifolds[pairKey];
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

						// Velocity impulse resolution with Angular Effects
						Vector3 velA = (stateA && dynamicA) ? stateA->linearVelocity : Vector3(0.0f, 0.0f, 0.0f);
						Vector3 velB = (stateB && dynamicB) ? stateB->linearVelocity : Vector3(0.0f, 0.0f, 0.0f);
						Vector3 omegaA = (stateA && dynamicA) ? stateA->angularVelocity : Vector3(0.0f, 0.0f, 0.0f);
						Vector3 omegaB = (stateB && dynamicB) ? stateB->angularVelocity : Vector3(0.0f, 0.0f, 0.0f);

						Vector3 rA = contactPt - transA.position;
						Vector3 rB = contactPt - transB.position;

						Vector3 pointVelA = velA + omegaA.Cross(rA);
						Vector3 pointVelB = velB + omegaB.Cross(rB);
						Vector3 relVel = pointVelB - pointVelA;
						float normVel = relVel.Dot(normal);

						if (normVel < 0.0f)
						{
							Vector3 invInertiaA =
								dynamicA ? computeInverseInertiaLocal(&colA, rbA->mass) : Vector3(0.0f, 0.0f, 0.0f);
							Vector3 invInertiaB =
								dynamicB ? computeInverseInertiaLocal(&colB, rbB->mass) : Vector3(0.0f, 0.0f, 0.0f);

							Vector3 rAxN = rA.Cross(normal);
							Vector3 rBxN = rB.Cross(normal);
							float angEffMassA =
								dynamicA ? rAxN.Dot(applyInverseInertia(rAxN, transA.rotation, invInertiaA)) : 0.0f;
							float angEffMassB =
								dynamicB ? rBxN.Dot(applyInverseInertia(rBxN, transB.rotation, invInertiaB)) : 0.0f;

							float totalEffMass = totalInvMass + angEffMassA + angEffMassB;
							if (totalEffMass > 0.0f)
							{
								float restA = rbA ? rbA->restitution : 0.0f;
								float restB = rbB ? rbB->restitution : 0.0f;
								float restitution = std::max(restA, restB);
								if (std::abs(normVel) < 0.25f)
								{
									restitution = 0.0f;
								}

								float impulseMag = -(1.0f + restitution) * normVel / totalEffMass;
								Vector3 impulse = normal * impulseMag;

								if (invMassA > 0.0f && stateA)
								{
									stateA->linearVelocity -= impulse * invMassA;
									stateA->angularVelocity -=
										applyInverseInertia(rA.Cross(impulse), transA.rotation, invInertiaA);
								}
								if (invMassB > 0.0f && stateB)
								{
									stateB->linearVelocity += impulse * invMassB;
									stateB->angularVelocity +=
										applyInverseInertia(rB.Cross(impulse), transB.rotation, invInertiaB);
								}

								// Friction impulse with angular effects
								Vector3 updPointVelA =
									(stateA && dynamicA ? stateA->linearVelocity : velA) +
									(stateA && dynamicA ? stateA->angularVelocity : omegaA).Cross(rA);
								Vector3 updPointVelB =
									(stateB && dynamicB ? stateB->linearVelocity : velB) +
									(stateB && dynamicB ? stateB->angularVelocity : omegaB).Cross(rB);
								Vector3 updRelVel = updPointVelB - updPointVelA;
								Vector3 tangentVel = updRelVel - normal * updRelVel.Dot(normal);
								float tangentSpeed = tangentVel.Length();

								if (tangentSpeed > 0.0001f)
								{
									Vector3 tangent = tangentVel / tangentSpeed;
									Vector3 rAxT = rA.Cross(tangent);
									Vector3 rBxT = rB.Cross(tangent);
									float angTanA =
										dynamicA ? rAxT.Dot(applyInverseInertia(rAxT, transA.rotation, invInertiaA))
												 : 0.0f;
									float angTanB =
										dynamicB ? rBxT.Dot(applyInverseInertia(rBxT, transB.rotation, invInertiaB))
												 : 0.0f;
									float totalTanMass = totalInvMass + angTanA + angTanB;

									if (totalTanMass > 0.0f)
									{
										float fA = rbA ? rbA->friction : 0.5f;
										float fB = rbB ? rbB->friction : 0.5f;
										float friction = std::sqrt(fA * fB);
										float maxFrictionImpulse = friction * impulseMag;
										float dynamicFrictionImpulse =
											std::min(maxFrictionImpulse, tangentSpeed / totalTanMass);
										Vector3 fImpulse = tangent * dynamicFrictionImpulse;

										if (invMassA > 0.0f && stateA)
										{
											stateA->linearVelocity += fImpulse * invMassA;
											stateA->angularVelocity +=
												applyInverseInertia(rA.Cross(fImpulse), transA.rotation, invInertiaA);
										}
										if (invMassB > 0.0f && stateB)
										{
											stateB->linearVelocity -= fImpulse * invMassB;
											stateB->angularVelocity -=
												applyInverseInertia(rB.Cross(fImpulse), transB.rotation, invInertiaB);
										}
									}
								}
							}
						}
					}
				}
			}
		}

		// Heightfield Terrain Collision
		auto terrainView = reg.view<Core::TerrainComponent, Core::TransformComponent>();
		for (auto rbEntity : colliderEntities)
		{
			auto* rb = reg.try_get<Core::RigidbodyComponent>(rbEntity);
			if (!rb || rb->isKinematic) continue;

			const auto& col = reg.get<Core::ColliderComponent>(rbEntity);
			auto& trans = reg.get<Core::TransformComponent>(rbEntity);
			auto& state = reg.get_or_emplace<Core::RigidbodyRuntimeState>(rbEntity);

			float bottomOffset = col.radius;
			if (col.shape == Core::ColliderShape::Box) bottomOffset = col.size.y * 0.5f;
			else if (col.shape == Core::ColliderShape::Capsule) bottomOffset = col.height * 0.5f;

			float bottomY = trans.position.y - bottomOffset;

			for (auto terrainEntity : terrainView)
			{
				const auto& terrainComp = terrainView.get<Core::TerrainComponent>(terrainEntity);
				const auto& terrainTrans = terrainView.get<Core::TransformComponent>(terrainEntity);

				float localX = trans.position.x - terrainTrans.position.x;
				float localZ = trans.position.z - terrainTrans.position.z;

				float terrainHeight = Core::Renderer::TerrainGenerator::sampleHeight(terrainComp, localX, localZ) +
									  terrainTrans.position.y;
				Vector3 terrainNormal = Core::Renderer::TerrainGenerator::sampleNormal(terrainComp, localX, localZ);

				if (bottomY < terrainHeight)
				{
					if (state.isSleeping) state.wakeUp();

					float penetration = terrainHeight - bottomY;
					trans.position += terrainNormal * penetration;

					uint64_t rbUuid = getEntityCanonicalUUID(reg, rbEntity);
					uint64_t terUuid = getEntityCanonicalUUID(reg, terrainEntity);
					auto pairKey =
						(rbUuid < terUuid) ? std::make_pair(rbUuid, terUuid) : std::make_pair(terUuid, rbUuid);

					if (iter == 0)
					{
						currentCollisions.push_back(pairKey);
					}

					Vector3 contactPt = trans.position - Vector3(0.0f, bottomOffset, 0.0f);
					Vector3 r = contactPt - trans.position;
					Vector3 pointVel = state.linearVelocity + state.angularVelocity.Cross(r);
					float normVel = pointVel.Dot(terrainNormal);

					if (normVel < 0.0f)
					{
						float invMass = (rb->mass > 0.0f) ? (1.0f / rb->mass) : 0.0f;
						Vector3 invInertia =
							(invMass > 0.0f) ? computeInverseInertiaLocal(&col, rb->mass) : Vector3(0.0f, 0.0f, 0.0f);
						Vector3 rxN = r.Cross(terrainNormal);
						float angEffMass =
							(invMass > 0.0f) ? rxN.Dot(applyInverseInertia(rxN, trans.rotation, invInertia)) : 0.0f;
						float totalEffMass = invMass + angEffMass;

						if (totalEffMass > 0.0f)
						{
							float restitution = (std::abs(normVel) < 0.25f) ? 0.0f : rb->restitution;
							float impulseMag = -(1.0f + restitution) * normVel / totalEffMass;
							Vector3 impulse = terrainNormal * impulseMag;

							state.linearVelocity += impulse * invMass;
							state.angularVelocity += applyInverseInertia(r.Cross(impulse), trans.rotation, invInertia);

							if (rb->restitution == 0.0f && state.linearVelocity.y > 0.0f)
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
								float angTan = (invMass > 0.0f)
												   ? rxT.Dot(applyInverseInertia(rxT, trans.rotation, invInertia))
												   : 0.0f;
								float totalTanMass = invMass + angTan;

								if (totalTanMass > 0.0f)
								{
									float frictionImpulseMag =
										std::min(rb->friction * impulseMag, tangentSpeed / totalTanMass);
									Vector3 fImpulse = -tangent * frictionImpulseMag;
									state.linearVelocity += fImpulse * invMass;
									state.angularVelocity +=
										applyInverseInertia(r.Cross(fImpulse), trans.rotation, invInertia);
								}
							}
						}
					}
				}
			}
		}
	}
}
