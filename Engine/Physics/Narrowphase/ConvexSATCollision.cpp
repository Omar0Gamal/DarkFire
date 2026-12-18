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

namespace df::physics
{
	namespace
	{
		// Hull points of a collision mesh: its vertex list, else the corners of its triangles or BVH triangles.
		std::vector<Vector3> hullVertices(const df::ColliderComponent& col)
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
		}

		const std::vector<df::CollisionTriangle>* meshTriangles(const df::ColliderComponent& col)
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
		}

		std::vector<Vector3> transformPoints(const std::vector<Vector3>& localVerts, const Matrix& world)
		{
			std::vector<Vector3> worldVerts;
			worldVerts.reserve(localVerts.size());
			for (const auto& v : localVerts)
			{
				worldVerts.push_back(Vector3::Transform(v, world));
			}
			return worldVerts;
		}

		// Normalised separating-axis candidates, skipping near-duplicates (|dot| > 0.999) and degenerate axes.
		void addAxis(std::vector<Vector3>& candidateAxes, Vector3 axis)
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
		}

		void addFaceNormals(std::vector<Vector3>& candidateAxes, const std::vector<df::CollisionTriangle>* tris,
			const Matrix& world)
		{
			if (!tris)
			{
				return;
			}
			for (const auto& tri : *tris)
			{
				Vector3 v0 = Vector3::Transform(tri.v0, world);
				Vector3 v1 = Vector3::Transform(tri.v1, world);
				Vector3 v2 = Vector3::Transform(tri.v2, world);
				Vector3 n = (v1 - v0).Cross(v2 - v0);
				addAxis(candidateAxes, n);
			}
		}

		void projectOntoAxis(const std::vector<Vector3>& points, const Vector3& axis, float& minOut, float& maxOut)
		{
			minOut = std::numeric_limits<float>::max();
			maxOut = -std::numeric_limits<float>::max();
			for (const auto& p : points)
			{
				float proj = p.Dot(axis);
				minOut = std::min(minOut, proj);
				maxOut = std::max(maxOut, proj);
			}
		}
	}

	bool testConvexConvex(const df::ColliderComponent& colA, const df::TransformComponent& transA,
		const df::ColliderComponent& colB, const df::TransformComponent& transB, Vector3& outNormal,
		float& outPenetration)
	{
		if (!colA.collisionMesh || !colB.collisionMesh)
		{
			OBB obbA = makeOBB(transA, colA);
			OBB obbB = makeOBB(transB, colB);
			return testOBBOBB(obbA, obbB, outNormal, outPenetration);
		}

		std::vector<Vector3> localVertsA = hullVertices(colA);
		std::vector<Vector3> localVertsB = hullVertices(colB);

		if (localVertsA.empty() || localVertsB.empty())
		{
			OBB obbA = makeOBB(transA, colA);
			OBB obbB = makeOBB(transB, colB);
			return testOBBOBB(obbA, obbB, outNormal, outPenetration);
		}

		Matrix worldA = transA.getLocalMatrix();
		Matrix worldB = transB.getLocalMatrix();
		std::vector<Vector3> worldVertsA = transformPoints(localVertsA, worldA);
		std::vector<Vector3> worldVertsB = transformPoints(localVertsB, worldB);

		std::vector<Vector3> candidateAxes;
		candidateAxes.reserve(64);

		// 1. Center-to-center axis
		Vector3 centerDelta = transB.position - transA.position;
		if (centerDelta.LengthSquared() > 1e-6f)
		{
			addAxis(candidateAxes, centerDelta);
		}

		// 2. World axes and both orientations
		for (const Vector3& axis :
			{Vector3(1.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f), Vector3(0.0f, 0.0f, 1.0f), transA.getRight(),
				transA.getUp(), transA.getForward(), transB.getRight(), transB.getUp(), transB.getForward()})
		{
			addAxis(candidateAxes, axis);
		}

		// 3. Face normals of A, then B
		addFaceNormals(candidateAxes, meshTriangles(colA), worldA);
		addFaceNormals(candidateAxes, meshTriangles(colB), worldB);

		float minPenetration = std::numeric_limits<float>::max();
		Vector3 bestAxis(0.0f, 1.0f, 0.0f);

		for (const auto& axis : candidateAxes)
		{
			float minA = 0.0f, maxA = 0.0f, minB = 0.0f, maxB = 0.0f;
			projectOntoAxis(worldVertsA, axis, minA, maxA);
			projectOntoAxis(worldVertsB, axis, minB, maxB);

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
