#include "Engine/Physics/Narrowphase/NarrowphaseInternal.h"
#include "Engine/Physics/BVH.h"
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
	bool TestSphereTriangleMesh(const Core::ColliderComponent& sphereCol, const Core::TransformComponent& sphereTrans,
		const Core::ColliderComponent& meshCol, const Core::TransformComponent& meshTrans, Vector3& outNormal,
		float& outPenetration)
	{
		if (!meshCol.collisionMesh || !meshCol.collisionMesh->bvh) return false;

		Matrix worldMesh = meshTrans.getLocalMatrix();
		Matrix invWorldMesh = worldMesh.Invert();

		Vector3 localSphereCenter = Vector3::Transform(sphereTrans.position, invWorldMesh);
		float avgScale = (meshTrans.scale.x + meshTrans.scale.y + meshTrans.scale.z) / 3.0f;
		float localSphereRadius = sphereCol.radius / (avgScale > 1e-4f ? avgScale : 1.0f);

		std::vector<uint32_t> candidateTris;
		meshCol.collisionMesh->bvh->querySphere(localSphereCenter, localSphereRadius, candidateTris);

		bool hit = false;
		float maxPen = -1e30f;
		Vector3 bestNormal;

		for (uint32_t triIdx : candidateTris)
		{
			const auto& tri = meshCol.collisionMesh->bvh->getTriangles()[triIdx];
			Vector3 n;
			float pen = 0.0f;
			if (TestSphereTriangle(localSphereCenter, localSphereRadius, tri.v0, tri.v1, tri.v2, n, pen))
			{
				if (pen > maxPen)
				{
					maxPen = pen;
					bestNormal = n;
					hit = true;
				}
			}
		}

		if (hit)
		{
			outPenetration = maxPen * avgScale;
			outNormal = Vector3::TransformNormal(bestNormal, worldMesh);
			outNormal.Normalize();
		}
		return hit;
	}

	bool TestOBBTriangleMesh(const Core::ColliderComponent& boxCol, const Core::TransformComponent& boxTrans,
		const Core::ColliderComponent& meshCol, const Core::TransformComponent& meshTrans, Vector3& outNormal,
		float& outPenetration)
	{
		if (!meshCol.collisionMesh || !meshCol.collisionMesh->bvh) return false;

		OBB obb = MakeOBB(boxTrans, boxCol);
		Matrix worldMesh = meshTrans.getLocalMatrix();
		Matrix invWorldMesh = worldMesh.Invert();

		OBB localOBB;
		localOBB.center = Vector3::Transform(obb.center, invWorldMesh);
		for (int i = 0; i < 3; ++i)
		{
			localOBB.axes[i] = Vector3::TransformNormal(obb.axes[i], invWorldMesh);
			float len = localOBB.axes[i].Length();
			if (len > 1e-6f) localOBB.axes[i] /= len;
		}
		localOBB.extents = Vector3(obb.extents.x / std::max(meshTrans.scale.x, 1e-4f),
			obb.extents.y / std::max(meshTrans.scale.y, 1e-4f), obb.extents.z / std::max(meshTrans.scale.z, 1e-4f));

		Vector3 localOBBAABBMin(localOBB.center.x - (std::abs(localOBB.axes[0].x) * localOBB.extents.x +
														std::abs(localOBB.axes[1].x) * localOBB.extents.y +
														std::abs(localOBB.axes[2].x) * localOBB.extents.z),
			localOBB.center.y -
				(std::abs(localOBB.axes[0].y) * localOBB.extents.x + std::abs(localOBB.axes[1].y) * localOBB.extents.y +
					std::abs(localOBB.axes[2].y) * localOBB.extents.z),
			localOBB.center.z -
				(std::abs(localOBB.axes[0].z) * localOBB.extents.x + std::abs(localOBB.axes[1].z) * localOBB.extents.y +
					std::abs(localOBB.axes[2].z) * localOBB.extents.z));
		Vector3 localOBBAABBMax(localOBB.center.x + (std::abs(localOBB.axes[0].x) * localOBB.extents.x +
														std::abs(localOBB.axes[1].x) * localOBB.extents.y +
														std::abs(localOBB.axes[2].x) * localOBB.extents.z),
			localOBB.center.y +
				(std::abs(localOBB.axes[0].y) * localOBB.extents.x + std::abs(localOBB.axes[1].y) * localOBB.extents.y +
					std::abs(localOBB.axes[2].y) * localOBB.extents.z),
			localOBB.center.z +
				(std::abs(localOBB.axes[0].z) * localOBB.extents.x + std::abs(localOBB.axes[1].z) * localOBB.extents.y +
					std::abs(localOBB.axes[2].z) * localOBB.extents.z));

		std::vector<uint32_t> candidateTris;
		meshCol.collisionMesh->bvh->queryAABB(localOBBAABBMin, localOBBAABBMax, candidateTris);

		bool hit = false;
		float maxPen = -1e30f;
		Vector3 bestNormal;

		for (uint32_t triIdx : candidateTris)
		{
			const auto& tri = meshCol.collisionMesh->bvh->getTriangles()[triIdx];
			Vector3 n;
			float pen = 0.0f;
			if (TestOBBTriangle(localOBB, tri.v0, tri.v1, tri.v2, n, pen))
			{
				if (pen > maxPen)
				{
					maxPen = pen;
					bestNormal = n;
					hit = true;
				}
			}
		}

		if (hit)
		{
			float avgScale = (meshTrans.scale.x + meshTrans.scale.y + meshTrans.scale.z) / 3.0f;
			outPenetration = maxPen * avgScale;
			outNormal = Vector3::TransformNormal(bestNormal, worldMesh);
			outNormal.Normalize();
		}
		return hit;
	}

	bool TestCapsuleTriangleMesh(const Core::ColliderComponent& capCol, const Core::TransformComponent& capTrans,
		const Core::ColliderComponent& meshCol, const Core::TransformComponent& meshTrans, Vector3& outNormal,
		float& outPenetration)
	{
		if (!meshCol.collisionMesh || !meshCol.collisionMesh->bvh) return false;

		float halfSeg = std::max(0.0f, capCol.height * 0.5f - capCol.radius);
		Vector3 up = capTrans.getUp();
		Vector3 worldP0 = capTrans.position - up * halfSeg;
		Vector3 worldP1 = capTrans.position + up * halfSeg;

		Matrix worldMesh = meshTrans.getLocalMatrix();
		Matrix invWorldMesh = worldMesh.Invert();

		Vector3 localP0 = Vector3::Transform(worldP0, invWorldMesh);
		Vector3 localP1 = Vector3::Transform(worldP1, invWorldMesh);

		float avgScale = (meshTrans.scale.x + meshTrans.scale.y + meshTrans.scale.z) / 3.0f;
		float localRadius = capCol.radius / (avgScale > 1e-4f ? avgScale : 1.0f);

		Vector3 minSeg(std::min(localP0.x, localP1.x), std::min(localP0.y, localP1.y), std::min(localP0.z, localP1.z));
		Vector3 maxSeg(std::max(localP0.x, localP1.x), std::max(localP0.y, localP1.y), std::max(localP0.z, localP1.z));
		Vector3 rVec(localRadius, localRadius, localRadius);
		Vector3 boxMin = minSeg - rVec;
		Vector3 boxMax = maxSeg + rVec;

		std::vector<uint32_t> candidateTris;
		meshCol.collisionMesh->bvh->queryAABB(boxMin, boxMax, candidateTris);

		bool hit = false;
		float maxPen = -1e30f;
		Vector3 bestNormal;

		for (uint32_t triIdx : candidateTris)
		{
			const auto& tri = meshCol.collisionMesh->bvh->getTriangles()[triIdx];
			Vector3 n;
			float pen = 0.0f;
			if (TestCapsuleTriangle(localP0, localP1, localRadius, tri.v0, tri.v1, tri.v2, n, pen))
			{
				if (pen > maxPen)
				{
					maxPen = pen;
					bestNormal = n;
					hit = true;
				}
			}
		}

		if (hit)
		{
			outPenetration = maxPen * avgScale;
			outNormal = Vector3::TransformNormal(bestNormal, worldMesh);
			outNormal.Normalize();
		}
		return hit;
	}
}
