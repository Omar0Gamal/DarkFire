#include "Engine/Physics/AdvancedSolvers.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Profiling/Profiler.h"
#include <cmath>
#include <algorithm>
#include <limits>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

namespace df::physics
{
	float computeSpringDamperForce(const SpringDamperParams& params, float currentLength,
		float compressionVelocity) noexcept
	{
		float x = params.restLength - currentLength;
		float c = (compressionVelocity >= 0.0f) ? params.bumpDamping : params.reboundDamping;
		float force = params.linearStiffness * x + params.cubicStiffness * (x * x * x) + c * compressionVelocity;

		if (currentLength < params.minLength)
		{
			float bumpPenetration = params.minLength - currentLength;
			force += params.bumpStopStiffness * bumpPenetration;
		}

		if (std::isnan(force) || std::isinf(force) || force < 0.0f)
		{
			force = 0.0f;
		}
		else if (force > params.maxForce)
		{
			force = params.maxForce;
		}

		return force;
	}

	void computeAntiRollForces(float leftCompression, float rightCompression, float antiRollStiffness,
		float& outLeftDeltaForce, float& outRightDeltaForce) noexcept
	{
		float rollForce = (leftCompression - rightCompression) * antiRollStiffness;
		outLeftDeltaForce = rollForce;
		outRightDeltaForce = -rollForce;
	}

	float computeLongitudinalSlipRatio(float wheelLinearSpeed, float groundForwardSpeed) noexcept
	{
		float denom = std::max(std::abs(groundForwardSpeed), 0.1f);
		float slipRatio = (wheelLinearSpeed - groundForwardSpeed) / denom;
		return std::clamp(slipRatio, -1.0f, 1.0f);
	}

	float computeLateralSlipAngle(float groundForwardSpeed, float groundLateralSpeed) noexcept
	{
		float denom = std::max(std::abs(groundForwardSpeed), 0.1f);
		return std::atan2(groundLateralSpeed, denom);
	}

	TireForceResult computeCombinedTireForces(const TireSlipParams& params, float normalLoad, float slipRatio,
		float slipAngleRad, float surfaceFriction) noexcept
	{
		TireForceResult result{};
		if (normalLoad <= 0.0f || surfaceFriction <= 0.0f)
		{
			return result;
		}

		float loadFactor = std::max(0.1f, 1.0f - params.loadSensitivity * normalLoad);
		float muEff = surfaceFriction * loadFactor;

		float Dx = muEff * params.longitudinalPeakD * normalLoad;
		float Dy = muEff * params.lateralPeakD * normalLoad;

		float Fx0 = Dx * std::sin(params.longitudinalShapeC * std::atan(params.longitudinalStiffnessB * slipRatio));
		float Fy0 = Dy * std::sin(params.lateralShapeC * std::atan(params.lateralStiffnessB * slipAngleRad));

		// Friction ellipse normalization
		float normX = (Dx > 1e-6f) ? (Fx0 / Dx) : 0.0f;
		float normY = (Dy > 1e-6f) ? (Fy0 / Dy) : 0.0f;
		float ellipseRadius = std::sqrt(normX * normX + normY * normY);

		if (ellipseRadius > 1.0f)
		{
			float invRadius = 1.0f / ellipseRadius;
			Fx0 *= invRadius;
			Fy0 *= invRadius;
		}

		// Friction circle bound: sqrt(Fx^2 + Fy^2) <= muEff * Fz
		float maxF = muEff * normalLoad;
		float mag = std::sqrt(Fx0 * Fx0 + Fy0 * Fy0);
		if (mag > maxF && mag > 1e-6f)
		{
			float scale = maxF / mag;
			Fx0 *= scale;
			Fy0 *= scale;
			mag = maxF;
		}

		result.longitudinalForce = Fx0;
		result.lateralForce = Fy0;
		result.combinedUtilization = (maxF > 1e-6f) ? std::clamp(mag / maxF, 0.0f, 1.0f) : 0.0f;

		return result;
	}

	AerodynamicWrench computeAerodynamicWrench(const AerodynamicsParams& params, const Vector3& worldVelocity,
		const Quaternion& bodyRotation) noexcept
	{
		AerodynamicWrench wrench{};
		float speedSq = worldVelocity.LengthSquared();
		if (speedSq < 1e-6f)
		{
			return wrench;
		}

		float speed = std::sqrt(speedSq);
		float q = 0.5f * params.airDensity * speedSq;

		Vector3 velDir = worldVelocity / speed;
		Vector3 dragForce = -velDir * (q * params.dragCoefficient * params.frontalArea);

		Vector3 bodyUp = Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), bodyRotation);
		Vector3 downforce = -bodyUp * (q * params.downforceCoefficient * params.frontalArea);

		wrench.worldForce = dragForce + downforce;

		Vector3 worldCoP = Vector3::Transform(params.localCenterOfPressure, bodyRotation);
		wrench.worldTorque = worldCoP.Cross(wrench.worldForce);

		return wrench;
	}

	namespace
	{
		Vector3 bodyAxis(const Quaternion& rotation, const Vector3& localAxis)
		{
			Vector3 axis = Vector3::Transform(localAxis, rotation);
			if (axis.LengthSquared() > 1e-5f) axis.Normalize();
			else axis = localAxis;
			return axis;
		}

		// Casts the mount's ray down the body axis and updates its suspension length, contact and spring load.
		void updateMountSuspension(df::Scene& scene, IPhysicsWorld& physics, df::Entity bodyEntity,
			const df::TransformComponent& trans, const Vector3& bodyUp, GroundContactMount& mount,
			std::vector<RaycastHit>& hits, float fixedDt, uint16_t groundLayerMask)
		{
			Vector3 worldMount = trans.position + Vector3::Transform(mount.localMountPoint, trans.rotation);
			float maxRayDist = mount.suspension.maxLength + mount.wheelRadius;

			hits.clear();
			physics.raycastAll(scene, worldMount, -bodyUp, maxRayDist, hits, groundLayerMask,
				QueryTriggerInteraction::Ignore);

			bool hasHit = false;
			RaycastHit closestHit{};
			float closestDist = std::numeric_limits<float>::max();

			for (const auto& h : hits)
			{
				if (h.entity == bodyEntity)
				{
					continue;
				}
				if (h.distance < closestDist)
				{
					closestDist = h.distance;
					closestHit = h;
					hasHit = true;
				}
			}

			if (hasHit)
			{
				float suspLength = closestHit.distance - mount.wheelRadius;
				suspLength = std::clamp(suspLength, 0.0f, mount.suspension.maxLength);

				float compVel = mount.grounded ? ((mount.currentLength - suspLength) / std::max(fixedDt, 1e-5f)) : 0.0f;

				mount.prevLength = mount.currentLength;
				mount.currentLength = suspLength;
				mount.grounded = true;
				mount.contactPoint = closestHit.point;
				mount.contactNormal = closestHit.normal;

				mount.normalLoad = computeSpringDamperForce(mount.suspension, mount.currentLength, compVel);
			}
			else
			{
				mount.grounded = false;
				mount.currentLength = mount.suspension.maxLength;
				mount.prevLength = mount.suspension.maxLength;
				mount.normalLoad = 0.0f;
			}
		}

		// Anti-roll bar: shifts load between this mount and its grounded partner by their compression difference.
		void applyAntiRoll(std::vector<GroundContactMount>& mounts, GroundContactMount& mount)
		{
			if (mount.pairedAntiRollMountIndex >= 0 &&
				mount.pairedAntiRollMountIndex < static_cast<int32_t>(mounts.size()))
			{
				const auto& paired = mounts[mount.pairedAntiRollMountIndex];
				if (paired.grounded)
				{
					float leftComp = mount.suspension.restLength - mount.currentLength;
					float rightComp = paired.suspension.restLength - paired.currentLength;
					float leftDelta = 0.0f;
					float rightDelta = 0.0f;
					computeAntiRollForces(leftComp, rightComp, mount.antiRollStiffness, leftDelta, rightDelta);
					mount.normalLoad = std::max(0.0f, mount.normalLoad + leftDelta);
				}
			}
		}

		struct BodyFrame
		{
			Vector3 up;
			Vector3 forward;
			Vector3 right;
		};

		// Tyre forces at the contact patch from slip ratio and slip angle, plus the normal support force; adds the
		// total force and its torque to the body.
		void applyTireForces(const GroundContactMount& mount, const df::TransformComponent& trans,
			df::RigidbodyRuntimeState& state, const BodyFrame& frame)
		{
			// Contact patch velocity
			Vector3 rMount = mount.contactPoint - trans.position;
			Vector3 patchVel = state.linearVelocity + state.angularVelocity.Cross(rMount);

			// Steer orientation
			Vector3 steerForward = frame.forward;
			Vector3 steerRight = frame.right;
			if (std::abs(mount.steerAngleRad) > 1e-5f)
			{
				Quaternion steerRot = Quaternion::CreateFromAxisAngle(frame.up, mount.steerAngleRad);
				steerForward = Vector3::Transform(steerForward, steerRot);
				steerRight = Vector3::Transform(steerRight, steerRot);
			}

			// Project forward and lateral directions onto ground contact plane
			Vector3 n = mount.contactNormal;
			if (n.LengthSquared() < 1e-5f) n = frame.up;
			Vector3 fwdOnPlane = steerForward - n * steerForward.Dot(n);
			if (fwdOnPlane.LengthSquared() > 1e-4f)
			{
				fwdOnPlane.Normalize();
			}
			else
			{
				fwdOnPlane = steerForward;
			}
			Vector3 latOnPlane = n.Cross(fwdOnPlane);
			latOnPlane.Normalize();

			float groundFwdSpeed = patchVel.Dot(fwdOnPlane);
			float groundLatSpeed = patchVel.Dot(latOnPlane);

			float slipRatio = computeLongitudinalSlipRatio(mount.drivenWheelLinearSpeed, groundFwdSpeed);
			float slipAngle = computeLateralSlipAngle(groundFwdSpeed, groundLatSpeed);

			TireForceResult tire = computeCombinedTireForces(mount.tire, mount.normalLoad, slipRatio, slipAngle, 1.0f);

			// Longitudinal force drives along fwdOnPlane
			Vector3 fLong = fwdOnPlane * tire.longitudinalForce;
			// Lateral force opposes lateral slide
			Vector3 fLat = -latOnPlane * tire.lateralForce;
			// Normal support force pushes along contact normal
			Vector3 fNorm = n * mount.normalLoad;

			Vector3 totalForce = fNorm + fLong + fLat;
			state.forceAccumulator += totalForce;
			state.torqueAccumulator += rMount.Cross(totalForce);
		}
	}

	void solveMultiPointGroundContacts(df::Scene& scene, IPhysicsWorld& physics, df::Entity bodyEntity,
		std::vector<GroundContactMount>& mounts, float fixedDt, uint16_t groundLayerMask)
	{
		DF_PROFILE_SCOPE("SolveMultiPointGroundContacts");
		if (!bodyEntity.isValid())
		{
			return;
		}

		auto handle = bodyEntity.getHandle();
		auto& reg = scene.getRegistry();
		if (!reg.all_of<df::TransformComponent, df::RigidbodyComponent, df::RigidbodyRuntimeState>(handle))
		{
			return;
		}

		auto& trans = reg.get<df::TransformComponent>(handle);
		auto& state = reg.get<df::RigidbodyRuntimeState>(handle);

		BodyFrame frame;
		frame.up = bodyAxis(trans.rotation, Vector3(0.0f, 1.0f, 0.0f));
		frame.forward = bodyAxis(trans.rotation, Vector3(0.0f, 0.0f, 1.0f));
		frame.right = bodyAxis(trans.rotation, Vector3(1.0f, 0.0f, 0.0f));

		// Pass 1: Raycast and compute suspension compression (reusable thread-local buffer to eliminate per-frame
		// allocations)
		thread_local std::vector<RaycastHit> tl_mountHits;
		tl_mountHits.reserve(16);
		for (auto& mount : mounts)
		{
			updateMountSuspension(scene, physics, bodyEntity, trans, frame.up, mount, tl_mountHits, fixedDt,
				groundLayerMask);
		}

		// Pass 2: Anti-roll coupling and contact plane slip force accumulation
		for (auto& mount : mounts)
		{
			if (!mount.grounded)
			{
				continue;
			}
			applyAntiRoll(mounts, mount);
			if (!(mount.normalLoad <= 0.0f)) // same as the original "<= 0 -> skip", including NaN
			{
				applyTireForces(mount, trans, state, frame);
			}
		}
	}
}
