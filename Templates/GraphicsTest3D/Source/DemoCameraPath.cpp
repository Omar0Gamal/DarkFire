#include "Templates/GraphicsTest3D/Source/DemoCameraPath.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace GraphicsTest3D
{
	namespace
	{
		struct Sample
		{
			Core::Vector3 position;
			float pitch = 0.0f;
			float yaw = 0.0f;
		};

		Sample toSample(const DemoCameraKey& k) { return { k.position, k.pitchDegrees, k.yawDegrees }; }

		Sample add(const Sample& a, const Sample& b) { return { a.position + b.position, a.pitch + b.pitch, a.yaw + b.yaw }; }
		Sample sub(const Sample& a, const Sample& b) { return { a.position - b.position, a.pitch - b.pitch, a.yaw - b.yaw }; }
		Sample scale(const Sample& a, float s) { return { a.position * s, a.pitch * s, a.yaw * s }; }

		// Time-aware Catmull-Rom tangent at key i (zero at the ends and at holds -> ease in/out).
		Sample tangent(const std::vector<DemoCameraKey>& keys, size_t i)
		{
			if (i == 0 || i + 1 >= keys.size())
			{
				return {};
			}
			const float dt = keys[i + 1].time - keys[i - 1].time;
			if (dt <= 1e-4f)
			{
				return {};
			}
			const Sample prev = toSample(keys[i - 1]);
			const Sample next = toSample(keys[i + 1]);
			const Sample cur = toSample(keys[i]);
			// A key equal to a neighbor is a hold: keep it still instead of overshooting.
			if (sub(cur, prev).position.LengthSquared() < 1e-6f && std::abs(cur.yaw - prev.yaw) < 1e-3f) return {};
			if (sub(next, cur).position.LengthSquared() < 1e-6f && std::abs(next.yaw - cur.yaw) < 1e-3f) return {};
			return scale(sub(next, prev), 1.0f / dt);
		}
	}

	DemoCameraPath::DemoCameraPath(std::vector<DemoCameraKey> keys)
		: m_keys(std::move(keys))
	{
		std::sort(m_keys.begin(), m_keys.end(), [](const DemoCameraKey& a, const DemoCameraKey& b) { return a.time < b.time; });
	}

	float DemoCameraPath::duration() const noexcept
	{
		return m_keys.empty() ? 0.0f : m_keys.back().time;
	}

	DemoCameraPose DemoCameraPath::evaluate(float timeSeconds) const
	{
		if (m_keys.empty())
		{
			return {};
		}
		if (timeSeconds <= m_keys.front().time || m_keys.size() == 1)
		{
			const auto& k = m_keys.front();
			return { k.position, k.pitchDegrees, k.yawDegrees };
		}
		if (timeSeconds >= m_keys.back().time)
		{
			const auto& k = m_keys.back();
			return { k.position, k.pitchDegrees, k.yawDegrees };
		}

		size_t i = 0;
		while (i + 1 < m_keys.size() && m_keys[i + 1].time <= timeSeconds) ++i;
		const auto& k0 = m_keys[i];
		const auto& k1 = m_keys[i + 1];
		const float h = std::max(k1.time - k0.time, 1e-4f);
		const float t = (timeSeconds - k0.time) / h;

		// Cubic Hermite basis.
		const float t2 = t * t;
		const float t3 = t2 * t;
		const float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
		const float h10 = t3 - 2.0f * t2 + t;
		const float h01 = -2.0f * t3 + 3.0f * t2;
		const float h11 = t3 - t2;

		const Sample p0 = toSample(k0);
		const Sample p1 = toSample(k1);
		const Sample m0 = scale(tangent(m_keys, i), h);
		const Sample m1 = scale(tangent(m_keys, i + 1), h);
		const Sample s = add(add(scale(p0, h00), scale(m0, h10)), add(scale(p1, h01), scale(m1, h11)));
		return { s.position, s.pitch, s.yaw };
	}

	DemoCameraPath DemoCameraPath::SponzaTour()
	{
		using V = Core::Vector3;
		// Yaw: 90 = +X down the nave, 270 = -X back toward the entrance. Pitch: negative looks up.
		return DemoCameraPath({
			{  0.0f, V(-12.70f, 1.42f,  0.36f),  -9.2f,  90.0f }, // reference pose (matches the Unity still)
			{  3.0f, V(-12.70f, 1.42f,  0.36f),  -9.2f,  90.0f }, // hold
			{ 10.0f, V( -5.00f, 1.80f,  0.30f), -12.0f,  90.0f }, // push in down the nave
			{ 16.0f, V( -1.00f, 1.60f, -1.40f),  -6.0f,  55.0f }, // drift left, looking into the arcade
			{ 22.0f, V(  3.50f, 1.60f,  1.20f),  -6.0f, 125.0f }, // cross over, looking into the far arcade
			{ 28.0f, V(  6.00f, 2.20f,  0.20f),  -6.0f,  90.0f }, // approach the far lion wall
			{ 31.0f, V(  5.70f, 3.80f,  0.20f), -58.0f, 125.0f }, // tilt up to the open roof as the crane starts
			{ 34.0f, V(  5.00f, 6.00f,  0.20f), -72.0f, 180.0f }, // crane up looking at the open roof, turning
			{ 40.0f, V(  3.50f, 7.60f,  0.20f),   6.0f, 270.0f }, // settle at gallery level, looking back
			{ 46.0f, V( -2.00f, 9.00f,  0.20f), -16.0f, 270.0f }, // rise toward the open roof
			{ 52.0f, V( -9.00f, 4.50f,  0.30f),   4.0f, 450.0f }, // turn back toward the nave while descending
			{ 58.0f, V(-12.70f, 1.42f,  0.36f),  -9.2f, 450.0f }, // land on the reference pose (450 = 90)
		});
	}
}
