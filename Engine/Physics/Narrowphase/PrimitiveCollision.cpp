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
	bool TestSphereSphere(
		const Core::ColliderComponent& colA, const Core::TransformComponent& transA,
		const Core::ColliderComponent& colB, const Core::TransformComponent& transB,
		Vector3& outNormal, float& outPenetration
	)
	{
		Vector3 delta = transB.position - transA.position;
		float distSq = delta.LengthSquared();
		float radiusSum = colA.radius + colB.radius;
		if (distSq < radiusSum * radiusSum)
		{
			float dist = std::sqrt(distSq);
			outNormal = (dist > 0.0001f) ? (delta / dist) : Vector3(0.0f, 1.0f, 0.0f);
			outPenetration = radiusSum - dist;
			return true;
		}
		return false;
	}

	bool TestBoxSphere(
		const Core::ColliderComponent& colBox, const Core::TransformComponent& transBox,
		const Core::ColliderComponent& colSphere, const Core::TransformComponent& transSphere,
		Vector3& outNormal, float& outPenetration
	)
	{
		Vector3 halfBox = colBox.size * 0.5f;
		Quaternion invRotBox;
		transBox.rotation.Inverse(invRotBox);
		Vector3 localSpherePos = Vector3::Transform(transSphere.position - transBox.position, invRotBox);

		Vector3 localClamped = Vector3(
			std::clamp(localSpherePos.x, -halfBox.x, halfBox.x),
			std::clamp(localSpherePos.y, -halfBox.y, halfBox.y),
			std::clamp(localSpherePos.z, -halfBox.z, halfBox.z)
		);
		Vector3 localDelta = localSpherePos - localClamped;
		float distSq = localDelta.LengthSquared();

		if (distSq > 0.000001f)
		{
			if (distSq < colSphere.radius * colSphere.radius)
			{
				float dist = std::sqrt(distSq);
				Vector3 localNorm = localDelta / dist;
				outNormal = Vector3::Transform(localNorm, transBox.rotation);
				outPenetration = colSphere.radius - dist;
				return true;
			}
			return false;
		}
		else
		{
			// Sphere center is inside Box: resolve along closest exit face in local space
			float distPosX = halfBox.x - localSpherePos.x;
			float distNegX = localSpherePos.x - (-halfBox.x);
			float distPosY = halfBox.y - localSpherePos.y;
			float distNegY = localSpherePos.y - (-halfBox.y);
			float distPosZ = halfBox.z - localSpherePos.z;
			float distNegZ = localSpherePos.z - (-halfBox.z);

			float minDist = distPosY;
			Vector3 localNorm = Vector3(0.0f, 1.0f, 0.0f);

			if (distPosX < minDist) { minDist = distPosX; localNorm = Vector3(1.0f, 0.0f, 0.0f); }
			if (distNegX < minDist) { minDist = distNegX; localNorm = Vector3(-1.0f, 0.0f, 0.0f); }
			if (distPosY < minDist) { minDist = distPosY; localNorm = Vector3(0.0f, 1.0f, 0.0f); }
			if (distNegY < minDist) { minDist = distNegY; localNorm = Vector3(0.0f, -1.0f, 0.0f); }
			if (distPosZ < minDist) { minDist = distPosZ; localNorm = Vector3(0.0f, 0.0f, 1.0f); }
			if (distNegZ < minDist) { minDist = distNegZ; localNorm = Vector3(0.0f, 0.0f, -1.0f); }

			outNormal = Vector3::Transform(localNorm, transBox.rotation);
			outPenetration = colSphere.radius + minDist;
			return true;
		}
	}

	bool TestCapsuleSphere(
		const Core::ColliderComponent& colCap, const Core::TransformComponent& transCap,
		const Core::ColliderComponent& colSphere, const Core::TransformComponent& transSphere,
		Vector3& outNormal, float& outPenetration
	)
	{
		float halfSeg = std::max(0.0f, colCap.height * 0.5f - colCap.radius);
		Vector3 up = transCap.getUp();
		Vector3 p0 = transCap.position - up * halfSeg;
		Vector3 p1 = transCap.position + up * halfSeg;

		Vector3 v = p1 - p0;
		Vector3 w = transSphere.position - p0;
		float vLenSq = v.LengthSquared();
		float t = (vLenSq > 1e-6f) ? std::clamp(w.Dot(v) / vLenSq, 0.0f, 1.0f) : 0.0f;
		Vector3 closestCapPt = p0 + v * t;

		Vector3 delta = transSphere.position - closestCapPt;
		float distSq = delta.LengthSquared();
		float radiusSum = colCap.radius + colSphere.radius;

		if (distSq < radiusSum * radiusSum)
		{
			float dist = std::sqrt(distSq);
			if (dist > 0.0001f)
			{
				outNormal = delta / dist;
			}
			else
			{
				Vector3 perp = Vector3::Transform(Vector3(1.0f, 0.0f, 0.0f), transCap.rotation);
				if (std::abs(perp.Dot(up)) > 0.9f)
				{
					perp = Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), transCap.rotation);
				}
				outNormal = perp;
			}
			outPenetration = radiusSum - dist;
			return true;
		}
		return false;
	}

	void ClosestPtSegmentSegment(
		const Vector3& p0, const Vector3& p1,
		const Vector3& q0, const Vector3& q1,
		float& s, float& t,
		Vector3& c1, Vector3& c2
	)
	{
		Vector3 u = p1 - p0;
		Vector3 v = q1 - q0;
		Vector3 w0 = p0 - q0;
		float a = u.Dot(u);
		float b = u.Dot(v);
		float c = v.Dot(v);
		float d = u.Dot(w0);
		float e = v.Dot(w0);

		s = 0.0f;
		t = 0.0f;

		if (a < 1e-6f && c < 1e-6f) { s = 0.0f; t = 0.0f; }
		else if (a < 1e-6f) { s = 0.0f; t = std::clamp(e / c, 0.0f, 1.0f); }
		else if (c < 1e-6f) { t = 0.0f; s = std::clamp(-d / a, 0.0f, 1.0f); }
		else
		{
			float denom = a * c - b * b;
			if (denom < 1e-6f) { s = 0.0f; t = std::clamp(e / c, 0.0f, 1.0f); }
			else
			{
				s = std::clamp((b * e - c * d) / denom, 0.0f, 1.0f);
				t = (b * s + e) / c;
				if (t < 0.0f)
				{
					t = 0.0f;
					s = std::clamp(-d / a, 0.0f, 1.0f);
				}
				else if (t > 1.0f)
				{
					t = 1.0f;
					s = std::clamp((b - d) / a, 0.0f, 1.0f);
				}
			}
		}

		c1 = p0 + u * s;
		c2 = q0 + v * t;
	}

	bool TestCapsuleCapsule(
		const Core::ColliderComponent& colA, const Core::TransformComponent& transA,
		const Core::ColliderComponent& colB, const Core::TransformComponent& transB,
		Vector3& outNormal, float& outPenetration
	)
	{
		float halfSegA = std::max(0.0f, colA.height * 0.5f - colA.radius);
		Vector3 upA = transA.getUp();
		Vector3 p0 = transA.position - upA * halfSegA;
		Vector3 p1 = transA.position + upA * halfSegA;
		Vector3 u = p1 - p0;

		float halfSegB = std::max(0.0f, colB.height * 0.5f - colB.radius);
		Vector3 upB = transB.getUp();
		Vector3 q0 = transB.position - upB * halfSegB;
		Vector3 q1 = transB.position + upB * halfSegB;
		Vector3 v = q1 - q0;

		float s = 0.0f;
		float t = 0.0f;
		Vector3 cA, cB;
		ClosestPtSegmentSegment(p0, p1, q0, q1, s, t, cA, cB);

		Vector3 delta = cB - cA;
		float distSq = delta.LengthSquared();
		float radiusSum = colA.radius + colB.radius;

		if (distSq < radiusSum * radiusSum)
		{
			float dist = std::sqrt(distSq);
			if (dist > 0.0001f)
			{
				outNormal = delta / dist;
			}
			else
			{
				Vector3 perp = u.Cross(v);
				if (perp.LengthSquared() > 1e-6f)
				{
					perp.Normalize();
					if ((transB.position - transA.position).Dot(perp) < 0.0f) perp = -perp;
					outNormal = perp;
				}
				else
				{
					Vector3 fallback = transB.position - transA.position;
					if (fallback.LengthSquared() > 1e-6f)
					{
						fallback.Normalize();
						outNormal = fallback;
					}
					else
					{
						outNormal = Vector3(0.0f, 1.0f, 0.0f);
					}
				}
			}
			outPenetration = radiusSum - dist;
			return true;
		}
		return false;
	}

	bool TestBoxCapsule(
		const Core::ColliderComponent& colBox, const Core::TransformComponent& transBox,
		const Core::ColliderComponent& colCap, const Core::TransformComponent& transCap,
		Vector3& outNormal, float& outPenetration
	)
	{
		Vector3 halfBox = colBox.size * 0.5f;
		float halfSeg = std::max(0.0f, colCap.height * 0.5f - colCap.radius);
		Vector3 upCap = transCap.getUp();
		Vector3 p0World = transCap.position - upCap * halfSeg;
		Vector3 p1World = transCap.position + upCap * halfSeg;

		Quaternion invRotBox;
		transBox.rotation.Inverse(invRotBox);
		Vector3 p0Local = Vector3::Transform(p0World - transBox.position, invRotBox);
		Vector3 p1Local = Vector3::Transform(p1World - transBox.position, invRotBox);
		Vector3 uLocal = p1Local - p0Local;

		// 1. Slab test of line segment against Box AABB [-halfBox, halfBox]
		float tMinSlab = 0.0f;
		float tMaxSlab = 1.0f;
		bool segmentIntersectsBox = true;

		for (int i = 0; i < 3; ++i)
		{
			float p0Comp = (i == 0) ? p0Local.x : (i == 1 ? p0Local.y : p0Local.z);
			float uComp  = (i == 0) ? uLocal.x  : (i == 1 ? uLocal.y  : uLocal.z);
			float hComp  = (i == 0) ? halfBox.x : (i == 1 ? halfBox.y : halfBox.z);

			if (std::abs(uComp) < 1e-6f)
			{
				if (p0Comp < -hComp || p0Comp > hComp)
				{
					segmentIntersectsBox = false;
					break;
				}
			}
			else
			{
				float t1 = (-hComp - p0Comp) / uComp;
				float t2 = (hComp - p0Comp) / uComp;
				if (t1 > t2) std::swap(t1, t2);
				tMinSlab = std::max(tMinSlab, t1);
				tMaxSlab = std::min(tMaxSlab, t2);
				if (tMinSlab > tMaxSlab)
				{
					segmentIntersectsBox = false;
					break;
				}
			}
		}

		if (segmentIntersectsBox)
		{
			// Segment penetrates or touches Box AABB
			float tInside = (tMinSlab + tMaxSlab) * 0.5f;
			Vector3 localPt = p0Local + uLocal * tInside;

			// Resolve along closest exit face in local space
			float distPosX = halfBox.x - localPt.x;
			float distNegX = localPt.x - (-halfBox.x);
			float distPosY = halfBox.y - localPt.y;
			float distNegY = localPt.y - (-halfBox.y);
			float distPosZ = halfBox.z - localPt.z;
			float distNegZ = localPt.z - (-halfBox.z);

			float minDist = distPosY;
			Vector3 localNorm = Vector3(0.0f, 1.0f, 0.0f);

			if (distPosX < minDist) { minDist = distPosX; localNorm = Vector3(1.0f, 0.0f, 0.0f); }
			if (distNegX < minDist) { minDist = distNegX; localNorm = Vector3(-1.0f, 0.0f, 0.0f); }
			if (distPosY < minDist) { minDist = distPosY; localNorm = Vector3(0.0f, 1.0f, 0.0f); }
			if (distNegY < minDist) { minDist = distNegY; localNorm = Vector3(0.0f, -1.0f, 0.0f); }
			if (distPosZ < minDist) { minDist = distPosZ; localNorm = Vector3(0.0f, 0.0f, 1.0f); }
			if (distNegZ < minDist) { minDist = distNegZ; localNorm = Vector3(0.0f, 0.0f, -1.0f); }

			outNormal = Vector3::Transform(localNorm, transBox.rotation);
			outPenetration = colCap.radius + minDist;
			return true;
		}

		// Segment is completely outside box: find closest point on segment to Box AABB
		auto distSqToAABB = [&](float tVal) -> float {
			Vector3 pt = p0Local + uLocal * tVal;
			Vector3 clamped(
				std::clamp(pt.x, -halfBox.x, halfBox.x),
				std::clamp(pt.y, -halfBox.y, halfBox.y),
				std::clamp(pt.z, -halfBox.z, halfBox.z)
			);
			return (pt - clamped).LengthSquared();
		};

		float aVal = 0.0f;
		float bVal = 1.0f;
		constexpr float phiRatio = 0.6180339887f;
		float cVal = bVal - phiRatio * (bVal - aVal);
		float dVal = aVal + phiRatio * (bVal - aVal);
		float fc = distSqToAABB(cVal);
		float fd = distSqToAABB(dVal);

		for (int iter = 0; iter < 24; ++iter)
		{
			if (fc < fd)
			{
				bVal = dVal;
				dVal = cVal;
				fd = fc;
				cVal = bVal - phiRatio * (bVal - aVal);
				fc = distSqToAABB(cVal);
			}
			else
			{
				aVal = cVal;
				cVal = dVal;
				fc = fd;
				dVal = aVal + phiRatio * (bVal - aVal);
				fd = distSqToAABB(dVal);
			}
		}
		float bestT = (aVal + bVal) * 0.5f;
		float minVal = distSqToAABB(bestT);

		auto checkCandT = [&](float candT) {
			if (candT >= 0.0f && candT <= 1.0f)
			{
				float val = distSqToAABB(candT);
				if (val < minVal)
				{
					minVal = val;
					bestT = candT;
				}
			}
		};
		checkCandT(0.0f);
		checkCandT(1.0f);

		Vector3 closestLocalPt = p0Local + uLocal * bestT;
		Vector3 localClamped = Vector3(
			std::clamp(closestLocalPt.x, -halfBox.x, halfBox.x),
			std::clamp(closestLocalPt.y, -halfBox.y, halfBox.y),
			std::clamp(closestLocalPt.z, -halfBox.z, halfBox.z)
		);
		Vector3 localDelta = closestLocalPt - localClamped;
		float distSq = localDelta.LengthSquared();

		if (distSq < colCap.radius * colCap.radius)
		{
			float dist = std::sqrt(distSq);
			Vector3 localNorm = (dist > 0.0001f) ? (localDelta / dist) : Vector3(0.0f, 1.0f, 0.0f);
			outNormal = Vector3::Transform(localNorm, transBox.rotation);
			outPenetration = colCap.radius - dist;
			return true;
		}

		return false;
	}

	OBB MakeOBB(const Core::TransformComponent& trans, const Core::ColliderComponent& col)
	{
		OBB obb{};
		obb.center = trans.position;
		obb.extents = col.size * 0.5f;
		obb.axes[0] = trans.getRight();
		obb.axes[1] = trans.getUp();
		obb.axes[2] = trans.getForward();
		return obb;
	}

	bool TestOBBOBB(const OBB& a, const OBB& b, Vector3& outNormal, float& outPenetration)
	{
		Vector3 D = b.center - a.center;

		float minOverlap = (std::numeric_limits<float>::max)();
		Vector3 bestAxis(0.0f, 1.0f, 0.0f);

		// Helper to test a single candidate axis L
		auto testAxis = [&](Vector3 L, float bias = 1.0f) -> bool
		{
			float lenSq = L.LengthSquared();
			if (lenSq < 0.0001f) return true; // Degenerate cross product (parallel edges)

			L /= std::sqrt(lenSq);

			float rA = a.extents.x * std::abs(a.axes[0].Dot(L))
			         + a.extents.y * std::abs(a.axes[1].Dot(L))
			         + a.extents.z * std::abs(a.axes[2].Dot(L));

			float rB = b.extents.x * std::abs(b.axes[0].Dot(L))
			         + b.extents.y * std::abs(b.axes[1].Dot(L))
			         + b.extents.z * std::abs(b.axes[2].Dot(L));

			float s = std::abs(D.Dot(L));
			float overlap = (rA + rB) - s;

			if (overlap <= 0.0f)
			{
				return false; // Separating axis found!
			}

			if (overlap * bias < minOverlap)
			{
				minOverlap = overlap * bias;
				bestAxis = L;
			}
			return true;
		};

		// 1. Box A face normals (3) - priority
		if (!testAxis(a.axes[0], 1.0f)) return false;
		if (!testAxis(a.axes[1], 1.0f)) return false;
		if (!testAxis(a.axes[2], 1.0f)) return false;

		// 2. Box B face normals (3) - priority
		if (!testAxis(b.axes[0], 1.0f)) return false;
		if (!testAxis(b.axes[1], 1.0f)) return false;
		if (!testAxis(b.axes[2], 1.0f)) return false;

		// 3. Edge cross products (3 x 3 = 9) - slight bias to prevent jittering on flat faces
		for (int i = 0; i < 3; ++i)
		{
			for (int j = 0; j < 3; ++j)
			{
				Vector3 axis = a.axes[i].Cross(b.axes[j]);
				if (!testAxis(axis, 1.05f)) return false;
			}
		}

		// Ensure normal points from A to B
		if (D.Dot(bestAxis) < 0.0f)
		{
			bestAxis = -bestAxis;
		}
		else if (std::abs(D.Dot(bestAxis)) < 0.00001f)
		{
			Vector3 diff = b.center - a.center;
			if (diff.LengthSquared() > 0.0001f)
			{
				diff.Normalize();
				if (diff.Dot(bestAxis) < 0.0f)
				{
					bestAxis = -bestAxis;
				}
			}
		}

		outNormal = bestAxis;
		outPenetration = minOverlap;
		return true;
	}
}
