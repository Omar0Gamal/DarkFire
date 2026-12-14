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

namespace Physics
{
	float ComputeSpringDamperForce(
		const SpringDamperParams& params,
		float currentLength,
		float compressionVelocity
	) noexcept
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

	void ComputeAntiRollForces(
		float leftCompression,
		float rightCompression,
		float antiRollStiffness,
		float& outLeftDeltaForce,
		float& outRightDeltaForce
	) noexcept
	{
		float rollForce = (leftCompression - rightCompression) * antiRollStiffness;
		outLeftDeltaForce = rollForce;
		outRightDeltaForce = -rollForce;
	}

	float ComputeLongitudinalSlipRatio(float wheelLinearSpeed, float groundForwardSpeed) noexcept
	{
		float denom = std::max(std::abs(groundForwardSpeed), 0.1f);
		float slipRatio = (wheelLinearSpeed - groundForwardSpeed) / denom;
		return std::clamp(slipRatio, -1.0f, 1.0f);
	}

	float ComputeLateralSlipAngle(float groundForwardSpeed, float groundLateralSpeed) noexcept
	{
		float denom = std::max(std::abs(groundForwardSpeed), 0.1f);
		return std::atan2(groundLateralSpeed, denom);
	}

	TireForceResult ComputeCombinedTireForces(
		const TireSlipParams& params,
		float normalLoad,
		float slipRatio,
		float slipAngleRad,
		float surfaceFriction
	) noexcept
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

	AerodynamicWrench ComputeAerodynamicWrench(
		const AerodynamicsParams& params,
		const Vector3& worldVelocity,
		const Quaternion& bodyRotation
	) noexcept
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

	void SolveMultiPointGroundContacts(
		Core::Scene& scene,
		IPhysicsWorld& physics,
		Core::Entity bodyEntity,
		std::vector<GroundContactMount>& mounts,
		float fixedDt,
		uint16_t groundLayerMask
	)
	{
		DF_PROFILE_SCOPE("SolveMultiPointGroundContacts");
		if (!bodyEntity.isValid())
		{
			return;
		}

		auto handle = bodyEntity.getHandle();
		auto& reg = scene.getRegistry();
		if (!reg.all_of<Core::TransformComponent, Core::RigidbodyComponent, Core::RigidbodyRuntimeState>(handle))
		{
			return;
		}

		auto& trans = reg.get<Core::TransformComponent>(handle);
		auto& state = reg.get<Core::RigidbodyRuntimeState>(handle);

		Vector3 bodyUp = Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), trans.rotation);
		if (bodyUp.LengthSquared() > 1e-5f) bodyUp.Normalize(); else bodyUp = Vector3(0.0f, 1.0f, 0.0f);

		Vector3 bodyForward = Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), trans.rotation);
		if (bodyForward.LengthSquared() > 1e-5f) bodyForward.Normalize(); else bodyForward = Vector3(0.0f, 0.0f, 1.0f);

		Vector3 bodyRight = Vector3::Transform(Vector3(1.0f, 0.0f, 0.0f), trans.rotation);
		if (bodyRight.LengthSquared() > 1e-5f) bodyRight.Normalize(); else bodyRight = Vector3(1.0f, 0.0f, 0.0f);

		// Pass 1: Raycast and compute suspension compression (reusable thread-local buffer to eliminate per-frame allocations)
		thread_local std::vector<RaycastHit> tl_mountHits;
		tl_mountHits.reserve(16);

		for (auto& mount : mounts)
		{
			Vector3 worldMount = trans.position + Vector3::Transform(mount.localMountPoint, trans.rotation);
			float maxRayDist = mount.suspension.maxLength + mount.wheelRadius;

			tl_mountHits.clear();
			physics.raycastAll(scene, worldMount, -bodyUp, maxRayDist, tl_mountHits, groundLayerMask, QueryTriggerInteraction::Ignore);

			bool hasHit = false;
			RaycastHit closestHit{};
			float closestDist = std::numeric_limits<float>::max();

			for (const auto& h : tl_mountHits)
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

				mount.normalLoad = ComputeSpringDamperForce(mount.suspension, mount.currentLength, compVel);
			}
			else
			{
				mount.grounded = false;
				mount.currentLength = mount.suspension.maxLength;
				mount.prevLength = mount.suspension.maxLength;
				mount.normalLoad = 0.0f;
			}
		}

		// Pass 2: Anti-roll coupling and contact plane slip force accumulation
		for (size_t i = 0; i < mounts.size(); ++i)
		{
			auto& mount = mounts[i];
			if (!mount.grounded)
			{
				continue;
			}

			// Anti-roll bar vertical force adjustment
			if (mount.pairedAntiRollMountIndex >= 0 && mount.pairedAntiRollMountIndex < static_cast<int32_t>(mounts.size()))
			{
				const auto& paired = mounts[mount.pairedAntiRollMountIndex];
				if (paired.grounded)
				{
					float leftComp = mount.suspension.restLength - mount.currentLength;
					float rightComp = paired.suspension.restLength - paired.currentLength;
					float leftDelta = 0.0f;
					float rightDelta = 0.0f;
					ComputeAntiRollForces(leftComp, rightComp, mount.antiRollStiffness, leftDelta, rightDelta);
					mount.normalLoad = std::max(0.0f, mount.normalLoad + leftDelta);
				}
			}

			if (mount.normalLoad <= 0.0f)
			{
				continue;
			}

			// Contact patch velocity
			Vector3 rMount = mount.contactPoint - trans.position;
			Vector3 patchVel = state.linearVelocity + state.angularVelocity.Cross(rMount);

			// Steer orientation
			Vector3 steerForward = bodyForward;
			Vector3 steerRight = bodyRight;
			if (std::abs(mount.steerAngleRad) > 1e-5f)
			{
				Quaternion steerRot = Quaternion::CreateFromAxisAngle(bodyUp, mount.steerAngleRad);
				steerForward = Vector3::Transform(steerForward, steerRot);
				steerRight = Vector3::Transform(steerRight, steerRot);
			}

			// Project forward and lateral directions onto ground contact plane
			Vector3 n = mount.contactNormal;
			if (n.LengthSquared() < 1e-5f) n = bodyUp;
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

			float slipRatio = ComputeLongitudinalSlipRatio(mount.drivenWheelLinearSpeed, groundFwdSpeed);
			float slipAngle = ComputeLateralSlipAngle(groundFwdSpeed, groundLatSpeed);

			TireForceResult tire = ComputeCombinedTireForces(mount.tire, mount.normalLoad, slipRatio, slipAngle, 1.0f);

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
}
