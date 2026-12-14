#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Result.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Physics/PhysicsWorld.h"
#include "Engine/Network/NetworkProtocol.h"
#include <cstdint>
#include <vector>
#include <deque>
#include <array>
#include <functional>
#include <map>
#include <string>
#include <optional>
#include <cmath>
#include <algorithm>

namespace Core::Network
{
	class DF_API NetworkClockSync
	{
	public:
		static constexpr size_t kMaxSamples = 16;

		struct Sample
		{
			double t1_clientSend = 0.0;
			double t2_serverRecv = 0.0;
			double t3_serverSend = 0.0;
			double t4_clientRecv = 0.0;
			double rtt = 0.0;
			double clockOffset = 0.0;
		};

		NetworkClockSync() = default;

		void addSample(double t1_clientSend, double t2_serverRecv, double t3_serverSend, double t4_clientRecv);

		double getEstimatedClockOffset() const noexcept { return m_estimatedClockOffset; }
		double getEstimatedRTT() const noexcept { return m_estimatedRTT; }
		size_t getSampleCount() const noexcept { return m_count; }

		float getTimeDilationScale(double currentClientLead, double targetLead) const noexcept;
		void reset();

	private:
		void recalculateWithIQR();

		std::array<Sample, kMaxSamples> m_samples{};
		size_t m_head = 0;
		size_t m_count = 0;
		double m_estimatedClockOffset = 0.0;
		double m_estimatedRTT = 0.0;
	};

	struct DF_API PlayerInputFrame
	{
		uint64_t tickIndex = 0;
		Vector3 moveInput = Vector3(0.0f, 0.0f, 0.0f);
		uint32_t actionButtons = 0;
	};

	class DF_API ClientPredictionEngine
	{
	public:
		static constexpr size_t kRingBufferSize = 128;
		using InputApplyCallback = std::function<void(Core::Scene&, const PlayerInputFrame&)>;

		struct PredictedFrameRecord
		{
			uint64_t tickIndex = 0;
			PlayerInputFrame input;
			Physics::PhysicsStateSnapshot snapshot;
			uint64_t stateHash = 0;
			bool valid = false;
		};

		struct ReconciliationResult
		{
			bool mispredictionDetected = false;
			uint32_t resimulatedTicks = 0;
			Vector3 positionErrorOffset = Vector3(0.0f, 0.0f, 0.0f);
		};

		ClientPredictionEngine() = default;

		void recordPredictedTick(
			uint64_t tickIndex,
			const PlayerInputFrame& input,
			const Physics::PhysicsStateSnapshot& snapshot,
			uint64_t stateHash
		);

		std::vector<PlayerInputFrame> buildRedundantInputPayload(uint64_t upToTick, uint32_t count = 4) const;

		ReconciliationResult reconcileWithAuthoritativeSnapshot(
			Core::Scene& scene,
			Physics::PhysicsWorld& physics,
			const Physics::PhysicsStateSnapshot& serverSnapshot,
			InputApplyCallback applyInputFn,
			float fixedDt = 1.0f / 60.0f,
			float positionErrorTolerance = 0.01f
		);

		Vector3 getVisualErrorOffset() const noexcept { return m_visualErrorOffset; }
		void setVisualErrorOffset(const Vector3& offset) noexcept { m_visualErrorOffset = offset; }
		void updateVisualErrorDecay(float dt, float smoothingRate = 15.0f);
		void resetVisualError() noexcept { m_visualErrorOffset = Vector3(0.0f, 0.0f, 0.0f); }

		uint64_t getCurrentPredictedTick() const noexcept { return m_currentPredictedTick; }
		void setCurrentPredictedTick(uint64_t tick) noexcept { m_currentPredictedTick = tick; }

		const PredictedFrameRecord* getFrameRecord(uint64_t tickIndex) const;
		void reset();

	private:
		std::array<PredictedFrameRecord, kRingBufferSize> m_ringBuffer{};
		uint64_t m_currentPredictedTick = 0;
		Vector3 m_visualErrorOffset = Vector3(0.0f, 0.0f, 0.0f);
	};

	enum class EntityDirtyFlags : uint8_t
	{
		None = 0,
		PositionChanged = 1 << 0,
		RotationChanged = 1 << 1,
		VelocityChanged = 1 << 2,
		SleepStateChanged = 1 << 3,
		TeleportChanged = 1 << 4
	};

	inline EntityDirtyFlags operator|(EntityDirtyFlags a, EntityDirtyFlags b) noexcept
	{
		return static_cast<EntityDirtyFlags>(static_cast<uint8_t>(a) | static_cast<uint8_t>(b));
	}

	inline EntityDirtyFlags operator&(EntityDirtyFlags a, EntityDirtyFlags b) noexcept
	{
		return static_cast<EntityDirtyFlags>(static_cast<uint8_t>(a) & static_cast<uint8_t>(b));
	}

	struct DF_API EntityReplicationState
	{
		uint64_t entityUuid = 0;
		Vector3 position = Vector3(0.0f, 0.0f, 0.0f);
		Quaternion rotation = Quaternion(0.0f, 0.0f, 0.0f, 1.0f);
		Vector3 linearVelocity = Vector3(0.0f, 0.0f, 0.0f);
		bool isSleeping = false;
		uint32_t teleportGeneration = 0;
	};

	class DF_API SnapshotDeltaCompressor
	{
	public:
		static void compressEntity(
			NetBitWriter& writer,
			const EntityReplicationState& current,
			const EntityReplicationState* baseline
		);

		static Core::Result<EntityReplicationState, std::string> decompressEntity(
			NetBitReader& reader,
			const EntityReplicationState* baseline
		);

		static void compressWorldSnapshot(
			NetBitWriter& writer,
			const std::vector<EntityReplicationState>& currentEntities,
			const std::vector<EntityReplicationState>* baselineEntities
		);

		static Core::Result<std::vector<EntityReplicationState>, std::string> decompressWorldSnapshot(
			NetBitReader& reader,
			const std::vector<EntityReplicationState>* baselineEntities
		);
	};

	class DF_API InterestManager
	{
	public:
		struct ClientInterestContext
		{
			uint64_t clientId = 0;
			Vector3 clientObserverPos = Vector3(0.0f, 0.0f, 0.0f);
			float maxRadius = 100.0f;
			uint32_t maxBytesPerSnapshot = 1024;
		};

		struct EntityInterestData
		{
			uint64_t entityUuid = 0;
			Vector3 position = Vector3(0.0f, 0.0f, 0.0f);
			float priorityWeight = 1.0f;
		};

		InterestManager() = default;

		std::vector<uint64_t> selectEntitiesForClient(
			const ClientInterestContext& client,
			const std::vector<EntityInterestData>& allEntities,
			size_t estimatedBytesPerEntity = 24
		);

		void reset();

	private:
		std::map<std::pair<uint64_t, uint64_t>, float> m_accumulatorAges;
	};

	class DF_API RemoteEntityInterpolator
	{
	public:
		struct RemoteSnapshotSample
		{
			double timestampMs = 0.0;
			Vector3 position = Vector3(0.0f, 0.0f, 0.0f);
			Vector3 velocity = Vector3(0.0f, 0.0f, 0.0f);
			Quaternion rotation = Quaternion(0.0f, 0.0f, 0.0f, 1.0f);
			uint32_t teleportGeneration = 0;
		};

		RemoteEntityInterpolator();

		void addSample(const RemoteSnapshotSample& sample);

		Vector3 getInterpolatedPosition(double serverTimeMs, float dt);
		Quaternion getInterpolatedRotation(double serverTimeMs);

		void setInterpolationDelayMs(double delayMs) noexcept { m_interpolationDelayMs = delayMs; }
		double getInterpolationDelayMs() const noexcept { return m_interpolationDelayMs; }

		void setMaxExtrapolationMs(double maxMs) noexcept { m_maxExtrapolationMs = maxMs; }
		double getMaxExtrapolationMs() const noexcept { return m_maxExtrapolationMs; }

		void setTeleportSnapThreshold(float dist) noexcept { m_teleportSnapThreshold = dist; }
		float getTeleportSnapThreshold() const noexcept { return m_teleportSnapThreshold; }

		Vector3 getVisualErrorOffset() const noexcept { return m_errorOffset; }
		void setVisualErrorOffset(const Vector3& offset) noexcept { m_errorOffset = offset; }
		void reset();

	private:
		std::deque<RemoteSnapshotSample> m_samples;
		double m_interpolationDelayMs = 100.0;
		double m_maxExtrapolationMs = 100.0;
		float m_teleportSnapThreshold = 5.0f;
		float m_smoothingRate = 15.0f;
		Vector3 m_errorOffset = Vector3(0.0f, 0.0f, 0.0f);
		uint32_t m_lastTeleportGen = 0;
	};
}
