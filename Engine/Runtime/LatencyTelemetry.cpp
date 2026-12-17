#include "Engine/Runtime/Application.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace df::runtime
{
	LatencyTelemetry::LatencyTelemetry(size_t capacity)
		: m_capacity(capacity > 0 ? capacity : DEFAULT_CAPACITY)
	{
		m_samples.reserve(m_capacity);
	}

	void LatencyTelemetry::pushSample(const FrameLatencySample& sample)
	{
		++m_totalSampleCount;
		if (m_samples.size() < m_capacity)
		{
			m_samples.push_back(sample);
		}
		else
		{
			m_samples[m_head] = sample;
			m_head = (m_head + 1) % m_capacity;
		}
	}

	void LatencyTelemetry::clear() noexcept
	{
		m_samples.clear();
		m_head = 0;
		m_totalSampleCount = 0;
	}

	FrameLatencyStats LatencyTelemetry::getStats() const
	{
		FrameLatencyStats stats{};
		stats.sampleCount = m_totalSampleCount;
		if (m_samples.empty())
		{
			return stats;
		}

		std::vector<float> frameTimes;
		frameTimes.reserve(m_samples.size());
		std::vector<float> inputLatencies;
		inputLatencies.reserve(m_samples.size());

		for (const auto& s : m_samples)
		{
			frameTimes.push_back(static_cast<float>(s.frameTimeMs()));
			inputLatencies.push_back(static_cast<float>(s.inputToPresentLatencyMs()));
		}

		std::sort(frameTimes.begin(), frameTimes.end());
		std::sort(inputLatencies.begin(), inputLatencies.end());

		auto computePercentile = [](const std::vector<float>& sortedData, double p) -> float
		{
			if (sortedData.empty()) return 0.0f;
			if (sortedData.size() == 1) return sortedData.front();
			double rank = p * static_cast<double>(sortedData.size() - 1);
			size_t lower = static_cast<size_t>(std::floor(rank));
			size_t upper = static_cast<size_t>(std::ceil(rank));
			if (lower == upper || upper >= sortedData.size())
			{
				return sortedData[(std::min)(lower, sortedData.size() - 1)];
			}
			float t = static_cast<float>(rank - static_cast<double>(lower));
			return sortedData[lower] * (1.0f - t) + sortedData[upper] * t;
		};

		stats.medianFrameTimeMs = computePercentile(frameTimes, 0.50);
		stats.p95FrameTimeMs = computePercentile(frameTimes, 0.95);
		stats.p99FrameTimeMs = computePercentile(frameTimes, 0.99);
		stats.medianInputToPresentMs = computePercentile(inputLatencies, 0.50);
		stats.p95InputToPresentMs = computePercentile(inputLatencies, 0.95);
		stats.p99InputToPresentMs = computePercentile(inputLatencies, 0.99);

		return stats;
	}
}
