#include "Engine/Renderer/Passes/DDGIInternal.h"
#include "Engine/Renderer/Passes/DDGIBVHBuilder.h"
#include <algorithm>
#include <cmath>

namespace Core::Renderer::Detail
{
	namespace
	{
		Math::Vector3 mulMat(const Math::Vector4& v, const Math::Matrix& m)
		{
			return Math::Vector3(v.x * m._11 + v.y * m._21 + v.z * m._31 + v.w * m._41,
				v.x * m._12 + v.y * m._22 + v.z * m._32 + v.w * m._42,
				v.x * m._13 + v.y * m._23 + v.z * m._33 + v.w * m._43);
		}

		Math::Vector3 mulNormalInvT(const Math::Vector3& nL, const Math::Matrix& invM)
		{
			Math::Vector3 nW(nL.x * invM._11 + nL.y * invM._12 + nL.z * invM._13,
				nL.x * invM._21 + nL.y * invM._22 + nL.z * invM._23,
				nL.x * invM._31 + nL.y * invM._32 + nL.z * invM._33);
			if (nW.LengthSquared() > 1e-8f) nW.Normalize();
			return nW;
		}
	}

	std::vector<Math::Vector4> ComputeDDGIProbeOffsets(const Math::Vector3& origin, uint32_t countX, uint32_t countY,
		uint32_t countZ, float spacing, std::span<const DDGIScenePrimitive> primitives,
		const std::vector<DDGIBVHNode>& bvhNodes, const std::vector<DDGITriangle>& bvhTris, uint32_t maxProbes)
	{
		std::vector<Math::Vector4> probeOffsets(maxProbes, Math::Vector4(0.0f, 0.0f, 0.0f, 1.0f));
		const uint32_t primCount = static_cast<uint32_t>(primitives.size());
		const bool hasBVH = !bvhNodes.empty() && !bvhTris.empty();
		const uint32_t totalProbes = countX * countY * countZ;
		if ((primCount == 0 && !hasBVH) || totalProbes == 0)
		{
			return probeOffsets;
		}

		constexpr uint32_t kNumDirs = 64u;
		Math::Vector3 rayDirs[kNumDirs];
		for (uint32_t d = 0; d < kNumDirs; ++d)
		{
			float y = 1.0f - (static_cast<float>(d) + 0.5f) / static_cast<float>(kNumDirs) * 2.0f;
			float r = std::sqrt(std::max(0.0f, 1.0f - y * y));
			float phi = static_cast<float>(d) * 2.39996323f;
			rayDirs[d] = Math::Vector3(std::cos(phi) * r, y, std::sin(phi) * r);
		}

		auto traceProbe = [&](const Math::Vector3& pos, bool& outInside, uint32_t& outBackfaces, float& outClosestBack,
							  Math::Vector3& outBackDir, float& outClosestFront, Math::Vector3& outFrontN)
		{
			outInside = false;
			outBackfaces = 0;
			outClosestBack = 1e9f;
			outBackDir = Math::Vector3(0.0f, 1.0f, 0.0f);
			outClosestFront = 1e9f;
			outFrontN = Math::Vector3(0.0f, 1.0f, 0.0f);

			for (uint32_t d = 0; d < kNumDirs; ++d)
			{
				const Math::Vector3& rDir = rayDirs[d];
				float bestT = spacing * 8.0f;
				bool bestHit = false;
				bool bestBack = false;
				Math::Vector3 bestN(0.0f, 1.0f, 0.0f);

				if (hasBVH)
				{
					float bvhT = bestT;
					Math::Vector3 bvhN(0.0f, 1.0f, 0.0f);
					bool bvhBack = false;
					if (TraceDDGIBVHRay(bvhNodes, bvhTris, pos, rDir, bestT, bvhT, bvhN, bvhBack))
					{
						bestHit = true;
						bestT = bvhT;
						bestN = bvhN;
						bestBack = bvhBack;
					}
				}

				for (uint32_t i = 0; i < primCount; ++i)
				{
					const DDGIScenePrimitive& p = primitives[i];
					Math::Vector3 origL = mulMat(Math::Vector4(pos.x, pos.y, pos.z, 1.0f), p.invWorldMatrix);
					Math::Vector3 dirL = mulMat(Math::Vector4(rDir.x, rDir.y, rDir.z, 0.0f), p.invWorldMatrix);
					float shapeType = p.albedoShape.w;

					if (shapeType < 0.5f) // Box [-0.5, 0.5]^3
					{
						if (std::abs(origL.x) < 0.495f && std::abs(origL.y) < 0.495f && std::abs(origL.z) < 0.495f)
						{
							outInside = true;
						}
						Math::Vector3 invD(std::abs(dirL.x) > 1e-6f ? (1.0f / dirL.x) : 1e8f,
							std::abs(dirL.y) > 1e-6f ? (1.0f / dirL.y) : 1e8f,
							std::abs(dirL.z) > 1e-6f ? (1.0f / dirL.z) : 1e8f);
						Math::Vector3 t0((-0.5f - origL.x) * invD.x, (-0.5f - origL.y) * invD.y,
							(-0.5f - origL.z) * invD.z);
						Math::Vector3 t1((0.5f - origL.x) * invD.x, (0.5f - origL.y) * invD.y,
							(0.5f - origL.z) * invD.z);
						float tEnter = std::max({std::min(t0.x, t1.x), std::min(t0.y, t1.y), std::min(t0.z, t1.z)});
						float tExit = std::min({std::max(t0.x, t1.x), std::max(t0.y, t1.y), std::max(t0.z, t1.z)});
						if (tEnter <= tExit && tExit > 0.001f)
						{
							bool isBack = (tEnter <= 0.001f);
							float tCand = isBack ? tExit : tEnter;
							if (tCand > 0.001f && tCand < bestT)
							{
								Math::Vector3 hitL = origL + dirL * tCand;
								Math::Vector3 nL(0.0f, 0.0f, 0.0f);
								if (std::abs(hitL.x) >= std::abs(hitL.y) && std::abs(hitL.x) >= std::abs(hitL.z))
									nL.x = hitL.x >= 0.0f ? 1.0f : -1.0f;
								else if (std::abs(hitL.y) >= std::abs(hitL.z)) nL.y = hitL.y >= 0.0f ? 1.0f : -1.0f;
								else nL.z = hitL.z >= 0.0f ? 1.0f : -1.0f;
								bestHit = true;
								bestBack = isBack;
								bestT = tCand;
								bestN = mulNormalInvT(nL, p.invWorldMatrix);
								if (isBack) bestN = -bestN;
							}
						}
					}
					else if (shapeType < 1.5f) // Sphere r=0.5
					{
						if (origL.LengthSquared() < 0.24f) outInside = true;
						float a = dirL.LengthSquared();
						float b = 2.0f * origL.Dot(dirL);
						float c = origL.LengthSquared() - 0.25f;
						float disc = b * b - 4.0f * a * c;
						if (disc >= 0.0f && a > 1e-8f)
						{
							float sq = std::sqrt(disc);
							float tNear = (-b - sq) / (2.0f * a);
							float tFar = (-b + sq) / (2.0f * a);
							bool isBack = (tNear <= 0.001f);
							float tCand = isBack ? tFar : tNear;
							if (tCand > 0.001f && tCand < bestT)
							{
								Math::Vector3 hitL = origL + dirL * tCand;
								hitL.Normalize();
								bestHit = true;
								bestBack = isBack;
								bestT = tCand;
								bestN = mulNormalInvT(hitL, p.invWorldMatrix);
								if (isBack) bestN = -bestN;
							}
						}
					}
				}

				if (bestHit)
				{
					if (bestBack)
					{
						++outBackfaces;
						if (bestT < outClosestBack)
						{
							outClosestBack = bestT;
							outBackDir = rDir;
						}
					}
					else if (bestT < outClosestFront)
					{
						outClosestFront = bestT;
						outFrontN = bestN;
					}
				}
			}
		};

		struct ExpandedBoxAABB
		{
			Math::Vector3 minPt;
			Math::Vector3 maxPt;
		};
		std::vector<ExpandedBoxAABB> expandedBoxes;
		constexpr float kBoxProbeMargin = 0.22f;
		expandedBoxes.reserve(primCount);
		for (uint32_t i = 0; i < primCount; ++i)
		{
			const DDGIScenePrimitive& p = primitives[i];
			if (p.albedoShape.w >= 0.5f) continue; // Boxes only
			Math::Vector3 bMin(1e9f, 1e9f, 1e9f);
			Math::Vector3 bMax(-1e9f, -1e9f, -1e9f);
			for (int cz = -1; cz <= 1; cz += 2)
			{
				for (int cy = -1; cy <= 1; cy += 2)
				{
					for (int cx = -1; cx <= 1; cx += 2)
					{
						Math::Vector3 w = mulMat(Math::Vector4(cx * 0.5f, cy * 0.5f, cz * 0.5f, 1.0f), p.worldMatrix);
						bMin.x = std::min(bMin.x, w.x);
						bMin.y = std::min(bMin.y, w.y);
						bMin.z = std::min(bMin.z, w.z);
						bMax.x = std::max(bMax.x, w.x);
						bMax.y = std::max(bMax.y, w.y);
						bMax.z = std::max(bMax.z, w.z);
					}
				}
			}
			expandedBoxes.push_back(
				{Math::Vector3(bMin.x - kBoxProbeMargin, bMin.y - kBoxProbeMargin, bMin.z - kBoxProbeMargin),
					Math::Vector3(bMax.x + kBoxProbeMargin, bMax.y + kBoxProbeMargin, bMax.z + kBoxProbeMargin)});
		}

		auto findExpandedBoxIdx = [&](const Math::Vector3& pt) -> int
		{
			for (size_t bi = 0; bi < expandedBoxes.size(); ++bi)
			{
				const auto& eb = expandedBoxes[bi];
				if (pt.x > eb.minPt.x && pt.x < eb.maxPt.x && pt.y > eb.minPt.y && pt.y < eb.maxPt.y &&
					pt.z > eb.minPt.z && pt.z < eb.maxPt.z)
				{
					return static_cast<int>(bi);
				}
			}
			return -1;
		};

		const uint32_t clampedCount = std::min(totalProbes, maxProbes);
		for (uint32_t probeIdx = 0; probeIdx < clampedCount; ++probeIdx)
		{
			uint32_t pz = probeIdx / (countX * countY);
			uint32_t rem = probeIdx % (countX * countY);
			uint32_t py = rem / countX;
			uint32_t px = rem % countX;
			Math::Vector3 basePos =
				origin + Math::Vector3((static_cast<float>(px) - static_cast<float>(countX) * 0.5f + 0.5f) * spacing,
							 (static_cast<float>(py) - static_cast<float>(countY) * 0.5f + 0.5f) * spacing,
							 (static_cast<float>(pz) - static_cast<float>(countZ) * 0.5f + 0.5f) * spacing);

			Math::Vector3 offset(0.0f, 0.0f, 0.0f);
			float active = 1.0f;

			for (int iter = 0; iter < 3; ++iter)
			{
				bool inside = false;
				uint32_t backfaces = 0;
				float closestBack = 1e9f, closestFront = 1e9f;
				Math::Vector3 backDir, frontN;
				traceProbe(basePos + offset, inside, backfaces, closestBack, backDir, closestFront, frontN);

				if (inside || backfaces * 4u > kNumDirs)
				{
					if (closestBack < 0.45f * spacing)
					{
						Math::Vector3 cand = offset + backDir * (closestBack + std::max(0.16f * spacing, 0.16f));
						if (cand.Length() > 0.48f * spacing)
						{
							cand.Normalize();
							cand *= (0.48f * spacing);
						}
						offset = cand;
					}
					else
					{
						active = 0.0f;
						break;
					}
				}
				else if (closestFront < std::max(0.14f * spacing, 0.15f))
				{
					Math::Vector3 cand = offset + frontN * (std::max(0.16f * spacing, 0.16f) - closestFront);
					if (cand.Length() > 0.45f * spacing)
					{
						cand.Normalize();
						cand *= (0.45f * spacing);
					}
					bool cInside = false;
					uint32_t cBack = 0;
					float cB = 1e9f, cF = 1e9f;
					Math::Vector3 cBD, cFN;
					traceProbe(basePos + cand, cInside, cBack, cB, cBD, cF, cFN);
					if (!cInside && cBack * 4u <= kNumDirs)
					{
						offset = cand;
					}
					break;
				}
				else
				{
					break;
				}
			}

			// Relocate out of any world-space box AABB expanded by 0.22m, or deactivate (w = 0)
			if (active > 0.5f)
			{
				int ebIdx = findExpandedBoxIdx(basePos + offset);
				if (ebIdx >= 0)
				{
					const auto& eb = expandedBoxes[ebIdx];
					Math::Vector3 cur = basePos + offset;
					const Math::Vector3 pushCands[6] = {Math::Vector3(eb.maxPt.x + 0.01f - cur.x, 0.0f, 0.0f),
						Math::Vector3(eb.minPt.x - 0.01f - cur.x, 0.0f, 0.0f),
						Math::Vector3(0.0f, eb.maxPt.y + 0.01f - cur.y, 0.0f),
						Math::Vector3(0.0f, eb.minPt.y - 0.01f - cur.y, 0.0f),
						Math::Vector3(0.0f, 0.0f, eb.maxPt.z + 0.01f - cur.z),
						Math::Vector3(0.0f, 0.0f, eb.minPt.z - 0.01f - cur.z)};
					bool relocated = false;
					float bestLen = 1e9f;
					Math::Vector3 bestOffset = offset;
					for (const auto& delta : pushCands)
					{
						Math::Vector3 cand = offset + delta;
						float candLen = cand.Length();
						if (candLen > 0.48f * spacing || candLen >= bestLen) continue;
						if (findExpandedBoxIdx(basePos + cand) >= 0) continue;
						bool cInside = false;
						uint32_t cBack = 0;
						float cB = 1e9f, cF = 1e9f;
						Math::Vector3 cBD, cFN;
						traceProbe(basePos + cand, cInside, cBack, cB, cBD, cF, cFN);
						if (!cInside && cBack * 4u <= kNumDirs)
						{
							relocated = true;
							bestLen = candLen;
							bestOffset = cand;
						}
					}
					if (relocated)
					{
						offset = bestOffset;
					}
					else
					{
						offset = Math::Vector3(0.0f, 0.0f, 0.0f);
						active = 0.0f;
					}
				}
			}

			// Final verification after relocation attempts
			if (active > 0.5f)
			{
				bool inside = false;
				uint32_t backfaces = 0;
				float closestBack = 1e9f, closestFront = 1e9f;
				Math::Vector3 backDir, frontN;
				traceProbe(basePos + offset, inside, backfaces, closestBack, backDir, closestFront, frontN);
				if (inside || backfaces * 4u > kNumDirs || findExpandedBoxIdx(basePos + offset) >= 0)
				{
					offset = Math::Vector3(0.0f, 0.0f, 0.0f);
					active = 0.0f;
				}
			}

			probeOffsets[probeIdx] = Math::Vector4(offset.x, offset.y, offset.z, active);
		}

		return probeOffsets;
	}
}
