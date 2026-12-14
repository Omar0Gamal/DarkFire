#include "Engine/Physics/Narrowphase/NarrowphaseInternal.h"
#include <algorithm>
#include <cmath>
#include <limits>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

namespace Physics
{
	namespace
	{
		inline bool RayTriangleMT(
			const Vector3& orig,
			const Vector3& dir,
			const Vector3& v0,
			const Vector3& v1,
			const Vector3& v2,
			float& outT)
		{
			const float EPSILON = 1e-7f;
			Vector3 edge1 = v1 - v0;
			Vector3 edge2 = v2 - v0;
			Vector3 h = dir.Cross(edge2);
			float a = edge1.Dot(h);

			if (std::abs(a) < EPSILON) return false;

			float f = 1.0f / a;
			Vector3 s = orig - v0;
			float u = f * s.Dot(h);
			if (u < 0.0f || u > 1.0f) return false;

			Vector3 q = s.Cross(edge1);
			float v = f * dir.Dot(q);
			if (v < 0.0f || u + v > 1.0f) return false;

			float t = f * edge2.Dot(q);
			if (t > EPSILON)
			{
				outT = t;
				return true;
			}
			return false;
		}
	}

	Vector3 ClosestPointOnTriangle(const Vector3& p, const Vector3& a, const Vector3& b, const Vector3& c)
	{
		Vector3 ab = b - a;
		Vector3 ac = c - a;
		Vector3 ap = p - a;

		float d1 = ab.Dot(ap);
		float d2 = ac.Dot(ap);
		if (d1 <= 0.0f && d2 <= 0.0f) return a;

		Vector3 bp = p - b;
		float d3 = ab.Dot(bp);
		float d4 = ac.Dot(bp);
		if (d3 >= 0.0f && d4 <= d3) return b;

		float vc = d1 * d4 - d3 * d2;
		if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
		{
			float v = d1 / (d1 - d3);
			return a + ab * v;
		}

		Vector3 cp = p - c;
		float d5 = ab.Dot(cp);
		float d6 = ac.Dot(cp);
		if (d6 >= 0.0f && d5 <= d6) return c;

		float vb = d5 * d2 - d1 * d6;
		if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
		{
			float w = d2 / (d2 - d6);
			return a + ac * w;
		}

		float va = d3 * d6 - d5 * d4;
		if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f)
		{
			float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
			return b + (c - b) * w;
		}

		float denom = 1.0f / (va + vb + vc);
		float v = vb * denom;
		float w = vc * denom;
		return a + ab * v + ac * w;
	}

	bool TestSphereTriangle(
		const Vector3& sphereCenter, float sphereRadius,
		const Vector3& a, const Vector3& b, const Vector3& c,
		Vector3& outNormal, float& outPenetration)
	{
		Vector3 closest = ClosestPointOnTriangle(sphereCenter, a, b, c);
		Vector3 diff = sphereCenter - closest;
		float distSq = diff.LengthSquared();
		if (distSq > sphereRadius * sphereRadius)
		{
			return false;
		}

		float dist = std::sqrt(distSq);
		if (dist > 1e-6f)
		{
			outNormal = diff / dist;
			outPenetration = sphereRadius - dist;
		}
		else
		{
			Vector3 e1 = b - a;
			Vector3 e2 = c - a;
			Vector3 n = e1.Cross(e2);
			float nlen = n.Length();
			outNormal = (nlen > 1e-6f) ? (n / nlen) : Vector3(0.0f, 1.0f, 0.0f);
			outPenetration = sphereRadius;
		}
		return true;
	}

	bool TestOBBTriangle(
		const OBB& obb,
		const Vector3& a, const Vector3& b, const Vector3& c,
		Vector3& outNormal, float& outPenetration)
	{
		Vector3 triNormal = (b - a).Cross(c - a);
		float triNormLen = triNormal.Length();
		if (triNormLen < 1e-6f) return false;
		triNormal /= triNormLen;

		Vector3 edges[3] = { b - a, c - b, a - c };

		Vector3 axes[13];
		int axisCount = 0;

		axes[axisCount++] = triNormal;
		axes[axisCount++] = obb.axes[0];
		axes[axisCount++] = obb.axes[1];
		axes[axisCount++] = obb.axes[2];

		for (int i = 0; i < 3; ++i)
		{
			for (int j = 0; j < 3; ++j)
			{
				Vector3 crossAxis = obb.axes[i].Cross(edges[j]);
				if (crossAxis.LengthSquared() > 1e-6f)
				{
					crossAxis.Normalize();
					axes[axisCount++] = crossAxis;
				}
			}
		}

		float minOverlap = 1e30f;
		Vector3 bestAxis = Vector3(0.0f, 1.0f, 0.0f);

		for (int i = 0; i < axisCount; ++i)
		{
			const Vector3& axis = axes[i];

			float pA = a.Dot(axis);
			float pB = b.Dot(axis);
			float pC = c.Dot(axis);
			float tMin = std::min(pA, std::min(pB, pC));
			float tMax = std::max(pA, std::max(pB, pC));

			float obbCenterProj = obb.center.Dot(axis);
			float obbRadius = obb.extents.x * std::abs(obb.axes[0].Dot(axis)) +
			                  obb.extents.y * std::abs(obb.axes[1].Dot(axis)) +
			                  obb.extents.z * std::abs(obb.axes[2].Dot(axis));

			float oMin = obbCenterProj - obbRadius;
			float oMax = obbCenterProj + obbRadius;

			if (tMin > oMax || oMin > tMax)
			{
				return false;
			}

			float overlap = std::min(tMax, oMax) - std::max(tMin, oMin);
			if (overlap < minOverlap)
			{
				minOverlap = overlap;
				bestAxis = axis;
				if (obbCenterProj < 0.5f * (tMin + tMax))
				{
					bestAxis = -bestAxis;
				}
			}
		}

		outPenetration = minOverlap;
		outNormal = bestAxis;
		return true;
	}

	bool TestCapsuleTriangle(
		const Vector3& capP0, const Vector3& capP1, float capRadius,
		const Vector3& a, const Vector3& b, const Vector3& c,
		Vector3& outNormal, float& outPenetration)
	{
		Vector3 bestSegPt = capP0;
		float minDistanceSq = std::numeric_limits<float>::max();

		// 1. Check segment-triangle intersection
		Vector3 segDir = capP1 - capP0;
		float segLen = segDir.Length();
		if (segLen > 1e-6f)
		{
			Vector3 segDirNorm = segDir / segLen;
			float rayT = 0.0f;
			if (RayTriangleMT(capP0, segDirNorm, a, b, c, rayT) && rayT >= 0.0f && rayT <= segLen)
			{
				bestSegPt = capP0 + segDirNorm * rayT;
				minDistanceSq = 0.0f;
			}
		}

		if (minDistanceSq > 0.0f)
		{
			// Candidate 1: Segment endpoint capP0
			Vector3 cp0 = ClosestPointOnTriangle(capP0, a, b, c);
			float d0 = (capP0 - cp0).LengthSquared();
			if (d0 < minDistanceSq)
			{
				minDistanceSq = d0;
				bestSegPt = capP0;
			}

			// Candidate 2: Segment endpoint capP1
			Vector3 cp1 = ClosestPointOnTriangle(capP1, a, b, c);
			float d1 = (capP1 - cp1).LengthSquared();
			if (d1 < minDistanceSq)
			{
				minDistanceSq = d1;
				bestSegPt = capP1;
			}

			// Candidates 3-5: Triangle vertices against segment
			float segLenSq = segDir.LengthSquared();
			if (segLenSq > 1e-6f)
			{
				const Vector3 triVerts[3] = { a, b, c };
				for (int i = 0; i < 3; ++i)
				{
					float param = std::clamp((triVerts[i] - capP0).Dot(segDir) / segLenSq, 0.0f, 1.0f);
					Vector3 p = capP0 + segDir * param;
					float d = (p - triVerts[i]).LengthSquared();
					if (d < minDistanceSq)
					{
						minDistanceSq = d;
						bestSegPt = p;
					}
				}

				// Candidates 6-8: Segment vs 3 triangle edges
				const Vector3 edges[3][2] = { { a, b }, { b, c }, { c, a } };
				for (int i = 0; i < 3; ++i)
				{
					float s = 0.0f;
					float t = 0.0f;
					Vector3 c1(0.0f, 0.0f, 0.0f);
					Vector3 c2(0.0f, 0.0f, 0.0f);
					ClosestPtSegmentSegment(capP0, capP1, edges[i][0], edges[i][1], s, t, c1, c2);
					float d = (c1 - c2).LengthSquared();
					if (d < minDistanceSq)
					{
						minDistanceSq = d;
						bestSegPt = c1;
					}
				}
			}
		}

		return TestSphereTriangle(bestSegPt, capRadius, a, b, c, outNormal, outPenetration);
	}
}
