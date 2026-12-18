#include "Engine/Physics/PhysicsWorldInternal.h"
#include "Engine/Core/Scene/TerrainHeightfield.h"
#include <algorithm>
#include <cmath>
#include <vector>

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
		// Clips the ray against the terrain's bounding box, marches it in heightfield-sized steps and bisects the
		// first crossing below the surface. Returns true with hitT when the ray reaches the terrain before tMax.
		bool raymarchTerrain(const df::TerrainComponent& terrain, const df::TransformComponent& trans,
			const Vector3& origin, const Vector3& normalizedDir, float tMax, float& hitT)
		{
			float halfSize = terrain.worldSize * 0.5f;
			Vector3 minBox = trans.position + Vector3(-halfSize, terrain.seaFloorDepth - 10.0f, -halfSize);
			Vector3 maxBox = trans.position + Vector3(halfSize, terrain.maxHeight + 10.0f, halfSize);

			float tBoxMin = 0.0f;
			float tBoxMax = tMax;
			for (int i = 0; i < 3; ++i)
			{
				float origComp = (i == 0) ? origin.x : (i == 1 ? origin.y : origin.z);
				float dirComp = (i == 0) ? normalizedDir.x : (i == 1 ? normalizedDir.y : normalizedDir.z);
				float minComp = (i == 0) ? minBox.x : (i == 1 ? minBox.y : minBox.z);
				float maxComp = (i == 0) ? maxBox.x : (i == 1 ? maxBox.y : maxBox.z);

				if (std::abs(dirComp) < 0.00001f)
				{
					if (origComp < minComp || origComp > maxComp)
					{
						return false;
					}
				}
				else
				{
					float ood = 1.0f / dirComp;
					float t1 = (minComp - origComp) * ood;
					float t2 = (maxComp - origComp) * ood;
					if (t1 > t2) std::swap(t1, t2);
					tBoxMin = std::max(tBoxMin, t1);
					tBoxMax = std::min(tBoxMax, t2);
					if (tBoxMin > tBoxMax)
					{
						return false;
					}
				}
			}

			float stepSize = std::clamp(terrain.worldSize / static_cast<float>(terrain.resolution), 0.25f, 2.0f);
			float prevT = tBoxMin;

			for (float t = tBoxMin + stepSize; t <= tBoxMax; t += stepSize)
			{
				Vector3 pos = origin + normalizedDir * t;
				float h =
					df::TerrainHeightfield::sampleHeight(terrain, pos.x - trans.position.x, pos.z - trans.position.z) +
					trans.position.y;
				float diff = pos.y - h;

				if (diff <= 0.0f)
				{
					float tLo = prevT;
					float tHi = t;
					for (int iter = 0; iter < 6; ++iter)
					{
						float tMid = (tLo + tHi) * 0.5f;
						Vector3 midPos = origin + normalizedDir * tMid;
						float midH = df::TerrainHeightfield::sampleHeight(terrain, midPos.x - trans.position.x,
										 midPos.z - trans.position.z) +
									 trans.position.y;
						if (midPos.y <= midH)
						{
							tHi = tMid;
						}
						else
						{
							tLo = tMid;
						}
					}

					hitT = (tLo + tHi) * 0.5f;
					return true;
				}

				prevT = t;
			}
			return false;
		}

		// Closest hit wins; exact ties go to the lower canonical UUID so results don't depend on registry order.
		bool isCloserHit(entt::registry& reg, const RaycastHit& current, entt::entity entity, float hitT)
		{
			if (!current.hasHit)
			{
				return hitT <= current.distance;
			}
			if (hitT < current.distance - 1e-6f)
			{
				return true;
			}
			if (std::abs(hitT - current.distance) <= 1e-6f)
			{
				uint64_t newUuid = getEntityCanonicalUUID(reg, entity);
				uint64_t currentUuid = getEntityCanonicalUUID(reg, current.entity.getHandle());
				return newUuid < currentUuid;
			}
			return false;
		}

		bool passesQueryFilter(const df::ColliderComponent& col, uint16_t layerMask,
			QueryTriggerInteraction triggerInteraction)
		{
			if ((layerMask & (1 << col.layer)) == 0)
			{
				return false;
			}
			return !(triggerInteraction == QueryTriggerInteraction::Ignore && col.isTrigger);
		}
	}

	bool PhysicsWorld::raycast(df::Scene& scene, const Vector3& origin, const Vector3& dir, float maxDist,
		RaycastHit& outHit, uint16_t layerMask, QueryTriggerInteraction triggerInteraction)
	{
		outHit.hasHit = false;
		outHit.distance = maxDist;

		if (dir.LengthSquared() < 1e-6f || maxDist <= 0.0f)
		{
			return false;
		}

		Vector3 normalizedDir = dir;
		normalizedDir.Normalize();

		auto& reg = scene.getRegistry();
		auto view = reg.view<df::ColliderComponent, df::TransformComponent>();

		for (auto entity : view)
		{
			const auto& col = view.get<df::ColliderComponent>(entity);
			const auto& trans = view.get<df::TransformComponent>(entity);
			if (!passesQueryFilter(col, layerMask, triggerInteraction))
			{
				continue;
			}

			float hitT = 0.0f;
			Vector3 hitNormal;
			if (raycastCollider(col, trans, origin, normalizedDir, outHit.distance, hitT, hitNormal) &&
				isCloserHit(reg, outHit, entity, hitT))
			{
				outHit.hasHit = true;
				outHit.distance = hitT;
				outHit.point = origin + normalizedDir * hitT;
				outHit.normal = hitNormal;
				outHit.entity = df::Entity(entity, &scene);
			}
		}

		// Raycast against TerrainComponent heightfields via ray-marching
		auto terrainView = reg.view<df::TerrainComponent, df::TransformComponent>();
		for (auto entity : terrainView)
		{
			const auto& terrain = terrainView.get<df::TerrainComponent>(entity);
			const auto& trans = terrainView.get<df::TransformComponent>(entity);

			float hitT = 0.0f;
			if (raymarchTerrain(terrain, trans, origin, normalizedDir, std::min(maxDist, outHit.distance), hitT) &&
				hitT < outHit.distance)
			{
				outHit.hasHit = true;
				outHit.distance = hitT;
				outHit.point = origin + normalizedDir * hitT;
				outHit.normal = df::TerrainHeightfield::sampleNormal(terrain, outHit.point.x - trans.position.x,
					outHit.point.z - trans.position.z);
				outHit.entity = df::Entity(entity, &scene);
			}
		}

		return outHit.hasHit;
	}

	void PhysicsWorld::raycastAll(df::Scene& scene, const Vector3& origin, const Vector3& dir, float maxDist,
		std::vector<RaycastHit>& outHits, uint16_t layerMask, QueryTriggerInteraction triggerInteraction,
		uint32_t maxHits)
	{
		outHits.clear();

		if (maxHits == 0 || maxDist <= 0.0f || dir.LengthSquared() < 1e-6f)
		{
			return;
		}

		Vector3 normalizedDir = dir;
		normalizedDir.Normalize();

		auto& reg = scene.getRegistry();
		auto view = reg.view<df::ColliderComponent, df::TransformComponent>();

		for (auto entity : view)
		{
			const auto& col = view.get<df::ColliderComponent>(entity);
			const auto& trans = view.get<df::TransformComponent>(entity);
			if (!passesQueryFilter(col, layerMask, triggerInteraction))
			{
				continue;
			}

			float hitT = 0.0f;
			Vector3 hitNormal;
			if (raycastCollider(col, trans, origin, normalizedDir, maxDist, hitT, hitNormal) && hitT <= maxDist)
			{
				RaycastHit hit;
				hit.hasHit = true;
				hit.distance = hitT;
				hit.point = origin + normalizedDir * hitT;
				hit.normal = hitNormal;
				hit.entity = df::Entity(entity, &scene);
				outHits.push_back(hit);
			}
		}

		// Terrain raymarching
		auto terrainView = reg.view<df::TerrainComponent, df::TransformComponent>();
		for (auto entity : terrainView)
		{
			const auto& terrain = terrainView.get<df::TerrainComponent>(entity);
			const auto& trans = terrainView.get<df::TransformComponent>(entity);

			float hitT = 0.0f;
			if (raymarchTerrain(terrain, trans, origin, normalizedDir, maxDist, hitT) && hitT <= maxDist)
			{
				RaycastHit hit;
				hit.hasHit = true;
				hit.distance = hitT;
				hit.point = origin + normalizedDir * hitT;
				hit.normal = df::TerrainHeightfield::sampleNormal(terrain, hit.point.x - trans.position.x,
					hit.point.z - trans.position.z);
				hit.entity = df::Entity(entity, &scene);
				outHits.push_back(hit);
			}
		}

		// Deterministic sort by (distance, canonicalUUID)
		std::sort(outHits.begin(), outHits.end(),
			[&](const RaycastHit& a, const RaycastHit& b)
			{
				if (std::abs(a.distance - b.distance) > 1e-5f)
				{
					return a.distance < b.distance;
				}
				uint64_t uuidA = getEntityCanonicalUUID(reg, a.entity.getHandle());
				uint64_t uuidB = getEntityCanonicalUUID(reg, b.entity.getHandle());
				return uuidA < uuidB;
			});

		if (outHits.size() > maxHits)
		{
			outHits.resize(maxHits);
		}
	}
}
