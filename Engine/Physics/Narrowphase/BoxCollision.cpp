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

// Box-vs-capsule and oriented-box (OBB) collision tests.
namespace df::physics
{
	namespace
	{
		// Slab test of the segment p0 + u*t, t in [0, 1], against the box [-halfBox, halfBox].
		bool clipSegmentToBox(const Vector3& p0Local, const Vector3& uLocal, const Vector3& halfBox, float& tMinSlab,
			float& tMaxSlab)
		{
			tMinSlab = 0.0f;
			tMaxSlab = 1.0f;
			for (int i = 0; i < 3; ++i)
			{
				float p0Comp = (i == 0) ? p0Local.x : (i == 1 ? p0Local.y : p0Local.z);
				float uComp = (i == 0) ? uLocal.x : (i == 1 ? uLocal.y : uLocal.z);
				float hComp = (i == 0) ? halfBox.x : (i == 1 ? halfBox.y : halfBox.z);

				if (std::abs(uComp) < 1e-6f)
				{
					if (p0Comp < -hComp || p0Comp > hComp)
					{
						return false;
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
						return false;
					}
				}
			}
			return true;
		}

		// The box face nearest to a point inside it: its local normal, and the distance to it in minDist.
		Vector3 nearestBoxFace(const Vector3& localPt, const Vector3& halfBox, float& minDist)
		{
			float distPosX = halfBox.x - localPt.x;
			float distNegX = localPt.x - (-halfBox.x);
			float distPosY = halfBox.y - localPt.y;
			float distNegY = localPt.y - (-halfBox.y);
			float distPosZ = halfBox.z - localPt.z;
			float distNegZ = localPt.z - (-halfBox.z);

			minDist = distPosY;
			Vector3 localNorm = Vector3(0.0f, 1.0f, 0.0f);

			if (distPosX < minDist)
			{
				minDist = distPosX;
				localNorm = Vector3(1.0f, 0.0f, 0.0f);
			}
			if (distNegX < minDist)
			{
				minDist = distNegX;
				localNorm = Vector3(-1.0f, 0.0f, 0.0f);
			}
			if (distPosY < minDist)
			{
				minDist = distPosY;
				localNorm = Vector3(0.0f, 1.0f, 0.0f);
			}
			if (distNegY < minDist)
			{
				minDist = distNegY;
				localNorm = Vector3(0.0f, -1.0f, 0.0f);
			}
			if (distPosZ < minDist)
			{
				minDist = distPosZ;
				localNorm = Vector3(0.0f, 0.0f, 1.0f);
			}
			if (distNegZ < minDist)
			{
				minDist = distNegZ;
				localNorm = Vector3(0.0f, 0.0f, -1.0f);
			}
			return localNorm;
		}

		// Segment parameter closest to the box: golden-section search on the squared distance, then the endpoints.
		float closestSegmentParamToBox(const Vector3& p0Local, const Vector3& uLocal, const Vector3& halfBox)
		{
			auto distSqToAABB = [&](float tVal) -> float
			{
				Vector3 pt = p0Local + uLocal * tVal;
				Vector3 clamped(std::clamp(pt.x, -halfBox.x, halfBox.x), std::clamp(pt.y, -halfBox.y, halfBox.y),
					std::clamp(pt.z, -halfBox.z, halfBox.z));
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

			auto checkCandT = [&](float candT)
			{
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
			return bestT;
		}
	}

	bool testBoxCapsule(const df::ColliderComponent& colBox, const df::TransformComponent& transBox,
		const df::ColliderComponent& colCap, const df::TransformComponent& transCap, Vector3& outNormal,
		float& outPenetration)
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

		float tMinSlab = 0.0f;
		float tMaxSlab = 1.0f;
		if (clipSegmentToBox(p0Local, uLocal, halfBox, tMinSlab, tMaxSlab))
		{
			// Segment penetrates or touches the box: resolve along the closest exit face in local space
			float tInside = (tMinSlab + tMaxSlab) * 0.5f;
			Vector3 localPt = p0Local + uLocal * tInside;
			float minDist = 0.0f;
			Vector3 localNorm = nearestBoxFace(localPt, halfBox, minDist);

			outNormal = Vector3::Transform(localNorm, transBox.rotation);
			outPenetration = colCap.radius + minDist;
			return true;
		}

		// Segment is completely outside box: find closest point on segment to Box AABB
		float bestT = closestSegmentParamToBox(p0Local, uLocal, halfBox);
		Vector3 closestLocalPt = p0Local + uLocal * bestT;
		Vector3 localClamped = Vector3(std::clamp(closestLocalPt.x, -halfBox.x, halfBox.x),
			std::clamp(closestLocalPt.y, -halfBox.y, halfBox.y), std::clamp(closestLocalPt.z, -halfBox.z, halfBox.z));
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

	OBB makeOBB(const df::TransformComponent& trans, const df::ColliderComponent& col)
	{
		OBB obb{};
		obb.center = trans.position;
		obb.extents = col.size * 0.5f;
		obb.axes[0] = trans.getRight();
		obb.axes[1] = trans.getUp();
		obb.axes[2] = trans.getForward();
		return obb;
	}

	bool testOBBOBB(const OBB& a, const OBB& b, Vector3& outNormal, float& outPenetration)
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

			float rA = a.extents.x * std::abs(a.axes[0].Dot(L)) + a.extents.y * std::abs(a.axes[1].Dot(L)) +
					   a.extents.z * std::abs(a.axes[2].Dot(L));

			float rB = b.extents.x * std::abs(b.axes[0].Dot(L)) + b.extents.y * std::abs(b.axes[1].Dot(L)) +
					   b.extents.z * std::abs(b.axes[2].Dot(L));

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
