#include "Engine/Renderer/Passes/DDGIInternal.h"
#include "Engine/Renderer/Passes/DDGIBVHBuilder.h"
#include <algorithm>
#include <cmath>

namespace df::renderer::detail
{
	namespace
	{
		math::Vector3 mulMat(const math::Vector4& v, const math::Matrix& m)
		{
			return math::Vector3(v.x * m._11 + v.y * m._21 + v.z * m._31 + v.w * m._41,
				v.x * m._12 + v.y * m._22 + v.z * m._32 + v.w * m._42,
				v.x * m._13 + v.y * m._23 + v.z * m._33 + v.w * m._43);
		}

		math::Vector3 mulNormalInvT(const math::Vector3& nL, const math::Matrix& invM)
		{
			math::Vector3 nW(nL.x * invM._11 + nL.y * invM._12 + nL.z * invM._13,
				nL.x * invM._21 + nL.y * invM._22 + nL.z * invM._23,
				nL.x * invM._31 + nL.y * invM._32 + nL.z * invM._33);
			if (nW.LengthSquared() > 1e-8f) nW.Normalize();
			return nW;
		}

		constexpr uint32_t kNumDirs = 64u;
		constexpr float kBoxProbeMargin = 0.22f;

		// Closest hit along one ray. The normal faces the probe: back-face hits are flipped.
		struct RayHit
		{
			float t = 0.0f;
			bool hit = false;
			bool back = false;
			math::Vector3 normal{0.0f, 1.0f, 0.0f};
		};

		// What a probe sees over all kNumDirs rays.
		struct ProbeTrace
		{
			bool inside = false;
			uint32_t backfaces = 0;
			float closestBack = 1e9f;
			math::Vector3 backDir{0.0f, 1.0f, 0.0f};
			float closestFront = 1e9f;
			math::Vector3 frontN{0.0f, 1.0f, 0.0f};

			// A probe that sees mostly back faces is inside geometry.
			bool isEmbedded() const { return inside || backfaces * 4u > kNumDirs; }
		};

		struct ExpandedBoxAABB
		{
			math::Vector3 minPt;
			math::Vector3 maxPt;
		};

		// Unit box [-0.5, 0.5]^3 in primitive space.
		void intersectBox(const DDGIScenePrimitive& p, const math::Vector3& origL, const math::Vector3& dirL,
			RayHit& best, bool& inside)
		{
			if (std::abs(origL.x) < 0.495f && std::abs(origL.y) < 0.495f && std::abs(origL.z) < 0.495f)
			{
				inside = true;
			}
			math::Vector3 invD(std::abs(dirL.x) > 1e-6f ? (1.0f / dirL.x) : 1e8f,
				std::abs(dirL.y) > 1e-6f ? (1.0f / dirL.y) : 1e8f, std::abs(dirL.z) > 1e-6f ? (1.0f / dirL.z) : 1e8f);
			math::Vector3 t0((-0.5f - origL.x) * invD.x, (-0.5f - origL.y) * invD.y, (-0.5f - origL.z) * invD.z);
			math::Vector3 t1((0.5f - origL.x) * invD.x, (0.5f - origL.y) * invD.y, (0.5f - origL.z) * invD.z);
			float tEnter = std::max({std::min(t0.x, t1.x), std::min(t0.y, t1.y), std::min(t0.z, t1.z)});
			float tExit = std::min({std::max(t0.x, t1.x), std::max(t0.y, t1.y), std::max(t0.z, t1.z)});
			if (!(tEnter <= tExit && tExit > 0.001f)) return;

			bool isBack = (tEnter <= 0.001f);
			float tCand = isBack ? tExit : tEnter;
			if (!(tCand > 0.001f && tCand < best.t)) return;

			math::Vector3 hitL = origL + dirL * tCand;
			math::Vector3 nL(0.0f, 0.0f, 0.0f);
			if (std::abs(hitL.x) >= std::abs(hitL.y) && std::abs(hitL.x) >= std::abs(hitL.z))
				nL.x = hitL.x >= 0.0f ? 1.0f : -1.0f;
			else if (std::abs(hitL.y) >= std::abs(hitL.z)) nL.y = hitL.y >= 0.0f ? 1.0f : -1.0f;
			else nL.z = hitL.z >= 0.0f ? 1.0f : -1.0f;
			best.hit = true;
			best.back = isBack;
			best.t = tCand;
			best.normal = mulNormalInvT(nL, p.invWorldMatrix);
			if (isBack) best.normal = -best.normal;
		}

		// Sphere of radius 0.5 in primitive space.
		void intersectSphere(const DDGIScenePrimitive& p, const math::Vector3& origL, const math::Vector3& dirL,
			RayHit& best, bool& inside)
		{
			if (origL.LengthSquared() < 0.24f) inside = true;
			float a = dirL.LengthSquared();
			float b = 2.0f * origL.Dot(dirL);
			float c = origL.LengthSquared() - 0.25f;
			float disc = b * b - 4.0f * a * c;
			if (!(disc >= 0.0f && a > 1e-8f)) return;

			float sq = std::sqrt(disc);
			float tNear = (-b - sq) / (2.0f * a);
			float tFar = (-b + sq) / (2.0f * a);
			bool isBack = (tNear <= 0.001f);
			float tCand = isBack ? tFar : tNear;
			if (!(tCand > 0.001f && tCand < best.t)) return;

			math::Vector3 hitL = origL + dirL * tCand;
			hitL.Normalize();
			best.hit = true;
			best.back = isBack;
			best.t = tCand;
			best.normal = mulNormalInvT(hitL, p.invWorldMatrix);
			if (isBack) best.normal = -best.normal;
		}

		class ProbeRelocator
		{
		public:
			ProbeRelocator(float spacing, std::span<const DDGIScenePrimitive> primitives,
				const std::vector<DDGIBVHNode>& bvhNodes, const std::vector<DDGITriangle>& bvhTris)
				: m_spacing(spacing)
				, m_primitives(primitives)
				, m_bvhNodes(bvhNodes)
				, m_bvhTris(bvhTris)
				, m_hasBVH(!bvhNodes.empty() && !bvhTris.empty())
			{
				// Fibonacci sphere directions.
				for (uint32_t d = 0; d < kNumDirs; ++d)
				{
					float y = 1.0f - (static_cast<float>(d) + 0.5f) / static_cast<float>(kNumDirs) * 2.0f;
					float r = std::sqrt(std::max(0.0f, 1.0f - y * y));
					float phi = static_cast<float>(d) * 2.39996323f;
					m_rayDirs[d] = math::Vector3(std::cos(phi) * r, y, std::sin(phi) * r);
				}
				buildExpandedBoxes();
			}

			// Offset (xyz) and active flag (w) for the probe at basePos.
			math::Vector4 relocate(const math::Vector3& basePos) const
			{
				math::Vector3 offset(0.0f, 0.0f, 0.0f);
				float active = 1.0f;
				nudgeAwayFromSurfaces(basePos, offset, active);
				// Relocate out of any world-space box AABB expanded by 0.22m, or deactivate (w = 0)
				if (active > 0.5f) pushOutOfExpandedBoxes(basePos, offset, active);

				// Final verification after relocation attempts
				if (active > 0.5f)
				{
					const ProbeTrace tr = trace(basePos + offset);
					if (tr.isEmbedded() || findExpandedBoxIdx(basePos + offset) >= 0)
					{
						offset = math::Vector3(0.0f, 0.0f, 0.0f);
						active = 0.0f;
					}
				}
				return math::Vector4(offset.x, offset.y, offset.z, active);
			}

		private:
			ProbeTrace trace(const math::Vector3& pos) const
			{
				ProbeTrace out;
				for (uint32_t d = 0; d < kNumDirs; ++d)
				{
					const math::Vector3& rDir = m_rayDirs[d];
					const RayHit best = traceRay(pos, rDir, out.inside);
					if (!best.hit) continue;
					if (best.back)
					{
						++out.backfaces;
						if (best.t < out.closestBack)
						{
							out.closestBack = best.t;
							out.backDir = rDir;
						}
					}
					else if (best.t < out.closestFront)
					{
						out.closestFront = best.t;
						out.frontN = best.normal;
					}
				}
				return out;
			}

			RayHit traceRay(const math::Vector3& pos, const math::Vector3& rDir, bool& inside) const
			{
				RayHit best;
				best.t = m_spacing * 8.0f;
				if (m_hasBVH)
				{
					float bvhT = best.t;
					math::Vector3 bvhN(0.0f, 1.0f, 0.0f);
					bool bvhBack = false;
					if (traceDDGIBVHRay(m_bvhNodes, m_bvhTris, pos, rDir, best.t, bvhT, bvhN, bvhBack))
					{
						best.hit = true;
						best.t = bvhT;
						best.normal = bvhN;
						best.back = bvhBack;
					}
				}

				for (const DDGIScenePrimitive& p : m_primitives)
				{
					math::Vector3 origL = mulMat(math::Vector4(pos.x, pos.y, pos.z, 1.0f), p.invWorldMatrix);
					math::Vector3 dirL = mulMat(math::Vector4(rDir.x, rDir.y, rDir.z, 0.0f), p.invWorldMatrix);
					float shapeType = p.albedoShape.w;
					if (shapeType < 0.5f) intersectBox(p, origL, dirL, best, inside);
					else if (shapeType < 1.5f) intersectSphere(p, origL, dirL, best, inside);
				}
				return best;
			}

			bool isClear(const math::Vector3& pos) const { return !trace(pos).isEmbedded(); }

			// Up to three steps: walk out through the nearest back face when embedded, or step back from a front
			// face that is too close. Deactivates a probe that is embedded with no nearby exit.
			void nudgeAwayFromSurfaces(const math::Vector3& basePos, math::Vector3& offset, float& active) const
			{
				const float s = m_spacing;
				for (int iter = 0; iter < 3; ++iter)
				{
					const ProbeTrace tr = trace(basePos + offset);
					if (tr.isEmbedded())
					{
						if (!(tr.closestBack < 0.45f * s))
						{
							active = 0.0f;
							return;
						}
						math::Vector3 cand = offset + tr.backDir * (tr.closestBack + std::max(0.16f * s, 0.16f));
						if (cand.Length() > 0.48f * s)
						{
							cand.Normalize();
							cand *= (0.48f * s);
						}
						offset = cand;
					}
					else if (tr.closestFront < std::max(0.14f * s, 0.15f))
					{
						math::Vector3 cand = offset + tr.frontN * (std::max(0.16f * s, 0.16f) - tr.closestFront);
						if (cand.Length() > 0.45f * s)
						{
							cand.Normalize();
							cand *= (0.45f * s);
						}
						if (isClear(basePos + cand)) offset = cand;
						return;
					}
					else
					{
						return;
					}
				}
			}

			// Tries the six axis pushes out of the expanded box and keeps the shortest clear one.
			void pushOutOfExpandedBoxes(const math::Vector3& basePos, math::Vector3& offset, float& active) const
			{
				int ebIdx = findExpandedBoxIdx(basePos + offset);
				if (ebIdx < 0) return;

				const auto& eb = m_expandedBoxes[ebIdx];
				math::Vector3 cur = basePos + offset;
				const math::Vector3 pushCands[6] = {math::Vector3(eb.maxPt.x + 0.01f - cur.x, 0.0f, 0.0f),
					math::Vector3(eb.minPt.x - 0.01f - cur.x, 0.0f, 0.0f),
					math::Vector3(0.0f, eb.maxPt.y + 0.01f - cur.y, 0.0f),
					math::Vector3(0.0f, eb.minPt.y - 0.01f - cur.y, 0.0f),
					math::Vector3(0.0f, 0.0f, eb.maxPt.z + 0.01f - cur.z),
					math::Vector3(0.0f, 0.0f, eb.minPt.z - 0.01f - cur.z)};
				bool relocated = false;
				float bestLen = 1e9f;
				math::Vector3 bestOffset = offset;
				for (const auto& delta : pushCands)
				{
					math::Vector3 cand = offset + delta;
					float candLen = cand.Length();
					if (candLen > 0.48f * m_spacing || candLen >= bestLen) continue;
					if (findExpandedBoxIdx(basePos + cand) >= 0) continue;
					if (isClear(basePos + cand))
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
					offset = math::Vector3(0.0f, 0.0f, 0.0f);
					active = 0.0f;
				}
			}

			// World AABBs of the box primitives, grown by kBoxProbeMargin.
			void buildExpandedBoxes()
			{
				m_expandedBoxes.reserve(m_primitives.size());
				for (const DDGIScenePrimitive& p : m_primitives)
				{
					if (p.albedoShape.w >= 0.5f) continue; // Boxes only
					math::Vector3 bMin(1e9f, 1e9f, 1e9f);
					math::Vector3 bMax(-1e9f, -1e9f, -1e9f);
					for (int cz = -1; cz <= 1; cz += 2)
					{
						for (int cy = -1; cy <= 1; cy += 2)
						{
							for (int cx = -1; cx <= 1; cx += 2)
							{
								math::Vector3 w =
									mulMat(math::Vector4(cx * 0.5f, cy * 0.5f, cz * 0.5f, 1.0f), p.worldMatrix);
								bMin.x = std::min(bMin.x, w.x);
								bMin.y = std::min(bMin.y, w.y);
								bMin.z = std::min(bMin.z, w.z);
								bMax.x = std::max(bMax.x, w.x);
								bMax.y = std::max(bMax.y, w.y);
								bMax.z = std::max(bMax.z, w.z);
							}
						}
					}
					const math::Vector3 margin(kBoxProbeMargin, kBoxProbeMargin, kBoxProbeMargin);
					m_expandedBoxes.push_back({bMin - margin, bMax + margin});
				}
			}

			int findExpandedBoxIdx(const math::Vector3& pt) const
			{
				for (size_t bi = 0; bi < m_expandedBoxes.size(); ++bi)
				{
					const auto& eb = m_expandedBoxes[bi];
					if (pt.x > eb.minPt.x && pt.x < eb.maxPt.x && pt.y > eb.minPt.y && pt.y < eb.maxPt.y &&
						pt.z > eb.minPt.z && pt.z < eb.maxPt.z)
					{
						return static_cast<int>(bi);
					}
				}
				return -1;
			}

			float m_spacing;
			std::span<const DDGIScenePrimitive> m_primitives;
			const std::vector<DDGIBVHNode>& m_bvhNodes;
			const std::vector<DDGITriangle>& m_bvhTris;
			bool m_hasBVH;
			math::Vector3 m_rayDirs[kNumDirs];
			std::vector<ExpandedBoxAABB> m_expandedBoxes;
		};
	}

	std::vector<math::Vector4> computeDDGIProbeOffsets(const math::Vector3& origin, uint32_t countX, uint32_t countY,
		uint32_t countZ, float spacing, std::span<const DDGIScenePrimitive> primitives,
		const std::vector<DDGIBVHNode>& bvhNodes, const std::vector<DDGITriangle>& bvhTris, uint32_t maxProbes)
	{
		std::vector<math::Vector4> probeOffsets(maxProbes, math::Vector4(0.0f, 0.0f, 0.0f, 1.0f));
		const bool hasBVH = !bvhNodes.empty() && !bvhTris.empty();
		const uint32_t totalProbes = countX * countY * countZ;
		if ((primitives.empty() && !hasBVH) || totalProbes == 0)
		{
			return probeOffsets;
		}

		const ProbeRelocator relocator(spacing, primitives, bvhNodes, bvhTris);
		const uint32_t clampedCount = std::min(totalProbes, maxProbes);
		for (uint32_t probeIdx = 0; probeIdx < clampedCount; ++probeIdx)
		{
			uint32_t pz = probeIdx / (countX * countY);
			uint32_t rem = probeIdx % (countX * countY);
			uint32_t py = rem / countX;
			uint32_t px = rem % countX;
			math::Vector3 basePos =
				origin + math::Vector3((static_cast<float>(px) - static_cast<float>(countX) * 0.5f + 0.5f) * spacing,
							 (static_cast<float>(py) - static_cast<float>(countY) * 0.5f + 0.5f) * spacing,
							 (static_cast<float>(pz) - static_cast<float>(countZ) * 0.5f + 0.5f) * spacing);
			probeOffsets[probeIdx] = relocator.relocate(basePos);
		}
		return probeOffsets;
	}
}
