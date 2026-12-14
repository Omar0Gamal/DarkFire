#include "Engine/Core/Scene/WorldSectorStreamer.h"
#include <algorithm>
#include <cmath>

namespace Core
{
	WorldSectorStreamer::WorldSectorStreamer(
		float sectorSize,
		float loadRadius,
		float unloadRadius)
		: m_sectorSize(sectorSize)
		, m_loadRadius(loadRadius)
		, m_unloadRadius(unloadRadius)
	{
		m_config.sectorSize = sectorSize;
		m_config.loadRadius = loadRadius;
		m_config.hysteresisRatio = (loadRadius > 0.0f) ? ((unloadRadius - loadRadius) / loadRadius) : 0.20f;
		m_config.maxLoadsPerFrame = 8;
		m_config.maxUnloadsPerFrame = 8;
		m_sectors.reserve(256);
	}

	void WorldSectorStreamer::init(const WorldSectorStreamerConfig& config)
	{
		m_config = config;
		m_sectorSize = config.sectorSize;
		m_loadRadius = config.loadRadius;
		m_unloadRadius = config.loadRadius * (1.0f + config.hysteresisRatio);
		clear();
	}

	void WorldSectorStreamer::createGrid(int32_t minX, int32_t maxX, int32_t minZ, int32_t maxZ)
	{
		clear();
		for (int32_t z = minZ; z <= maxZ; ++z)
		{
			for (int32_t x = minX; x <= maxX; ++x)
			{
				WorldSectorDesc s{};
				s.coord = { x, z };
				s.center = Vector3(
					static_cast<float>(x) * m_sectorSize + (m_sectorSize * 0.5f),
					0.0f,
					static_cast<float>(z) * m_sectorSize + (m_sectorSize * 0.5f)
				);
				s.radius = m_sectorSize * 0.7071f;
				s.state = SectorState::Unloaded;
				s.entityCount = 64;
				s.meshInstanceCount = 128;
				s.memoryBytes = 256 * 1024;
				m_sectors.push_back(s);
			}
		}
	}

	void WorldSectorStreamer::registerSector(int32_t x, int32_t z, uint32_t entityCount, size_t memoryBytes)
	{
		int idx = findSectorIndex(x, z);
		if (idx >= 0)
		{
			m_sectors[static_cast<size_t>(idx)].entityCount = entityCount;
			m_sectors[static_cast<size_t>(idx)].memoryBytes = memoryBytes;
			return;
		}

		WorldSectorDesc desc{};
		desc.coord = SectorCoord{ x, z };
		desc.center = Vector3(
			static_cast<float>(x) * m_sectorSize + (m_sectorSize * 0.5f),
			0.0f,
			static_cast<float>(z) * m_sectorSize + (m_sectorSize * 0.5f)
		);
		desc.radius = m_sectorSize * 0.7071f;
		desc.entityCount = entityCount;
		desc.memoryBytes = memoryBytes;
		desc.state = SectorState::Unloaded;
		desc.loadProgress = 0.0f;
		m_sectors.push_back(desc);
	}

	void WorldSectorStreamer::registerSector(const WorldSectorDesc& sector)
	{
		int idx = findSectorIndex(sector.coord.x, sector.coord.z);
		if (idx >= 0)
		{
			m_sectors[static_cast<size_t>(idx)] = sector;
			return;
		}
		m_sectors.push_back(sector);
	}

	int WorldSectorStreamer::findSectorIndex(int32_t x, int32_t z) const noexcept
	{
		for (size_t i = 0; i < m_sectors.size(); ++i)
		{
			if (m_sectors[i].coord.x == x && m_sectors[i].coord.z == z)
			{
				return static_cast<int>(i);
			}
		}
		return -1;
	}

	bool WorldSectorStreamer::isSectorLoaded(int32_t x, int32_t z) const noexcept
	{
		int idx = findSectorIndex(x, z);
		return (idx >= 0) && (m_sectors[static_cast<size_t>(idx)].state == SectorState::Loaded);
	}

	SectorState WorldSectorStreamer::getSectorState(int32_t x, int32_t z) const noexcept
	{
		int idx = findSectorIndex(x, z);
		return (idx >= 0) ? m_sectors[static_cast<size_t>(idx)].state : SectorState::Unloaded;
	}

	uint32_t WorldSectorStreamer::getLoadedSectorCount() const noexcept
	{
		return m_loadedCount;
	}

	size_t WorldSectorStreamer::getPendingLoadCount() const noexcept
	{
		size_t count = 0;
		for (const auto& s : m_sectors)
		{
			if (s.state == SectorState::PendingLoad) ++count;
		}
		return count;
	}

	size_t WorldSectorStreamer::getPendingUnloadCount() const noexcept
	{
		size_t count = 0;
		for (const auto& s : m_sectors)
		{
			if (s.state == SectorState::PendingUnload) ++count;
		}
		return count;
	}

	uint32_t WorldSectorStreamer::getTotalSectorCount() const noexcept
	{
		return static_cast<uint32_t>(m_sectors.size());
	}

	size_t WorldSectorStreamer::getActiveStreamedBytes() const noexcept
	{
		return m_activeStreamedBytes;
	}

	void WorldSectorStreamer::clear() noexcept
	{
		m_sectors.clear();
		m_sectors.reserve(256);
		m_activeStreamedBytes = 0;
		m_loadedCount = 0;
	}

	void WorldSectorStreamer::update(
		const Vector3& cameraPosition,
		const Vector3& cameraVelocity,
		float dt) noexcept
	{
		// Velocity lookahead to prioritize loading in movement direction
		const Vector3 predictedPos = cameraPosition + cameraVelocity * std::clamp(dt, 0.0f, 0.5f);
		const float loadDist = m_loadRadius;
		const float unloadDist = m_unloadRadius;

		// 1. Distance evaluation & state transition requests
		for (auto& s : m_sectors)
		{
			s.distanceToCamera = Vector3::Distance(s.center, predictedPos);

			if (s.state == SectorState::Unloaded || s.state == SectorState::PendingUnload)
			{
				if (s.distanceToCamera <= loadDist)
				{
					s.state = SectorState::PendingLoad;
				}
			}
			else if (s.state == SectorState::Loaded || s.state == SectorState::PendingLoad)
			{
				if (s.distanceToCamera > unloadDist)
				{
					s.state = SectorState::PendingUnload;
				}
			}
		}

		// 2. Process budgeted loads
		uint32_t loadsRemaining = m_config.maxLoadsPerFrame > 0 ? m_config.maxLoadsPerFrame : 8;
		for (auto& s : m_sectors)
		{
			if (loadsRemaining == 0) break;
			if (s.state == SectorState::PendingLoad)
			{
				s.state = SectorState::Loaded;
				s.loadProgress = 1.0f;
				--loadsRemaining;
			}
		}

		// 3. Process budgeted unloads
		uint32_t unloadsRemaining = m_config.maxUnloadsPerFrame > 0 ? m_config.maxUnloadsPerFrame : 8;
		for (auto& s : m_sectors)
		{
			if (unloadsRemaining == 0) break;
			if (s.state == SectorState::PendingUnload)
			{
				s.state = SectorState::Unloaded;
				s.loadProgress = 0.0f;
				--unloadsRemaining;
			}
		}

		// 4. Update resident metrics
		uint32_t loaded = 0;
		size_t activeBytes = 0;
		for (const auto& s : m_sectors)
		{
			if (s.state == SectorState::Loaded)
			{
				++loaded;
				activeBytes += s.memoryBytes;
			}
		}

		m_loadedCount = loaded;
		m_activeStreamedBytes = activeBytes;
	}
}
