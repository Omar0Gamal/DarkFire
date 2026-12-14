#include "Engine/Renderer/Animation/AnimationClip.h"
#include <cmath>
#include <algorithm>

namespace Core::Renderer
{
	void normalizeSkinWeights(Vector4& weights) noexcept
	{
		float* w = reinterpret_cast<float*>(&weights);
		bool invalid = false;
		for (int i = 0; i < 4; ++i)
		{
			if (std::isnan(w[i]) || std::isinf(w[i]) || w[i] < 0.0f)
			{
				w[i] = 0.0f;
				invalid = true;
			}
		}

		const float sum = weights.x + weights.y + weights.z + weights.w;
		if (sum <= 1e-6f || invalid && sum <= 1e-6f)
		{
			weights = Vector4(1.0f, 0.0f, 0.0f, 0.0f);
			return;
		}

		weights.x /= sum;
		weights.y /= sum;
		weights.z /= sum;
		weights.w /= sum;
	}

	void skinVertexCPU(const SkinnedVertexCPU& inVert, std::span<const Matrix4x4> palette,
		Vector3& outPos, Vector3& outNormal, Vector3& outTangent) noexcept
	{
		outPos = Vector3::Zero;
		outNormal = Vector3::Zero;
		outTangent = Vector3::Zero;

		const float weights[4] = { inVert.weights.x, inVert.weights.y, inVert.weights.z, inVert.weights.w };

		for (int i = 0; i < 4; ++i)
		{
			const float w = weights[i];
			if (w <= 1e-7f)
			{
				continue;
			}

			const uint32_t bIdx = inVert.boneIndices[i];
			if (bIdx < palette.size())
			{
				const auto& m = palette[bIdx];
				outPos += w * Vector3::Transform(inVert.position, m);
				outNormal += w * Vector3::TransformNormal(inVert.normal, m);
				outTangent += w * Vector3::TransformNormal(inVert.tangent, m);
			}
		}

		if (outNormal.LengthSquared() > 1e-8f)
		{
			outNormal.Normalize();
		}
		if (outTangent.LengthSquared() > 1e-8f)
		{
			outTangent.Normalize();
		}
	}

	AnimationClip::AnimationClip(std::string_view name, float duration, float ticksPerSecond)
		: m_name(name)
		, m_duration(duration > 0.0f ? duration : 1.0f)
		, m_ticksPerSecond(ticksPerSecond > 0.0f ? ticksPerSecond : 30.0f)
	{
	}

	BoneTrack& AnimationClip::getOrCreateTrack(int32_t boneIndex)
	{
		for (auto& track : m_tracks)
		{
			if (track.boneIndex == boneIndex)
			{
				return track;
			}
		}
		m_tracks.emplace_back();
		m_tracks.back().boneIndex = boneIndex;
		return m_tracks.back();
	}

	void AnimationClip::addPositionKey(int32_t boneIndex, float time, const Vector3& pos)
	{
		getOrCreateTrack(boneIndex).positions.push_back({ time, pos });
	}

	void AnimationClip::addRotationKey(int32_t boneIndex, float time, const Quaternion& rot)
	{
		getOrCreateTrack(boneIndex).rotations.push_back({ time, rot });
	}

	void AnimationClip::addScaleKey(int32_t boneIndex, float time, const Vector3& scale)
	{
		getOrCreateTrack(boneIndex).scales.push_back({ time, scale });
	}

	void AnimationClip::addEvent(float normalizedTime, std::string_view name, std::function<void(const std::string&)> callback)
	{
		m_events.push_back({ std::clamp(normalizedTime, 0.0f, 1.0f), std::string(name), std::move(callback) });
	}

	void AnimationClip::fireEvents(float prevNormalizedTime, float currentNormalizedTime) const
	{
		for (const auto& ev : m_events)
		{
			if (prevNormalizedTime <= currentNormalizedTime)
			{
				if (ev.normalizedTime >= prevNormalizedTime && ev.normalizedTime <= currentNormalizedTime)
				{
					if (ev.callback) ev.callback(ev.name);
				}
			}
			else
			{
				// Wrapped around loop
				if (ev.normalizedTime >= prevNormalizedTime || ev.normalizedTime <= currentNormalizedTime)
				{
					if (ev.callback) ev.callback(ev.name);
				}
			}
		}
	}

	template<typename KeyType, typename ValueType, typename Interpolator>
	static ValueType sampleKeyTrack(const std::vector<KeyType>& keys, float time, const ValueType& defaultValue, Interpolator&& interp) noexcept
	{
		if (keys.empty())
		{
			return defaultValue;
		}
		if (keys.size() == 1 || time <= keys.front().time)
		{
			return keys.front().value;
		}
		if (time >= keys.back().time)
		{
			return keys.back().value;
		}

		for (size_t i = 0; i + 1 < keys.size(); ++i)
		{
			if (time >= keys[i].time && time <= keys[i + 1].time)
			{
				const float span = keys[i + 1].time - keys[i].time;
				const float factor = (span > 1e-6f) ? ((time - keys[i].time) / span) : 0.0f;
				return interp(keys[i].value, keys[i + 1].value, factor);
			}
		}

		return keys.back().value;
	}

	bool AnimationClip::sampleBoneTransform(int32_t boneIndex, float time, Vector3& outPos, Quaternion& outRot, Vector3& outScale) const noexcept
	{
		const BoneTrack* foundTrack = nullptr;
		for (const auto& track : m_tracks)
		{
			if (track.boneIndex == boneIndex)
			{
				foundTrack = &track;
				break;
			}
		}

		if (!foundTrack)
		{
			return false;
		}

		const float clampedTime = std::clamp(time, 0.0f, m_duration);

		outPos = sampleKeyTrack(foundTrack->positions, clampedTime, Vector3::Zero,
			[](const Vector3& a, const Vector3& b, float t) noexcept { return Vector3::Lerp(a, b, t); });

		outRot = sampleKeyTrack(foundTrack->rotations, clampedTime, Quaternion::Identity,
			[](const Quaternion& a, const Quaternion& b, float t) noexcept { return Quaternion::Slerp(a, b, t); });

		outScale = sampleKeyTrack(foundTrack->scales, clampedTime, Vector3(1.0f, 1.0f, 1.0f),
			[](const Vector3& a, const Vector3& b, float t) noexcept { return Vector3::Lerp(a, b, t); });

		return true;
	}
}
