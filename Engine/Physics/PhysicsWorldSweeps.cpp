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

namespace df::physics
{
	namespace
	{
		struct SweepCandidate
		{
			bool hit = false;
			bool startPenetrating = false;
			float t = 0.0f;
			Vector3 normal;
			Vector3 point;
		};

		bool passesQueryFilter(const df::ColliderComponent& col, uint16_t layerMask,
			QueryTriggerInteraction triggerInteraction)
		{
			if ((layerMask & (1 << col.layer)) == 0) return false;
			return !(triggerInteraction == QueryTriggerInteraction::Ignore && col.isTrigger);
		}

		// Overlap at the sweep origin counts as a hit at distance 0.
		bool testInitialOverlap(const df::ColliderComponent& sweepCol, df::TransformComponent& sweepTrans,
			const df::ColliderComponent& col, const df::TransformComponent& trans, const Vector3& origin,
			SweepCandidate& out)
		{
			sweepTrans.position = origin;
			Vector3 initialNorm;
			float initialPen = 0.0f;
			if (testColliderPair(sweepCol, sweepTrans, col, trans, initialNorm, initialPen))
			{
				out.t = 0.0f;
				out.startPenetrating = true;
				out.point = origin;
				out.normal = -initialNorm;
				out.hit = true;
				return true;
			}
			return false;
		}

		// Steps the shape along the ray until it overlaps, then bisects 8 times between the last two steps.
		// contactOffset moves the reported point from the shape centre back to its surface.
		void stepAndBisect(const df::ColliderComponent& sweepCol, df::TransformComponent& sweepTrans,
			const df::ColliderComponent& col, const df::TransformComponent& trans, const Vector3& origin,
			const Vector3& normalizedDir, float limit, float stepSize, float contactOffset, SweepCandidate& out)
		{
			float currentT = 0.0f;
			while (currentT <= limit)
			{
				sweepTrans.position = origin + normalizedDir * currentT;
				Vector3 norm;
				float pen = 0.0f;

				if (testColliderPair(sweepCol, sweepTrans, col, trans, norm, pen))
				{
					float tLo = std::max(0.0f, currentT - stepSize);
					float tHi = currentT;
					for (int iter = 0; iter < 8; ++iter)
					{
						float tMid = (tLo + tHi) * 0.5f;
						sweepTrans.position = origin + normalizedDir * tMid;
						Vector3 midNorm;
						float midPen = 0.0f;
						if (testColliderPair(sweepCol, sweepTrans, col, trans, midNorm, midPen))
						{
							tHi = tMid;
							norm = midNorm;
						}
						else
						{
							tLo = tMid;
						}
					}
					out.t = tHi;
					if (norm.Dot(normalizedDir) > 0.0f) norm = -norm;
					out.normal = norm;
					out.point = (origin + normalizedDir * out.t) - norm * contactOffset;
					out.hit = true;
					return;
				}

				currentT += stepSize;
			}
		}

		// Exact sphere-vs-sphere sweep (ray against a sphere of the summed radii).
		void sweepSphereAnalytic(const Vector3& origin, float radius, const Vector3& normalizedDir,
			const df::ColliderComponent& col, const df::TransformComponent& trans, float limit, SweepCandidate& out)
		{
			float rTotal = radius + col.radius;
			Vector3 m = origin - trans.position;
			float b = m.Dot(normalizedDir);
			float c = m.Dot(m) - rTotal * rTotal;

			if (c <= 0.0f)
			{
				out.t = 0.0f;
				out.startPenetrating = true;
				out.normal = -normalizedDir;
				out.point = origin;
				out.hit = true;
			}
			else if (b <= 0.0f)
			{
				float discr = b * b - c;
				if (discr >= 0.0f)
				{
					float t = -b - std::sqrt(discr);
					if (t >= 0.0f && t <= limit)
					{
						out.t = t;
						Vector3 sphereCenterAtT = origin + normalizedDir * t;
						out.normal = sphereCenterAtT - trans.position;
						if (out.normal.LengthSquared() > 1e-6f) out.normal.Normalize();
						out.point = sphereCenterAtT - out.normal * radius;
						out.hit = true;
					}
				}
			}
		}

		// Keeps the closest hit; exact ties go to the lower canonical UUID so results don't depend on registry order.
		void keepClosestHit(df::Scene& scene, entt::entity entity, const SweepCandidate& candidate, SweepHit& outHit)
		{
			auto& reg = scene.getRegistry();
			bool isCloser = false;
			if (!outHit.hasHit)
			{
				isCloser = (candidate.t <= outHit.distance);
			}
			else if (candidate.t < outHit.distance - 1e-6f)
			{
				isCloser = true;
			}
			else if (std::abs(candidate.t - outHit.distance) <= 1e-6f)
			{
				uint64_t newUuid = getEntityCanonicalUUID(reg, entity);
				uint64_t currentUuid = getEntityCanonicalUUID(reg, outHit.entity.getHandle());
				isCloser = (newUuid < currentUuid);
			}

			if (isCloser)
			{
				outHit.hasHit = true;
				outHit.startPenetrating = candidate.startPenetrating;
				outHit.distance = candidate.t;
				outHit.normal = candidate.normal;
				outHit.point = candidate.point;
				outHit.entity = df::Entity(entity, &scene);
			}
		}
	}

	bool PhysicsWorld::sphereCast(df::Scene& scene, const Vector3& origin, float radius, const Vector3& dir,
		float maxDist, SweepHit& outHit, uint16_t layerMask, QueryTriggerInteraction triggerInteraction)
	{
		outHit.hasHit = false;
		outHit.startPenetrating = false;
		outHit.distance = maxDist;

		bool canSweep = (dir.LengthSquared() >= 1e-6f && maxDist > 0.0f);
		Vector3 normalizedDir = dir;
		if (canSweep)
		{
			normalizedDir.Normalize();
		}

		auto& reg = scene.getRegistry();
		auto view = reg.view<df::ColliderComponent, df::TransformComponent>();
		static thread_local df::ColliderComponent sweepCol;
		sweepCol.shape = df::ColliderShape::Sphere;
		sweepCol.radius = radius;

		static thread_local df::TransformComponent sweepTrans;
		sweepTrans.position = origin;
		sweepTrans.rotation = df::Quaternion(0.0f, 0.0f, 0.0f, 1.0f);
		sweepTrans.scale = Vector3(1.0f, 1.0f, 1.0f);

		for (auto entity : view)
		{
			const auto& col = view.get<df::ColliderComponent>(entity);
			const auto& trans = view.get<df::TransformComponent>(entity);
			if (!passesQueryFilter(col, layerMask, triggerInteraction)) continue;

			SweepCandidate candidate;
			candidate.t = maxDist + 1.0f;
			if (!testInitialOverlap(sweepCol, sweepTrans, col, trans, origin, candidate) && canSweep)
			{
				// Analytical sweep for sphere-vs-sphere, step-and-bisect for others
				if (col.shape == df::ColliderShape::Sphere)
				{
					sweepSphereAnalytic(origin, radius, normalizedDir, col, trans, outHit.distance, candidate);
				}
				else
				{
					stepAndBisect(sweepCol, sweepTrans, col, trans, origin, normalizedDir, outHit.distance,
						std::max(0.05f, radius * 0.25f), radius, candidate);
				}
			}

			if (candidate.hit)
			{
				keepClosestHit(scene, entity, candidate, outHit);
			}
		}

		return outHit.hasHit;
	}

	bool PhysicsWorld::boxCast(df::Scene& scene, const Vector3& origin, const Vector3& halfExtents,
		const Quaternion& orientation, const Vector3& dir, float maxDist, SweepHit& outHit, uint16_t layerMask,
		QueryTriggerInteraction triggerInteraction)
	{
		outHit.hasHit = false;
		outHit.startPenetrating = false;
		outHit.distance = maxDist;

		bool canSweep = (dir.LengthSquared() >= 1e-6f && maxDist > 0.0f);
		Vector3 normalizedDir = dir;
		if (canSweep)
		{
			normalizedDir.Normalize();
		}

		auto& reg = scene.getRegistry();
		auto view = reg.view<df::ColliderComponent, df::TransformComponent>();

		static thread_local df::ColliderComponent sweepCol;
		sweepCol.shape = df::ColliderShape::Box;
		sweepCol.size = halfExtents * 2.0f;

		static thread_local df::TransformComponent sweepTrans;
		sweepTrans.position = origin;
		sweepTrans.rotation = orientation;
		sweepTrans.scale = Vector3(1.0f, 1.0f, 1.0f);

		const float minExtent = std::min(halfExtents.x, std::min(halfExtents.y, halfExtents.z));
		const float stepSize = std::max(0.05f, minExtent * 0.25f);

		for (auto entity : view)
		{
			const auto& col = view.get<df::ColliderComponent>(entity);
			const auto& trans = view.get<df::TransformComponent>(entity);
			if (!passesQueryFilter(col, layerMask, triggerInteraction)) continue;

			SweepCandidate candidate;
			candidate.t = maxDist + 1.0f;
			if (!testInitialOverlap(sweepCol, sweepTrans, col, trans, origin, candidate) && canSweep)
			{
				stepAndBisect(sweepCol, sweepTrans, col, trans, origin, normalizedDir, outHit.distance, stepSize,
					minExtent, candidate);
			}

			if (candidate.hit)
			{
				keepClosestHit(scene, entity, candidate, outHit);
			}
		}

		return outHit.hasHit;
	}
}
