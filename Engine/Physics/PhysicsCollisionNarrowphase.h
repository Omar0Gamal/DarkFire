#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Core/Scene/Components.h"

namespace df::physics
{
	using df::Matrix;
	using df::Quaternion;
	using df::Vector3;

	struct DF_API OBB
	{
		Vector3 center = Vector3(0.0f, 0.0f, 0.0f);
		Vector3 axes[3] = {Vector3(1.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f), Vector3(0.0f, 0.0f, 1.0f)};
		Vector3 extents = Vector3(0.5f, 0.5f, 0.5f);
	};

	DF_API OBB makeOBB(const df::TransformComponent& trans, const df::ColliderComponent& col);
	DF_API bool testOBBOBB(const OBB& a, const OBB& b, Vector3& outNormal, float& outPenetration);

	DF_API void computeColliderWorldAABB(const df::ColliderComponent& col, const df::TransformComponent& trans,
		Vector3& outMin, Vector3& outMax);

	DF_API Vector3 closestPointOnTriangle(const Vector3& p, const Vector3& a, const Vector3& b, const Vector3& c);
	DF_API bool testSphereTriangle(const Vector3& sphereCenter, float sphereRadius, const Vector3& a, const Vector3& b,
		const Vector3& c, Vector3& outNormal, float& outPenetration);
	DF_API bool testOBBTriangle(const OBB& obb, const Vector3& a, const Vector3& b, const Vector3& c,
		Vector3& outNormal, float& outPenetration);
	DF_API bool testCapsuleTriangle(const Vector3& capP0, const Vector3& capP1, float capRadius, const Vector3& a,
		const Vector3& b, const Vector3& c, Vector3& outNormal, float& outPenetration);

	DF_API bool testSphereTriangleMesh(const df::ColliderComponent& sphereCol,
		const df::TransformComponent& sphereTrans, const df::ColliderComponent& meshCol,
		const df::TransformComponent& meshTrans, Vector3& outNormal, float& outPenetration);

	DF_API bool testOBBTriangleMesh(const df::ColliderComponent& boxCol, const df::TransformComponent& boxTrans,
		const df::ColliderComponent& meshCol, const df::TransformComponent& meshTrans, Vector3& outNormal,
		float& outPenetration);

	DF_API bool testCapsuleTriangleMesh(const df::ColliderComponent& capCol, const df::TransformComponent& capTrans,
		const df::ColliderComponent& meshCol, const df::TransformComponent& meshTrans, Vector3& outNormal,
		float& outPenetration);

	DF_API bool testConvexConvex(const df::ColliderComponent& colA, const df::TransformComponent& transA,
		const df::ColliderComponent& colB, const df::TransformComponent& transB, Vector3& outNormal,
		float& outPenetration);

	DF_API bool testColliderPair(const df::ColliderComponent& colA, const df::TransformComponent& transA,
		const df::ColliderComponent& colB, const df::TransformComponent& transB, Vector3& outNormal,
		float& outPenetration);

	DF_API bool raycastCollider(const df::ColliderComponent& col, const df::TransformComponent& trans,
		const Vector3& origin, const Vector3& normalizedDir, float maxDist, float& outT, Vector3& outNormal);
}
