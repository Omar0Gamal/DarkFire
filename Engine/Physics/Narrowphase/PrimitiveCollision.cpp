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
	bool TestSphereSphere(const Core::ColliderComponent& colA, const Core::TransformComponent& transA,
		const Core::ColliderComponent& colB, const Core::TransformComponent& transB, Vector3& outNormal,
		float& outPenetration)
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

	bool TestBoxSphere(const Core::ColliderComponent& colBox, const Core::TransformComponent& transBox,
		const Core::ColliderComponent& colSphere, const Core::TransformComponent& transSphere, Vector3& outNormal,
		float& outPenetration)
	{
		Vector3 halfBox = colBox.size * 0.5f;
		Quaternion invRotBox;
		transBox.rotation.Inverse(invRotBox);
		Vector3 localSpherePos = Vector3::Transform(transSphere.position - transBox.position, invRotBox);

		Vector3 localClamped = Vector3(std::clamp(localSpherePos.x, -halfBox.x, halfBox.x),
			std::clamp(localSpherePos.y, -halfBox.y, halfBox.y), std::clamp(localSpherePos.z, -halfBox.z, halfBox.z));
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

			outNormal = Vector3::Transform(localNorm, transBox.rotation);
			outPenetration = colSphere.radius + minDist;
			return true;
		}
	}

	bool TestCapsuleSphere(const Core::ColliderComponent& colCap, const Core::TransformComponent& transCap,
		const Core::ColliderComponent& colSphere, const Core::TransformComponent& transSphere, Vector3& outNormal,
		float& outPenetration)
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

	void ClosestPtSegmentSegment(const Vector3& p0, const Vector3& p1, const Vector3& q0, const Vector3& q1, float& s,
		float& t, Vector3& c1, Vector3& c2)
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

		if (a < 1e-6f && c < 1e-6f)
		{
			s = 0.0f;
			t = 0.0f;
		}
		else if (a < 1e-6f)
		{
			s = 0.0f;
			t = std::clamp(e / c, 0.0f, 1.0f);
		}
		else if (c < 1e-6f)
		{
			t = 0.0f;
			s = std::clamp(-d / a, 0.0f, 1.0f);
		}
		else
		{
			float denom = a * c - b * b;
			if (denom < 1e-6f)
			{
				s = 0.0f;
				t = std::clamp(e / c, 0.0f, 1.0f);
			}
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

	bool TestCapsuleCapsule(const Core::ColliderComponent& colA, const Core::TransformComponent& transA,
		const Core::ColliderComponent& colB, const Core::TransformComponent& transB, Vector3& outNormal,
		float& outPenetration)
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
}
