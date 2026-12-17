#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Physics/IPhysicsWorld.h"
#include "Engine/Core/Scene/Entity.h"
#include <vector>
#include <cstdint>

namespace Core
{
	class Scene;
}

namespace Physics
{
	using Core::Quaternion;
	using Core::Vector3;

	// 1. Nonlinear Spring-Damper & Anti-Roll Coupling Primitives
	struct DF_API SpringDamperParams
	{
		float restLength = 0.5f;
		float minLength = 0.15f;
		float maxLength = 0.65f;
		float linearStiffness = 25000.0f;    // k1, N/m
		float cubicStiffness = 50000.0f;     // k3, N/m^3 progressive nonlinearity
		float bumpDamping = 3500.0f;         // c_bump, N*s/m when compressing
		float reboundDamping = 4500.0f;      // c_rebound, N*s/m when extending
		float bumpStopStiffness = 100000.0f; // extra stiffness when currentLength < minLength
		float maxForce = 200000.0f;
	};

	DF_API float computeSpringDamperForce(const SpringDamperParams& params, float currentLength,
		float compressionVelocity) noexcept;

	DF_API void computeAntiRollForces(float leftCompression, float rightCompression, float antiRollStiffness,
		float& outLeftDeltaForce, float& outRightDeltaForce) noexcept;

	// 2. Semi-Empirical Longitudinal/Lateral Slip & Combined-Friction Model
	struct DF_API TireSlipParams
	{
		float longitudinalStiffnessB = 10.0f;
		float longitudinalShapeC = 1.65f;
		float longitudinalPeakD = 1.0f;
		float lateralStiffnessB = 8.5f;
		float lateralShapeC = 1.30f;
		float lateralPeakD = 1.0f;
		float loadSensitivity = 0.00001f; // slight reduction of peak mu at very high vertical loads
	};

	struct DF_API TireForceResult
	{
		float longitudinalForce = 0.0f;   // Fx
		float lateralForce = 0.0f;        // Fy
		float combinedUtilization = 0.0f; // in [0, 1]
	};

	DF_API float computeLongitudinalSlipRatio(float wheelLinearSpeed, float groundForwardSpeed) noexcept;

	DF_API float computeLateralSlipAngle(float groundForwardSpeed, float groundLateralSpeed) noexcept;

	DF_API TireForceResult computeCombinedTireForces(const TireSlipParams& params, float normalLoad, float slipRatio,
		float slipAngleRad, float surfaceFriction = 1.0f) noexcept;

	// 3. Aerodynamic Drag, Lift/Downforce & Center-of-Pressure Moments
	struct DF_API AerodynamicsParams
	{
		float airDensity = 1.225f;                                  // kg/m^3
		float frontalArea = 2.2f;                                   // m^2
		float dragCoefficient = 0.32f;                              // Cd
		float downforceCoefficient = 0.85f;                         // Cl, positive = downward along local -Y
		Vector3 localCenterOfPressure = Vector3(0.0f, 0.2f, -0.3f); // offset from CoM in local body space
	};

	struct DF_API AerodynamicWrench
	{
		Vector3 worldForce = Vector3(0.0f, 0.0f, 0.0f);
		Vector3 worldTorque = Vector3(0.0f, 0.0f, 0.0f);
	};

	DF_API AerodynamicWrench computeAerodynamicWrench(const AerodynamicsParams& params, const Vector3& worldVelocity,
		const Quaternion& bodyRotation) noexcept;

	// 4. Multi-Point Ground-Contact & Surface-Alignment Solver
	struct DF_API GroundContactMount
	{
		Vector3 localMountPoint = Vector3(0.0f, 0.0f, 0.0f);
		SpringDamperParams suspension{};
		TireSlipParams tire{};
		float wheelRadius = 0.35f;
		float steerAngleRad = 0.0f;
		float drivenWheelLinearSpeed = 0.0f;
		int32_t pairedAntiRollMountIndex = -1;
		float antiRollStiffness = 5000.0f;

		// Runtime state
		float prevLength = 0.5f;
		float currentLength = 0.5f;
		bool grounded = false;
		Vector3 contactPoint = Vector3(0.0f, 0.0f, 0.0f);
		Vector3 contactNormal = Vector3(0.0f, 1.0f, 0.0f);
		float normalLoad = 0.0f;
	};

	DF_API void solveMultiPointGroundContacts(Core::Scene& scene, IPhysicsWorld& physics, Core::Entity bodyEntity,
		std::vector<GroundContactMount>& mounts, float fixedDt, uint16_t groundLayerMask = 0xFFFF);
}
