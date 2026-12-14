#include "Engine/Physics/PhysicsWorldInternal.h"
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
	void PhysicsWorld::overlapSphere(
		Core::Scene& scene,
		const Vector3& center,
		float radius,
		std::vector<Core::Entity>& outEntities,
		uint16_t layerMask,
		QueryTriggerInteraction triggerInteraction,
		uint32_t maxHits
	)
	{
		outEntities.clear();

		if (maxHits == 0 || radius <= 0.0f)
		{
			return;
		}

		Core::ColliderComponent sphereCol;
		sphereCol.shape = Core::ColliderShape::Sphere;
		sphereCol.radius = radius;

		Core::TransformComponent sphereTrans;
		sphereTrans.position = center;
		sphereTrans.rotation = Core::Quaternion(0.0f, 0.0f, 0.0f, 1.0f);
		sphereTrans.scale = Vector3(1.0f, 1.0f, 1.0f);

		struct OverlapItem
		{
			float distanceSq = 0.0f;
			uint64_t uuid = 0;
			entt::entity handle = entt::null;
		};
		std::vector<OverlapItem> candidates;

		auto& reg = scene.getRegistry();
		auto view = reg.view<Core::ColliderComponent, Core::TransformComponent>();

		for (auto entity : view)
		{
			const auto& col = view.get<Core::ColliderComponent>(entity);
			const auto& trans = view.get<Core::TransformComponent>(entity);

			if ((layerMask & (1 << col.layer)) == 0) continue;
			if (triggerInteraction == QueryTriggerInteraction::Ignore && col.isTrigger) continue;

			Vector3 norm;
			float pen = 0.0f;
			if (TestColliderPair(sphereCol, sphereTrans, col, trans, norm, pen))
			{
				OverlapItem item;
				item.distanceSq = (trans.position - center).LengthSquared();
				item.uuid = GetEntityCanonicalUUID(reg, entity);
				item.handle = entity;
				candidates.push_back(item);
			}
		}

		// Sort deterministically by (distanceSq, uuid)
		std::sort(candidates.begin(), candidates.end(), [](const OverlapItem& a, const OverlapItem& b) {
			if (std::abs(a.distanceSq - b.distanceSq) > 1e-5f)
			{
				return a.distanceSq < b.distanceSq;
			}
			return a.uuid < b.uuid;
		});

		uint32_t count = std::min(static_cast<uint32_t>(candidates.size()), maxHits);
		outEntities.reserve(count);
		for (uint32_t i = 0; i < count; ++i)
		{
			outEntities.emplace_back(candidates[i].handle, &scene);
		}
	}
}
