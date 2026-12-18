#include <doctest/doctest.h>
#include "Engine/Physics/AdvancedSolvers.h"
#include "Engine/Physics/PhysicsWorld.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/EngineContext.h"
#include <cmath>
#include <vector>

using namespace df;
using namespace df::physics;

TEST_CASE("Milestone 6.1: Nonlinear Spring-Damper & Anti-Roll Coupling")
{
	SpringDamperParams paramsLinear;
	paramsLinear.restLength = 0.5f;
	paramsLinear.minLength = 0.15f;
	paramsLinear.maxLength = 0.65f;
	paramsLinear.linearStiffness = 25000.0f;
	paramsLinear.cubicStiffness = 0.0f;
	paramsLinear.bumpDamping = 3500.0f;
	paramsLinear.reboundDamping = 4500.0f;
	paramsLinear.bumpStopStiffness = 100000.0f;
	paramsLinear.maxForce = 200000.0f;

	SpringDamperParams paramsNonlinear = paramsLinear;
	paramsNonlinear.cubicStiffness = 50000.0f;

	// 1. Verify progressive cubic stiffness (k3 > 0) produces strictly greater restoring force at high compression
	float currentLengthHighComp = 0.25f; // compression x = 0.5 - 0.25 = 0.25m
	float fLinear = computeSpringDamperForce(paramsLinear, currentLengthHighComp, 0.0f);
	float fNonlinear = computeSpringDamperForce(paramsNonlinear, currentLengthHighComp, 0.0f);

	CHECK(fLinear == doctest::Approx(25000.0f * 0.25f));
	CHECK(fNonlinear == doctest::Approx(25000.0f * 0.25f + 50000.0f * 0.25f * 0.25f * 0.25f));
	CHECK(fNonlinear > fLinear);

	// 2. Verify bump and rebound damping asymmetry
	float currentLengthMid = 0.40f;                                                   // compression x = 0.10m
	float fBump = computeSpringDamperForce(paramsLinear, currentLengthMid, 1.0f);     // compressing at 1 m/s
	float fRebound = computeSpringDamperForce(paramsLinear, currentLengthMid, -0.5f); // extending at -0.5 m/s

	float fStatic = computeSpringDamperForce(paramsLinear, currentLengthMid, 0.0f);
	CHECK(fBump - fStatic == doctest::Approx(3500.0f * 1.0f));
	CHECK(fStatic - fRebound == doctest::Approx(4500.0f * 0.5f));

	// 3. Verify bump-stop engages below minLength
	float currentLengthBumpStop = 0.10f; // minLength = 0.15f -> 0.05m into bump stop
	float fWithBumpStop = computeSpringDamperForce(paramsLinear, currentLengthBumpStop, 0.0f);
	float expectedBase = paramsLinear.linearStiffness * (paramsLinear.restLength - currentLengthBumpStop);
	float expectedBumpStop = paramsLinear.bumpStopStiffness * (paramsLinear.minLength - currentLengthBumpStop);
	CHECK(fWithBumpStop == doctest::Approx(expectedBase + expectedBumpStop));

	// 4. Verify extension beyond rest length never pulls down (clamped to 0)
	float currentLengthOverExtended = 0.60f; // x = -0.10m
	float fExtended = computeSpringDamperForce(paramsLinear, currentLengthOverExtended, 0.0f);
	CHECK(fExtended == 0.0f);

	// 5. Verify Anti-Roll force transfer is equal and opposite
	float leftDelta = 0.0f;
	float rightDelta = 0.0f;
	float antiRollK = 5000.0f;
	computeAntiRollForces(0.20f, 0.10f, antiRollK, leftDelta, rightDelta);

	CHECK(leftDelta == doctest::Approx((0.20f - 0.10f) * antiRollK));
	CHECK(rightDelta == doctest::Approx(-(0.20f - 0.10f) * antiRollK));
	CHECK(leftDelta + rightDelta == doctest::Approx(0.0f));
}

TEST_CASE("Milestone 6.2: Semi-Empirical Tire Slip & Friction-Ellipse Combined Grip")
{
	TireSlipParams params;
	params.longitudinalStiffnessB = 10.0f;
	params.longitudinalShapeC = 1.65f;
	params.longitudinalPeakD = 1.0f;
	params.lateralStiffnessB = 8.5f;
	params.lateralShapeC = 1.30f;
	params.lateralPeakD = 1.0f;
	params.loadSensitivity = 0.00001f;

	float normalLoad = 4000.0f;

	// 1. Slip Ratio & Slip Angle basic tests
	float slipDriving = computeLongitudinalSlipRatio(22.0f, 20.0f);
	CHECK(slipDriving == doctest::Approx(0.10f));

	float slipBraking = computeLongitudinalSlipRatio(16.0f, 20.0f);
	CHECK(slipBraking == doctest::Approx(-0.20f));

	float slipAngle = computeLateralSlipAngle(20.0f, 2.0f);
	CHECK(slipAngle == doctest::Approx(std::atan2(2.0f, 20.0f)));

	// 2. Pure Longitudinal Slip curve check
	TireForceResult resLongZero = computeCombinedTireForces(params, normalLoad, 0.0f, 0.0f, 1.0f);
	CHECK(resLongZero.longitudinalForce == doctest::Approx(0.0f));
	CHECK(resLongZero.lateralForce == doctest::Approx(0.0f));

	TireForceResult resLongPeak = computeCombinedTireForces(params, normalLoad, 0.15f, 0.0f, 1.0f);
	CHECK(resLongPeak.longitudinalForce > 0.0f);

	TireForceResult resLongHigh = computeCombinedTireForces(params, normalLoad, 0.80f, 0.0f, 1.0f);
	CHECK(resLongHigh.longitudinalForce > 0.0f);
	CHECK(resLongPeak.longitudinalForce >= resLongHigh.longitudinalForce * 0.95f);

	// 3. Pure Lateral Slip curve check
	TireForceResult resLatZero = computeCombinedTireForces(params, normalLoad, 0.0f, 0.0f, 1.0f);
	CHECK(resLatZero.lateralForce == doctest::Approx(0.0f));

	TireForceResult resLatPeak = computeCombinedTireForces(params, normalLoad, 0.0f, 0.18f, 1.0f);
	CHECK(resLatPeak.lateralForce > 0.0f);

	// 4. Combined Braking + Cornering (friction ellipse constraint)
	float combSlipRatio = 0.25f;
	float combSlipAngle = 0.20f;
	float combNormalLoad = 5000.0f;
	float surfaceFriction = 1.0f;

	TireForceResult resCombined =
		computeCombinedTireForces(params, combNormalLoad, combSlipRatio, combSlipAngle, surfaceFriction);

	float totalCombinedForce = std::sqrt(resCombined.longitudinalForce * resCombined.longitudinalForce +
										 resCombined.lateralForce * resCombined.lateralForce);

	float muEff = surfaceFriction * (1.0f - params.loadSensitivity * combNormalLoad);
	float maxCircleForce = muEff * combNormalLoad;

	// Total force magnitude sqrt(Fx^2 + Fy^2) never exceeds mu_eff * Fz + 1e-3
	CHECK(totalCombinedForce <= maxCircleForce + 0.001f);
	CHECK(resCombined.combinedUtilization <= 1.0f);
	CHECK(resCombined.combinedUtilization > 0.8f);
}

TEST_CASE("Milestone 6.3: Aerodynamic Drag, Downforce & Center-of-Pressure Pitch Torque")
{
	AerodynamicsParams params;
	params.airDensity = 1.225f;
	params.frontalArea = 2.2f;
	params.dragCoefficient = 0.32f;
	params.downforceCoefficient = 0.85f;
	params.localCenterOfPressure = Vector3(0.0f, 0.2f, -0.3f);

	Quaternion bodyRot = Quaternion(0.0f, 0.0f, 0.0f, 1.0f);

	// 1. Test speed 10 m/s
	Vector3 vel1(0.0f, 0.0f, 10.0f);
	AerodynamicWrench w1 = computeAerodynamicWrench(params, vel1, bodyRot);

	// 2. Test speed 20 m/s
	Vector3 vel2(0.0f, 0.0f, 20.0f);
	AerodynamicWrench w2 = computeAerodynamicWrench(params, vel2, bodyRot);

	// Verify quadratic scaling: doubling speed quadruples drag and downforce
	CHECK(std::abs(w2.worldForce.z) == doctest::Approx(std::abs(w1.worldForce.z) * 4.0f).epsilon(0.001f));
	CHECK(std::abs(w2.worldForce.y) == doctest::Approx(std::abs(w1.worldForce.y) * 4.0f).epsilon(0.001f));

	// Drag opposes forward velocity (-Z)
	CHECK(w1.worldForce.z < 0.0f);
	// Downforce pushes downward (-Y)
	CHECK(w1.worldForce.y < 0.0f);

	// 3. Verify off-center localCenterOfPressure generates exact r_CoP x F_aero torque
	Vector3 expectedTorque = params.localCenterOfPressure.Cross(w1.worldForce);
	CHECK(w1.worldTorque.x == doctest::Approx(expectedTorque.x).epsilon(0.0001f));
	CHECK(w1.worldTorque.y == doctest::Approx(expectedTorque.y).epsilon(0.0001f));
	CHECK(w1.worldTorque.z == doctest::Approx(expectedTorque.z).epsilon(0.0001f));
}

TEST_CASE("Milestone 6.4: Multi-Point Ground-Contact & Surface-Alignment Rig")
{
	Scene scene;
	PhysicsWorld physics;
	physics.init(Vector3(0.0f, -9.81f, 0.0f), 1.0f / 60.0f);

	// Static Ground Box: top surface at y = 0.0f
	auto floor = scene.createEntityWithUUID(df::UUID(1), "Floor");
	auto& floorCol = floor.addComponent<ColliderComponent>();
	floorCol.shape = ColliderShape::Box;
	floorCol.size = Vector3(50.0f, 1.0f, 50.0f);
	auto& floorTrans = floor.getComponent<TransformComponent>();
	floorTrans.position = Vector3(0.0f, -0.5f, 0.0f);

	// Vehicle Chassis Rig: 1200 kg
	auto car = scene.createEntityWithUUID(df::UUID(10), "CarRig");
	auto& carCol = car.addComponent<ColliderComponent>();
	carCol.shape = ColliderShape::Box;
	carCol.size = Vector3(2.0f, 0.8f, 4.0f);
	auto& carTrans = car.getComponent<TransformComponent>();
	carTrans.position = Vector3(0.0f, 1.1f, 0.0f); // Drop onto suspension

	auto& carRb = car.addComponent<RigidbodyComponent>();
	carRb.mass = 1200.0f;
	carRb.useGravity = true;
	auto& carState = car.addComponent<RigidbodyRuntimeState>();

	scene.updateTransforms();

	// Configure 4 suspension mounts: FL, FR, RL, RR
	std::vector<GroundContactMount> mounts(4);
	float halfTrack = 0.8f;
	float halfWheelbase = 1.3f;

	mounts[0].localMountPoint = Vector3(halfTrack, -0.2f, halfWheelbase); // FL
	mounts[0].pairedAntiRollMountIndex = 1;

	mounts[1].localMountPoint = Vector3(-halfTrack, -0.2f, halfWheelbase); // FR
	mounts[1].pairedAntiRollMountIndex = 0;

	mounts[2].localMountPoint = Vector3(halfTrack, -0.2f, -halfWheelbase); // RL
	mounts[2].pairedAntiRollMountIndex = 3;

	mounts[3].localMountPoint = Vector3(-halfTrack, -0.2f, -halfWheelbase); // RR
	mounts[3].pairedAntiRollMountIndex = 2;

	for (auto& m : mounts)
	{
		m.suspension.restLength = 0.5f;
		m.suspension.minLength = 0.15f;
		m.suspension.maxLength = 0.65f;
		m.suspension.linearStiffness = 25000.0f;
		m.suspension.cubicStiffness = 50000.0f;
		m.suspension.bumpDamping = 3500.0f;
		m.suspension.reboundDamping = 4500.0f;
		m.wheelRadius = 0.35f;
		m.antiRollStiffness = 5000.0f;
	}

	// Step 180 ticks (3 seconds)
	constexpr float dt = 1.0f / 60.0f;
	for (int tick = 0; tick < 180; ++tick)
	{
		solveMultiPointGroundContacts(scene, physics, car, mounts, dt);
		physics.step(scene, dt);
		df::EngineContext::get().frameArena.reset();
	}

	// Verify the chassis settles stably near suspension equilibrium height without NaN or oscillation divergence
	CHECK(!std::isnan(carTrans.position.y));
	CHECK(!std::isinf(carTrans.position.y));
	CHECK(carTrans.position.y > 0.6f);
	CHECK(carTrans.position.y < 0.95f);
	CHECK(std::abs(carState.linearVelocity.y) < 0.1f);

	for (const auto& m : mounts)
	{
		CHECK(m.grounded == true);
		CHECK(m.normalLoad > 1000.0f);
	}
}

namespace
{
	// Floor plus four jointed pairs: distance to a world anchor, ball-socket, motorised hinge with limits, fixed.
	// Returns the distance joint id.
	// Body A: Suspended via Distance Joint from static anchor at (0, 5, 0)
	uint32_t addDistanceJointBody(Scene& scene, PhysicsWorld& physics)
	{
		auto bodyA = scene.createEntityWithUUID(df::UUID(10), "BodyA");
		auto& bACol = bodyA.addComponent<ColliderComponent>();
		bACol.shape = ColliderShape::Sphere;
		bACol.radius = 0.5f;
		auto& bARb = bodyA.addComponent<RigidbodyComponent>();
		bARb.mass = 2.0f;
		auto& bATrans = bodyA.getComponent<TransformComponent>();
		bATrans.position = Vector3(0.0f, 3.5f, 0.0f);
		bodyA.addComponent<RigidbodyRuntimeState>();

		JointConstraint distJoint{};
		distJoint.type = JointType::Distance;
		distJoint.entityAUuid = 10;
		distJoint.entityBUuid = 0; // static world anchor
		distJoint.localAnchorA = Vector3(0.0f, 0.5f, 0.0f);
		distJoint.localAnchorB = Vector3(0.0f, 5.0f, 0.0f);
		distJoint.minDistance = 0.5f;
		distJoint.maxDistance = 1.5f;
		return physics.addJoint(distJoint);
	}

	// Body B and Body C: Connected via BallSocket Joint
	uint32_t addBallSocketPair(Scene& scene, PhysicsWorld& physics)
	{
		auto bodyB = scene.createEntityWithUUID(df::UUID(20), "BodyB");
		auto& bBCol = bodyB.addComponent<ColliderComponent>();
		bBCol.shape = ColliderShape::Box;
		bBCol.size = Vector3(1.0f, 1.0f, 1.0f);
		auto& bBRb = bodyB.addComponent<RigidbodyComponent>();
		bBRb.mass = 1.5f;
		bBRb.isKinematic = true; // Kinematic anchor
		auto& bBTrans = bodyB.getComponent<TransformComponent>();
		bBTrans.position = Vector3(5.0f, 4.0f, 0.0f);
		bodyB.addComponent<RigidbodyRuntimeState>();

		auto bodyC = scene.createEntityWithUUID(df::UUID(21), "BodyC");
		auto& bCCol = bodyC.addComponent<ColliderComponent>();
		bCCol.shape = ColliderShape::Box;
		bCCol.size = Vector3(1.0f, 1.0f, 1.0f);
		auto& bCRb = bodyC.addComponent<RigidbodyComponent>();
		bCRb.mass = 1.0f;
		auto& bCTrans = bodyC.getComponent<TransformComponent>();
		bCTrans.position = Vector3(5.0f, 2.5f, 0.0f);
		bodyC.addComponent<RigidbodyRuntimeState>();

		JointConstraint ballSocket{};
		ballSocket.type = JointType::BallSocket;
		ballSocket.entityAUuid = 20;
		ballSocket.entityBUuid = 21;
		ballSocket.localAnchorA = Vector3(0.0f, -0.75f, 0.0f);
		ballSocket.localAnchorB = Vector3(0.0f, 0.75f, 0.0f);
		return physics.addJoint(ballSocket);
	}

	// Body D: Hinge joint with motor and angular limits
	uint32_t addMotorHingeBody(Scene& scene, PhysicsWorld& physics)
	{
		auto bodyD = scene.createEntityWithUUID(df::UUID(30), "BodyD");
		auto& bDCol = bodyD.addComponent<ColliderComponent>();
		bDCol.shape = ColliderShape::Box;
		bDCol.size = Vector3(0.5f, 2.0f, 0.5f);
		auto& bDRb = bodyD.addComponent<RigidbodyComponent>();
		bDRb.mass = 1.0f;
		bDRb.useGravity = false;
		auto& bDTrans = bodyD.getComponent<TransformComponent>();
		bDTrans.position = Vector3(-5.0f, 3.0f, 0.0f);
		bodyD.addComponent<RigidbodyRuntimeState>();

		JointConstraint hinge{};
		hinge.type = JointType::Hinge;
		hinge.entityAUuid = 30;
		hinge.entityBUuid = 0; // anchored to world
		hinge.localAnchorA = Vector3(0.0f, 1.0f, 0.0f);
		hinge.localAnchorB = Vector3(-5.0f, 4.0f, 0.0f);
		hinge.localAxisA = Vector3(1.0f, 0.0f, 0.0f);
		hinge.localAxisB = Vector3(1.0f, 0.0f, 0.0f);
		hinge.enableAngularLimits = true;
		hinge.minAngleRad = -0.5f;
		hinge.maxAngleRad = 0.5f;
		hinge.enableMotor = true;
		hinge.targetMotorVelocity = 2.0f;
		hinge.maxMotorTorque = 50.0f;
		return physics.addJoint(hinge);
	}

	// Body E and Body F: Fixed Joint
	uint32_t addFixedJointPair(Scene& scene, PhysicsWorld& physics)
	{
		auto bodyE = scene.createEntityWithUUID(df::UUID(40), "BodyE");
		auto& bECol = bodyE.addComponent<ColliderComponent>();
		bECol.shape = ColliderShape::Box;
		bECol.size = Vector3(1.0f, 1.0f, 1.0f);
		auto& bERb = bodyE.addComponent<RigidbodyComponent>();
		bERb.mass = 2.0f;
		auto& bETrans = bodyE.getComponent<TransformComponent>();
		bETrans.position = Vector3(0.0f, 1.5f, 5.0f);
		bodyE.addComponent<RigidbodyRuntimeState>();

		auto bodyF = scene.createEntityWithUUID(df::UUID(41), "BodyF");
		auto& bFCol = bodyF.addComponent<ColliderComponent>();
		bFCol.shape = ColliderShape::Box;
		bFCol.size = Vector3(1.0f, 1.0f, 1.0f);
		auto& bFRb = bodyF.addComponent<RigidbodyComponent>();
		bFRb.mass = 1.0f;
		auto& bFTrans = bodyF.getComponent<TransformComponent>();
		bFTrans.position = Vector3(0.0f, 2.5f, 5.0f);
		bodyF.addComponent<RigidbodyRuntimeState>();

		JointConstraint fixedJoint{};
		fixedJoint.type = JointType::Fixed;
		fixedJoint.entityAUuid = 40;
		fixedJoint.entityBUuid = 41;
		fixedJoint.localAnchorA = Vector3(0.0f, 0.5f, 0.0f);
		fixedJoint.localAnchorB = Vector3(0.0f, -0.5f, 0.0f);
		return physics.addJoint(fixedJoint);
	}

	uint32_t addJointTestBodies(Scene& scene, PhysicsWorld& physics)
	{
		// Static Ground
		auto floor = scene.createEntityWithUUID(df::UUID(1), "Floor");
		auto& floorCol = floor.addComponent<ColliderComponent>();
		floorCol.shape = ColliderShape::Box;
		floorCol.size = Vector3(50.0f, 1.0f, 50.0f);
		auto& floorTrans = floor.getComponent<TransformComponent>();
		floorTrans.position = Vector3(0.0f, -0.5f, 0.0f);

		const uint32_t distJointId = addDistanceJointBody(scene, physics);
		CHECK(distJointId > 0);
		CHECK(addBallSocketPair(scene, physics) > 0);
		CHECK(addMotorHingeBody(scene, physics) > 0);
		CHECK(addFixedJointPair(scene, physics) > 0);

		return distJointId;
	}
}

TEST_CASE("Milestone 6.5 & 6.6: Multi-Body Joints (Distance, BallSocket, Hinge, Fixed) & Deterministic Replay")
{
	Scene scene;
	PhysicsWorld physics;
	physics.init(Vector3(0.0f, -9.81f, 0.0f), 1.0f / 60.0f);

	const uint32_t distJointId = addJointTestBodies(scene, physics);

	scene.updateTransforms();
	CHECK(physics.getJoints().size() == 4);

	// Step 50 ticks
	constexpr float dt = 1.0f / 60.0f;
	for (int tick = 0; tick < 50; ++tick)
	{
		physics.step(scene, dt);
		df::EngineContext::get().frameArena.reset();
	}

	// Capture state snapshot at tick 50
	PhysicsStateSnapshot snapshotAt50 = physics.captureState(scene);
	CHECK(snapshotAt50.joints.size() == 4);
	uint64_t hashAt50 = physics.computeStateHash(scene);

	// Simulate further 250 ticks (to tick 300) -> Run A
	for (int tick = 0; tick < 250; ++tick)
	{
		physics.step(scene, dt);
		df::EngineContext::get().frameArena.reset();
	}
	uint64_t hashAt300_RunA = physics.computeStateHash(scene);

	// Restore state to tick 50
	physics.applyState(scene, snapshotAt50);
	scene.updateTransforms();
	uint64_t hashRestored = physics.computeStateHash(scene);
	CHECK(hashRestored == hashAt50);
	CHECK(physics.getJoints().size() == 4);

	// Re-simulate 250 ticks (to tick 300) -> Run B
	for (int tick = 0; tick < 250; ++tick)
	{
		physics.step(scene, dt);
		df::EngineContext::get().frameArena.reset();
	}
	uint64_t hashAt300_RunB = physics.computeStateHash(scene);

	// Verify exact deterministic replay
	CHECK(hashAt300_RunA == hashAt300_RunB);

	// Test removeJoint and clearJoints
	CHECK(physics.removeJoint(distJointId) == true);
	CHECK(physics.getJoints().size() == 3);
	physics.clearJoints();
	CHECK(physics.getJoints().empty());
}
