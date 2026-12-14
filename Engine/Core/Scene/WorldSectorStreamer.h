#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include <cstdint>
#include <vector>

namespace Core
{
	struct SectorCoord
	{
		int32_t x = 0;
		int32_t z = 0;

		constexpr bool operator==(const SectorCoord& other) const noexcept
		{
			return x == other.x && z == other.z;
		}

		constexpr bool operator!=(const SectorCoord& other) const noexcept
		{
			return !(*this == other);
		}
	};

	enum class SectorState : uint8_t
	{
		Unloaded = 0,
		Loading = 1,
		PendingLoad = 1,
		Loaded = 2,
		Resident = 2,
		PendingUnload = 3
	};
	using SectorStreamingState = SectorState;

	struct WorldSectorDesc
	{
		SectorCoord coord{};
		Vector3 center = Vector3::Zero;
		float radius = 45.0f;
		SectorState state = SectorState::Unloaded;
		float distanceToCamera = 0.0f;
		uint32_t priority = 0;
		uint32_t entityCount = 64;
		uint32_t meshInstanceCount = 128;
		union
		{
			size_t memoryBytes = 256 * 1024;
			size_t residentBytes;
		};
		float loadProgress = 0.0f;
	};
	using WorldSector = WorldSectorDesc;

	struct WorldSectorStreamerConfig
	{
		float sectorSize = 64.0f;
		float loadRadius = 128.0f;
		float hysteresisRatio = 0.20f;
		uint32_t maxLoadsPerFrame = 4;
		uint32_t maxUnloadsPerFrame = 4;
	};

	class DF_API WorldSectorStreamer
	{
	public:
		explicit WorldSectorStreamer(
			float sectorSize = 128.0f,
			float loadRadius = 256.0f,
			float unloadRadius = 320.0f);
		~WorldSectorStreamer() = default;

		void init(const WorldSectorStreamerConfig& config);
		void createGrid(int32_t minX, int32_t maxX, int32_t minZ, int32_t maxZ);

		void update(const Vector3& cameraPosition, const Vector3& cameraVelocity, float dt) noexcept;
		void update(const Vector3& cameraPosition, float dt) noexcept
		{
			update(cameraPosition, Vector3::Zero, dt);
		}

		void registerSector(int32_t x, int32_t z, uint32_t entityCount, size_t memoryBytes);
		void registerSector(const WorldSectorDesc& sector);

		[[nodiscard]] bool isSectorLoaded(int32_t x, int32_t z) const noexcept;
		[[nodiscard]] SectorState getSectorState(int32_t x, int32_t z) const noexcept;

		[[nodiscard]] uint32_t getLoadedSectorCount() const noexcept;
		[[nodiscard]] size_t getResidentCount() const noexcept { return getLoadedSectorCount(); }
		[[nodiscard]] size_t getPendingLoadCount() const noexcept;
		[[nodiscard]] size_t getPendingUnloadCount() const noexcept;
		[[nodiscard]] uint32_t getTotalSectorCount() const noexcept;
		[[nodiscard]] size_t getActiveStreamedBytes() const noexcept;
		[[nodiscard]] size_t getTotalResidentBytes() const noexcept { return getActiveStreamedBytes(); }

		void setSectorSize(float size) noexcept { m_sectorSize = size; m_config.sectorSize = size; }
		[[nodiscard]] float getSectorSize() const noexcept { return m_sectorSize; }

		void setLoadRadius(float radius) noexcept { m_loadRadius = radius; m_config.loadRadius = radius; }
		[[nodiscard]] float getLoadRadius() const noexcept { return m_loadRadius; }

		void setUnloadRadius(float radius) noexcept { m_unloadRadius = radius; }
		[[nodiscard]] float getUnloadRadius() const noexcept { return m_unloadRadius; }

		[[nodiscard]] const WorldSectorStreamerConfig& getConfig() const noexcept { return m_config; }
		[[nodiscard]] const std::vector<WorldSectorDesc>& getSectors() const noexcept { return m_sectors; }

		void clear() noexcept;

	private:
		float m_sectorSize = 128.0f;
		float m_loadRadius = 256.0f;
		float m_unloadRadius = 320.0f;
		WorldSectorStreamerConfig m_config{};

		std::vector<WorldSectorDesc> m_sectors;
		size_t m_activeStreamedBytes = 0;
		uint32_t m_loadedCount = 0;

		[[nodiscard]] int findSectorIndex(int32_t x, int32_t z) const noexcept;
	};
}
