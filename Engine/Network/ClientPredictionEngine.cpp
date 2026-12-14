#include "Engine/Network/NetworkPredictionAndReplication.h"
#include "Engine/Physics/PhysicsWorld.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Profiling/Profiler.h"
#include <cmath>
#include <vector>
#include <algorithm>

namespace Core::Network
{
	void ClientPredictionEngine::recordPredictedTick(
		uint64_t tickIndex,
		const PlayerInputFrame& input,
		const Physics::PhysicsStateSnapshot& snapshot,
		uint64_t stateHash
	)
	{
		DF_PROFILE_SCOPE("ClientPredictionEngine::RecordPredictedTick");
		size_t idx = tickIndex % kRingBufferSize;
		m_ringBuffer[idx] = PredictedFrameRecord{
			tickIndex,
			input,
			snapshot,
			stateHash,
			true
		};

		if (tickIndex > m_currentPredictedTick)
		{
			m_currentPredictedTick = tickIndex;
		}
	}

	std::vector<PlayerInputFrame> ClientPredictionEngine::buildRedundantInputPayload(
		uint64_t upToTick,
		uint32_t count
	) const
	{
		std::vector<PlayerInputFrame> payload;
		if (count == 0)
		{
			return payload;
		}

		payload.reserve(count);
		int64_t startTick = static_cast<int64_t>(upToTick) - static_cast<int64_t>(count) + 1;
		if (startTick < 0)
		{
			startTick = 0;
		}

		for (uint64_t t = static_cast<uint64_t>(startTick); t <= upToTick; ++t)
		{
			size_t idx = t % kRingBufferSize;
			const auto& rec = m_ringBuffer[idx];
			if (rec.valid && rec.tickIndex == t)
			{
				payload.push_back(rec.input);
			}
		}

		return payload;
	}

	ClientPredictionEngine::ReconciliationResult ClientPredictionEngine::reconcileWithAuthoritativeSnapshot(
		Core::Scene& scene,
		Physics::PhysicsWorld& physics,
		const Physics::PhysicsStateSnapshot& serverSnapshot,
		InputApplyCallback applyInputFn,
		float fixedDt,
		float positionErrorTolerance
	)
	{
		DF_PROFILE_SCOPE("ClientPredictionEngine::ReconcileWithAuthoritativeSnapshot");
		ReconciliationResult result;

		if (serverSnapshot.tickIndex > m_currentPredictedTick)
		{
			return result;
		}

		size_t srvIdx = serverSnapshot.tickIndex % kRingBufferSize;
		const auto& predRec = m_ringBuffer[srvIdx];
		if (!predRec.valid || predRec.tickIndex != serverSnapshot.tickIndex)
		{
			return result;
		}

		bool misprediction = false;
		Vector3 maxPosError = Vector3(0.0f, 0.0f, 0.0f);
		float maxDistSq = 0.0f;

		for (const auto& srvBody : serverSnapshot.bodies)
		{
			for (const auto& predBody : predRec.snapshot.bodies)
			{
				if (predBody.entityUuid == srvBody.entityUuid)
				{
					Vector3 diff = predBody.position - srvBody.position;
					float distSq = diff.LengthSquared();
					if (distSq > positionErrorTolerance * positionErrorTolerance)
					{
						misprediction = true;
						if (distSq > maxDistSq)
						{
							maxDistSq = distSq;
							maxPosError = diff;
						}
					}
					break;
				}
			}
		}

		if (!misprediction)
		{
			return result;
		}

		result.mispredictionDetected = true;
		result.positionErrorOffset = maxPosError;
		m_visualErrorOffset = maxPosError;

		// 1. Rewind world to authoritative server snapshot
		physics.applyState(scene, serverSnapshot);
		scene.updateTransforms();

		// 2. Re-simulate forward up to m_currentPredictedTick
		for (uint64_t t = serverSnapshot.tickIndex + 1; t <= m_currentPredictedTick; ++t)
		{
			size_t ringIdx = t % kRingBufferSize;
			auto& frame = m_ringBuffer[ringIdx];

			if (applyInputFn)
			{
				applyInputFn(scene, frame.input);
			}

			physics.step(scene, fixedDt);
			scene.updateTransforms();

			frame.snapshot = physics.captureState(scene);
			frame.stateHash = physics.computeStateHash(scene);
			frame.valid = true;
			++result.resimulatedTicks;
		}

		return result;
	}

	void ClientPredictionEngine::updateVisualErrorDecay(float dt, float smoothingRate)
	{
		m_visualErrorOffset *= std::exp(-dt * smoothingRate);
		if (m_visualErrorOffset.LengthSquared() < 0.000001f)
		{
			m_visualErrorOffset = Vector3(0.0f, 0.0f, 0.0f);
		}
	}

	const ClientPredictionEngine::PredictedFrameRecord* ClientPredictionEngine::getFrameRecord(uint64_t tickIndex) const
	{
		size_t idx = tickIndex % kRingBufferSize;
		const auto& rec = m_ringBuffer[idx];
		if (rec.valid && rec.tickIndex == tickIndex)
		{
			return &rec;
		}
		return nullptr;
	}

	void ClientPredictionEngine::reset()
	{
		for (auto& rec : m_ringBuffer)
		{
			rec = PredictedFrameRecord{};
		}
		m_currentPredictedTick = 0;
		m_visualErrorOffset = Vector3(0.0f, 0.0f, 0.0f);
	}
}
