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

namespace Physics
{
	void ComputeColliderWorldAABB(
		const Core::ColliderComponent& col,
		const Core::TransformComponent& trans,
		Vector3& outMin,
		Vector3& outMax
	)
	{
		if (col.shape == Core::ColliderShape::Sphere)
		{
			Vector3 rVec(col.radius, col.radius, col.radius);
			outMin = trans.position - rVec;
			outMax = trans.position + rVec;
		}
		else if (col.shape == Core::ColliderShape::Box)
		{
			OBB obb = MakeOBB(trans, col);
			Vector3 hx(
				obb.extents.x * std::abs(obb.axes[0].x) + obb.extents.y * std::abs(obb.axes[1].x) + obb.extents.z * std::abs(obb.axes[2].x),
				obb.extents.x * std::abs(obb.axes[0].y) + obb.extents.y * std::abs(obb.axes[1].y) + obb.extents.z * std::abs(obb.axes[2].y),
				obb.extents.x * std::abs(obb.axes[0].z) + obb.extents.y * std::abs(obb.axes[1].z) + obb.extents.z * std::abs(obb.axes[2].z)
			);
			outMin = obb.center - hx;
			outMax = obb.center + hx;
		}
		else if (col.shape == Core::ColliderShape::Capsule)
		{
			float halfSeg = std::max(0.0f, col.height * 0.5f - col.radius);
			Vector3 up = trans.getUp();
			Vector3 p0 = trans.position - up * halfSeg;
			Vector3 p1 = trans.position + up * halfSeg;

			Vector3 minSeg(
				std::min(p0.x, p1.x),
				std::min(p0.y, p1.y),
				std::min(p0.z, p1.z)
			);
			Vector3 maxSeg(
				std::max(p0.x, p1.x),
				std::max(p0.y, p1.y),
				std::max(p0.z, p1.z)
			);

			Vector3 rVec(col.radius, col.radius, col.radius);
			outMin = minSeg - rVec;
			outMax = maxSeg + rVec;
		}
		else if ((col.shape == Core::ColliderShape::TriangleMesh || col.shape == Core::ColliderShape::ConvexMesh) && col.collisionMesh != nullptr)
		{
			Vector3 bMin = col.collisionMesh->boundsMin;
			Vector3 bMax = col.collisionMesh->boundsMax;
			if (col.collisionMesh->bvh)
			{
				bMin = col.collisionMesh->bvh->getBoundsMin();
				bMax = col.collisionMesh->bvh->getBoundsMax();
			}

			Matrix worldM = trans.getLocalMatrix();
			Vector3 corners[8] = {
				Vector3(bMin.x, bMin.y, bMin.z),
				Vector3(bMax.x, bMin.y, bMin.z),
				Vector3(bMin.x, bMax.y, bMin.z),
				Vector3(bMax.x, bMax.y, bMin.z),
				Vector3(bMin.x, bMin.y, bMax.z),
				Vector3(bMax.x, bMin.y, bMax.z),
				Vector3(bMin.x, bMax.y, bMax.z),
				Vector3(bMax.x, bMax.y, bMax.z)
			};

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

	bool TestColliderPair(
		const Core::ColliderComponent& colA, const Core::TransformComponent& transA,
		const Core::ColliderComponent& colB, const Core::TransformComponent& transB,
		Vector3& outNormal, float& outPenetration
	)
	{
		// 1. Sphere vs Sphere
		if (colA.shape == Core::ColliderShape::Sphere && colB.shape == Core::ColliderShape::Sphere)
		{
			return TestSphereSphere(colA, transA, colB, transB, outNormal, outPenetration);
		}

		// 2. Box vs Box
		if (colA.shape == Core::ColliderShape::Box && colB.shape == Core::ColliderShape::Box)
		{
			OBB obbA = MakeOBB(transA, colA);
			OBB obbB = MakeOBB(transB, colB);
			return TestOBBOBB(obbA, obbB, outNormal, outPenetration);
		}

		// 3. Box vs Sphere
		if (colA.shape == Core::ColliderShape::Box && colB.shape == Core::ColliderShape::Sphere)
		{
			return TestBoxSphere(colA, transA, colB, transB, outNormal, outPenetration);
		}

		// 4. Sphere vs Box
		if (colA.shape == Core::ColliderShape::Sphere && colB.shape == Core::ColliderShape::Box)
		{
			if (TestBoxSphere(colB, transB, colA, transA, outNormal, outPenetration))
			{
				outNormal = -outNormal;
				return true;
			}
			return false;
		}

		// 5. Capsule vs Sphere
		if (colA.shape == Core::ColliderShape::Capsule && colB.shape == Core::ColliderShape::Sphere)
		{
			return TestCapsuleSphere(colA, transA, colB, transB, outNormal, outPenetration);
		}

		// 6. Sphere vs Capsule
		if (colA.shape == Core::ColliderShape::Sphere && colB.shape == Core::ColliderShape::Capsule)
		{
			if (TestCapsuleSphere(colB, transB, colA, transA, outNormal, outPenetration))
			{
				outNormal = -outNormal;
				return true;
			}
			return false;
		}

		// 7. Capsule vs Capsule
		if (colA.shape == Core::ColliderShape::Capsule && colB.shape == Core::ColliderShape::Capsule)
		{
			return TestCapsuleCapsule(colA, transA, colB, transB, outNormal, outPenetration);
		}

		// 8. Box vs Capsule
		if (colA.shape == Core::ColliderShape::Box && colB.shape == Core::ColliderShape::Capsule)
		{
			return TestBoxCapsule(colA, transA, colB, transB, outNormal, outPenetration);
		}

		// 9. Capsule vs Box
		if (colA.shape == Core::ColliderShape::Capsule && colB.shape == Core::ColliderShape::Box)
		{
			if (TestBoxCapsule(colB, transB, colA, transA, outNormal, outPenetration))
			{
				outNormal = -outNormal;
				return true;
			}
			return false;
		}

		// 10. Sphere vs TriangleMesh / ConvexMesh
		if (colA.shape == Core::ColliderShape::Sphere && (colB.shape == Core::ColliderShape::TriangleMesh || colB.shape == Core::ColliderShape::ConvexMesh))
		{
			return TestSphereTriangleMesh(colA, transA, colB, transB, outNormal, outPenetration);
		}
		if ((colA.shape == Core::ColliderShape::TriangleMesh || colA.shape == Core::ColliderShape::ConvexMesh) && colB.shape == Core::ColliderShape::Sphere)
		{
			if (TestSphereTriangleMesh(colB, transB, colA, transA, outNormal, outPenetration))
			{
				outNormal = -outNormal;
				return true;
			}
			return false;
		}

		// 11. Box vs TriangleMesh / ConvexMesh
		if (colA.shape == Core::ColliderShape::Box && (colB.shape == Core::ColliderShape::TriangleMesh || colB.shape == Core::ColliderShape::ConvexMesh))
		{
			return TestOBBTriangleMesh(colA, transA, colB, transB, outNormal, outPenetration);
		}
		if ((colA.shape == Core::ColliderShape::TriangleMesh || colA.shape == Core::ColliderShape::ConvexMesh) && colB.shape == Core::ColliderShape::Box)
		{
			if (TestOBBTriangleMesh(colB, transB, colA, transA, outNormal, outPenetration))
			{
				outNormal = -outNormal;
				return true;
			}
			return false;
		}

		// 12. Capsule vs TriangleMesh / ConvexMesh
		if (colA.shape == Core::ColliderShape::Capsule && (colB.shape == Core::ColliderShape::TriangleMesh || colB.shape == Core::ColliderShape::ConvexMesh))
		{
			return TestCapsuleTriangleMesh(colA, transA, colB, transB, outNormal, outPenetration);
		}
		if ((colA.shape == Core::ColliderShape::TriangleMesh || colA.shape == Core::ColliderShape::ConvexMesh) && colB.shape == Core::ColliderShape::Capsule)
		{
			if (TestCapsuleTriangleMesh(colB, transB, colA, transA, outNormal, outPenetration))
			{
				outNormal = -outNormal;
				return true;
			}
			return false;
		}

		// 13. ConvexMesh vs ConvexMesh
		if (colA.shape == Core::ColliderShape::ConvexMesh && colB.shape == Core::ColliderShape::ConvexMesh)
		{
			return TestConvexConvex(colA, transA, colB, transB, outNormal, outPenetration);
		}

		// 14. TriangleMesh vs TriangleMesh (unsupported dynamic concave-concave collision)
		if (colA.shape == Core::ColliderShape::TriangleMesh && colB.shape == Core::ColliderShape::TriangleMesh)
		{
			return false;
		}

		return false;
	}
}
