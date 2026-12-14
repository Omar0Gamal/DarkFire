#include "Engine/Network/NetworkPredictionAndReplication.h"
#include <algorithm>
#include <vector>
#include <utility>

namespace Core::Network
{
	std::vector<uint64_t> InterestManager::selectEntitiesForClient(
		const ClientInterestContext& client,
		const std::vector<EntityInterestData>& allEntities,
		size_t estimatedBytesPerEntity
	)
	{
		struct Candidate
		{
			uint64_t entityUuid = 0;
			float score = 0.0f;
		};

		std::vector<Candidate> candidates;
		candidates.reserve(allEntities.size());

		for (const auto& entity : allEntities)
		{
			float dist = (entity.position - client.clientObserverPos).Length();
			if (dist > client.maxRadius)
			{
				continue; // Outside client interest sphere
			}

			float distFactor = 1.0f - (dist / client.maxRadius);
			auto key = std::make_pair(client.clientId, entity.entityUuid);
			float age = m_accumulatorAges[key];

			float score = distFactor * entity.priorityWeight + age * 0.2f;
			candidates.push_back(Candidate{ entity.entityUuid, score });
		}

		std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
			return a.score > b.score;
		});

		size_t maxEntities = (estimatedBytesPerEntity > 0)
			? (client.maxBytesPerSnapshot / estimatedBytesPerEntity)
			: candidates.size();

		size_t selectCount = std::min(maxEntities, candidates.size());
		std::vector<uint64_t> selected;
		selected.reserve(selectCount);

		for (size_t i = 0; i < selectCount; ++i)
		{
			selected.push_back(candidates[i].entityUuid);
			auto key = std::make_pair(client.clientId, candidates[i].entityUuid);
			m_accumulatorAges[key] = 0.0f;
		}

		for (size_t i = selectCount; i < candidates.size(); ++i)
		{
			auto key = std::make_pair(client.clientId, candidates[i].entityUuid);
			m_accumulatorAges[key] += 1.0f;
		}

		return selected;
	}

	void InterestManager::reset()
	{
		m_accumulatorAges.clear();
	}
}
