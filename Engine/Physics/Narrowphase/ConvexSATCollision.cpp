#include "Engine/Physics/Narrowphase/NarrowphaseInternal.h"
#include "Engine/Physics/BVH.h"
#include <algorithm>
#include <cmath>
#include <vector>
#include <limits>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

namespace Physics
{
	bool TestConvexConvex(
		const Core::ColliderComponent& colA, const Core::TransformComponent& transA,
		const Core::ColliderComponent& colB, const Core::TransformComponent& transB,
		Vector3& outNormal, float& outPenetration)
	{
		if (!colA.collisionMesh || !colB.collisionMesh)
		{
			OBB obbA = MakeOBB(transA, colA);
			OBB obbB = MakeOBB(transB, colB);
			return TestOBBOBB(obbA, obbB, outNormal, outPenetration);
		}

		const auto getVertices = [](const Core::ColliderComponent& col) -> std::vector<Vector3>
		{
			std::vector<Vector3> v;
			if (col.collisionMesh)
			{
				if (!col.collisionMesh->vertices.empty())
				{
					return col.collisionMesh->vertices;
				}
				if (!col.collisionMesh->triangles.empty())
				{
					v.reserve(col.collisionMesh->triangles.size() * 3);
					for (const auto& tri : col.collisionMesh->triangles)
					{
						v.push_back(tri.v0);
						v.push_back(tri.v1);
						v.push_back(tri.v2);
					}
					return v;
				}
				if (col.collisionMesh->bvh && !col.collisionMesh->bvh->getTriangles().empty())
				{
					const auto& bvhTris = col.collisionMesh->bvh->getTriangles();
					v.reserve(bvhTris.size() * 3);
					for (const auto& tri : bvhTris)
					{
						v.push_back(tri.v0);
						v.push_back(tri.v1);
						v.push_back(tri.v2);
					}
					return v;
				}
			}
			return v;
		};

		std::vector<Vector3> localVertsA = getVertices(colA);
		std::vector<Vector3> localVertsB = getVertices(colB);

		if (localVertsA.empty() || localVertsB.empty())
		{
			OBB obbA = MakeOBB(transA, colA);
			OBB obbB = MakeOBB(transB, colB);
			return TestOBBOBB(obbA, obbB, outNormal, outPenetration);
		}

		Matrix worldA = transA.getLocalMatrix();
		Matrix worldB = transB.getLocalMatrix();

		std::vector<Vector3> worldVertsA;
		worldVertsA.reserve(localVertsA.size());
		for (const auto& v : localVertsA)
		{
			worldVertsA.push_back(Vector3::Transform(v, worldA));
		}

		std::vector<Vector3> worldVertsB;
		worldVertsB.reserve(localVertsB.size());
		for (const auto& v : localVertsB)
		{
			worldVertsB.push_back(Vector3::Transform(v, worldB));
		}

		std::vector<Vector3> candidateAxes;
		candidateAxes.reserve(64);

		auto addAxis = [&candidateAxes](Vector3 axis)
		{
			float lenSq = axis.LengthSquared();
			if (lenSq < 1e-6f)
			{
				return;
			}
			axis /= std::sqrt(lenSq);

			for (const auto& existing : candidateAxes)
			{
				if (std::abs(existing.Dot(axis)) > 0.999f)
				{
					return;
				}
			}
			candidateAxes.push_back(axis);
		};

		// 1. Center-to-center axis
		Vector3 cA = transA.position;
		Vector3 cB = transB.position;
		Vector3 centerDelta = cB - cA;
		if (centerDelta.LengthSquared() > 1e-6f)
		{
			addAxis(centerDelta);
		}

		// 2. Primary / orientation axes
		addAxis(Vector3(1.0f, 0.0f, 0.0f));
		addAxis(Vector3(0.0f, 1.0f, 0.0f));
		addAxis(Vector3(0.0f, 0.0f, 1.0f));
		addAxis(transA.getRight());
		addAxis(transA.getUp());
		addAxis(transA.getForward());
		addAxis(transB.getRight());
		addAxis(transB.getUp());
		addAxis(transB.getForward());

		// 3. Face normals of A
		const auto getTriangles = [](const Core::ColliderComponent& col) -> const std::vector<Core::CollisionTriangle>*
		{
			if (col.collisionMesh)
			{
				if (!col.collisionMesh->triangles.empty())
				{
					return &col.collisionMesh->triangles;
				}
				if (col.collisionMesh->bvh && !col.collisionMesh->bvh->getTriangles().empty())
				{
					return &col.collisionMesh->bvh->getTriangles();
				}
			}
			return nullptr;
		};

		if (const auto* trisA = getTriangles(colA))
		{
			for (const auto& tri : *trisA)
			{
				Vector3 v0 = Vector3::Transform(tri.v0, worldA);
				Vector3 v1 = Vector3::Transform(tri.v1, worldA);
				Vector3 v2 = Vector3::Transform(tri.v2, worldA);
				Vector3 n = (v1 - v0).Cross(v2 - v0);
				addAxis(n);
			}
		}

		// 4. Face normals of B
		if (const auto* trisB = getTriangles(colB))
		{
			for (const auto& tri : *trisB)
			{
				Vector3 v0 = Vector3::Transform(tri.v0, worldB);
				Vector3 v1 = Vector3::Transform(tri.v1, worldB);
				Vector3 v2 = Vector3::Transform(tri.v2, worldB);
				Vector3 n = (v1 - v0).Cross(v2 - v0);
				addAxis(n);
			}
		}

		float minPenetration = std::numeric_limits<float>::max();
		Vector3 bestAxis(0.0f, 1.0f, 0.0f);

		for (const auto& axis : candidateAxes)
		{
			float minA = std::numeric_limits<float>::max();
			float maxA = -std::numeric_limits<float>::max();
			for (const auto& p : worldVertsA)
			{
				float proj = p.Dot(axis);
				minA = std::min(minA, proj);
				maxA = std::max(maxA, proj);
			}

			float minB = std::numeric_limits<float>::max();
			float maxB = -std::numeric_limits<float>::max();
			for (const auto& p : worldVertsB)
			{
				float proj = p.Dot(axis);
				minB = std::min(minB, proj);
				maxB = std::max(maxB, proj);
			}

			if (minA > maxB || minB > maxA)
			{
				return false;
			}

			float overlap = std::min(maxA, maxB) - std::max(minA, minB);
			if (overlap < minPenetration)
			{
				minPenetration = overlap;
				Vector3 candidateNorm = axis;

				float midA = (minA + maxA) * 0.5f;
				float midB = (minB + maxB) * 0.5f;
				if (midB < midA)
				{
					candidateNorm = -candidateNorm;
				}
				else if (std::abs(midB - midA) < 1e-5f)
				{
					if (centerDelta.Dot(candidateNorm) < 0.0f)
					{
						candidateNorm = -candidateNorm;
					}
				}

				bestAxis = candidateNorm;
			}
		}

		outPenetration = minPenetration;
		outNormal = bestAxis;
		return true;
	}
}
