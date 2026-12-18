#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Renderer/Animation/Skeleton.h"
#include "Engine/Renderer/Animation/AnimationClip.h"
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include <functional>
#include <memory>
#include <array>

namespace df::renderer
{
	struct DF_API AnimState
	{
		std::string name;
		std::shared_ptr<AnimationClip> clip;
		bool looping = true;
		float playbackSpeed = 1.0f;
	};

	struct DF_API AnimTransition
	{
		std::string fromState;
		std::string toState;
		float crossFadeDuration = 0.2f;
		std::function<bool()> condition;
	};

	struct DF_API BlendSpace1D
	{
		struct Sample
		{
			float value = 0.0f;
			std::shared_ptr<AnimationClip> clip;
		};

		std::vector<Sample> samples;

		void addSample(float val, std::shared_ptr<AnimationClip> clip);
		bool sample(float param, float time, int32_t boneIndex, Vector3& outPos, Quaternion& outRot,
			Vector3& outScale) const noexcept;
	};

	struct DF_API BlendSpace2D
	{
		struct Sample
		{
			Vector2 position{0.0f, 0.0f};
			std::shared_ptr<AnimationClip> clip;
		};

		std::vector<Sample> samples;

		void addSample(const Vector2& pos, std::shared_ptr<AnimationClip> clip);
		bool sample(const Vector2& param, float time, int32_t boneIndex, Vector3& outPos, Quaternion& outRot,
			Vector3& outScale) const noexcept;
	};

	class DF_API AnimationStateMachine
	{
	public:
		static constexpr size_t MAX_BONES = 256;

		AnimationStateMachine();
		~AnimationStateMachine() = default;

		void addState(const AnimState& state);
		void addTransition(const AnimTransition& transition);
		void setState(std::string_view stateName, float crossFadeDuration = 0.2f);

		void setAdditiveLayer(std::shared_ptr<AnimationClip> clip, float weight = 1.0f) noexcept;
		void clearAdditiveLayer() noexcept;

		void update(float dt, std::vector<Matrix4x4>& outPalette, const Skeleton& skeleton);

		[[nodiscard]] const std::string& getCurrentStateName() const noexcept { return m_currentStateName; }
		[[nodiscard]] const std::string& getPreviousStateName() const noexcept { return m_previousStateName; }
		[[nodiscard]] bool isInTransition() const noexcept { return m_inTransition; }
		[[nodiscard]] float getStateTime() const noexcept { return m_stateTime; }
		[[nodiscard]] float getTransitionAlpha() const noexcept;

	private:
		void evaluateTransitions();
		void advanceCurrentState(const AnimState* current, float dt);
		float advanceTransition(const AnimState* previous, float dt);
		void advanceAdditive(float dt);
		Matrix4x4 sampleLocalPose(const BoneInfo& bone, int32_t boneIndex, const AnimState* current,
			const AnimState* previous, float alpha) const;

		std::unordered_map<std::string, AnimState> m_states;
		std::vector<AnimTransition> m_transitions;

		std::string m_currentStateName;
		std::string m_previousStateName;
		float m_stateTime = 0.0f;
		float m_previousStateTime = 0.0f;
		float m_transitionTime = 0.0f;
		float m_transitionDuration = 0.2f;
		bool m_inTransition = false;

		std::shared_ptr<AnimationClip> m_additiveClip;
		float m_additiveWeight = 0.0f;
		float m_additiveTime = 0.0f;

		// Pre-allocated scratch pose buffers for zero steady-state heap allocations
		std::array<Vector3, MAX_BONES> m_scratchPos{};
		std::array<Quaternion, MAX_BONES> m_scratchRot{};
		std::array<Vector3, MAX_BONES> m_scratchScale{};

		std::array<Vector3, MAX_BONES> m_scratchPosPrev{};
		std::array<Quaternion, MAX_BONES> m_scratchRotPrev{};
		std::array<Vector3, MAX_BONES> m_scratchScalePrev{};

		std::array<Matrix4x4, MAX_BONES> m_scratchGlobalPose{};
	};
}
