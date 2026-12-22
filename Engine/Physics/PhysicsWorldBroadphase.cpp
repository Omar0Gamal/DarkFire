#include "Engine/Physics/PhysicsWorldInternal.h"
#include "Engine/Core/EngineContext.h"
#include <algorithm>
#include <cmath>
#include <memory_resource>
#include <unordered_map>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

namespace df::physics
{
	void PhysicsWorld::executeBroadphase(df::Scene& scene, std::pmr::vector<entt::entity>& outColliderEntities,
		std::pmr::vector<std::pair<size_t, size_t>>& outCandidatePairs)
	{
		auto& reg = scene.getRegistry();
		auto colView = reg.view<df::ColliderComponent, df::TransformComponent>();
		for (auto entity : colView)
		{
			outColliderEntities.push_back(entity);
		}
		std::sort(outColliderEntities.begin(), outColliderEntities.end(), [&](entt::entity a, entt::entity b)
			{ return getEntityCanonicalUUID(reg, a) < getEntityCanonicalUUID(reg, b); });

		size_t numColliders = outColliderEntities.size();
		if (numColliders == 0)
		{
			m_lastStepBroadphasePairs = 0;
			return;
		}

		auto* arenaResource = df::EngineContext::get().frameArena.resource();
		constexpr float cellSize = 4.0f;
		constexpr float invCellSize = 1.0f / cellSize;
		constexpr int kMaxSpan = 8;

		std::pmr::unordered_map<uint64_t, std::pmr::vector<size_t>> grid(arenaResource);

		// Colliders spanning more than kMaxSpan cells on any axis (large ground planes, level meshes) are not put in
		// the grid; they are tested against every collider by AABB below. Clamping them to the first kMaxSpan cells
		// would drop every contact beyond that region.
		struct ColliderBounds
		{
			Vector3 minPt;
			Vector3 maxPt;
			bool excluded = false;
		};
		std::pmr::vector<ColliderBounds> bounds(arenaResource);
		bounds.resize(numColliders);
		std::pmr::vector<size_t> oversized(arenaResource);

		for (size_t i = 0; i < numColliders; ++i)
		{
			auto ent = outColliderEntities[i];
			const auto& col = reg.get<df::ColliderComponent>(ent);
			const auto& trans = reg.get<df::TransformComponent>(ent);

			Vector3 minPt, maxPt;
			computeColliderWorldAABB(col, trans, minPt, maxPt);
			bounds[i] = {minPt, maxPt, false};

			// Checked in float before any cast to int (casting NaN or out-of-range values is UB).
			constexpr float kMaxCoord = 1.0e8f;
			auto isFinite = [](const Vector3& v)
			{ return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
			auto inRange = [](const Vector3& v)
			{ return std::abs(v.x) < kMaxCoord && std::abs(v.y) < kMaxCoord && std::abs(v.z) < kMaxCoord; };
			if (!isFinite(minPt) || !isFinite(maxPt))
			{
				// A NaN/inf transform cannot produce a meaningful contact and would spread NaN into every body it
				// touched: leave it out of pairing entirely.
				bounds[i].excluded = true;
				continue;
			}
			if (!inRange(minPt) || !inRange(maxPt))
			{
				oversized.push_back(i);
				continue;
			}

			int minX = static_cast<int>(std::floor(minPt.x * invCellSize));
			int minY = static_cast<int>(std::floor(minPt.y * invCellSize));
			int minZ = static_cast<int>(std::floor(minPt.z * invCellSize));
			int maxX = static_cast<int>(std::floor(maxPt.x * invCellSize));
			int maxY = static_cast<int>(std::floor(maxPt.y * invCellSize));
			int maxZ = static_cast<int>(std::floor(maxPt.z * invCellSize));

			if (maxX - minX >= kMaxSpan || maxY - minY >= kMaxSpan || maxZ - minZ >= kMaxSpan)
			{
				oversized.push_back(i);
				continue;
			}

			for (int z = minZ; z <= maxZ; ++z)
			{
				for (int y = minY; y <= maxY; ++y)
				{
					for (int x = minX; x <= maxX; ++x)
					{
						constexpr uint64_t p1 = 73856093ULL;
						constexpr uint64_t p2 = 19349663ULL;
						constexpr uint64_t p3 = 83492791ULL;
						uint64_t cellHash = (static_cast<uint64_t>(x) * p1) ^ (static_cast<uint64_t>(y) * p2) ^
											(static_cast<uint64_t>(z) * p3);
						grid[cellHash].push_back(i);
					}
				}
			}
		}

		// Collect unique candidate index pairs
		for (const auto& [cellHash, indices] : grid)
		{
			size_t count = indices.size();
			for (size_t a = 0; a < count; ++a)
			{
				for (size_t b = a + 1; b < count; ++b)
				{
					size_t idxA = indices[a];
					size_t idxB = indices[b];
					if (idxA > idxB) std::swap(idxA, idxB);
					else if (idxA == idxB) continue;
					outCandidatePairs.emplace_back(idxA, idxB);
				}
			}
		}
		auto overlaps = [&bounds](size_t a, size_t b)
		{
			const auto& A = bounds[a];
			const auto& B = bounds[b];
			return !(A.maxPt.x < B.minPt.x || B.maxPt.x < A.minPt.x || A.maxPt.y < B.minPt.y ||
					 B.maxPt.y < A.minPt.y || A.maxPt.z < B.minPt.z || B.maxPt.z < A.minPt.z);
		};
		for (size_t big : oversized)
		{
			for (size_t other = 0; other < numColliders; ++other)
			{
				if (other != big && !bounds[other].excluded && overlaps(big, other))
				{
					outCandidatePairs.emplace_back(std::min(big, other), std::max(big, other));
				}
			}
		}

		std::sort(outCandidatePairs.begin(), outCandidatePairs.end());
		outCandidatePairs.erase(std::unique(outCandidatePairs.begin(), outCandidatePairs.end()),
			outCandidatePairs.end());

		// Filter by collision layer matrix
		outCandidatePairs.erase(std::remove_if(outCandidatePairs.begin(), outCandidatePairs.end(),
									[&](const std::pair<size_t, size_t>& pair)
									{
										const auto& colA =
											reg.get<df::ColliderComponent>(outColliderEntities[pair.first]);
										const auto& colB =
											reg.get<df::ColliderComponent>(outColliderEntities[pair.second]);
										return !canCollide(colA.layer, colB.layer);
									}),
			outCandidatePairs.end());

		m_lastStepBroadphasePairs = static_cast<uint32_t>(outCandidatePairs.size());
	}
}
