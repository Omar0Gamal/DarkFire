#include "Engine/Network/NetworkPredictionAndReplication.h"
#include "Engine/Core/Profiling/Profiler.h"
#include <algorithm>
#include <cmath>

namespace Core::Network
{
	RemoteEntityInterpolator::RemoteEntityInterpolator()
		: m_interpolationDelayMs(100.0)
		, m_maxExtrapolationMs(100.0)
		, m_teleportSnapThreshold(5.0f)
		, m_smoothingRate(15.0f)
		, m_errorOffset(Vector3(0.0f, 0.0f, 0.0f))
		, m_lastTeleportGen(0)
	{
	}

	void RemoteEntityInterpolator::addSample(const RemoteSnapshotSample& sample)
	{
		if (m_samples.empty())
		{
			m_lastTeleportGen = sample.teleportGeneration;
			m_samples.push_back(sample);
			return;
		}

		if (sample.teleportGeneration != m_lastTeleportGen)
		{
			m_lastTeleportGen = sample.teleportGeneration;
			m_errorOffset = Vector3(0.0f, 0.0f, 0.0f); // Instant snap, zero out error smoothing
			m_samples.clear();
		}
		else
		{
			float dist = (sample.position - m_samples.back().position).Length();
			if (dist > m_teleportSnapThreshold)
			{
				m_errorOffset = Vector3(0.0f, 0.0f, 0.0f);
				m_samples.clear();
			}
		}

		m_samples.push_back(sample);
		while (m_samples.size() > 64)
		{
			m_samples.pop_front();
		}
	}

	Vector3 RemoteEntityInterpolator::getInterpolatedPosition(double serverTimeMs, float dt)
	{
		DF_PROFILE_SCOPE("RemoteEntityInterpolator::GetInterpolatedPosition");
		if (m_samples.empty())
		{
			return Vector3(0.0f, 0.0f, 0.0f);
		}

		double renderTimeMs = serverTimeMs - m_interpolationDelayMs;

		// 1. If render time is before first sample, clamp to first sample
		if (renderTimeMs <= m_samples.front().timestampMs)
		{
			m_errorOffset *= std::exp(-dt * m_smoothingRate);
			return m_samples.front().position + m_errorOffset;
		}

		// 2. If render time is past latest sample, extrapolate
		if (renderTimeMs >= m_samples.back().timestampMs)
		{
			const auto& latest = m_samples.back();
			double extraMs = renderTimeMs - latest.timestampMs;
			double clampedExtraSec = std::min(extraMs, m_maxExtrapolationMs) / 1000.0;

			Vector3 extrapPos = latest.position + latest.velocity * static_cast<float>(clampedExtraSec);

			m_errorOffset *= std::exp(-dt * m_smoothingRate);
			return extrapPos + m_errorOffset;
		}

		// 3. Find bracket [S0, S1] for Hermite Spline
		const RemoteSnapshotSample* s0 = nullptr;
		const RemoteSnapshotSample* s1 = nullptr;

		for (size_t i = 0; i < m_samples.size() - 1; ++i)
		{
			if (renderTimeMs >= m_samples[i].timestampMs && renderTimeMs <= m_samples[i + 1].timestampMs)
			{
				s0 = &m_samples[i];
				s1 = &m_samples[i + 1];
				break;
			}
		}

		if (!s0 || !s1)
		{
			m_errorOffset *= std::exp(-dt * m_smoothingRate);
			return m_samples.back().position + m_errorOffset;
		}

		double deltaMs = s1->timestampMs - s0->timestampMs;
		if (deltaMs <= 0.0001)
		{
			m_errorOffset *= std::exp(-dt * m_smoothingRate);
			return s1->position + m_errorOffset;
		}

		float deltaSec = static_cast<float>(deltaMs / 1000.0);
		float u = static_cast<float>((renderTimeMs - s0->timestampMs) / deltaMs);
		u = std::clamp(u, 0.0f, 1.0f);

		float u2 = u * u;
		float u3 = u2 * u;

		float h00 = 2.0f * u3 - 3.0f * u2 + 1.0f;
		float h10 = u3 - 2.0f * u2 + u;
		float h01 = -2.0f * u3 + 3.0f * u2;
		float h11 = u3 - u2;

		Vector3 hermitePos = s0->position * h00
			+ s0->velocity * (h10 * deltaSec)
			+ s1->position * h01
			+ s1->velocity * (h11 * deltaSec);

		// Overshoot clamping against bounding box of [p0, p1]
		Vector3 bMin = Vector3::Min(s0->position, s1->position);
		Vector3 bMax = Vector3::Max(s0->position, s1->position);
		Vector3 margin = (bMax - bMin) * 0.25f + Vector3(0.1f, 0.1f, 0.1f);
		bMin -= margin;
		bMax += margin;

		hermitePos.Clamp(bMin, bMax);

		m_errorOffset *= std::exp(-dt * m_smoothingRate);
		return hermitePos + m_errorOffset;
	}

	Quaternion RemoteEntityInterpolator::getInterpolatedRotation(double serverTimeMs)
	{
		if (m_samples.empty())
		{
			return Quaternion(0.0f, 0.0f, 0.0f, 1.0f);
		}

		double renderTimeMs = serverTimeMs - m_interpolationDelayMs;

		if (renderTimeMs <= m_samples.front().timestampMs)
		{
			return m_samples.front().rotation;
		}

		if (renderTimeMs >= m_samples.back().timestampMs)
		{
			return m_samples.back().rotation;
		}

		const RemoteSnapshotSample* s0 = nullptr;
		const RemoteSnapshotSample* s1 = nullptr;

		for (size_t i = 0; i < m_samples.size() - 1; ++i)
		{
			if (renderTimeMs >= m_samples[i].timestampMs && renderTimeMs <= m_samples[i + 1].timestampMs)
			{
				s0 = &m_samples[i];
				s1 = &m_samples[i + 1];
				break;
			}
		}

		if (!s0 || !s1)
		{
			return m_samples.back().rotation;
		}

		double deltaMs = s1->timestampMs - s0->timestampMs;
		if (deltaMs <= 0.0001)
		{
			return s1->rotation;
		}

		float u = static_cast<float>((renderTimeMs - s0->timestampMs) / deltaMs);
		u = std::clamp(u, 0.0f, 1.0f);

		return Quaternion::Slerp(s0->rotation, s1->rotation, u);
	}

	void RemoteEntityInterpolator::reset()
	{
		m_samples.clear();
		m_errorOffset = Vector3(0.0f, 0.0f, 0.0f);
		m_lastTeleportGen = 0;
	}
}
