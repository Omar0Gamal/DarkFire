#include "Engine/Physics/CharacterController.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Physics/PhysicsWorld.h"
#include "Engine/Core/Profiling/Profiler.h"
#include <algorithm>
#include <cmath>

namespace Physics
{
	KinematicCharacterController::KinematicCharacterController(const CharacterControllerParams& params)
		: m_params(params)
	{
	}

	void KinematicCharacterController::move(Core::Scene& scene, PhysicsWorld& physics, Core::Entity characterEntity,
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

		// 1. Initial overlap depenetration recovery
		{
			SweepHit depenHit;
			if (physics.sphereCast(scene, currentPos, m_params.radius, Vector3(0.0f, -1.0f, 0.0f), 0.001f, depenHit,
					mask))
			{
				if (depenHit.startPenetrating)
				{
					const float pushDist = (std::min)(m_params.depenetrationMax, 0.05f);
					currentPos += depenHit.normal * pushDist;
				}
			}
		}

		// 2. Moving platform velocity inheritance
		if (m_isGrounded && m_currentPlatformUuid.isValid() && dt > 1e-5f)
		{
			Core::Entity plat = scene.findEntityByUUID(m_currentPlatformUuid);
			if (plat.isValid())
			{
				const auto* rbState = plat.tryGetComponent<Core::RigidbodyRuntimeState>();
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

		// 3. Iterative Move-and-Slide
		Vector3 remaining = displacement;
		const Vector3 up = Vector3(0.0f, 1.0f, 0.0f);

		for (uint32_t iter = 0; iter < m_params.maxSlideIterations; ++iter)
		{
			const float remainingLen = remaining.Length();
			if (remainingLen < 1e-5f)
			{
				break;
			}

			const Vector3 moveDir = remaining / remainingLen;
			const float checkDist = remainingLen + m_params.skinWidth;

			SweepHit hit;
			const bool hasHit = physics.sphereCast(scene, currentPos, m_params.radius, moveDir, checkDist, hit, mask);

			if (!hasHit || !hit.hasHit)
			{
				currentPos += remaining;
				remaining = Vector3::Zero;
				break;
			}

			// We hit an obstacle: advance up to hit distance minus skinWidth
			const float advanceDist = (std::max)(0.0f, hit.distance - m_params.skinWidth);
			currentPos += moveDir * advanceDist;

			// Check slope angle against vertical
			const float cosSlope = std::clamp(hit.normal.Dot(up), -1.0f, 1.0f);
			const float slopeAngle = std::acos(cosSlope);
			const bool isSteep = slopeAngle > m_params.maxSlopeAngleRad;

			// Try stair step-up if hitting a steep obstacle while moving horizontally
			bool steppedUp = false;
			if (isSteep && m_params.stepHeight > 1e-4f && remainingLen > advanceDist)
			{
				const float stepH = m_params.stepHeight;
				const Vector3 stepUpPos = currentPos + up * stepH;

				SweepHit stepUpHit;
				// Check ceiling clearance
				if (!physics.sphereCast(scene, currentPos, m_params.radius, up, stepH, stepUpHit, mask))
				{
					// Sweep horizontally at step height
					const float forwardDist = remainingLen - advanceDist;
					SweepHit stepFwdHit;
					if (!physics.sphereCast(scene, stepUpPos, m_params.radius, moveDir, forwardDist, stepFwdHit, mask))
					{
						const Vector3 stepFwdPos = stepUpPos + moveDir * forwardDist;
						SweepHit stepDownHit;
						// Sweep back down
						if (physics.sphereCast(scene, stepFwdPos, m_params.radius, -up, stepH + m_params.skinWidth,
								stepDownHit, mask))
						{
							const float landCos = std::clamp(stepDownHit.normal.Dot(up), -1.0f, 1.0f);
							if (std::acos(landCos) <= m_params.maxSlopeAngleRad)
							{
								currentPos =
									stepFwdPos - up * (std::max)(0.0f, stepDownHit.distance - m_params.skinWidth);
								remaining = Vector3::Zero;
								steppedUp = true;
							}
						}
					}
				}
			}

			if (steppedUp)
			{
				break;
			}

			// Calculate remaining vector after advance
			const float leftoverLen = (std::max)(0.0f, remainingLen - advanceDist);
			Vector3 leftover = moveDir * leftoverLen;

			if (isSteep)
			{
				// Prevent climbing steep slopes: cancel upward velocity along steep surface
				if (leftover.Dot(up) > 0.0f)
				{
					leftover.y = 0.0f;
				}
				// Slide along steep wall / cliff
				Vector3 slide = leftover - hit.normal * leftover.Dot(hit.normal);
				// Add downward gravity slide acceleration on steep slopes
				if (dt > 1e-5f)
				{
					const Vector3 slideDir = -up - hit.normal * (-up).Dot(hit.normal);
					slide += slideDir * (m_params.gravity * dt);
				}
				remaining = slide;
			}
			else
			{
				// Walkable slope or flat plane: standard slide plane projection
				remaining = leftover - hit.normal * leftover.Dot(hit.normal);
			}
		}

		// 4. Downward Ground Snapping / Adhesion
		const bool descendingOrFlat = displacement.y <= 0.05f;
		if (descendingOrFlat && m_params.groundAdhesionDistance > 1e-4f)
		{
			SweepHit groundHit;
			const float adhesionDist = m_params.groundAdhesionDistance + m_params.skinWidth;
			if (physics.sphereCast(scene, currentPos, m_params.radius, -up, adhesionDist, groundHit, mask))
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
					m_currentPlatformUuid = groundHit.entity ? groundHit.entity.getUUID() : Core::UUID{};
				}
				else
				{
					// Surface is too steep to be grounded
					m_isGrounded = false;
					m_groundNormal = up;
					m_currentPlatformUuid = Core::UUID{};
				}
			}
			else
			{
				m_isGrounded = false;
				m_groundNormal = up;
				m_currentPlatformUuid = Core::UUID{};
			}
		}
		else if (displacement.y > 0.05f)
		{
			// Ascending (e.g. jumping)
			m_isGrounded = false;
			m_groundNormal = up;
			m_currentPlatformUuid = Core::UUID{};
		}

		// 5. Final transform and velocity updates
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
