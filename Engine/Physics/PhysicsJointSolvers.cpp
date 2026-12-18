#include "Engine/Physics/PhysicsJointSolvers.h"
#include <algorithm>
#include <cmath>
#include <span>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

namespace df::physics::detail
{
	namespace
	{
		// Keeps the hinge angle inside [minAngle, maxAngle].
		void applyHingeAngularLimits(const JointConstraint& j, const JointBodies& s, const Vector3& worldHingeA)
		{
			df::TransformComponent& transA = *s.transA;
			df::RigidbodyRuntimeState* stateA = s.stateA;
			const bool dynamicA = s.dynamicA;
			const float invMassA = s.invMassA;
			const Vector3 invInertiaA = s.invInertiaA;
			df::TransformComponent* transBPtr = s.transBPtr;
			df::RigidbodyRuntimeState* stateB = s.stateB;
			const bool dynamicB = s.dynamicB;
			const float invMassB = s.invMassB;
			const Vector3 invInertiaB = s.invInertiaB;
			const df::Quaternion rotB = s.rotB;
			Vector3 curWA;
			Vector3 curWB;

			Vector3 uA = (std::abs(j.localAxisA.y) < 0.9f) ? j.localAxisA.Cross(Vector3(0.0f, 1.0f, 0.0f))
														   : j.localAxisA.Cross(Vector3(1.0f, 0.0f, 0.0f));
			uA.Normalize();
			Vector3 uB = (std::abs(j.localAxisB.y) < 0.9f) ? j.localAxisB.Cross(Vector3(0.0f, 1.0f, 0.0f))
														   : j.localAxisB.Cross(Vector3(1.0f, 0.0f, 0.0f));
			uB.Normalize();

			Vector3 worldUA = Vector3::Transform(uA, transA.rotation);
			Vector3 worldUB = transBPtr ? Vector3::Transform(uB, transBPtr->rotation) : uB;

			Vector3 projUB = worldUB - worldHingeA * worldUB.Dot(worldHingeA);
			if (projUB.LengthSquared() > 1e-5f)
			{
				projUB.Normalize();
				float cosTheta = std::clamp(worldUA.Dot(projUB), -1.0f, 1.0f);
				float sinTheta = worldHingeA.Dot(worldUA.Cross(projUB));
				float currentAngle = std::atan2(sinTheta, cosTheta);

				float limitError = 0.0f;
				float limitSign = 0.0f;
				if (currentAngle < j.minAngleRad)
				{
					limitError = j.minAngleRad - currentAngle;
					limitSign = 1.0f;
				}
				else if (currentAngle > j.maxAngleRad)
				{
					limitError = currentAngle - j.maxAngleRad;
					limitSign = -1.0f;
				}

				if (limitError > 1e-4f)
				{
					Vector3 limDir = worldHingeA * limitSign;
					curWA = (dynamicA && stateA) ? stateA->angularVelocity : Vector3(0.0f, 0.0f, 0.0f);
					curWB = (dynamicB && stateB) ? stateB->angularVelocity : Vector3(0.0f, 0.0f, 0.0f);
					float relSpeedLim = (curWB - curWA).Dot(limDir);
					if (relSpeedLim < 0.0f)
					{
						float angKA = (invMassA > 0.0f)
										  ? limDir.Dot(applyInverseInertia(limDir, transA.rotation, invInertiaA))
										  : 0.0f;
						float angKB =
							(invMassB > 0.0f) ? limDir.Dot(applyInverseInertia(limDir, rotB, invInertiaB)) : 0.0f;
						float totalAngK = angKA + angKB;
						if (totalAngK > 1e-6f)
						{
							float imp = -relSpeedLim / totalAngK;
							Vector3 tImp = limDir * imp;
							if (invMassA > 0.0f && stateA)
								stateA->angularVelocity -= applyInverseInertia(tImp, transA.rotation, invInertiaA);
							if (invMassB > 0.0f && stateB)
								stateB->angularVelocity += applyInverseInertia(tImp, rotB, invInertiaB);
						}
					}
				}
			}
		}

		// Drives the relative angular velocity about the hinge axis to the target.
		void applyHingeMotor(const JointConstraint& j, const JointBodies& s, const Vector3& worldHingeA,
			float fixedTimeStep, int solverIterations)
		{
			df::TransformComponent& transA = *s.transA;
			df::RigidbodyRuntimeState* stateA = s.stateA;
			const bool dynamicA = s.dynamicA;
			const float invMassA = s.invMassA;
			const Vector3 invInertiaA = s.invInertiaA;
			df::RigidbodyRuntimeState* stateB = s.stateB;
			const bool dynamicB = s.dynamicB;
			const float invMassB = s.invMassB;
			const Vector3 invInertiaB = s.invInertiaB;
			const df::Quaternion rotB = s.rotB;
			Vector3 curWA;
			Vector3 curWB;

			curWA = (dynamicA && stateA) ? stateA->angularVelocity : Vector3(0.0f, 0.0f, 0.0f);
			curWB = (dynamicB && stateB) ? stateB->angularVelocity : Vector3(0.0f, 0.0f, 0.0f);
			float relW = (curWB - curWA).Dot(worldHingeA);
			float deltaW = j.targetMotorVelocity - relW;

			float angKA = (invMassA > 0.0f)
							  ? worldHingeA.Dot(applyInverseInertia(worldHingeA, transA.rotation, invInertiaA))
							  : 0.0f;
			float angKB =
				(invMassB > 0.0f) ? worldHingeA.Dot(applyInverseInertia(worldHingeA, rotB, invInertiaB)) : 0.0f;
			float totalAngK = angKA + angKB;

			if (totalAngK > 1e-6f)
			{
				float desiredImpulse = deltaW / totalAngK;
				float maxImpulse = (j.maxMotorTorque * fixedTimeStep) / static_cast<float>(solverIterations);
				desiredImpulse = std::clamp(desiredImpulse, -maxImpulse, maxImpulse);
				Vector3 tImp = worldHingeA * desiredImpulse;
				if (invMassA > 0.0f && stateA)
					stateA->angularVelocity -= applyInverseInertia(tImp, transA.rotation, invInertiaA);
				if (invMassB > 0.0f && stateB) stateB->angularVelocity += applyInverseInertia(tImp, rotB, invInertiaB);
			}
		}

		// Aligns the two hinge axes, then applies limits and the motor.
		void solveHingeAngular(const JointConstraint& j, const JointBodies& s, float fixedTimeStep,
			int solverIterations)
		{
			df::TransformComponent& transA = *s.transA;
			df::RigidbodyRuntimeState* stateA = s.stateA;
			const bool dynamicA = s.dynamicA;
			const float invMassA = s.invMassA;
			const Vector3 invInertiaA = s.invInertiaA;
			df::TransformComponent* transBPtr = s.transBPtr;
			df::RigidbodyRuntimeState* stateB = s.stateB;
			const bool dynamicB = s.dynamicB;
			const float invMassB = s.invMassB;
			const Vector3 invInertiaB = s.invInertiaB;
			const df::Quaternion rotB = s.rotB;

			Vector3 worldHingeA = Vector3::Transform(j.localAxisA, transA.rotation);
			if (worldHingeA.LengthSquared() > 1e-5f) worldHingeA.Normalize();
			else worldHingeA = Vector3(1.0f, 0.0f, 0.0f);
			Vector3 worldHingeB = transBPtr ? Vector3::Transform(j.localAxisB, transBPtr->rotation) : j.localAxisB;
			if (worldHingeB.LengthSquared() > 1e-5f) worldHingeB.Normalize();
			else worldHingeB = Vector3(1.0f, 0.0f, 0.0f);

			Vector3 axisCross = worldHingeA.Cross(worldHingeB);
			float crossLen = axisCross.Length();
			if (crossLen > 1e-4f)
			{
				Vector3 cDir = axisCross / crossLen;
				float angKA =
					(invMassA > 0.0f) ? cDir.Dot(applyInverseInertia(cDir, transA.rotation, invInertiaA)) : 0.0f;
				float angKB = (invMassB > 0.0f) ? cDir.Dot(applyInverseInertia(cDir, rotB, invInertiaB)) : 0.0f;
				float totalAngK = angKA + angKB;
				if (totalAngK > 1e-6f)
				{
					float corr = (crossLen * 0.2f) / totalAngK;
					Vector3 tImp = cDir * corr;
					if (invMassA > 0.0f && stateA)
						stateA->angularVelocity += applyInverseInertia(tImp, transA.rotation, invInertiaA);
					if (invMassB > 0.0f && stateB)
						stateB->angularVelocity -= applyInverseInertia(tImp, rotB, invInertiaB);
				}
			}

			Vector3 curWA = (dynamicA && stateA) ? stateA->angularVelocity : Vector3(0.0f, 0.0f, 0.0f);
			Vector3 curWB = (dynamicB && stateB) ? stateB->angularVelocity : Vector3(0.0f, 0.0f, 0.0f);
			Vector3 wRel = curWB - curWA;
			Vector3 wPerp = wRel - worldHingeA * wRel.Dot(worldHingeA);
			float perpSpeed = wPerp.Length();
			if (perpSpeed > 1e-5f)
			{
				Vector3 pDir = wPerp / perpSpeed;
				float angKA =
					(invMassA > 0.0f) ? pDir.Dot(applyInverseInertia(pDir, transA.rotation, invInertiaA)) : 0.0f;
				float angKB = (invMassB > 0.0f) ? pDir.Dot(applyInverseInertia(pDir, rotB, invInertiaB)) : 0.0f;
				float totalAngK = angKA + angKB;
				if (totalAngK > 1e-6f)
				{
					float imp = perpSpeed / totalAngK;
					Vector3 tImp = pDir * imp;
					if (invMassA > 0.0f && stateA)
						stateA->angularVelocity += applyInverseInertia(tImp, transA.rotation, invInertiaA);
					if (invMassB > 0.0f && stateB)
						stateB->angularVelocity -= applyInverseInertia(tImp, rotB, invInertiaB);
				}
			}

			if (j.enableAngularLimits)
			{
				applyHingeAngularLimits(j, s, worldHingeA);
			}

			if (j.enableMotor)
			{
				applyHingeMotor(j, s, worldHingeA, fixedTimeStep, solverIterations);
			}
		}

		// Removes all relative rotation between the two bodies.
		void solveFixedAngular(const JointConstraint& j, const JointBodies& s)
		{
			df::TransformComponent& transA = *s.transA;
			df::RigidbodyRuntimeState* stateA = s.stateA;
			const bool dynamicA = s.dynamicA;
			const float invMassA = s.invMassA;
			const Vector3 invInertiaA = s.invInertiaA;
			df::RigidbodyRuntimeState* stateB = s.stateB;
			const bool dynamicB = s.dynamicB;
			const float invMassB = s.invMassB;
			const Vector3 invInertiaB = s.invInertiaB;
			const df::Quaternion rotB = s.rotB;

			Vector3 curWA = (dynamicA && stateA) ? stateA->angularVelocity : Vector3(0.0f, 0.0f, 0.0f);
			Vector3 curWB = (dynamicB && stateB) ? stateB->angularVelocity : Vector3(0.0f, 0.0f, 0.0f);
			Vector3 relW = curWB - curWA;
			float relWSpeed = relW.Length();
			if (relWSpeed > 1e-5f)
			{
				Vector3 dir = relW / relWSpeed;
				float angKA =
					(invMassA > 0.0f) ? dir.Dot(applyInverseInertia(dir, transA.rotation, invInertiaA)) : 0.0f;
				float angKB = (invMassB > 0.0f) ? dir.Dot(applyInverseInertia(dir, rotB, invInertiaB)) : 0.0f;
				float totalAngK = angKA + angKB;
				if (totalAngK > 1e-6f)
				{
					float imp = relWSpeed / totalAngK;
					Vector3 tImp = dir * imp;
					if (invMassA > 0.0f && stateA)
						stateA->angularVelocity += applyInverseInertia(tImp, transA.rotation, invInertiaA);
					if (invMassB > 0.0f && stateB)
						stateB->angularVelocity -= applyInverseInertia(tImp, rotB, invInertiaB);
				}
			}
		}
	}

	// Spring or min/max distance between the two anchors.
	void solveDistanceJoint(const JointConstraint& j, const JointBodies& s, float fixedTimeStep, int solverIterations)
	{
		df::TransformComponent& transA = *s.transA;
		df::RigidbodyRuntimeState* stateA = s.stateA;
		const float invMassA = s.invMassA;
		const Vector3 invInertiaA = s.invInertiaA;
		df::TransformComponent* transBPtr = s.transBPtr;
		df::RigidbodyRuntimeState* stateB = s.stateB;
		const float invMassB = s.invMassB;
		const Vector3 invInertiaB = s.invInertiaB;
		const float totalInvMass = s.totalInvMass;
		const Vector3 worldAnchorA = s.worldAnchorA;
		const Vector3 rA = s.rA;
		const Vector3 pointVelA = s.pointVelA;
		const Vector3 worldAnchorB = s.worldAnchorB;
		const Vector3 rB = s.rB;
		const Vector3 pointVelB = s.pointVelB;
		const df::Quaternion rotB = s.rotB;

		Vector3 delta = worldAnchorB - worldAnchorA;
		float dist = delta.Length();
		Vector3 dir = (dist > 1e-5f) ? (delta / dist) : Vector3(0.0f, 1.0f, 0.0f);

		if (j.springStiffness > 0.0f)
		{
			float targetDist = (j.minDistance > 0.0f) ? ((j.minDistance + j.maxDistance) * 0.5f) : j.maxDistance;
			float displacement = dist - targetDist;
			float relVel = (pointVelB - pointVelA).Dot(dir);
			float springForce = j.springStiffness * displacement + j.springDamping * relVel;
			float impulseMag = (springForce * fixedTimeStep) / static_cast<float>(solverIterations);
			Vector3 impulse = dir * impulseMag;

			if (invMassA > 0.0f && stateA)
			{
				stateA->linearVelocity += impulse * invMassA;
				stateA->angularVelocity += applyInverseInertia(rA.Cross(impulse), transA.rotation, invInertiaA);
			}
			if (invMassB > 0.0f && stateB)
			{
				stateB->linearVelocity -= impulse * invMassB;
				stateB->angularVelocity -= applyInverseInertia(rB.Cross(impulse), rotB, invInertiaB);
			}
		}
		else
		{
			float posError = 0.0f;
			float sign = 0.0f;
			if (dist > j.maxDistance)
			{
				posError = dist - j.maxDistance;
				sign = 1.0f;
			}
			else if (dist < j.minDistance)
			{
				posError = j.minDistance - dist;
				sign = -1.0f;
			}

			if (posError > 1e-5f)
			{
				Vector3 normal = dir * sign;
				Vector3 rAxN = rA.Cross(normal);
				Vector3 rBxN = rB.Cross(normal);
				float angEffA =
					(invMassA > 0.0f) ? rAxN.Dot(applyInverseInertia(rAxN, transA.rotation, invInertiaA)) : 0.0f;
				float angEffB = (invMassB > 0.0f) ? rBxN.Dot(applyInverseInertia(rBxN, rotB, invInertiaB)) : 0.0f;
				float effMass = totalInvMass + angEffA + angEffB;

				if (effMass > 1e-6f)
				{
					float correction = (posError * 0.35f) / effMass;
					if (invMassA > 0.0f) transA.position += normal * (correction * invMassA);
					if (invMassB > 0.0f && transBPtr) transBPtr->position -= normal * (correction * invMassB);

					float relVelNorm = (pointVelB - pointVelA).Dot(normal);
					if (relVelNorm > 0.0f)
					{
						float impulseMag = relVelNorm / effMass;
						Vector3 impulse = normal * impulseMag;
						if (invMassA > 0.0f && stateA)
						{
							stateA->linearVelocity += impulse * invMassA;
							stateA->angularVelocity +=
								applyInverseInertia(rA.Cross(impulse), transA.rotation, invInertiaA);
						}
						if (invMassB > 0.0f && stateB)
						{
							stateB->linearVelocity -= impulse * invMassB;
							stateB->angularVelocity -= applyInverseInertia(rB.Cross(impulse), rotB, invInertiaB);
						}
					}
				}
			}
		}
	}

	// Ball-socket, hinge and fixed joints: pull the anchors together, then apply angular limits.
	void solveAnchoredJoint(const JointConstraint& j, const JointBodies& s, float fixedTimeStep, int solverIterations)
	{
		df::TransformComponent& transA = *s.transA;
		df::RigidbodyRuntimeState* stateA = s.stateA;
		const bool dynamicA = s.dynamicA;
		const float invMassA = s.invMassA;
		const Vector3 invInertiaA = s.invInertiaA;
		df::TransformComponent* transBPtr = s.transBPtr;
		df::RigidbodyRuntimeState* stateB = s.stateB;
		const bool dynamicB = s.dynamicB;
		const float invMassB = s.invMassB;
		const Vector3 invInertiaB = s.invInertiaB;
		const float totalInvMass = s.totalInvMass;
		const Vector3 worldAnchorA = s.worldAnchorA;
		const Vector3 rA = s.rA;
		const Vector3 worldAnchorB = s.worldAnchorB;
		const Vector3 rB = s.rB;
		const df::Quaternion rotB = s.rotB;

		Vector3 posErr = worldAnchorB - worldAnchorA;
		float errDist = posErr.Length();
		if (errDist > 1e-5f)
		{
			Vector3 dir = posErr / errDist;
			Vector3 rAxD = rA.Cross(dir);
			Vector3 rBxD = rB.Cross(dir);
			float angEffA =
				(invMassA > 0.0f) ? rAxD.Dot(applyInverseInertia(rAxD, transA.rotation, invInertiaA)) : 0.0f;
			float angEffB = (invMassB > 0.0f) ? rBxD.Dot(applyInverseInertia(rBxD, rotB, invInertiaB)) : 0.0f;
			float effMass = totalInvMass + angEffA + angEffB;

			if (effMass > 1e-6f)
			{
				float correction = (errDist * 0.35f) / effMass;
				if (invMassA > 0.0f) transA.position += dir * (correction * invMassA);
				if (invMassB > 0.0f && transBPtr) transBPtr->position -= dir * (correction * invMassB);
			}
		}

		Vector3 curVelA = (dynamicA && stateA) ? stateA->linearVelocity : Vector3(0.0f, 0.0f, 0.0f);
		Vector3 curOmegaA = (dynamicA && stateA) ? stateA->angularVelocity : Vector3(0.0f, 0.0f, 0.0f);
		Vector3 curPtVelA = curVelA + curOmegaA.Cross(rA);

		Vector3 curVelB = (dynamicB && stateB) ? stateB->linearVelocity : Vector3(0.0f, 0.0f, 0.0f);
		Vector3 curOmegaB = (dynamicB && stateB) ? stateB->angularVelocity : Vector3(0.0f, 0.0f, 0.0f);
		Vector3 curPtVelB = curVelB + curOmegaB.Cross(rB);

		Vector3 relV = curPtVelB - curPtVelA;
		float relSpeed = relV.Length();
		if (relSpeed > 1e-5f)
		{
			Vector3 vDir = relV / relSpeed;
			Vector3 rAxV = rA.Cross(vDir);
			Vector3 rBxV = rB.Cross(vDir);
			float angV_A = (invMassA > 0.0f) ? rAxV.Dot(applyInverseInertia(rAxV, transA.rotation, invInertiaA)) : 0.0f;
			float angV_B = (invMassB > 0.0f) ? rBxV.Dot(applyInverseInertia(rBxV, rotB, invInertiaB)) : 0.0f;
			float effMassV = totalInvMass + angV_A + angV_B;
			if (effMassV > 1e-6f)
			{
				float impMag = relSpeed / effMassV;
				Vector3 imp = vDir * impMag;
				if (invMassA > 0.0f && stateA)
				{
					stateA->linearVelocity += imp * invMassA;
					stateA->angularVelocity += applyInverseInertia(rA.Cross(imp), transA.rotation, invInertiaA);
				}
				if (invMassB > 0.0f && stateB)
				{
					stateB->linearVelocity -= imp * invMassB;
					stateB->angularVelocity -= applyInverseInertia(rB.Cross(imp), rotB, invInertiaB);
				}
			}
		}

		if (j.type == JointType::Hinge)
		{
			solveHingeAngular(j, s, fixedTimeStep, solverIterations);
		}
		else if (j.type == JointType::Fixed)
		{
			solveFixedAngular(j, s);
		}
	}
}
