#pragma once

#include "Engine/Core/Math/Math.h"
#include <vector>

namespace GraphicsTest3D
{
	// A keyframed camera fly-through. Positions and angles are interpolated with time-aware
	// Catmull-Rom (Hermite) tangents, so uneven key spacing still gives constant-feeling motion.
	// Two keys with the same pose produce a hold; the first and last keys ease in/out.
	struct DemoCameraKey
	{
		float time = 0.0f;              // seconds from the start of the path
		Core::Vector3 position;
		float pitchDegrees = 0.0f;      // negative looks up (matches TransformComponent euler X)
		float yawDegrees = 0.0f;        // 90 looks down +X (the classic Sponza nave)
	};

	struct DemoCameraPose
	{
		Core::Vector3 position;
		float pitchDegrees = 0.0f;
		float yawDegrees = 0.0f;
	};

	class DemoCameraPath
	{
	public:
		explicit DemoCameraPath(std::vector<DemoCameraKey> keys);

		// The Sponza Atrium tour used for the engine demo; starts and ends at the reference pose.
		static DemoCameraPath SponzaTour();

		[[nodiscard]] float duration() const noexcept;
		[[nodiscard]] DemoCameraPose evaluate(float timeSeconds) const;
		[[nodiscard]] const std::vector<DemoCameraKey>& keys() const noexcept { return m_keys; }

	private:
		std::vector<DemoCameraKey> m_keys;
	};
}
