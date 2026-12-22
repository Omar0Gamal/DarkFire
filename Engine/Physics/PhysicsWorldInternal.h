#pragma once

#include "Engine/Physics/PhysicsWorld.h"
#include "Engine/Physics/PhysicsCollisionNarrowphase.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Math/Math.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

namespace df::physics
{
	constexpr float kSleepLinearVelSq = 0.01f;
	constexpr float kSleepAngularVelSq = 0.01f;
	constexpr float kSleepTimeThreshold = 0.5f;
	constexpr float kPenetrationSlop = 0.005f;
	constexpr float kBaumgarteBeta = 0.25f;

	inline uint64_t getEntityCanonicalUUID(const entt::registry& reg, entt::entity e)
	{
		const auto* idComp = reg.try_get<df::IdentityComponent>(e);
		if (idComp && idComp->id.isValid())
		{
			return idComp->id.value();
		}
		return static_cast<uint64_t>(e);
	}

	inline df::Entity findEntityByCanonicalUUID(df::Scene& scene, uint64_t uuid)
	{
		df::Entity ent = scene.findEntityByUUID(df::UUID(uuid));
		if (!ent.isValid())
		{
			entt::entity raw = static_cast<entt::entity>(uuid);
			if (scene.getRegistry().valid(raw))
			{
				ent = df::Entity(raw, &scene);
			}
		}
		return ent;
	}

	inline Vector3 computeInverseInertiaLocal(const df::ColliderComponent* col, float mass)
	{
		if (mass <= 0.0f)
		{
			return Vector3(0.0f, 0.0f, 0.0f);
		}

		if (!col)
		{
			float inv = 12.0f / (mass * 2.0f);
			return Vector3(inv, inv, inv);
		}

		if (col->shape == df::ColliderShape::Sphere)
		{
			float r = std::max(0.001f, col->radius);
			float invI = 2.5f / (mass * r * r);
			return Vector3(invI, invI, invI);
		}
		else if (col->shape == df::ColliderShape::Box)
		{
			float w = std::max(0.001f, col->size.x);
			float h = std::max(0.001f, col->size.y);
			float d = std::max(0.001f, col->size.z);
			return Vector3(12.0f / (mass * (h * h + d * d)), 12.0f / (mass * (w * w + d * d)),
				12.0f / (mass * (w * w + h * h)));
		}
		else if (col->shape == df::ColliderShape::Capsule)
		{
			float r = std::max(0.001f, col->radius);
			float h = std::max(0.001f, col->height);
			float invIy = 2.0f / (mass * r * r);
			float invIxz = 12.0f / (mass * (3.0f * r * r + h * h));
			return Vector3(invIxz, invIy, invIxz);
		}
		else
		{
			float w = std::max(0.001f, col->size.x);
			float h = std::max(0.001f, col->size.y);
			float d = std::max(0.001f, col->size.z);
			return Vector3(12.0f / (mass * (h * h + d * d)), 12.0f / (mass * (w * w + d * d)),
				12.0f / (mass * (w * w + h * h)));
		}
	}

	inline Vector3 applyInverseInertia(const Vector3& v, const df::Quaternion& rot, const Vector3& invInertiaLocal)
	{
		if (invInertiaLocal.x == 0.0f && invInertiaLocal.y == 0.0f && invInertiaLocal.z == 0.0f)
		{
			return Vector3(0.0f, 0.0f, 0.0f);
		}
		df::Quaternion invRot;
		rot.Inverse(invRot);
		Vector3 localV = Vector3::Transform(v, invRot);
		Vector3 localScaled(localV.x * invInertiaLocal.x, localV.y * invInertiaLocal.y, localV.z * invInertiaLocal.z);
		return Vector3::Transform(localScaled, rot);
	}

	inline Vector3 computeContactPoint(const df::ColliderComponent& colA, const df::TransformComponent& transA,
		bool dynamicA, const df::ColliderComponent& colB, const df::TransformComponent& transB, bool dynamicB,
		const Vector3& normal, float penetration)
	{
		auto getSurfacePoint = [](const df::ColliderComponent& col, const df::TransformComponent& trans,
								   const Vector3& dir) -> Vector3
		{
			if (col.shape == df::ColliderShape::Sphere)
			{
				return trans.position + dir * col.radius;
			}
			else if (col.shape == df::ColliderShape::Box)
			{
				OBB obb = makeOBB(trans, col);
				df::Quaternion invRot;
				trans.rotation.Inverse(invRot);
				Vector3 localDir = Vector3::Transform(dir, invRot);
				float tX = std::abs(localDir.x) > 1e-5f ? (obb.extents.x / std::abs(localDir.x)) : 1e9f;
				float tY = std::abs(localDir.y) > 1e-5f ? (obb.extents.y / std::abs(localDir.y)) : 1e9f;
				float tZ = std::abs(localDir.z) > 1e-5f ? (obb.extents.z / std::abs(localDir.z)) : 1e9f;
				float tMin = std::min(tX, std::min(tY, tZ));
				Vector3 localPt = localDir * tMin;
				return trans.position + Vector3::Transform(localPt, trans.rotation);
			}
			else if (col.shape == df::ColliderShape::Capsule)
			{
				float halfSeg = std::max(0.0f, col.height * 0.5f - col.radius);
				Vector3 up = trans.getUp();
				Vector3 center =
					(dir.Dot(up) >= 0.0f) ? (trans.position + up * halfSeg) : (trans.position - up * halfSeg);
				return center + dir * col.radius;
			}
			return trans.position + dir * 0.5f;
		};

		// Mesh colliders have no analytic support point, and their pivot can be tens of metres from the contact
		// (a level mesh at the origin), which would give a huge lever arm. Take the point from the primitive side.
		auto isMesh = [](const df::ColliderComponent& col)
		{ return col.shape == df::ColliderShape::TriangleMesh || col.shape == df::ColliderShape::ConvexMesh; };
		const bool meshA = isMesh(colA);
		const bool meshB = isMesh(colB);
		if (meshA && meshB)
		{
			// No primitive side: use the centre of the overlap of the two world AABBs.
			Vector3 minA, maxA, minB, maxB;
			computeColliderWorldAABB(colA, transA, minA, maxA);
			computeColliderWorldAABB(colB, transB, minB, maxB);
			const Vector3 lo(std::max(minA.x, minB.x), std::max(minA.y, minB.y), std::max(minA.z, minB.z));
			const Vector3 hi(std::min(maxA.x, maxB.x), std::min(maxA.y, maxB.y), std::min(maxA.z, maxB.z));
			return (lo + hi) * 0.5f;
		}
		if (meshA)
		{
			return getSurfacePoint(colB, transB, -normal) + normal * (penetration * 0.5f);
		}
		if (meshB)
		{
			return getSurfacePoint(colA, transA, normal) + normal * (penetration * 0.5f);
		}

		if (dynamicA && !dynamicB)
		{
			Vector3 surfB = getSurfacePoint(colB, transB, -normal);
			return surfB + normal * (penetration * 0.5f);
		}
		else if (!dynamicA && dynamicB)
		{
			Vector3 surfA = getSurfacePoint(colA, transA, normal);
			return surfA + normal * (penetration * 0.5f);
		}
		else
		{
			Vector3 surfA = getSurfacePoint(colA, transA, normal);
			Vector3 surfB = getSurfacePoint(colB, transB, -normal);
			return (surfA + surfB) * 0.5f;
		}
	}
}
