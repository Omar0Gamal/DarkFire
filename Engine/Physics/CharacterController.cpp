#include "Engine/Physics/CharacterController.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Physics/PhysicsWorld.h"
#include "Engine/Core/Profiling/Profiler.h"
#include <algorithm>
#include <cmath>

namespace df::physics
{
	KinematicCharacterController::KinematicCharacterController(const CharacterControllerParams& params)
		: m_params(params)
	{
	}

	namespace
	{
		const Vector3 kUp = Vector3(0.0f, 1.0f, 0.0f);

		// Sweeps the character capsule. The pivot (entity position) is the centre of the bottom hemisphere; the
		// capsule's segment runs up to pivot + (height - 2*radius). The capsule is covered by spheres of the
		// capsule radius spaced at most one radius apart along the segment, and the nearest hit wins, so the whole
		// body height is collision-checked (a lone sphere at the feet let the character walk through low beams).
		bool capsuleCast(df::Scene& scene, PhysicsWorld& physics, const CharacterControllerParams& params,
			const Vector3& origin, const Vector3& dir, float maxDist, SweepHit& outHit, uint16_t mask)
		{
			const float radius = (std::max)(params.radius, 1e-3f);
			const float segLen = (std::max)(0.0f, params.height - 2.0f * radius);
			const int steps = (segLen > 0.0f) ? static_cast<int>(std::ceil(segLen / radius)) : 0;
			bool any = false;
			for (int k = 0; k <= steps; ++k)
			{
				const float t = (steps > 0) ? static_cast<float>(k) / static_cast<float>(steps) : 0.0f;
				SweepHit hit;
				if (physics.sphereCast(scene, origin + kUp * (segLen * t), radius, dir, maxDist, hit, mask) &&
					hit.hasHit)
				{
					const bool better = !any || (hit.startPenetrating && !outHit.startPenetrating) ||
										(hit.startPenetrating == outHit.startPenetrating && hit.distance < outHit.distance);
					if (better)
					{
						outHit = hit;
						any = true;
					}
				}
			}
			return any;
		}

		// Pushes the capsule out of anything it already overlaps (at most depenetrationMax, capped at 5 cm).
		void depenetrate(df::Scene& scene, PhysicsWorld& physics, const CharacterControllerParams& params,
			uint16_t mask, Vector3& currentPos)
		{
			SweepHit depenHit;
			if (capsuleCast(scene, physics, params, currentPos, Vector3(0.0f, -1.0f, 0.0f), 0.001f, depenHit,
					mask))
			{
				if (depenHit.startPenetrating)
				{
					const float pushDist = (std::min)(params.depenetrationMax, 0.05f);
					currentPos += depenHit.normal * pushDist;
				}
			}
		}

		// Carries the character with the platform it stands on (linear plus angular velocity at the contact).
		void inheritPlatformMotion(df::Scene& scene, df::UUID platformUuid, float dt, Vector3& currentPos)
		{
			df::Entity plat = scene.findEntityByUUID(platformUuid);
			if (plat.isValid())
			{
				const auto* rbState = plat.tryGetComponent<df::RigidbodyRuntimeState>();
				if (rbState)
				{
					const Vector3 platLinearVel = rbState->linearVelocity;
					const Vector3 platAngVel = rbState->angularVelocity;
					const Vector3 r = currentPos - plat.getTransform().position;
					const Vector3 platContactVel = platLinearVel + platAngVel.Cross(r);
					currentPos += platContactVel * dt;
				}
			}
		}

		// Tries to climb a step: up by stepHeight, forward by the rest of the move, then back down onto a walkable
		// surface. Returns true and updates currentPos when the step succeeds.
		bool tryStepUp(df::Scene& scene, PhysicsWorld& physics, const CharacterControllerParams& params, uint16_t mask,
			const Vector3& moveDir, float forwardDist, Vector3& currentPos)
		{
			const float stepH = params.stepHeight;
			const Vector3 stepUpPos = currentPos + kUp * stepH;

			SweepHit stepUpHit;
			// Check ceiling clearance
			if (capsuleCast(scene, physics, params, currentPos, kUp, stepH, stepUpHit, mask))
			{
				return false;
			}
			// Sweep horizontally at step height
			SweepHit stepFwdHit;
			if (capsuleCast(scene, physics, params, stepUpPos, moveDir, forwardDist, stepFwdHit, mask))
			{
				return false;
			}
			const Vector3 stepFwdPos = stepUpPos + moveDir * forwardDist;
			SweepHit stepDownHit;
			// Sweep back down
			if (capsuleCast(scene, physics, params, stepFwdPos, -kUp, stepH + params.skinWidth, stepDownHit, mask))
			{
				const float landCos = std::clamp(stepDownHit.normal.Dot(kUp), -1.0f, 1.0f);
				if (std::acos(landCos) <= params.maxSlopeAngleRad)
				{
					currentPos = stepFwdPos - kUp * (std::max)(0.0f, stepDownHit.distance - params.skinWidth);
					return true;
				}
			}
			return false;
		}

		// Projects what is left of the move onto the hit surface. Steep surfaces can't be climbed and add a downhill
		// gravity slide.
		Vector3 slideAlongSurface(const CharacterControllerParams& params, const Vector3& hitNormal, Vector3 leftover,
			bool isSteep, float dt)
		{
			if (isSteep)
			{
				// Prevent climbing steep slopes: cancel upward velocity along steep surface
				if (leftover.Dot(kUp) > 0.0f)
				{
					leftover.y = 0.0f;
				}
				// Slide along steep wall / cliff
				Vector3 slide = leftover - hitNormal * leftover.Dot(hitNormal);
				// Add downward gravity slide acceleration on steep slopes
				if (dt > 1e-5f)
				{
					const Vector3 slideDir = -kUp - hitNormal * (-kUp).Dot(hitNormal);
					slide += slideDir * (params.gravity * dt);
				}
				return slide;
			}
			// Walkable slope or flat plane: standard slide plane projection
			return leftover - hitNormal * leftover.Dot(hitNormal);
		}

		// Sweeps along the displacement, stopping at obstacles, stepping up stairs and sliding along surfaces for up
		// to maxSlideIterations.
		void moveAndSlide(df::Scene& scene, PhysicsWorld& physics, const CharacterControllerParams& params,
			uint16_t mask, const Vector3& displacement, float dt, Vector3& currentPos)
		{
			Vector3 remaining = displacement;
			for (uint32_t iter = 0; iter < params.maxSlideIterations; ++iter)
			{
				const float remainingLen = remaining.Length();
				if (remainingLen < 1e-5f)
				{
					break;
				}

				const Vector3 moveDir = remaining / remainingLen;
				const float checkDist = remainingLen + params.skinWidth;

				SweepHit hit;
				const bool hasHit = capsuleCast(scene, physics, params, currentPos, moveDir, checkDist, hit, mask);

				if (!hasHit || !hit.hasHit)
				{
					currentPos += remaining;
					break;
				}

				// We hit an obstacle: advance up to hit distance minus skinWidth
				const float advanceDist = (std::max)(0.0f, hit.distance - params.skinWidth);
				currentPos += moveDir * advanceDist;

				// Check slope angle against vertical
				const float cosSlope = std::clamp(hit.normal.Dot(kUp), -1.0f, 1.0f);
				const float slopeAngle = std::acos(cosSlope);
				const bool isSteep = slopeAngle > params.maxSlopeAngleRad;

				// Try stair step-up if hitting a steep obstacle while moving horizontally
				if (isSteep && params.stepHeight > 1e-4f && remainingLen > advanceDist &&
					tryStepUp(scene, physics, params, mask, moveDir, remainingLen - advanceDist, currentPos))
				{
					break;
				}

				// Calculate remaining vector after advance
				const float leftoverLen = (std::max)(0.0f, remainingLen - advanceDist);
				remaining = slideAlongSurface(params, hit.normal, moveDir * leftoverLen, isSteep, dt);
			}
		}
	}

	void KinematicCharacterController::move(df::Scene& scene, PhysicsWorld& physics, df::Entity characterEntity,
		const Vector3& displacement, float dt)
	{
		DF_PROFILE_SCOPE("KinematicCharacterController::move");
		if (!characterEntity.isValid())
		{
			return;
		}

		auto& trans = characterEntity.getTransform();
		const Vector3 startPos = trans.position;
		Vector3 currentPos = startPos;
		const uint16_t mask = static_cast<uint16_t>(m_params.layerMask & ~(1 << m_params.characterLayer));
		const Vector3 up = kUp;

		depenetrate(scene, physics, m_params, mask, currentPos);
		if (m_isGrounded && m_currentPlatformUuid.isValid() && dt > 1e-5f)
		{
			inheritPlatformMotion(scene, m_currentPlatformUuid, dt, currentPos);
		}
		moveAndSlide(scene, physics, m_params, mask, displacement, dt, currentPos);

		// Downward Ground Snapping / Adhesion
		const bool descendingOrFlat = displacement.y <= 0.05f;
		if (descendingOrFlat && m_params.groundAdhesionDistance > 1e-4f)
		{
			SweepHit groundHit;
			const float adhesionDist = m_params.groundAdhesionDistance + m_params.skinWidth;
			if (capsuleCast(scene, physics, m_params, currentPos, -up, adhesionDist, groundHit, mask))
			{
				const float cosGround = std::clamp(groundHit.normal.Dot(up), -1.0f, 1.0f);
				const float groundSlope = std::acos(cosGround);

				if (groundSlope <= m_params.maxSlopeAngleRad)
				{
					// Snap smoothly down to ground surface
					const float snapDown = (std::max)(0.0f, groundHit.distance - m_params.skinWidth);
					currentPos.y -= snapDown;

					m_isGrounded = true;
					m_groundNormal = groundHit.normal;
					m_currentPlatformUuid = groundHit.entity ? groundHit.entity.getUUID() : df::UUID{};
				}
				else
				{
					// Surface is too steep to be grounded
					m_isGrounded = false;
					m_groundNormal = up;
					m_currentPlatformUuid = df::UUID{};
				}
			}
			else
			{
				m_isGrounded = false;
				m_groundNormal = up;
				m_currentPlatformUuid = df::UUID{};
			}
		}
		else if (displacement.y > 0.05f)
		{
			// Ascending (e.g. jumping)
			m_isGrounded = false;
			m_groundNormal = up;
			m_currentPlatformUuid = df::UUID{};
		}

		// Final transform and velocity updates
		trans.position = currentPos;
		if (dt > 1e-5f)
		{
			m_velocity = (currentPos - startPos) / dt;
		}
		else
		{
			m_velocity = Vector3::Zero;
		}
	}
}
