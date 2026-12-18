#pragma once
#include "Engine/Physics/PhysicsWorldInternal.h"

// Per-joint solvers used by PhysicsWorld::solveJointConstraints (PhysicsJointSolvers.cpp).
namespace df::physics::detail
{
	// Per-joint body state gathered once by solveJointConstraints.
	struct JointBodies
	{
		df::TransformComponent* transA;
		df::RigidbodyRuntimeState* stateA;
		bool dynamicA;
		float invMassA;
		Vector3 invInertiaA;
		df::TransformComponent* transBPtr;
		df::RigidbodyRuntimeState* stateB;
		bool dynamicB;
		float invMassB;
		Vector3 invInertiaB;
		float totalInvMass;
		Vector3 worldAnchorA;
		Vector3 rA;
		Vector3 pointVelA;
		Vector3 worldAnchorB;
		Vector3 rB;
		Vector3 pointVelB;
		df::Quaternion rotB;
	};

	void solveDistanceJoint(const JointConstraint& j, const JointBodies& s, float fixedTimeStep, int solverIterations);

	void solveAnchoredJoint(const JointConstraint& j, const JointBodies& s, float fixedTimeStep, int solverIterations);
}
