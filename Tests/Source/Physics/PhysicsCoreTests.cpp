#include <doctest/doctest.h>
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Renderer/SceneExtraction.h"
#include "Engine/Physics/BVH.h"
#include "Engine/Physics/PhysicsWorld.h"
#include "Engine/Physics/PhysicsCollisionNarrowphase.h"
#include "Engine/Core/EngineContext.h"
#include <cmath>
#include <vector>
#include <cstdint>

using namespace df;
using namespace df::physics;

TEST_CASE("Milestone 3.1: Decoupled 60 Hz Physics & Sub-Frame Transform Interpolation")
{
	// 1. Verify TransformComponent Interpolation
	TransformComponent tc(Vector3(0.0f, 10.0f, 0.0f), Quaternion(0.0f, 0.0f, 0.0f, 1.0f), Vector3(1.0f, 1.0f, 1.0f));
	tc.syncPreviousTransform(); // prevPosition = (0, 10, 0)

	// Simulate physics step advancing entity to y = 20
	tc.position = Vector3(0.0f, 20.0f, 0.0f);

	Matrix m0 = tc.getInterpolatedMatrix(0.0f);
	CHECK(math::getTranslation(m0).y == doctest::Approx(10.0f));

	Matrix mHalf = tc.getInterpolatedMatrix(0.5f);
	CHECK(math::getTranslation(mHalf).y == doctest::Approx(15.0f));

	Matrix m1 = tc.getInterpolatedMatrix(1.0f);
	CHECK(math::getTranslation(m1).y == doctest::Approx(20.0f));

	// 2. Verify scene extraction with alpha and explicit interpolation policy
	Scene scene;
	auto camEntity = scene.createEntity("MainCamera");
	auto& cam = camEntity.addComponent<CameraComponent>();
	cam.isPrimary = true;
	auto& camTrans = camEntity.getComponent<TransformComponent>();
	camTrans.position = Vector3(0.0f, 5.0f, -10.0f);
	camTrans.syncPreviousTransform();
	camTrans.position = Vector3(0.0f, 5.0f, 0.0f); // Variable freelook moved camera forward
	scene.updateTransforms();

	auto meshEntity = scene.createEntity("MovingMesh");
	auto& meshComp = meshEntity.addComponent<MeshRendererComponent>();
	meshComp.meshPath = "Mesh.obj";
	auto& meshTrans = meshEntity.getComponent<TransformComponent>();
	meshTrans.interpolate = true; // Explicit simulation tick ownership
	meshTrans.position = Vector3(0.0f, 10.0f, 0.0f);
	meshTrans.syncPreviousTransform();
	meshTrans.position = Vector3(0.0f, 30.0f, 0.0f); // Physics moved it to 30
	scene.updateTransforms();

	renderer::RenderScene renderScene;
	extractRenderScene(scene, renderScene, 16.0f / 9.0f, 0.5f);

	// By default, camera does NOT interpolate against fixed step (no rubber-banding)
	CHECK(renderScene.camera.position.z == doctest::Approx(0.0f));

	REQUIRE(renderScene.meshes.size() == 1);
	Vector3 extractedPos = math::getTranslation(renderScene.meshes[0].world);
	CHECK(extractedPos.y == doctest::Approx(20.0f)); // Lerp(10, 30, 0.5) = 20

	// If explicit camera interpolation is enabled:
	cam.interpolate = true;
	extractRenderScene(scene, renderScene, 16.0f / 9.0f, 0.5f);
	CHECK(renderScene.camera.position.z == doctest::Approx(-5.0f)); // Lerp(-10, 0, 0.5) = -5
}

TEST_CASE("Milestone 3.1: Per-Instance Motion Vectors (prevWorld) & Teleport Discontinuity Reset")
{
	Scene scene;

	// Primary camera
	auto camEntity = scene.createEntity("PrimaryCamera");
	auto& cam = camEntity.addComponent<CameraComponent>();
	cam.isPrimary = true;
	auto& camTrans = camEntity.getComponent<TransformComponent>();
	camTrans.position = Vector3(0.0f, 5.0f, -10.0f);
	camTrans.syncPreviousTransform();

	// Moving mesh renderer entity with interpolate = true
	auto meshEntity = scene.createEntity("MovingMesh");
	auto& meshComp = meshEntity.addComponent<MeshRendererComponent>();
	meshComp.meshPath = "TestMesh.obj";
	auto& meshTrans = meshEntity.getComponent<TransformComponent>();
	meshTrans.interpolate = true;

	// Set position to (0, 10, 0), syncPreviousTransform(), move to (0, 30, 0)
	meshTrans.position = Vector3(0.0f, 10.0f, 0.0f);
	meshTrans.syncPreviousTransform();
	meshTrans.position = Vector3(0.0f, 30.0f, 0.0f);
	scene.updateTransforms();

	renderer::RenderScene renderScene;
	extractRenderScene(scene, renderScene, 16.0f / 9.0f, 0.5f);

	REQUIRE(renderScene.meshes.size() == 1);
	CHECK(math::getTranslation(renderScene.meshes[0].world).y == doctest::Approx(20.0f));
	CHECK(math::getTranslation(renderScene.meshes[0].prevWorld).y == doctest::Approx(10.0f));

	// Call meshTrans.teleport(Vector3(100.0f, 50.0f, -20.0f))
	meshTrans.teleport(Vector3(100.0f, 50.0f, -20.0f));
	scene.updateTransforms();
	extractRenderScene(scene, renderScene, 16.0f / 9.0f, 0.5f);

	REQUIRE(renderScene.meshes.size() == 1);
	Vector3 worldPos = math::getTranslation(renderScene.meshes[0].world);
	Vector3 prevWorldPos = math::getTranslation(renderScene.meshes[0].prevWorld);
	CHECK(worldPos.x == doctest::Approx(100.0f));
	CHECK(worldPos.y == doctest::Approx(50.0f));
	CHECK(worldPos.z == doctest::Approx(-20.0f));
	CHECK(prevWorldPos.x == doctest::Approx(100.0f));
	CHECK(prevWorldPos.y == doctest::Approx(50.0f));
	CHECK(prevWorldPos.z == doctest::Approx(-20.0f));
	CHECK(renderScene.meshes[0].teleportGeneration >= 1);
}

TEST_CASE("Milestone 3.2: Sphere vs TriangleMesh Narrowphase Contact Resolution")
{
	// Create horizontal ground triangle at y = 0
	std::vector<Vector3> vertices = {Vector3(-5.0f, 0.0f, -5.0f), Vector3(5.0f, 0.0f, -5.0f),
		Vector3(0.0f, 0.0f, 5.0f)};
	std::vector<uint32_t> indices = {0, 1, 2};

	auto colMesh = std::make_shared<CollisionMesh>();
	colMesh->vertices = vertices;
	colMesh->indices = indices;
	colMesh->bvh = std::make_shared<BVH>();
	colMesh->bvh->build(vertices, indices);
	colMesh->boundsMin = colMesh->bvh->getBoundsMin();
	colMesh->boundsMax = colMesh->bvh->getBoundsMax();

	ColliderComponent meshCol;
	meshCol.shape = ColliderShape::TriangleMesh;
	meshCol.collisionMesh = colMesh;
	TransformComponent meshTrans(Vector3(0.0f, 0.0f, 0.0f), Quaternion(0.0f, 0.0f, 0.0f, 1.0f),
		Vector3(1.0f, 1.0f, 1.0f));

	ColliderComponent sphereCol;
	sphereCol.shape = ColliderShape::Sphere;
	sphereCol.radius = 1.0f;
	// Position sphere at y = 0.6 (penetrating ground by 0.4)
	TransformComponent sphereTrans(Vector3(0.0f, 0.6f, 0.0f), Quaternion(0.0f, 0.0f, 0.0f, 1.0f),
		Vector3(1.0f, 1.0f, 1.0f));

	Vector3 outNormal;
	float outPenetration = 0.0f;
	bool collided = testColliderPair(sphereCol, sphereTrans, meshCol, meshTrans, outNormal, outPenetration);

	CHECK(collided == true);
	CHECK(outPenetration == doctest::Approx(0.4f).epsilon(0.01f));
	CHECK(outNormal.y == doctest::Approx(1.0f));

	// Raycast against triangle mesh collider
	float rayT = 0.0f;
	Vector3 rayNorm;
	bool rayHit = raycastCollider(meshCol, meshTrans, Vector3(0.0f, 5.0f, 0.0f), Vector3(0.0f, -1.0f, 0.0f), 10.0f,
		rayT, rayNorm);
	CHECK(rayHit == true);
	CHECK(rayT == doctest::Approx(5.0f));
}

namespace
{
	// 1. Off-center collision imparting angular velocity and rotating transform.rotation
	void checkOffCenterCollisionImpartingAngularVelocity(PhysicsWorld& physics)
	{
		Scene sceneOffCenter;
		auto boxA = sceneOffCenter.createEntity("BoxA");
		auto& colA = boxA.addComponent<ColliderComponent>();
		colA.shape = ColliderShape::Box;
		colA.size = Vector3(1.0f, 1.0f, 1.0f);
		auto& rbA = boxA.addComponent<RigidbodyComponent>();
		rbA.mass = 1.0f;
		rbA.useGravity = false;
		auto& transA = boxA.getComponent<TransformComponent>();
		transA.position = Vector3(0.0f, 0.0f, 0.0f);

		auto boxB = sceneOffCenter.createEntity("BoxB");
		auto& colB = boxB.addComponent<ColliderComponent>();
		colB.shape = ColliderShape::Box;
		colB.size = Vector3(1.0f, 1.0f, 1.0f);
		auto& rbB = boxB.addComponent<RigidbodyComponent>();
		rbB.mass = 1.0f;
		rbB.useGravity = false;
		auto& transB = boxB.getComponent<TransformComponent>();
		transB.position = Vector3(-0.9f, 0.3f, 0.0f);
		auto& stateB = boxB.addComponent<RigidbodyRuntimeState>();
		stateB.linearVelocity = Vector3(5.0f, 0.0f, 0.0f);

		sceneOffCenter.updateTransforms();

		// Step once to trigger off-center collision
		physics.step(sceneOffCenter, 1.0f / 60.0f);
		df::EngineContext::get().frameArena.reset();

		auto& stateA = boxA.getComponent<RigidbodyRuntimeState>();
		CHECK(stateA.angularVelocity.Length() > 0.0f);

		// Step subsequent ticks to verify rotation changes
		for (int s = 0; s < 5; ++s)
		{
			physics.step(sceneOffCenter, 1.0f / 60.0f);
			df::EngineContext::get().frameArena.reset();
		}

		CHECK((transA.rotation.x != 0.0f || transA.rotation.y != 0.0f || transA.rotation.z != 0.0f));
		CHECK(transA.rotation.w != doctest::Approx(1.0f));
	}

	// 2. 3-box vertical stack resting on a static floor box: step 120 ticks (2.0s)
	void checkBoxVerticalStackRestingStaticFloor(PhysicsWorld& physics)
	{
		Scene sceneStack;

		auto floor = sceneStack.createEntity("Floor");
		auto& floorCol = floor.addComponent<ColliderComponent>();
		floorCol.shape = ColliderShape::Box;
		floorCol.size = Vector3(10.0f, 1.0f, 10.0f);
		auto& floorTrans = floor.getComponent<TransformComponent>();
		floorTrans.position = Vector3(0.0f, -0.5f, 0.0f);

		auto b1 = sceneStack.createEntity("Box1");
		auto& col1 = b1.addComponent<ColliderComponent>();
		col1.shape = ColliderShape::Box;
		col1.size = Vector3(1.0f, 1.0f, 1.0f);
		auto& rb1 = b1.addComponent<RigidbodyComponent>();
		rb1.mass = 1.0f;
		rb1.restitution = 0.0f;
		rb1.friction = 0.6f;
		rb1.canSleep = true;
		auto& t1 = b1.getComponent<TransformComponent>();
		t1.position = Vector3(0.0f, 0.5f, 0.0f);

		auto b2 = sceneStack.createEntity("Box2");
		auto& col2 = b2.addComponent<ColliderComponent>();
		col2.shape = ColliderShape::Box;
		col2.size = Vector3(1.0f, 1.0f, 1.0f);
		auto& rb2 = b2.addComponent<RigidbodyComponent>();
		rb2.mass = 1.0f;
		rb2.restitution = 0.0f;
		rb2.friction = 0.6f;
		rb2.canSleep = true;
		auto& t2 = b2.getComponent<TransformComponent>();
		t2.position = Vector3(0.0f, 1.5f, 0.0f);

		auto b3 = sceneStack.createEntity("Box3");
		auto& col3 = b3.addComponent<ColliderComponent>();
		col3.shape = ColliderShape::Box;
		col3.size = Vector3(1.0f, 1.0f, 1.0f);
		auto& rb3 = b3.addComponent<RigidbodyComponent>();
		rb3.mass = 1.0f;
		rb3.restitution = 0.0f;
		rb3.friction = 0.6f;
		rb3.canSleep = true;
		auto& t3 = b3.getComponent<TransformComponent>();
		t3.position = Vector3(0.0f, 2.5f, 0.0f);

		sceneStack.updateTransforms();

		// Step 120 ticks (2.0s)
		for (int i = 0; i < 120; ++i)
		{
			physics.step(sceneStack, 1.0f / 60.0f);
			df::EngineContext::get().frameArena.reset();
		}

		// Verify stable heights and no NaN/explosions
		CHECK(!std::isnan(t1.position.y));
		CHECK(!std::isnan(t2.position.y));
		CHECK(!std::isnan(t3.position.y));
		CHECK(!std::isinf(t1.position.y));
		CHECK(!std::isinf(t2.position.y));
		CHECK(!std::isinf(t3.position.y));
		CHECK(t1.position.y > 0.2f);
		CHECK(t1.position.y < 0.8f);
		CHECK(t2.position.y > 1.2f);
		CHECK(t2.position.y < 1.8f);
		CHECK(t3.position.y > 2.2f);
		CHECK(t3.position.y < 2.8f);

		// Verify all boxes transition to state.isSleeping == true
		auto& s1 = b1.getComponent<RigidbodyRuntimeState>();
		auto& s2 = b2.getComponent<RigidbodyRuntimeState>();
		auto& s3 = b3.getComponent<RigidbodyRuntimeState>();
		CHECK(s1.isSleeping == true);
		CHECK(s2.isSleeping == true);
		CHECK(s3.isSleeping == true);

		// 3. Drop another body onto the sleeping stack and verify wake up
		auto b4 = sceneStack.createEntity("DroppingBox");
		auto& col4 = b4.addComponent<ColliderComponent>();
		col4.shape = ColliderShape::Box;
		col4.size = Vector3(1.0f, 1.0f, 1.0f);
		auto& rb4 = b4.addComponent<RigidbodyComponent>();
		rb4.mass = 2.0f;
		auto& t4 = b4.getComponent<TransformComponent>();
		t4.position = Vector3(0.0f, 3.8f, 0.0f);
		sceneStack.updateTransforms();

		// Step ticks for b4 to fall onto b3 and wake the stack
		for (int i = 0; i < 40; ++i)
		{
			physics.step(sceneStack, 1.0f / 60.0f);
			df::EngineContext::get().frameArena.reset();
		}

		// Verify b3 is awake
		CHECK(s3.isSleeping == false);
	}
}

TEST_CASE("Milestone 3.4: 3D Angular Impulse Solver, Stacking Stability & Island Sleeping")
{
	PhysicsWorld physics;
	physics.init(Vector3(0.0f, -9.81f, 0.0f), 1.0f / 60.0f);

	// 1. Off-center collision imparting angular velocity and rotating transform.rotation
	checkOffCenterCollisionImpartingAngularVelocity(physics);

	// 2. 3-box vertical stack resting on a static floor box: step 120 ticks (2.0s)
	checkBoxVerticalStackRestingStaticFloor(physics);
}

TEST_CASE("Milestone 3.5: Initial-Overlap Sweeps (startPenetrating) & High-Speed Rigid-Body CCD")
{
	Scene scene;
	PhysicsWorld physics;
	physics.init(Vector3(0.0f, -9.81f, 0.0f), 1.0f / 60.0f);

	// Static obstacle at (0, 0, 5.0f) with size (2.0f, 2.0f, 2.0f)
	auto obst = scene.createEntity("Obstacle");
	auto& obstCol = obst.addComponent<ColliderComponent>();
	obstCol.shape = ColliderShape::Box;
	obstCol.size = Vector3(2.0f, 2.0f, 2.0f);
	auto& obstTrans = obst.getComponent<TransformComponent>();
	obstTrans.position = Vector3(0.0f, 0.0f, 5.0f);
	scene.updateTransforms();

	// sphereCast starting inside obstacle: origin = (0, 0, 5.0f), radius = 0.5f
	SweepHit hitSph;
	bool hasHitSph =
		physics.sphereCast(scene, Vector3(0.0f, 0.0f, 5.0f), 0.5f, Vector3(0.0f, 0.0f, 1.0f), 10.0f, hitSph);
	CHECK(hasHitSph == true);
	CHECK(hitSph.hasHit == true);
	CHECK(hitSph.startPenetrating == true);
	CHECK(hitSph.distance == doctest::Approx(0.0f));

	// boxCast starting inside obstacle: origin = (0, 0, 5.0f)
	SweepHit hitBox;
	bool hasHitBox = physics.boxCast(scene, Vector3(0.0f, 0.0f, 5.0f), Vector3(0.5f, 0.5f, 0.5f),
		Quaternion(0.0f, 0.0f, 0.0f, 1.0f), Vector3(0.0f, 0.0f, 1.0f), 10.0f, hitBox);
	CHECK(hasHitBox == true);
	CHECK(hitBox.hasHit == true);
	CHECK(hitBox.startPenetrating == true);
	CHECK(hitBox.distance == doctest::Approx(0.0f));

	// High-speed projectile with rb.useCCD = true toward a thin static wall of thickness 0.2f at z = 2.0f
	Scene ccdScene;
	auto wall = ccdScene.createEntity("ThinWall");
	auto& wallCol = wall.addComponent<ColliderComponent>();
	wallCol.shape = ColliderShape::Box;
	wallCol.size = Vector3(10.0f, 10.0f, 0.2f);
	auto& wallTrans = wall.getComponent<TransformComponent>();
	wallTrans.position = Vector3(0.0f, 0.0f, 2.0f);

	auto proj = ccdScene.createEntity("Projectile");
	auto& projCol = proj.addComponent<ColliderComponent>();
	projCol.shape = ColliderShape::Sphere;
	projCol.radius = 0.2f;
	auto& projTrans = proj.getComponent<TransformComponent>();
	projTrans.position = Vector3(0.0f, 0.0f, 0.0f);

	auto& projRb = proj.addComponent<RigidbodyComponent>();
	projRb.mass = 1.0f;
	projRb.useCCD = true;
	projRb.useGravity = false;
	projRb.drag = 0.0f;

	auto& projState = proj.addComponent<RigidbodyRuntimeState>();
	projState.linearVelocity = Vector3(0.0f, 0.0f, 200.0f);

	ccdScene.updateTransforms();

	// Step one tick (1/60s)
	physics.step(ccdScene, 1.0f / 60.0f);
	df::EngineContext::get().frameArena.reset();

	// Verify the sphere did NOT tunnel through z = 2.0f
	CHECK(projTrans.position.z <= 2.0f);
	CHECK(projTrans.position.z > 0.0f);
}

TEST_CASE("Milestone 3.6: Fixed-Step Replay (captureState / applyState) & 1000-Tick Canonical State Hashing")
{
	Scene scene;
	PhysicsWorld physics;
	physics.init(Vector3(0.0f, -9.81f, 0.0f), 1.0f / 60.0f);

	// Static floor
	auto floor = scene.createEntityWithUUID(df::UUID(1), "Floor");
	auto& floorCol = floor.addComponent<ColliderComponent>();
	floorCol.shape = ColliderShape::Box;
	floorCol.size = Vector3(20.0f, 1.0f, 20.0f);
	auto& floorTrans = floor.getComponent<TransformComponent>();
	floorTrans.position = Vector3(0.0f, -0.5f, 0.0f);

	// Dynamic Body 1: Sphere
	auto b1 = scene.createEntityWithUUID(df::UUID(10), "Sphere1");
	auto& col1 = b1.addComponent<ColliderComponent>();
	col1.shape = ColliderShape::Sphere;
	col1.radius = 0.5f;
	auto& rb1 = b1.addComponent<RigidbodyComponent>();
	rb1.mass = 1.0f;
	rb1.restitution = 0.3f;
	auto& t1 = b1.getComponent<TransformComponent>();
	t1.position = Vector3(0.0f, 2.0f, 0.0f);

	// Dynamic Body 2: Box
	auto b2 = scene.createEntityWithUUID(df::UUID(20), "Box1");
	auto& col2 = b2.addComponent<ColliderComponent>();
	col2.shape = ColliderShape::Box;
	col2.size = Vector3(1.0f, 1.0f, 1.0f);
	auto& rb2 = b2.addComponent<RigidbodyComponent>();
	rb2.mass = 1.5f;
	rb2.restitution = 0.2f;
	auto& t2 = b2.getComponent<TransformComponent>();
	t2.position = Vector3(0.1f, 4.0f, 0.0f);

	// Dynamic Body 3: Sphere
	auto b3 = scene.createEntityWithUUID(df::UUID(30), "Sphere2");
	auto& col3 = b3.addComponent<ColliderComponent>();
	col3.shape = ColliderShape::Sphere;
	col3.radius = 0.4f;
	auto& rb3 = b3.addComponent<RigidbodyComponent>();
	rb3.mass = 0.8f;
	rb3.restitution = 0.4f;
	auto& t3 = b3.getComponent<TransformComponent>();
	t3.position = Vector3(-0.1f, 6.0f, 0.1f);

	scene.updateTransforms();

	// Step 100 ticks
	for (int i = 0; i < 100; ++i)
	{
		physics.step(scene, 1.0f / 60.0f);
		df::EngineContext::get().frameArena.reset();
	}

	auto snapshot = physics.captureState(scene);
	uint64_t hashAt100 = physics.computeStateHash(scene);

	// Step another 900 ticks (to tick 1,000)
	for (int i = 0; i < 900; ++i)
	{
		physics.step(scene, 1.0f / 60.0f);
		df::EngineContext::get().frameArena.reset();
	}
	uint64_t hashAt1000_RunA = physics.computeStateHash(scene);

	// Restore tick 100 via physics.applyState
	physics.applyState(scene, snapshot);
	scene.updateTransforms();
	uint64_t hashRestored = physics.computeStateHash(scene);
	CHECK(hashRestored == hashAt100);

	// Re-simulate 900 ticks to tick 1,000
	for (int i = 0; i < 900; ++i)
	{
		physics.step(scene, 1.0f / 60.0f);
		df::EngineContext::get().frameArena.reset();
	}
	uint64_t hashAt1000_RunB = physics.computeStateHash(scene);
	CHECK(hashAt1000_RunB == hashAt1000_RunA);
}
