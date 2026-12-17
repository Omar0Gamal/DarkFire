#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "Engine/Physics/PhysicsCollisionNarrowphase.h"

namespace Physics
{
	// Analytical primitive collision tests
	DF_API bool testSphereSphere(const Core::ColliderComponent& colA, const Core::TransformComponent& transA,
		const Core::ColliderComponent& colB, const Core::TransformComponent& transB, Vector3& outNormal,
		float& outPenetration);

	DF_API bool testBoxSphere(const Core::ColliderComponent& colBox, const Core::TransformComponent& transBox,
		const Core::ColliderComponent& colSphere, const Core::TransformComponent& transSphere, Vector3& outNormal,
		float& outPenetration);

	DF_API bool testCapsuleSphere(const Core::ColliderComponent& colCap, const Core::TransformComponent& transCap,
		const Core::ColliderComponent& colSphere, const Core::TransformComponent& transSphere, Vector3& outNormal,
		float& outPenetration);

	DF_API void closestPtSegmentSegment(const Vector3& p0, const Vector3& p1, const Vector3& q0, const Vector3& q1,
		float& s, float& t, Vector3& c1, Vector3& c2);

	DF_API bool testCapsuleCapsule(const Core::ColliderComponent& colA, const Core::TransformComponent& transA,
		const Core::ColliderComponent& colB, const Core::TransformComponent& transB, Vector3& outNormal,
		float& outPenetration);

	DF_API bool testBoxCapsule(const Core::ColliderComponent& colBox, const Core::TransformComponent& transBox,
		const Core::ColliderComponent& colCap, const Core::TransformComponent& transCap, Vector3& outNormal,
		float& outPenetration);

	DF_API bool testCapsuleTriangle(const Vector3& capP0, const Vector3& capP1, float capRadius, const Vector3& a,
		const Vector3& b, const Vector3& c, Vector3& outNormal, float& outPenetration);

	DF_API bool testCapsuleTriangleMesh(const Core::ColliderComponent& capCol, const Core::TransformComponent& capTrans,
		const Core::ColliderComponent& meshCol, const Core::TransformComponent& meshTrans, Vector3& outNormal,
		float& outPenetration);

	DF_API bool testConvexConvex(const Core::ColliderComponent& colA, const Core::TransformComponent& transA,
		const Core::ColliderComponent& colB, const Core::TransformComponent& transB, Vector3& outNormal,
		float& outPenetration);

	inline Vector3 closestPtPointTriangle(const Vector3& p, const Vector3& a, const Vector3& b, const Vector3& c)
	{
		return closestPointOnTriangle(p, a, b, c);
	}
}
