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
	namespace
	{
		bool raycastSphere(const df::ColliderComponent& col, const df::TransformComponent& trans, const Vector3& origin,
			const Vector3& normalizedDir, float maxDist, float& outT, Vector3& outNormal)
		{
			Vector3 m = origin - trans.position;
			float radiusSq = col.radius * col.radius;
			if (m.LengthSquared() <= radiusSq)
			{
				outT = 0.0f;
				outNormal = -normalizedDir;
				return true;
			}

			float b = m.Dot(normalizedDir);
			float c = m.Dot(m) - radiusSq;

			if (c > 0.0f && b > 0.0f)
			{
				return false;
			}

			float discr = b * b - c;
			if (discr < 0.0f)
			{
				return false;
			}

			float t = -b - std::sqrt(discr);
			if (t < 0.0f)
			{
				t = 0.0f;
			}

			if (t <= maxDist)
			{
				outT = t;
				Vector3 hitPoint = origin + normalizedDir * t;
				outNormal = hitPoint - trans.position;
				if (outNormal.LengthSquared() > 1e-6f) outNormal.Normalize();
				else outNormal = -normalizedDir;
				return true;
			}
			return false;
		}

		bool raycastBox(const df::ColliderComponent& col, const df::TransformComponent& trans, const Vector3& origin,
			const Vector3& normalizedDir, float maxDist, float& outT, Vector3& outNormal)
		{
			Quaternion invRot;
			trans.rotation.Inverse(invRot);
			Vector3 localOrigin = Vector3::Transform(origin - trans.position, invRot);
			Vector3 localDir = Vector3::Transform(normalizedDir, invRot);

			Vector3 halfSize = col.size * 0.5f;

			if (std::abs(localOrigin.x) <= halfSize.x && std::abs(localOrigin.y) <= halfSize.y &&
				std::abs(localOrigin.z) <= halfSize.z)
			{
				outT = 0.0f;
				outNormal = -normalizedDir;
				return true;
			}

			Vector3 minPt = -halfSize;
			Vector3 maxPt = halfSize;

			float tmin = 0.0f;
			float tmax = maxDist;
			Vector3 hitNorm(0.0f, 1.0f, 0.0f);

			for (int i = 0; i < 3; ++i)
			{
				float origComp = (i == 0) ? localOrigin.x : (i == 1 ? localOrigin.y : localOrigin.z);
				float dirComp = (i == 0) ? localDir.x : (i == 1 ? localDir.y : localDir.z);
				float minComp = (i == 0) ? minPt.x : (i == 1 ? minPt.y : minPt.z);
				float maxComp = (i == 0) ? maxPt.x : (i == 1 ? maxPt.y : maxPt.z);

				if (std::abs(dirComp) < 0.00001f)
				{
					if (origComp < minComp || origComp > maxComp)
					{
						return false;
					}
				}
				else
				{
					float ood = 1.0f / dirComp;
					float t1 = (minComp - origComp) * ood;
					float t2 = (maxComp - origComp) * ood;
					Vector3 n1 = (i == 0) ? Vector3(-1, 0, 0) : (i == 1 ? Vector3(0, -1, 0) : Vector3(0, 0, -1));

					if (t1 > t2)
					{
						std::swap(t1, t2);
						n1 = -n1;
					}

					if (t1 > tmin)
					{
						tmin = t1;
						hitNorm = n1;
					}
					tmax = std::min(tmax, t2);

					if (tmin > tmax)
					{
						return false;
					}
				}
			}

			if (tmin <= maxDist)
			{
				outT = tmin;
				outNormal = Vector3::Transform(hitNorm, trans.rotation);
				outNormal.Normalize();
				return true;
			}
			return false;
		}

		// Ray against the capsule's cylinder part (|y| <= halfSeg) in capsule space; keeps the nearest hit.
		void raycastCapsuleCylinder(const Vector3& localOrigin, const Vector3& localDir, float r, float halfSeg,
			float& closestT, bool& foundHit, Vector3& hitLocalNormal)
		{
			float A = localDir.x * localDir.x + localDir.z * localDir.z;
			float B = 2.0f * (localOrigin.x * localDir.x + localOrigin.z * localDir.z);
			float C = localOrigin.x * localOrigin.x + localOrigin.z * localOrigin.z - r * r;

			if (A > 1e-7f)
			{
				float discr = B * B - 4.0f * A * C;
				if (discr >= 0.0f)
				{
					float sqrtDiscr = std::sqrt(discr);
					float t0 = (-B - sqrtDiscr) / (2.0f * A);
					float t1 = (-B + sqrtDiscr) / (2.0f * A);

					if (t0 >= 0.0f && t0 < closestT)
					{
						float y = localOrigin.y + t0 * localDir.y;
						if (y >= -halfSeg && y <= halfSeg)
						{
							closestT = t0;
							foundHit = true;
							hitLocalNormal =
								Vector3(localOrigin.x + t0 * localDir.x, 0.0f, localOrigin.z + t0 * localDir.z);
							hitLocalNormal.Normalize();
						}
					}
					if (!foundHit && t1 >= 0.0f && t1 < closestT)
					{
						float y = localOrigin.y + t1 * localDir.y;
						if (y >= -halfSeg && y <= halfSeg)
						{
							closestT = t1;
							foundHit = true;
							hitLocalNormal =
								Vector3(localOrigin.x + t1 * localDir.x, 0.0f, localOrigin.z + t1 * localDir.z);
							hitLocalNormal.Normalize();
						}
					}
				}
			}
		}

		bool raycastCapsule(const df::ColliderComponent& col, const df::TransformComponent& trans,
			const Vector3& origin, const Vector3& normalizedDir, float maxDist, float& outT, Vector3& outNormal)
		{
			Quaternion invRot;
			trans.rotation.Inverse(invRot);
			Vector3 localOrigin = Vector3::Transform(origin - trans.position, invRot);
			Vector3 localDir = Vector3::Transform(normalizedDir, invRot);

			float r = col.radius;
			float halfSeg = std::max(0.0f, col.height * 0.5f - r);

			// Check if local origin is inside capsule
			float clampedY = std::clamp(localOrigin.y, -halfSeg, halfSeg);
			Vector3 segPt(0.0f, clampedY, 0.0f);
			if ((localOrigin - segPt).LengthSquared() <= r * r)
			{
				outT = 0.0f;
				outNormal = -normalizedDir;
				return true;
			}

			float closestT = maxDist;
			bool foundHit = false;
			Vector3 hitLocalNormal(0.0f, 1.0f, 0.0f);

			if (halfSeg > 0.0f)
			{
				raycastCapsuleCylinder(localOrigin, localDir, r, halfSeg, closestT, foundHit, hitLocalNormal);
			}

			// 2. Top cap (sphere at (0, halfSeg, 0))
			Vector3 topCenter(0.0f, halfSeg, 0.0f);
			Vector3 mTop = localOrigin - topCenter;
			float bTop = mTop.Dot(localDir);
			float cTop = mTop.Dot(mTop) - r * r;
			float discrTop = bTop * bTop - cTop;
			if (discrTop >= 0.0f)
			{
				float tTop = -bTop - std::sqrt(discrTop);
				if (tTop >= 0.0f && tTop < closestT)
				{
					Vector3 pt = localOrigin + localDir * tTop;
					if (pt.y >= halfSeg - 1e-4f)
					{
						closestT = tTop;
						foundHit = true;
						hitLocalNormal = pt - topCenter;
						if (hitLocalNormal.LengthSquared() > 1e-6f) hitLocalNormal.Normalize();
						else hitLocalNormal = Vector3(0.0f, 1.0f, 0.0f);
					}
				}
			}

			// 3. Bottom cap (sphere at (0, -halfSeg, 0))
			Vector3 botCenter(0.0f, -halfSeg, 0.0f);
			Vector3 mBot = localOrigin - botCenter;
			float bBot = mBot.Dot(localDir);
			float cBot = mBot.Dot(mBot) - r * r;
			float discrBot = bBot * bBot - cBot;
			if (discrBot >= 0.0f)
			{
				float tBot = -bBot - std::sqrt(discrBot);
				if (tBot >= 0.0f && tBot < closestT)
				{
					Vector3 pt = localOrigin + localDir * tBot;
					if (pt.y <= -halfSeg + 1e-4f)
					{
						closestT = tBot;
						foundHit = true;
						hitLocalNormal = pt - botCenter;
						if (hitLocalNormal.LengthSquared() > 1e-6f) hitLocalNormal.Normalize();
						else hitLocalNormal = Vector3(0.0f, -1.0f, 0.0f);
					}
				}
			}

			if (foundHit && closestT <= maxDist)
			{
				outT = closestT;
				outNormal = Vector3::Transform(hitLocalNormal, trans.rotation);
				outNormal.Normalize();
				return true;
			}
			return false;
		}

		bool raycastMesh(const df::ColliderComponent& col, const df::TransformComponent& trans, const Vector3& origin,
			const Vector3& normalizedDir, float maxDist, float& outT, Vector3& outNormal)
		{
			if (!col.collisionMesh || !col.collisionMesh->bvh) return false;

			Matrix world = trans.getLocalMatrix();
			Matrix invWorld = world.Invert();

			Vector3 localOrigin = Vector3::Transform(origin, invWorld);
			Vector3 localDir = Vector3::TransformNormal(normalizedDir, invWorld);
			float localDirLen = localDir.Length();
			if (localDirLen < 1e-6f) return false;

			Vector3 normLocalDir = localDir / localDirLen;
			float localMaxDist = maxDist * localDirLen;

			float localT = 0.0f;
			Vector3 localNormal;
			uint32_t hitTri = 0;
			if (col.collisionMesh->bvh->raycast(localOrigin, normLocalDir, localMaxDist, localT, localNormal, hitTri))
			{
				outT = localT / localDirLen;
				Matrix invWorldTranspose = invWorld.Transpose();
				outNormal = Vector3::TransformNormal(localNormal, invWorldTranspose);
				outNormal.Normalize();
				return true;
			}
			return false;
		}
	}

	bool raycastCollider(const df::ColliderComponent& col, const df::TransformComponent& trans, const Vector3& origin,
		const Vector3& normalizedDir, float maxDist, float& outT, Vector3& outNormal)
	{
		switch (col.shape)
		{
			case df::ColliderShape::Sphere:
				return raycastSphere(col, trans, origin, normalizedDir, maxDist, outT, outNormal);
			case df::ColliderShape::Box:
				return raycastBox(col, trans, origin, normalizedDir, maxDist, outT, outNormal);
			case df::ColliderShape::Capsule:
				return raycastCapsule(col, trans, origin, normalizedDir, maxDist, outT, outNormal);
			case df::ColliderShape::TriangleMesh:
			case df::ColliderShape::ConvexMesh:
				return raycastMesh(col, trans, origin, normalizedDir, maxDist, outT, outNormal);
			default:
				return false;
		}
	}
}
