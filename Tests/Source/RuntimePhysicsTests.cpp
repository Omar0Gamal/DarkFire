#include <doctest/doctest.h>
#include "Engine/Platform/Input.h"
#include "Engine/Platform/KeyCodes.h"
#include "Engine/Runtime/LayerStack.h"
#include "Engine/Runtime/Config.h"
#include "Engine/Core/Scripting/ScriptableEntity.h"
#include "Engine/Core/Scripting/ScriptRegistry.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Serialization/SceneSerializer.h"
#include "Engine/Physics/PhysicsWorld.h"
#include "Engine/Core/Math/Math.h"
#include <memory>
#include <cmath>

using df::Vector3;

namespace
{
	class TestScriptA : public df::ScriptableEntity
	{
	public:
		int createCount = 0;
		int startCount = 0;
		int updateCount = 0;
		int fixedUpdateCount = 0;
		int lateUpdateCount = 0;
		int destroyCount = 0;
		int collisionEnterCount = 0;
		int collisionExitCount = 0;
		int triggerEnterCount = 0;
		int triggerExitCount = 0;

		void onCreate() override { ++createCount; }
		void onStart() override { ++startCount; }
		void onUpdate(float dt) override
		{
			(void)dt;
			++updateCount;
		}
		void onFixedUpdate(float fixedDt) override
		{
			(void)fixedDt;
			++fixedUpdateCount;
		}
		void onLateUpdate(float dt) override
		{
			(void)dt;
			++lateUpdateCount;
		}
		void onDestroy() override { ++destroyCount; }
		void onCollisionEnter(df::Entity other) override
		{
			(void)other;
			++collisionEnterCount;
		}
		void onCollisionExit(df::Entity other) override
		{
			(void)other;
			++collisionExitCount;
		}
		void onTriggerEnter(df::Entity other) override
		{
			(void)other;
			++triggerEnterCount;
		}
		void onTriggerExit(df::Entity other) override
		{
			(void)other;
			++triggerExitCount;
		}
	};
}

TEST_SUITE("Milestone P5: Runtime, Scripting & Physics")
{
	TEST_CASE("P5.2 - Native Scripting & ScriptRegistry lifecycle")
	{
		df::ScriptRegistry::get().clear();
		df::ScriptRegistry::get().registerScript<TestScriptA>("TestScriptA");

		CHECK(df::ScriptRegistry::get().isRegistered("TestScriptA"));
		CHECK_FALSE(df::ScriptRegistry::get().isRegistered("NonExistentScript"));

		auto scriptInst = df::ScriptRegistry::get().instantiate("TestScriptA");
		REQUIRE(scriptInst.get() != nullptr);

		df::Scene scene;
		auto ent = scene.createEntity("TestActor");
		scriptInst->bind(ent, &scene);

		auto* casted = dynamic_cast<TestScriptA*>(scriptInst.get());
		REQUIRE(casted != nullptr);

		casted->onCreate();
		casted->onStart();
		casted->onFixedUpdate(1.0f / 60.0f);
		casted->onUpdate(0.016f);
		casted->onLateUpdate(0.016f);
		casted->onDestroy();

		CHECK(casted->createCount == 1);
		CHECK(casted->startCount == 1);
		CHECK(casted->fixedUpdateCount == 1);
		CHECK(casted->updateCount == 1);
		CHECK(casted->lateUpdateCount == 1);
		CHECK(casted->destroyCount == 1);
	}

	TEST_CASE("P5.2 - ScriptsComponent preserves unrecognized scripts as MissingScriptData")
	{
		df::Scene scene;
		auto ent = scene.createEntity("CustomActor");
		auto& sc = ent.addComponent<df::ScriptsComponent>();
		sc.addScript("KnownScript");
		sc.missingScripts.push_back(df::MissingScriptData{"FutureModuleScript", "{\"speed\": 10.5}"});

		df::SceneSerializer serializer(&scene);
		std::string jsonStr = serializer.serializeToString();

		df::Scene deserializedScene;
		df::SceneSerializer deserializer(&deserializedScene);
		bool success = deserializer.deserializeFromString(jsonStr);
		REQUIRE(success);

		auto loadedEnt = deserializedScene.findEntityByName("CustomActor");
		REQUIRE(loadedEnt.isValid());
		REQUIRE(loadedEnt.hasComponent<df::ScriptsComponent>());

		const auto& loadedSC = loadedEnt.getComponent<df::ScriptsComponent>();
		REQUIRE(loadedSC.scripts.size() == 1);
		CHECK(loadedSC.scripts[0].scriptName == "KnownScript");
		REQUIRE(loadedSC.missingScripts.size() == 1);
		CHECK(loadedSC.missingScripts[0].scriptName == "FutureModuleScript");
		CHECK(loadedSC.missingScripts[0].rawJson == "{\"speed\": 10.5}");
	}

	TEST_CASE("P5.3 - PhysicsWorld gravity integration over 60 steps")
	{
		df::physics::PhysicsWorld physics;
		Vector3 gravity(0.0f, -9.81f, 0.0f);
		float dt = 1.0f / 60.0f;
		physics.init(gravity, dt);

		df::Scene scene;
		auto ball = scene.createEntity("FallingBall");
		auto& trans = ball.getComponent<df::TransformComponent>();
		trans.position = Vector3(0.0f, 10.0f, 0.0f);

		auto& rb = ball.addComponent<df::RigidbodyComponent>();
		rb.useGravity = true;
		rb.drag = 0.0f; // No drag for analytical verification

		for (int step = 0; step < 60; ++step)
		{
			physics.step(scene, dt);
		}

		// Analytical: t = 1.0s, v = gt = -9.81 m/s, y = y0 + 0.5 * g * t^2
		auto* state = ball.tryGetComponent<df::RigidbodyRuntimeState>();
		REQUIRE(state != nullptr);
		CHECK(state->linearVelocity.y == doctest::Approx(-9.81f).epsilon(0.05f));

		// Position after 60 steps with Euler integration
		CHECK(trans.position.y < 10.0f);
		CHECK(trans.position.y == doctest::Approx(5.095f).epsilon(0.1f));
	}

	TEST_CASE("P5.3 - PhysicsWorld collision resolution and bounce")
	{
		df::physics::PhysicsWorld physics;
		physics.init(Vector3(0.0f, 0.0f, 0.0f), 1.0f / 60.0f); // Zero gravity

		df::Scene scene;

		// Static wall at x = 2
		auto wall = scene.createEntity("Wall");
		auto& wallTrans = wall.getComponent<df::TransformComponent>();
		wallTrans.position = Vector3(2.0f, 0.0f, 0.0f);
		auto& wallCol = wall.addComponent<df::ColliderComponent>();
		wallCol.shape = df::ColliderShape::Box;
		wallCol.size = Vector3(1.0f, 10.0f, 10.0f);

		// Dynamic sphere at x = 1.2 moving right at +10 m/s
		auto sphere = scene.createEntity("Sphere");
		auto& sphereTrans = sphere.getComponent<df::TransformComponent>();
		sphereTrans.position = Vector3(1.2f, 0.0f, 0.0f);
		auto& sphereCol = sphere.addComponent<df::ColliderComponent>();
		sphereCol.shape = df::ColliderShape::Sphere;
		sphereCol.radius = 0.5f;

		auto& sphereRb = sphere.addComponent<df::RigidbodyComponent>();
		sphereRb.mass = 1.0f;
		sphereRb.restitution = 1.0f; // Perfect elastic collision
		sphereRb.drag = 0.0f;
		sphereRb.useGravity = false;

		auto& state = scene.getRegistry().emplace<df::RigidbodyRuntimeState>(sphere.getHandle());
		state.linearVelocity = Vector3(10.0f, 0.0f, 0.0f);

		// Step physics
		physics.step(scene, 1.0f / 60.0f);

		// Sphere should have bounced back with negative X velocity
		CHECK(state.linearVelocity.x < 0.0f);
		CHECK(state.linearVelocity.x == doctest::Approx(-10.0f).epsilon(0.01f));
	}

	TEST_CASE("P5.3 - Box-Sphere deep penetration resolution prevents ground clipping")
	{
		df::physics::PhysicsWorld physics;
		physics.init(Vector3(0.0f, 0.0f, 0.0f), 1.0f / 60.0f);

		df::Scene scene;

		// Static ground box at y = -0.5, size = (50, 1, 50) -> top face is y = 0.0
		auto ground = scene.createEntity("Ground");
		auto& gTrans = ground.getComponent<df::TransformComponent>();
		gTrans.position = Vector3(0.0f, -0.5f, 0.0f);
		auto& gCol = ground.addComponent<df::ColliderComponent>();
		gCol.shape = df::ColliderShape::Box;
		gCol.size = Vector3(50.0f, 1.0f, 50.0f);

		// Dynamic sphere with radius = 0.5 placed with center at y = -0.05 (inside the box)
		auto sphere = scene.createEntity("Sphere");
		auto& sTrans = sphere.getComponent<df::TransformComponent>();
		sTrans.position = Vector3(0.0f, -0.05f, 0.0f);
		auto& sCol = sphere.addComponent<df::ColliderComponent>();
		sCol.shape = df::ColliderShape::Sphere;
		sCol.radius = 0.5f;

		auto& sRb = sphere.addComponent<df::RigidbodyComponent>();
		sRb.mass = 1.0f;
		sRb.restitution = 0.0f;
		sRb.useGravity = false;

		physics.step(scene, 1.0f / 60.0f);

		// Positional correction must push the sphere center completely out to y >= 0.5f
		CHECK(sTrans.position.y >= 0.5f);
		CHECK(sTrans.position.y == doctest::Approx(0.5f).epsilon(0.001f));
	}

	TEST_CASE("P5.3 - OBB vs OBB SAT collision detects rotated box intersection")
	{
		df::physics::PhysicsWorld physics;
		physics.init(Vector3(0.0f, 0.0f, 0.0f), 1.0f / 60.0f);

		df::Scene scene;

		// Box A at (0, 0, 0), size (1, 1, 1), unrotated
		auto boxA = scene.createEntity("BoxA");
		auto& aTrans = boxA.getComponent<df::TransformComponent>();
		aTrans.position = Vector3(0.0f, 0.0f, 0.0f);
		auto& aCol = boxA.addComponent<df::ColliderComponent>();
		aCol.shape = df::ColliderShape::Box;
		aCol.size = Vector3(1.0f, 1.0f, 1.0f);

		// Box B at (1.1, 0, 0), size (1, 1, 1), rotated 45 degrees around Y
		// Unrotated: right edge of A is 0.5, left edge of B is 1.1 - 0.5 = 0.6 (no AABB collision).
		// Rotated 45 deg: corner of B extends by 0.5 * sqrt(2) = 0.707, reaching 1.1 - 0.707 = 0.393 (< 0.5).
		// OBB SAT MUST detect this collision and resolve it!
		auto boxB = scene.createEntity("BoxB");
		auto& bTrans = boxB.getComponent<df::TransformComponent>();
		bTrans.position = Vector3(1.1f, 0.0f, 0.0f);
		bTrans.setEulerDegrees(Vector3(0.0f, 45.0f, 0.0f));
		auto& bCol = boxB.addComponent<df::ColliderComponent>();
		bCol.shape = df::ColliderShape::Box;
		bCol.size = Vector3(1.0f, 1.0f, 1.0f);

		auto& bRb = boxB.addComponent<df::RigidbodyComponent>();
		bRb.mass = 1.0f;
		bRb.isKinematic = false;
		bRb.useGravity = false;

		physics.step(scene, 1.0f / 60.0f);

		// Positional correction must push Box B rightward away from Box A
		CHECK(bTrans.position.x > 1.1f);
	}

	TEST_CASE("P5.3 - Trigger detection dispatches enter/exit without physical response")
	{
		df::ScriptRegistry::get().clear();
		df::ScriptRegistry::get().registerScript<TestScriptA>("TestScriptA");

		df::physics::PhysicsWorld physics;
		physics.init(Vector3(0.0f, 0.0f, 0.0f), 1.0f / 60.0f);

		df::Scene scene;

		// Trigger zone at (0, 0, 0)
		auto triggerEnt = scene.createEntity("TriggerZone");
		auto& tCol = triggerEnt.addComponent<df::ColliderComponent>();
		tCol.shape = df::ColliderShape::Box;
		tCol.size = Vector3(2.0f, 2.0f, 2.0f);
		tCol.isTrigger = true;

		auto& tSc = triggerEnt.addComponent<df::ScriptsComponent>();
		tSc.addScript("TestScriptA");
		auto tScriptInst = df::ScriptRegistry::get().instantiate("TestScriptA");
		tScriptInst->bind(triggerEnt, &scene);
		tSc.scripts[0].instance = tScriptInst;
		tSc.scripts[0].isStarted = true;

		// Moving entity entering trigger
		auto actor = scene.createEntity("Actor");
		actor.getComponent<df::TransformComponent>().position = Vector3(0.0f, 0.0f, 0.0f);
		auto& aCol = actor.addComponent<df::ColliderComponent>();
		aCol.shape = df::ColliderShape::Sphere;
		aCol.radius = 0.5f;

		// Step 1: Actor is inside trigger -> trigger enter
		physics.step(scene, 1.0f / 60.0f);

		auto* script = dynamic_cast<TestScriptA*>(tSc.scripts[0].instance.get());
		REQUIRE(script != nullptr);
		CHECK(script->triggerEnterCount == 1);
		CHECK(script->triggerExitCount == 0);

		// Move actor far outside trigger
		actor.getComponent<df::TransformComponent>().position = Vector3(100.0f, 0.0f, 0.0f);

		// Step 2: Actor moved away -> trigger exit
		physics.step(scene, 1.0f / 60.0f);
		CHECK(script->triggerEnterCount == 1);
		CHECK(script->triggerExitCount == 1);
	}

	TEST_CASE("P5.3 - 16x16 Collision matrix layer filtering")
	{
		df::physics::PhysicsWorld physics;
		physics.init(Vector3(0.0f, 0.0f, 0.0f), 1.0f / 60.0f);

		// Layer 1 and Layer 2 do NOT collide
		std::array<uint16_t, 16> matrix{};
		matrix.fill(0xFFFF);
		matrix[1] &= ~(1 << 2); // Layer 1 does not collide with Layer 2
		matrix[2] &= ~(1 << 1); // Layer 2 does not collide with Layer 1
		physics.setCollisionMatrix(matrix);

		df::Scene scene;

		auto entA = scene.createEntity("EntityA");
		entA.getComponent<df::TransformComponent>().position = Vector3(0.0f, 0.0f, 0.0f);
		auto& colA = entA.addComponent<df::ColliderComponent>();
		colA.shape = df::ColliderShape::Sphere;
		colA.radius = 1.0f;
		colA.layer = 1;

		auto entB = scene.createEntity("EntityB");
		entB.getComponent<df::TransformComponent>().position = Vector3(0.5f, 0.0f, 0.0f);
		auto& colB = entB.addComponent<df::ColliderComponent>();
		colB.shape = df::ColliderShape::Sphere;
		colB.radius = 1.0f;
		colB.layer = 2;

		auto& rbB = entB.addComponent<df::RigidbodyComponent>();
		rbB.mass = 1.0f;
		rbB.drag = 0.0f;
		rbB.useGravity = false;
		auto& stateB = scene.getRegistry().emplace<df::RigidbodyRuntimeState>(entB.getHandle());
		stateB.linearVelocity = Vector3(5.0f, 0.0f, 0.0f);

		physics.step(scene, 1.0f / 60.0f);

		// Because layer 1 and 2 don't collide, entB should pass right through without velocity change
		CHECK(stateB.linearVelocity.x == doctest::Approx(5.0f));
	}

	TEST_CASE("P5.3 - Physics raycasting")
	{
		df::physics::PhysicsWorld physics;
		physics.init(Vector3(0.0f, 0.0f, 0.0f), 1.0f / 60.0f);

		df::Scene scene;

		// Sphere at (0, 0, 10)
		auto sphere = scene.createEntity("TargetSphere");
		sphere.getComponent<df::TransformComponent>().position = Vector3(0.0f, 0.0f, 10.0f);
		auto& col = sphere.addComponent<df::ColliderComponent>();
		col.shape = df::ColliderShape::Sphere;
		col.radius = 1.0f;

		df::physics::RaycastHit hit;
		bool hasHit = physics.raycast(scene, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 1.0f), 50.0f, hit);

		REQUIRE(hasHit);
		CHECK(hit.hasHit);
		CHECK(hit.distance == doctest::Approx(9.0f)); // 10.0 - radius 1.0
		CHECK(hit.point.z == doctest::Approx(9.0f));
		CHECK(hit.entity == sphere);
	}
}
