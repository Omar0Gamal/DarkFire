#include "Engine/Network/NetworkPredictionAndReplication.h"
#include "Engine/Core/Profiling/Profiler.h"
#include <algorithm>
#include <numeric>

namespace Core::Network
{
	void NetworkClockSync::addSample(double t1_clientSend, double t2_serverRecv, double t3_serverSend, double t4_clientRecv)
	{
		DF_PROFILE_SCOPE("NetworkClockSync::AddSample");
		double rtt = (t4_clientRecv - t1_clientSend) - (t3_serverSend - t2_serverRecv);
		if (rtt < 0.0)
		{
			rtt = 0.0;
		}

		double offset = ((t2_serverRecv - t1_clientSend) + (t3_serverSend - t4_clientRecv)) * 0.5;

		m_samples[m_head] = Sample{
			t1_clientSend,
			t2_serverRecv,
			t3_serverSend,
			t4_clientRecv,
			rtt,
			offset
		};
		m_head = (m_head + 1) % kMaxSamples;
		if (m_count < kMaxSamples)
		{
			++m_count;
		}

		recalculateWithIQR();
	}

	void NetworkClockSync::recalculateWithIQR()
	{
		if (m_count == 0)
		{
			m_estimatedClockOffset = 0.0;
			m_estimatedRTT = 0.0;
			return;
		}

		if (m_count < 4)
		{
			double totalOffset = 0.0;
			double totalRTT = 0.0;
			for (size_t i = 0; i < m_count; ++i)
			{
				totalOffset += m_samples[i].clockOffset;
				totalRTT += m_samples[i].rtt;
			}
			m_estimatedClockOffset = totalOffset / static_cast<double>(m_count);
			m_estimatedRTT = totalRTT / static_cast<double>(m_count);
			return;
		}

		size_t sampleCount = m_count;
		std::array<double, kMaxSamples> sortedOffsets{};
		for (size_t i = 0; i < sampleCount; ++i)
		{
			sortedOffsets[i] = m_samples[i].clockOffset;
		}
		std::sort(sortedOffsets.begin(), sortedOffsets.begin() + sampleCount);

		size_t n = sampleCount;
		double q1 = sortedOffsets[n / 4];
		double q3 = sortedOffsets[(3 * n) / 4];
		double iqr = q3 - q1;
		if (iqr < 0.0001)
		{
			iqr = 1.0;
		}

		double lowerBound = q1 - 2.0 * iqr;
		double upperBound = q3 + 2.0 * iqr;

		double validOffsetSum = 0.0;
		double validRTTSum = 0.0;
		size_t validCount = 0;

		for (size_t i = 0; i < m_count; ++i)
		{
			const auto& s = m_samples[i];
			if (s.clockOffset >= lowerBound && s.clockOffset <= upperBound)
			{
				validOffsetSum += s.clockOffset;
				validRTTSum += s.rtt;
				++validCount;
			}
		}

		if (validCount > 0)
		{
			m_estimatedClockOffset = validOffsetSum / static_cast<double>(validCount);
			m_estimatedRTT = validRTTSum / static_cast<double>(validCount);
		}
		else
		{
			m_estimatedClockOffset = sortedOffsets[n / 2];
			size_t lastIdx = (m_head + kMaxSamples - 1) % kMaxSamples;
			m_estimatedRTT = m_samples[lastIdx].rtt;
		}
	}

	float NetworkClockSync::getTimeDilationScale(double currentClientLead, double targetLead) const noexcept
	{
		double diff = currentClientLead - targetLead;
		float scale = 1.0f - static_cast<float>(diff * 0.05);
		return std::clamp(scale, 0.98f, 1.02f);
	}

	void NetworkClockSync::reset()
	{
		m_head = 0;
		m_count = 0;
		m_estimatedClockOffset = 0.0;
		m_estimatedRTT = 0.0;
	}
}
