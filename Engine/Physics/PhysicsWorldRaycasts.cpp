#include "Engine/Physics/PhysicsWorldInternal.h"
#include "Engine/Renderer/TerrainGenerator.h"
#include <algorithm>
#include <cmath>
#include <vector>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

namespace Physics
{
	bool PhysicsWorld::raycast(Core::Scene& scene, const Vector3& origin, const Vector3& dir, float maxDist,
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
		auto view = reg.view<Core::ColliderComponent, Core::TransformComponent>();

		for (auto entity : view)
		{
			const auto& col = view.get<Core::ColliderComponent>(entity);
			const auto& trans = view.get<Core::TransformComponent>(entity);

			if ((layerMask & (1 << col.layer)) == 0)
			{
				continue;
			}
			if (triggerInteraction == QueryTriggerInteraction::Ignore && col.isTrigger)
			{
				continue;
			}

			float hitT = 0.0f;
			Vector3 hitNormal;
			if (RaycastCollider(col, trans, origin, normalizedDir, outHit.distance, hitT, hitNormal))
			{
				bool isCloser = false;
				if (!outHit.hasHit)
				{
					isCloser = (hitT <= outHit.distance);
				}
				else if (hitT < outHit.distance - 1e-6f)
				{
					isCloser = true;
				}
				else if (std::abs(hitT - outHit.distance) <= 1e-6f)
				{
					uint64_t newUuid = GetEntityCanonicalUUID(reg, entity);
					uint64_t currentUuid = GetEntityCanonicalUUID(reg, outHit.entity.getHandle());
					isCloser = (newUuid < currentUuid);
				}

				if (isCloser)
				{
					outHit.hasHit = true;
					outHit.distance = hitT;
					outHit.point = origin + normalizedDir * hitT;
					outHit.normal = hitNormal;
					outHit.entity = Core::Entity(entity, &scene);
				}
			}
		}

		// Raycast against TerrainComponent heightfields via ray-marching
		auto terrainView = reg.view<Core::TerrainComponent, Core::TransformComponent>();
		for (auto entity : terrainView)
		{
			const auto& terrain = terrainView.get<Core::TerrainComponent>(entity);
			const auto& trans = terrainView.get<Core::TransformComponent>(entity);

			float halfSize = terrain.worldSize * 0.5f;
			Vector3 minBox = trans.position + Vector3(-halfSize, terrain.seaFloorDepth - 10.0f, -halfSize);
			Vector3 maxBox = trans.position + Vector3(halfSize, terrain.maxHeight + 10.0f, halfSize);

			float tBoxMin = 0.0f;
			float tBoxMax = std::min(maxDist, outHit.distance);
			bool hitsBox = true;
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
						hitsBox = false;
						break;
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
						hitsBox = false;
						break;
					}
				}
			}

			if (!hitsBox) continue;

			float stepSize = std::clamp(terrain.worldSize / static_cast<float>(terrain.resolution), 0.25f, 2.0f);
			float prevT = tBoxMin;

			for (float t = tBoxMin + stepSize; t <= tBoxMax; t += stepSize)
			{
				Vector3 pos = origin + normalizedDir * t;
				float h = Core::Renderer::TerrainGenerator::sampleHeight(terrain, pos.x - trans.position.x,
							  pos.z - trans.position.z) +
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
						float midH = Core::Renderer::TerrainGenerator::sampleHeight(terrain,
										 midPos.x - trans.position.x, midPos.z - trans.position.z) +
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

					float hitT = (tLo + tHi) * 0.5f;
					if (hitT < outHit.distance)
					{
						outHit.hasHit = true;
						outHit.distance = hitT;
						outHit.point = origin + normalizedDir * hitT;
						outHit.normal = Core::Renderer::TerrainGenerator::sampleNormal(terrain,
							outHit.point.x - trans.position.x, outHit.point.z - trans.position.z);
						outHit.entity = Core::Entity(entity, &scene);
					}
					break;
				}

				prevT = t;
			}
		}

		return outHit.hasHit;
	}

	void PhysicsWorld::raycastAll(Core::Scene& scene, const Vector3& origin, const Vector3& dir, float maxDist,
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
		auto view = reg.view<Core::ColliderComponent, Core::TransformComponent>();

		for (auto entity : view)
		{
			const auto& col = view.get<Core::ColliderComponent>(entity);
			const auto& trans = view.get<Core::TransformComponent>(entity);

			if ((layerMask & (1 << col.layer)) == 0)
			{
				continue;
			}
			if (triggerInteraction == QueryTriggerInteraction::Ignore && col.isTrigger)
			{
				continue;
			}

			float hitT = 0.0f;
			Vector3 hitNormal;
			if (RaycastCollider(col, trans, origin, normalizedDir, maxDist, hitT, hitNormal))
			{
				if (hitT <= maxDist)
				{
					RaycastHit hit;
					hit.hasHit = true;
					hit.distance = hitT;
					hit.point = origin + normalizedDir * hitT;
					hit.normal = hitNormal;
					hit.entity = Core::Entity(entity, &scene);
					outHits.push_back(hit);
				}
			}
		}

		// Terrain raymarching
		auto terrainView = reg.view<Core::TerrainComponent, Core::TransformComponent>();
		for (auto entity : terrainView)
		{
			const auto& terrain = terrainView.get<Core::TerrainComponent>(entity);
			const auto& trans = terrainView.get<Core::TransformComponent>(entity);

			float halfSize = terrain.worldSize * 0.5f;
			Vector3 minBox = trans.position + Vector3(-halfSize, terrain.seaFloorDepth - 10.0f, -halfSize);
			Vector3 maxBox = trans.position + Vector3(halfSize, terrain.maxHeight + 10.0f, halfSize);

			float tBoxMin = 0.0f;
			float tBoxMax = maxDist;
			bool hitsBox = true;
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
						hitsBox = false;
						break;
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
						hitsBox = false;
						break;
					}
				}
			}

			if (!hitsBox) continue;

			float stepSize = std::clamp(terrain.worldSize / static_cast<float>(terrain.resolution), 0.25f, 2.0f);
			float prevT = tBoxMin;

			for (float t = tBoxMin + stepSize; t <= tBoxMax; t += stepSize)
			{
				Vector3 pos = origin + normalizedDir * t;
				float h = Core::Renderer::TerrainGenerator::sampleHeight(terrain, pos.x - trans.position.x,
							  pos.z - trans.position.z) +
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
						float midH = Core::Renderer::TerrainGenerator::sampleHeight(terrain,
										 midPos.x - trans.position.x, midPos.z - trans.position.z) +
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

					float hitT = (tLo + tHi) * 0.5f;
					if (hitT <= maxDist)
					{
						RaycastHit hit;
						hit.hasHit = true;
						hit.distance = hitT;
						hit.point = origin + normalizedDir * hitT;
						hit.normal = Core::Renderer::TerrainGenerator::sampleNormal(terrain,
							hit.point.x - trans.position.x, hit.point.z - trans.position.z);
						hit.entity = Core::Entity(entity, &scene);
						outHits.push_back(hit);
					}
					break;
				}

				prevT = t;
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
				uint64_t uuidA = GetEntityCanonicalUUID(reg, a.entity.getHandle());
				uint64_t uuidB = GetEntityCanonicalUUID(reg, b.entity.getHandle());
				return uuidA < uuidB;
			});

		if (outHits.size() > maxHits)
		{
			outHits.resize(maxHits);
		}
	}
}
