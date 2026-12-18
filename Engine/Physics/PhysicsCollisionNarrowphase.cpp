#include "Engine/Physics/Narrowphase/NarrowphaseInternal.h"
#include "Engine/Physics/BVH.h"
#include <algorithm>
#include <cmath>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

namespace df::physics
{
	void computeColliderWorldAABB(const df::ColliderComponent& col, const df::TransformComponent& trans,
		Vector3& outMin, Vector3& outMax)
	{
		if (col.shape == df::ColliderShape::Sphere)
		{
			Vector3 rVec(col.radius, col.radius, col.radius);
			outMin = trans.position - rVec;
			outMax = trans.position + rVec;
		}
		else if (col.shape == df::ColliderShape::Box)
		{
			OBB obb = makeOBB(trans, col);
			Vector3 hx(obb.extents.x * std::abs(obb.axes[0].x) + obb.extents.y * std::abs(obb.axes[1].x) +
						   obb.extents.z * std::abs(obb.axes[2].x),
				obb.extents.x * std::abs(obb.axes[0].y) + obb.extents.y * std::abs(obb.axes[1].y) +
					obb.extents.z * std::abs(obb.axes[2].y),
				obb.extents.x * std::abs(obb.axes[0].z) + obb.extents.y * std::abs(obb.axes[1].z) +
					obb.extents.z * std::abs(obb.axes[2].z));
			outMin = obb.center - hx;
			outMax = obb.center + hx;
		}
		else if (col.shape == df::ColliderShape::Capsule)
		{
			float halfSeg = std::max(0.0f, col.height * 0.5f - col.radius);
			Vector3 up = trans.getUp();
			Vector3 p0 = trans.position - up * halfSeg;
			Vector3 p1 = trans.position + up * halfSeg;

			Vector3 minSeg(std::min(p0.x, p1.x), std::min(p0.y, p1.y), std::min(p0.z, p1.z));
			Vector3 maxSeg(std::max(p0.x, p1.x), std::max(p0.y, p1.y), std::max(p0.z, p1.z));

			Vector3 rVec(col.radius, col.radius, col.radius);
			outMin = minSeg - rVec;
			outMax = maxSeg + rVec;
		}
		else if ((col.shape == df::ColliderShape::TriangleMesh || col.shape == df::ColliderShape::ConvexMesh) &&
				 col.collisionMesh != nullptr)
		{
			Vector3 bMin = col.collisionMesh->boundsMin;
			Vector3 bMax = col.collisionMesh->boundsMax;
			if (col.collisionMesh->bvh)
			{
				bMin = col.collisionMesh->bvh->getBoundsMin();
				bMax = col.collisionMesh->bvh->getBoundsMax();
			}

			Matrix worldM = trans.getLocalMatrix();
			Vector3 corners[8] = {Vector3(bMin.x, bMin.y, bMin.z), Vector3(bMax.x, bMin.y, bMin.z),
				Vector3(bMin.x, bMax.y, bMin.z), Vector3(bMax.x, bMax.y, bMin.z), Vector3(bMin.x, bMin.y, bMax.z),
				Vector3(bMax.x, bMin.y, bMax.z), Vector3(bMin.x, bMax.y, bMax.z), Vector3(bMax.x, bMax.y, bMax.z)};

			Vector3 wFirst = Vector3::Transform(corners[0], worldM);
			outMin = wFirst;
			outMax = wFirst;

			for (int i = 1; i < 8; ++i)
			{
				Vector3 wP = Vector3::Transform(corners[i], worldM);
				outMin = Vector3::Min(outMin, wP);
				outMax = Vector3::Max(outMax, wP);
			}
		}
		else
		{
			outMin = trans.position - Vector3(0.5f, 0.5f, 0.5f);
			outMax = trans.position + Vector3(0.5f, 0.5f, 0.5f);
		}
	}

	namespace
	{
		using PairTest = bool (*)(const df::ColliderComponent&, const df::TransformComponent&,
			const df::ColliderComponent&, const df::TransformComponent&, Vector3&, float&);

		// Runs a test written for (B, A) and flips the normal so it still points from A to B.
		bool testSwapped(PairTest test, const df::ColliderComponent& colA, const df::TransformComponent& transA,
			const df::ColliderComponent& colB, const df::TransformComponent& transB, Vector3& outNormal,
			float& outPenetration)
		{
			if (test(colB, transB, colA, transA, outNormal, outPenetration))
			{
				outNormal = -outNormal;
				return true;
			}
			return false;
		}

		bool testBoxBox(const df::ColliderComponent& colA, const df::TransformComponent& transA,
			const df::ColliderComponent& colB, const df::TransformComponent& transB, Vector3& outNormal,
			float& outPenetration)
		{
			OBB obbA = makeOBB(transA, colA);
			OBB obbB = makeOBB(transB, colB);
			return testOBBOBB(obbA, obbB, outNormal, outPenetration);
		}

		bool isMeshShape(df::ColliderShape shape)
		{
			return shape == df::ColliderShape::TriangleMesh || shape == df::ColliderShape::ConvexMesh;
		}

		// The test for a primitive (sphere, box, capsule) against a mesh, or null.
		PairTest primitiveVsMeshTest(df::ColliderShape primitive)
		{
			switch (primitive)
			{
				case df::ColliderShape::Sphere:
					return &testSphereTriangleMesh;
				case df::ColliderShape::Box:
					return &testOBBTriangleMesh;
				case df::ColliderShape::Capsule:
					return &testCapsuleTriangleMesh;
				default:
					return nullptr;
			}
		}
	}

	bool testColliderPair(const df::ColliderComponent& colA, const df::TransformComponent& transA,
		const df::ColliderComponent& colB, const df::TransformComponent& transB, Vector3& outNormal,
		float& outPenetration)
	{
		using Shape = df::ColliderShape;
		const Shape a = colA.shape;
		const Shape b = colB.shape;

		// Primitive pairs; each mixed pair has one test, run swapped when the order is reversed.
		if (a == Shape::Sphere && b == Shape::Sphere)
			return testSphereSphere(colA, transA, colB, transB, outNormal, outPenetration);
		if (a == Shape::Box && b == Shape::Box)
			return testBoxBox(colA, transA, colB, transB, outNormal, outPenetration);
		if (a == Shape::Box && b == Shape::Sphere)
			return testBoxSphere(colA, transA, colB, transB, outNormal, outPenetration);
		if (a == Shape::Sphere && b == Shape::Box)
			return testSwapped(&testBoxSphere, colA, transA, colB, transB, outNormal, outPenetration);
		if (a == Shape::Capsule && b == Shape::Sphere)
			return testCapsuleSphere(colA, transA, colB, transB, outNormal, outPenetration);
		if (a == Shape::Sphere && b == Shape::Capsule)
			return testSwapped(&testCapsuleSphere, colA, transA, colB, transB, outNormal, outPenetration);
		if (a == Shape::Capsule && b == Shape::Capsule)
			return testCapsuleCapsule(colA, transA, colB, transB, outNormal, outPenetration);
		if (a == Shape::Box && b == Shape::Capsule)
			return testBoxCapsule(colA, transA, colB, transB, outNormal, outPenetration);
		if (a == Shape::Capsule && b == Shape::Box)
			return testSwapped(&testBoxCapsule, colA, transA, colB, transB, outNormal, outPenetration);

		// Primitive vs triangle or convex mesh.
		if (isMeshShape(b))
		{
			if (PairTest test = primitiveVsMeshTest(a))
				return test(colA, transA, colB, transB, outNormal, outPenetration);
		}
		if (isMeshShape(a))
		{
			if (PairTest test = primitiveVsMeshTest(b))
				return testSwapped(test, colA, transA, colB, transB, outNormal, outPenetration);
		}

		// Convex vs convex. Concave-concave (triangle mesh vs triangle or convex mesh) is not supported.
		if (a == Shape::ConvexMesh && b == Shape::ConvexMesh)
			return testConvexConvex(colA, transA, colB, transB, outNormal, outPenetration);

		return false;
	}
}
