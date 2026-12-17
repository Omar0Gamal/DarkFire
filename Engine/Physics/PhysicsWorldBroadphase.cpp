#include "Engine/Physics/PhysicsWorldInternal.h"
#include "Engine/Runtime/EngineContext.h"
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

namespace Physics
{
	void PhysicsWorld::executeBroadphase(Core::Scene& scene, std::pmr::vector<entt::entity>& outColliderEntities,
		std::pmr::vector<std::pair<size_t, size_t>>& outCandidatePairs)
	{
		auto& reg = scene.getRegistry();
		auto colView = reg.view<Core::ColliderComponent, Core::TransformComponent>();
		for (auto entity : colView)
		{
			outColliderEntities.push_back(entity);
		}
		std::sort(outColliderEntities.begin(), outColliderEntities.end(), [&](entt::entity a, entt::entity b)
			{ return GetEntityCanonicalUUID(reg, a) < GetEntityCanonicalUUID(reg, b); });

		size_t numColliders = outColliderEntities.size();
		if (numColliders == 0)
		{
			m_lastStepBroadphasePairs = 0;
			return;
		}

		auto* arenaResource = Core::EngineContext::Get().frameArena.resource();
		constexpr float cellSize = 4.0f;
		constexpr float invCellSize = 1.0f / cellSize;
		constexpr int kMaxSpan = 8;

		std::pmr::unordered_map<uint64_t, std::pmr::vector<size_t>> grid(arenaResource);

		for (size_t i = 0; i < numColliders; ++i)
		{
			auto ent = outColliderEntities[i];
			const auto& col = reg.get<Core::ColliderComponent>(ent);
			const auto& trans = reg.get<Core::TransformComponent>(ent);

			Vector3 minPt, maxPt;
			ComputeColliderWorldAABB(col, trans, minPt, maxPt);

			int minX = static_cast<int>(std::floor(minPt.x * invCellSize));
			int minY = static_cast<int>(std::floor(minPt.y * invCellSize));
			int minZ = static_cast<int>(std::floor(minPt.z * invCellSize));
			int maxX = static_cast<int>(std::floor(maxPt.x * invCellSize));
			int maxY = static_cast<int>(std::floor(maxPt.y * invCellSize));
			int maxZ = static_cast<int>(std::floor(maxPt.z * invCellSize));

			maxX = std::min(maxX, minX + kMaxSpan - 1);
			maxY = std::min(maxY, minY + kMaxSpan - 1);
			maxZ = std::min(maxZ, minZ + kMaxSpan - 1);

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
		std::sort(outCandidatePairs.begin(), outCandidatePairs.end());
		outCandidatePairs.erase(std::unique(outCandidatePairs.begin(), outCandidatePairs.end()),
			outCandidatePairs.end());

		// Filter by collision layer matrix
		outCandidatePairs.erase(std::remove_if(outCandidatePairs.begin(), outCandidatePairs.end(),
									[&](const std::pair<size_t, size_t>& pair)
									{
										const auto& colA =
											reg.get<Core::ColliderComponent>(outColliderEntities[pair.first]);
										const auto& colB =
											reg.get<Core::ColliderComponent>(outColliderEntities[pair.second]);
										return !canCollide(colA.layer, colB.layer);
									}),
			outCandidatePairs.end());

		m_lastStepBroadphasePairs = static_cast<uint32_t>(outCandidatePairs.size());
	}
}
