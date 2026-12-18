#include "Engine/Renderer/Animation/AnimationStateMachine.h"
#include "Engine/Core/Profiling/Profiler.h"
#include <algorithm>
#include <cmath>

namespace df::renderer
{
	void BlendSpace1D::addSample(float val, std::shared_ptr<AnimationClip> clip)
	{
		samples.push_back({val, std::move(clip)});
		std::sort(samples.begin(), samples.end(),
			[](const Sample& a, const Sample& b) noexcept { return a.value < b.value; });
	}

	bool BlendSpace1D::sample(float param, float time, int32_t boneIndex, Vector3& outPos, Quaternion& outRot,
		Vector3& outScale) const noexcept
	{
		if (samples.empty())
		{
			return false;
		}
		if (samples.size() == 1 || param <= samples.front().value)
		{
			return samples.front().clip
					   ? samples.front().clip->sampleBoneTransform(boneIndex, time, outPos, outRot, outScale)
					   : false;
		}
		if (param >= samples.back().value)
		{
			return samples.back().clip
					   ? samples.back().clip->sampleBoneTransform(boneIndex, time, outPos, outRot, outScale)
					   : false;
		}

		for (size_t i = 0; i + 1 < samples.size(); ++i)
		{
			if (param >= samples[i].value && param <= samples[i + 1].value)
			{
				const float span = samples[i + 1].value - samples[i].value;
				const float t = (span > 1e-5f) ? ((param - samples[i].value) / span) : 0.0f;

				Vector3 p0, p1, s0, s1;
				Quaternion r0, r1;
				bool ok0 = samples[i].clip && samples[i].clip->sampleBoneTransform(boneIndex, time, p0, r0, s0);
				bool ok1 = samples[i + 1].clip && samples[i + 1].clip->sampleBoneTransform(boneIndex, time, p1, r1, s1);

				if (ok0 && ok1)
				{
					outPos = Vector3::Lerp(p0, p1, t);
					outRot = Quaternion::Slerp(r0, r1, t);
					outScale = Vector3::Lerp(s0, s1, t);
					return true;
				}
				if (ok0)
				{
					outPos = p0;
					outRot = r0;
					outScale = s0;
					return true;
				}
				if (ok1)
				{
					outPos = p1;
					outRot = r1;
					outScale = s1;
					return true;
				}
				return false;
			}
		}

		return false;
	}

	void BlendSpace2D::addSample(const Vector2& pos, std::shared_ptr<AnimationClip> clip)
	{
		samples.push_back({pos, std::move(clip)});
	}

	bool BlendSpace2D::sample(const Vector2& param, float time, int32_t boneIndex, Vector3& outPos, Quaternion& outRot,
		Vector3& outScale) const noexcept
	{
		if (samples.empty())
		{
			return false;
		}
		if (samples.size() == 1)
		{
			return samples[0].clip ? samples[0].clip->sampleBoneTransform(boneIndex, time, outPos, outRot, outScale)
								   : false;
		}

		// Inverse distance weighting over samples
		float totalWeight = 0.0f;
		Vector3 accumPos = Vector3::Zero;
		Vector3 accumScale = Vector3::Zero;
		Quaternion accumRot = Quaternion::Identity;
		bool firstRot = true;

		for (const auto& smp : samples)
		{
			if (!smp.clip) continue;
			const float distSq = Vector2::DistanceSquared(param, smp.position);
			const float weight = 1.0f / (1.0f + distSq * 4.0f);

			Vector3 p, s;
			Quaternion r;
			if (smp.clip->sampleBoneTransform(boneIndex, time, p, r, s))
			{
				accumPos += p * weight;
				accumScale += s * weight;
				if (firstRot)
				{
					accumRot = r;
					firstRot = false;
				}
				else
				{
					accumRot = Quaternion::Slerp(accumRot, r, weight / (totalWeight + weight));
				}
				totalWeight += weight;
			}
		}

		if (totalWeight > 1e-5f)
		{
			outPos = accumPos * (1.0f / totalWeight);
			outScale = accumScale * (1.0f / totalWeight);
			outRot = accumRot;
			return true;
		}

		return false;
	}

	AnimationStateMachine::AnimationStateMachine()
	{
		m_transitions.reserve(32);
	}

	void AnimationStateMachine::addState(const AnimState& state)
	{
		m_states[state.name] = state;
		if (m_currentStateName.empty())
		{
			m_currentStateName = state.name;
		}
	}

	void AnimationStateMachine::addTransition(const AnimTransition& transition)
	{
		m_transitions.push_back(transition);
	}

	void AnimationStateMachine::setState(std::string_view stateName, float crossFadeDuration)
	{
		const std::string name(stateName);
		if (name == m_currentStateName)
		{
			return;
		}

		if (m_states.find(name) == m_states.end())
		{
			return;
		}

		if (crossFadeDuration > 1e-4f && !m_currentStateName.empty())
		{
			m_previousStateName = m_currentStateName;
			m_previousStateTime = m_stateTime;
			m_transitionTime = 0.0f;
			m_transitionDuration = crossFadeDuration;
			m_inTransition = true;
		}
		else
		{
			m_inTransition = false;
			m_previousStateName.clear();
		}

		m_currentStateName = name;
		m_stateTime = 0.0f;
	}

	void AnimationStateMachine::setAdditiveLayer(std::shared_ptr<AnimationClip> clip, float weight) noexcept
	{
		m_additiveClip = std::move(clip);
		m_additiveWeight = std::clamp(weight, 0.0f, 1.0f);
	}

	void AnimationStateMachine::clearAdditiveLayer() noexcept
	{
		m_additiveClip.reset();
		m_additiveWeight = 0.0f;
		m_additiveTime = 0.0f;
	}

	float AnimationStateMachine::getTransitionAlpha() const noexcept
	{
		if (!m_inTransition || m_transitionDuration <= 1e-5f)
		{
			return 1.0f;
		}
		return std::clamp(m_transitionTime / m_transitionDuration, 0.0f, 1.0f);
	}

	void AnimationStateMachine::update(float dt, std::vector<Matrix4x4>& outPalette, const Skeleton& skeleton)
	{
		DF_PROFILE_SCOPE("AnimationStateMachine::update");
		const size_t boneCount = skeleton.getBoneCount();
		if (boneCount == 0)
		{
			return;
		}

		// Ensure output palette is correctly sized (if already sized, no heap allocations occur)
		if (outPalette.size() != boneCount)
		{
			outPalette.resize(boneCount);
		}

		evaluateTransitions();

		auto itCurrent = m_states.find(m_currentStateName);
		const AnimState* current = itCurrent != m_states.end() ? &itCurrent->second : nullptr;
		advanceCurrentState(current, dt);

		float alpha = 1.0f;
		const AnimState* previous = nullptr;
		if (m_inTransition)
		{
			auto itPrev = m_states.find(m_previousStateName);
			previous = itPrev != m_states.end() ? &itPrev->second : nullptr;
			alpha = advanceTransition(previous, dt);
		}
		advanceAdditive(dt);

		// 3. Sample bone poses using pre-allocated scratch arrays
		const size_t clampedBones = (std::min)(boneCount, MAX_BONES);
		const auto& bones = skeleton.getBones();

		for (size_t i = 0; i < clampedBones; ++i)
		{
			const Matrix4x4 localM = sampleLocalPose(bones[i], static_cast<int32_t>(i), current, previous, alpha);

			// Compute global matrix
			const int32_t parentIdx = bones[i].parentIndex;
			if (parentIdx >= 0 && static_cast<size_t>(parentIdx) < i)
			{
				m_scratchGlobalPose[i] = localM * m_scratchGlobalPose[parentIdx];
			}
			else
			{
				m_scratchGlobalPose[i] = localM;
			}

			// Final skinning palette matrix
			outPalette[i] = bones[i].inverseBindPose * m_scratchGlobalPose[i];
		}
	}

	void AnimationStateMachine::evaluateTransitions()
	{
		// 1. Evaluate state transitions
		if (!m_inTransition)
		{
			for (const auto& trans : m_transitions)
			{
				if (trans.fromState == m_currentStateName && trans.condition && trans.condition())
				{
					setState(trans.toState, trans.crossFadeDuration);
					break;
				}
			}
		}
	}

	// Advances (and wraps or clamps) the current state's time and fires the clip events it passed.
	void AnimationStateMachine::advanceCurrentState(const AnimState* current, float dt)
	{
		if (current && current->clip)
		{
			const float speed = current->playbackSpeed;
			const float duration = current->clip->getDuration();
			const float prevTime = m_stateTime;

			m_stateTime += dt * speed;
			if (current->looping && duration > 1e-4f)
			{
				m_stateTime = std::fmod(m_stateTime, duration);
				if (m_stateTime < 0.0f) m_stateTime += duration;
			}
			else
			{
				m_stateTime = std::clamp(m_stateTime, 0.0f, duration);
			}

			// Fire animation events
			if (duration > 1e-4f)
			{
				current->clip->fireEvents(prevTime / duration, m_stateTime / duration);
			}
		}
	}

	// Advances the outgoing state and the cross-fade; returns the blend weight of the incoming state.
	float AnimationStateMachine::advanceTransition(const AnimState* previous, float dt)
	{
		float alpha = 1.0f;
		if (previous && previous->clip)
		{
			const float duration = previous->clip->getDuration();
			m_previousStateTime += dt * previous->playbackSpeed;
			if (previous->looping && duration > 1e-4f)
			{
				m_previousStateTime = std::fmod(m_previousStateTime, duration);
				if (m_previousStateTime < 0.0f) m_previousStateTime += duration;
			}
		}

		m_transitionTime += dt;
		if (m_transitionTime >= m_transitionDuration)
		{
			m_inTransition = false;
			m_previousStateName.clear();
			alpha = 1.0f;
		}
		else
		{
			alpha = (m_transitionDuration > 1e-5f) ? (m_transitionTime / m_transitionDuration) : 1.0f;
		}
		return alpha;
	}

	void AnimationStateMachine::advanceAdditive(float dt)
	{
		if (m_additiveClip)
		{
			m_additiveTime += dt;
			const float addDur = m_additiveClip->getDuration();
			if (addDur > 1e-4f)
			{
				m_additiveTime = std::fmod(m_additiveTime, addDur);
			}
		}
	}

	// Bind pose, overridden by the current clip, cross-faded from the previous clip and offset by the additive
	// layer, as a local TRS matrix.
	Matrix4x4 AnimationStateMachine::sampleLocalPose(const BoneInfo& bone, int32_t boneIndex, const AnimState* current,
		const AnimState* previous, float alpha) const
	{
		Vector3 defaultPos = Vector3::Zero;
		Quaternion defaultRot = Quaternion::Identity;
		Vector3 defaultScale = Vector3(1.0f, 1.0f, 1.0f);
		math::decomposeTRS(bone.localBindPose, defaultPos, defaultRot, defaultScale);

		Vector3 currPos = defaultPos;
		Quaternion currRot = defaultRot;
		Vector3 currScale = defaultScale;

		if (current && current->clip)
		{
			current->clip->sampleBoneTransform(boneIndex, m_stateTime, currPos, currRot, currScale);
		}

		if (m_inTransition && previous && previous->clip)
		{
			Vector3 prevPos = defaultPos;
			Quaternion prevRot = defaultRot;
			Vector3 prevScale = defaultScale;

			previous->clip->sampleBoneTransform(boneIndex, m_previousStateTime, prevPos, prevRot, prevScale);

			currPos = Vector3::Lerp(prevPos, currPos, alpha);
			currRot = Quaternion::Slerp(prevRot, currRot, alpha);
			currScale = Vector3::Lerp(prevScale, currScale, alpha);
		}

		if (m_additiveClip && m_additiveWeight > 1e-4f)
		{
			Vector3 addPos = Vector3::Zero;
			Quaternion addRot = Quaternion::Identity;
			Vector3 addScale = Vector3(1.0f, 1.0f, 1.0f);

			if (m_additiveClip->sampleBoneTransform(boneIndex, m_additiveTime, addPos, addRot, addScale))
			{
				currPos += addPos * m_additiveWeight;
				currRot = Quaternion::Slerp(currRot, currRot * addRot, m_additiveWeight);
			}
		}

		return math::createTransformTRS(currPos, currRot, currScale);
	}
}
