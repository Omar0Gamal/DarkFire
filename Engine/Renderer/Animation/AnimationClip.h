#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include <string>
#include <string_view>
#include <vector>
#include <functional>
#include <span>
#include <cstdint>

namespace Core::Renderer
{
	struct DF_API Vector3Key
	{
		float time = 0.0f;
		Vector3 value{ 0.0f, 0.0f, 0.0f };
	};

	struct DF_API QuaternionKey
	{
		float time = 0.0f;
		Quaternion value{ 0.0f, 0.0f, 0.0f, 1.0f };
	};

	struct DF_API BoneTrack
	{
		int32_t boneIndex = -1;
		std::string boneName;
		std::vector<Vector3Key> positions;
		std::vector<QuaternionKey> rotations;
		std::vector<Vector3Key> scales;
	};

	struct DF_API AnimationEvent
	{
		float normalizedTime = 0.0f; // [0.0, 1.0]
		std::string name;
		std::function<void(const std::string&)> callback;
	};

	struct DF_API SkinnedVertexCPU
	{
		Vector3 position{ 0.0f, 0.0f, 0.0f };
		Vector3 normal{ 0.0f, 1.0f, 0.0f };
		Vector3 tangent{ 1.0f, 0.0f, 0.0f };
		Vector4 weights{ 1.0f, 0.0f, 0.0f, 0.0f };
		uint32_t boneIndices[4]{ 0, 0, 0, 0 };
	};

	DF_API void normalizeSkinWeights(Vector4& weights) noexcept;

	DF_API void skinVertexCPU(const SkinnedVertexCPU& inVert, std::span<const Matrix4x4> palette,
		Vector3& outPos, Vector3& outNormal, Vector3& outTangent) noexcept;

	class DF_API AnimationClip
	{
	public:
		AnimationClip(std::string_view name = "Clip", float duration = 1.0f, float ticksPerSecond = 30.0f);
		~AnimationClip() = default;

		void addPositionKey(int32_t boneIndex, float time, const Vector3& pos);
		void addRotationKey(int32_t boneIndex, float time, const Quaternion& rot);
		void addScaleKey(int32_t boneIndex, float time, const Vector3& scale);

		void addEvent(float normalizedTime, std::string_view name, std::function<void(const std::string&)> callback);
		void fireEvents(float prevNormalizedTime, float currentNormalizedTime) const;

		bool sampleBoneTransform(int32_t boneIndex, float time, Vector3& outPos, Quaternion& outRot, Vector3& outScale) const noexcept;

		[[nodiscard]] const std::string& getName() const noexcept { return m_name; }
		[[nodiscard]] float getDuration() const noexcept { return m_duration; }
		void setDuration(float duration) noexcept { m_duration = duration; }
		[[nodiscard]] float getTicksPerSecond() const noexcept { return m_ticksPerSecond; }
		[[nodiscard]] const std::vector<BoneTrack>& getTracks() const noexcept { return m_tracks; }
		[[nodiscard]] const std::vector<AnimationEvent>& getEvents() const noexcept { return m_events; }

	private:
		BoneTrack& getOrCreateTrack(int32_t boneIndex);

		std::string m_name;
		float m_duration = 1.0f;
		float m_ticksPerSecond = 30.0f;
		std::vector<BoneTrack> m_tracks;
		std::vector<AnimationEvent> m_events;
	};
}
