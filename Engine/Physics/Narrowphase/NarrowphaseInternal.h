#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "Engine/Physics/PhysicsCollisionNarrowphase.h"

namespace df::physics
{
	// Analytical primitive collision tests
	DF_API bool testSphereSphere(const df::ColliderComponent& colA, const df::TransformComponent& transA,
		const df::ColliderComponent& colB, const df::TransformComponent& transB, Vector3& outNormal,
		float& outPenetration);

	DF_API bool testBoxSphere(const df::ColliderComponent& colBox, const df::TransformComponent& transBox,
		const df::ColliderComponent& colSphere, const df::TransformComponent& transSphere, Vector3& outNormal,
		float& outPenetration);

	DF_API bool testCapsuleSphere(const df::ColliderComponent& colCap, const df::TransformComponent& transCap,
		const df::ColliderComponent& colSphere, const df::TransformComponent& transSphere, Vector3& outNormal,
		float& outPenetration);

	DF_API void closestPtSegmentSegment(const Vector3& p0, const Vector3& p1, const Vector3& q0, const Vector3& q1,
		float& s, float& t, Vector3& c1, Vector3& c2);

	DF_API bool testCapsuleCapsule(const df::ColliderComponent& colA, const df::TransformComponent& transA,
		const df::ColliderComponent& colB, const df::TransformComponent& transB, Vector3& outNormal,
		float& outPenetration);

	DF_API bool testBoxCapsule(const df::ColliderComponent& colBox, const df::TransformComponent& transBox,
		const df::ColliderComponent& colCap, const df::TransformComponent& transCap, Vector3& outNormal,
		float& outPenetration);

	DF_API bool testCapsuleTriangle(const Vector3& capP0, const Vector3& capP1, float capRadius, const Vector3& a,
		const Vector3& b, const Vector3& c, Vector3& outNormal, float& outPenetration);

	DF_API bool testCapsuleTriangleMesh(const df::ColliderComponent& capCol, const df::TransformComponent& capTrans,
		const df::ColliderComponent& meshCol, const df::TransformComponent& meshTrans, Vector3& outNormal,
		float& outPenetration);

	DF_API bool testConvexConvex(const df::ColliderComponent& colA, const df::TransformComponent& transA,
		const df::ColliderComponent& colB, const df::TransformComponent& transB, Vector3& outNormal,
		float& outPenetration);

	inline Vector3 closestPtPointTriangle(const Vector3& p, const Vector3& a, const Vector3& b, const Vector3& c)
	{
		return closestPointOnTriangle(p, a, b, c);
	}
}
