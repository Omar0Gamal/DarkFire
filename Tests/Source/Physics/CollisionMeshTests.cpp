#include <doctest/doctest.h>
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Physics/BVH.h"
#include "Engine/Physics/PhysicsWorld.h"
#include "Engine/Physics/PhysicsCollisionNarrowphase.h"
#include <cmath>
#include <vector>
#include <cstdint>

using namespace df;
using namespace df::physics;

TEST_CASE("Milestone 3.2: Arbitrary TriangleMesh Collider & BVH Tree Construction")
{
	// Create a pyramid/ramp mesh: 4 vertices, 4 triangles
	std::vector<Vector3> vertices = {
		Vector3(-2.0f, 0.0f, -2.0f), // 0
		Vector3(2.0f, 0.0f, -2.0f),  // 1
		Vector3(2.0f, 0.0f, 2.0f),   // 2
		Vector3(-2.0f, 0.0f, 2.0f),  // 3
		Vector3(0.0f, 3.0f, 0.0f)    // 4 Apex
	};

	std::vector<uint32_t> indices = {// Base (2 triangles)
		0, 2, 1, 0, 3, 2,
		// Sides (4 triangles)
		0, 1, 4, 1, 2, 4, 2, 3, 4, 3, 0, 4};

	BVH bvh;
	bvh.build(vertices, indices);

	CHECK(bvh.getTriangles().size() == 6);
	CHECK(bvh.getNodes().size() >= 1);
	CHECK(bvh.getBoundsMin().y == doctest::Approx(0.0f));
	CHECK(bvh.getBoundsMax().y == doctest::Approx(3.0f));

	// Raycast straight down at apex
	float outT = 0.0f;
	Vector3 outNormal;
	uint32_t outTri = 0;
	bool hit = bvh.raycast(Vector3(0.0f, 10.0f, 0.0f), Vector3(0.0f, -1.0f, 0.0f), 20.0f, outT, outNormal, outTri);
	CHECK(hit == true);
	CHECK(outT == doctest::Approx(7.0f)); // 10.0 - 3.0 = 7.0

	// Raycast missing the mesh
	bool miss = bvh.raycast(Vector3(10.0f, 10.0f, 10.0f), Vector3(0.0f, 1.0f, 0.0f), 50.0f, outT, outNormal, outTri);
	CHECK(miss == false);

	// AABB query over apex
	std::vector<uint32_t> queryTris;
	bvh.queryAABB(Vector3(-0.5f, 2.5f, -0.5f), Vector3(0.5f, 3.5f, 0.5f), queryTris);
	CHECK(queryTris.size() >= 1);
}

TEST_CASE("Milestone 3.3: Directional Sweep Queries (sphereCast and boxCast)")
{
	Scene scene;
	PhysicsWorld physics;
	physics.init(Vector3(0.0f, -9.81f, 0.0f), 1.0f / 60.0f);

	// 1. Box obstacle at (0, 0, 10), size 2x2x2
	auto boxEntity = scene.createEntity("ObstacleBox");
	auto& boxCol = boxEntity.addComponent<ColliderComponent>();
	boxCol.shape = ColliderShape::Box;
	boxCol.size = Vector3(2.0f, 2.0f, 2.0f);
	auto& boxTrans = boxEntity.getComponent<TransformComponent>();
	boxTrans.position = Vector3(0.0f, 0.0f, 10.0f);

	// 2. Sphere obstacle at (10, 0, 0), radius 1.0
	auto sphereEntity = scene.createEntity("ObstacleSphere");
	auto& sphCol = sphereEntity.addComponent<ColliderComponent>();
	sphCol.shape = ColliderShape::Sphere;
	sphCol.radius = 1.0f;
	auto& sphTrans = sphereEntity.getComponent<TransformComponent>();
	sphTrans.position = Vector3(10.0f, 0.0f, 0.0f);

	scene.updateTransforms();

	// Test sphereCast against sphere obstacle
	// Swept sphere radius = 0.5, origin = (0, 0, 0), target sphere at (10, 0, 0) radius 1.0
	// Expected hit at distance = 10.0 - 1.0 - 0.5 = 8.5
	SweepHit hitSph;
	bool hasHitSph =
		physics.sphereCast(scene, Vector3(0.0f, 0.0f, 0.0f), 0.5f, Vector3(1.0f, 0.0f, 0.0f), 20.0f, hitSph);
	CHECK(hasHitSph == true);
	CHECK(hitSph.distance == doctest::Approx(8.5f));
	CHECK(hitSph.normal.x == doctest::Approx(-1.0f));

	// Test sphereCast against box obstacle
	// Swept sphere radius = 0.5, origin = (0, 0, 0), box at z = 10.0 with size 2 (extents 1.0)
	// Box front face is at z = 9.0. Swept sphere hits around z = 8.5
	SweepHit hitBox;
	bool hasHitBox =
		physics.sphereCast(scene, Vector3(0.0f, 0.0f, 0.0f), 0.5f, Vector3(0.0f, 0.0f, 1.0f), 20.0f, hitBox);
	CHECK(hasHitBox == true);
	CHECK(hitBox.distance > 8.0f);
	CHECK(hitBox.distance < 9.0f);
	CHECK(hitBox.normal.z < -0.9f);

	// Test boxCast against box obstacle
	SweepHit hitBoxCast;
	bool hasHitBoxCast = physics.boxCast(scene, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.5f, 0.5f, 0.5f),
		Quaternion(0.0f, 0.0f, 0.0f, 1.0f), Vector3(0.0f, 0.0f, 1.0f), 20.0f, hitBoxCast);
	CHECK(hasHitBoxCast == true);
	CHECK(hitBoxCast.distance > 8.0f);
	CHECK(hitBoxCast.distance < 9.0f);
	CHECK(hitBoxCast.normal.z < -0.9f);

	// Test sweep in empty direction
	SweepHit hitMiss;
	bool hasHitMiss =
		physics.sphereCast(scene, Vector3(0.0f, 0.0f, 0.0f), 0.5f, Vector3(0.0f, 1.0f, 0.0f), 20.0f, hitMiss);
	CHECK(hasHitMiss == false);
}

TEST_CASE("Milestone 3.2: Deterministic Multi-Hit Queries, UUID Tie-Breaking & Trigger Filtering")
{
	Scene scene;
	PhysicsWorld physics;
	physics.init(Vector3(0.0f, -9.81f, 0.0f), 1.0f / 60.0f);

	// Create two sphere colliders at the exact same distance along +Z:
	// ent200 created first with df::UUID(200), ent100 created second with df::UUID(100)
	auto ent200 = scene.createEntityWithUUID(df::UUID(200), "Sphere200");
	auto& col200 = ent200.addComponent<ColliderComponent>();
	col200.shape = ColliderShape::Sphere;
	col200.radius = 1.0f;
	auto& trans200 = ent200.getComponent<TransformComponent>();
	trans200.position = Vector3(0.0f, 0.0f, 10.0f);

	auto ent100 = scene.createEntityWithUUID(df::UUID(100), "Sphere100");
	auto& col100 = ent100.addComponent<ColliderComponent>();
	col100.shape = ColliderShape::Sphere;
	col100.radius = 1.0f;
	auto& trans100 = ent100.getComponent<TransformComponent>();
	trans100.position = Vector3(0.0f, 0.0f, 10.0f);

	scene.updateTransforms();

	// Raycast deterministically selects the entity with the smaller UUID (df::UUID(100))
	RaycastHit hitOrderA;
	bool hasHitOrderA = physics.raycast(scene, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 1.0f), 50.0f, hitOrderA);
	CHECK(hasHitOrderA == true);
	CHECK(hitOrderA.entity.getUUID().value() == 100ULL);

	// In reverse creation order on another scene, verify it still deterministically picks df::UUID(100)
	Scene sceneReverse;
	auto rev100 = sceneReverse.createEntityWithUUID(df::UUID(100), "Sphere100");
	auto& revCol100 = rev100.addComponent<ColliderComponent>();
	revCol100.shape = ColliderShape::Sphere;
	revCol100.radius = 1.0f;
	auto& revTrans100 = rev100.getComponent<TransformComponent>();
	revTrans100.position = Vector3(0.0f, 0.0f, 10.0f);

	auto rev200 = sceneReverse.createEntityWithUUID(df::UUID(200), "Sphere200");
	auto& revCol200 = rev200.addComponent<ColliderComponent>();
	revCol200.shape = ColliderShape::Sphere;
	revCol200.radius = 1.0f;
	auto& revTrans200 = rev200.getComponent<TransformComponent>();
	revTrans200.position = Vector3(0.0f, 0.0f, 10.0f);

	sceneReverse.updateTransforms();

	RaycastHit hitOrderB;
	bool hasHitOrderB =
		physics.raycast(sceneReverse, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 1.0f), 50.0f, hitOrderB);
	CHECK(hasHitOrderB == true);
	CHECK(hitOrderB.entity.getUUID().value() == 100ULL);

	// Add a trigger sphere collider in front of them (isTrigger = true at z = 5.0)
	auto triggerEnt = scene.createEntityWithUUID(df::UUID(300), "TriggerSphere");
	auto& triggerCol = triggerEnt.addComponent<ColliderComponent>();
	triggerCol.shape = ColliderShape::Sphere;
	triggerCol.radius = 1.0f;
	triggerCol.isTrigger = true;
	auto& triggerTrans = triggerEnt.getComponent<TransformComponent>();
	triggerTrans.position = Vector3(0.0f, 0.0f, 5.0f);
	scene.updateTransforms();

	// Raycast with QueryTriggerInteraction::Collide hits the trigger
	RaycastHit hitTrigger;
	bool hitTriggerResult = physics.raycast(scene, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 1.0f), 50.0f,
		hitTrigger, 0xFFFF, QueryTriggerInteraction::Collide);
	CHECK(hitTriggerResult == true);
	CHECK(hitTrigger.entity.getUUID().value() == 300ULL);
	CHECK(hitTrigger.distance == doctest::Approx(4.0f));

	// Raycast with QueryTriggerInteraction::Ignore skips the trigger and hits the solid sphere
	RaycastHit hitIgnore;
	bool hitIgnoreResult = physics.raycast(scene, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 1.0f), 50.0f,
		hitIgnore, 0xFFFF, QueryTriggerInteraction::Ignore);
	CHECK(hitIgnoreResult == true);
	CHECK(hitIgnore.entity.getUUID().value() == 100ULL);
	CHECK(hitIgnore.distance == doctest::Approx(9.0f));

	// Verify raycastAll returns hits sorted deterministically by (distance, UUID)
	std::vector<RaycastHit> allHits;
	physics.raycastAll(scene, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 1.0f), 50.0f, allHits, 0xFFFF,
		QueryTriggerInteraction::Collide);
	REQUIRE(allHits.size() == 3);
	CHECK(allHits[0].entity.getUUID().value() == 300ULL);
	CHECK(allHits[0].distance == doctest::Approx(4.0f));
	CHECK(allHits[1].entity.getUUID().value() == 100ULL);
	CHECK(allHits[1].distance == doctest::Approx(9.0f));
	CHECK(allHits[2].entity.getUUID().value() == 200ULL);
	CHECK(allHits[2].distance == doctest::Approx(9.0f));

	// Verify overlapSphere returns hits sorted deterministically by (distance, UUID)
	std::vector<Entity> overlapEntities;
	physics.overlapSphere(scene, Vector3(0.0f, 0.0f, 10.0f), 2.0f, overlapEntities, 0xFFFF,
		QueryTriggerInteraction::Collide);
	REQUIRE(overlapEntities.size() == 2);
	CHECK(overlapEntities[0].getUUID().value() == 100ULL);
	CHECK(overlapEntities[1].getUUID().value() == 200ULL);
}

namespace
{
	// 9x9 vertices on a gentle sine/cosine surface, two triangles per cell.
	void buildWavyGrid(std::vector<Vector3>& vertices, std::vector<uint32_t>& indices)
	{
		for (int z = 0; z <= 8; ++z)
		{
			for (int x = 0; x <= 8; ++x)
			{
				float fx = static_cast<float>(x) - 4.0f;
				float fz = static_cast<float>(z) - 4.0f;
				float fy = std::sin(fx * 0.8f) * std::cos(fz * 0.8f) * 0.5f;
				vertices.emplace_back(fx, fy, fz);
			}
		}

		for (int z = 0; z < 8; ++z)
		{
			for (int x = 0; x < 8; ++x)
			{
				uint32_t i0 = static_cast<uint32_t>(z * 9 + x);
				uint32_t i1 = static_cast<uint32_t>(z * 9 + (x + 1));
				uint32_t i2 = static_cast<uint32_t>((z + 1) * 9 + x);
				uint32_t i3 = static_cast<uint32_t>((z + 1) * 9 + (x + 1));

				// Triangle 1
				indices.push_back(i0);
				indices.push_back(i1);
				indices.push_back(i2);

				// Triangle 2
				indices.push_back(i1);
				indices.push_back(i3);
				indices.push_back(i2);
			}
		}
	}

	void checkBvhMatchesBruteForce(const BVH& bvh)
	{
		// Shoot 50 rays at varied angles: verify bvh.raycast and bvh.raycastBruteForce agree on hit/miss and outT
		// within 1e-4f
		uint32_t hitCount = 0;
		for (int i = 0; i < 50; ++i)
		{
			float angle = static_cast<float>(i) * 0.25f;
			Vector3 origin(std::cos(angle) * 3.0f, 5.0f, std::sin(angle) * 3.0f);
			Vector3 target(std::sin(angle * 0.7f) * 2.0f, 0.0f, std::cos(angle * 0.7f) * 2.0f);
			Vector3 dir = target - origin;
			dir.Normalize();
			float maxDist = 30.0f;

			float tBvh = 0.0f;
			Vector3 nBvh;
			uint32_t triBvh = 0;
			bool hitBvh = bvh.raycast(origin, dir, maxDist, tBvh, nBvh, triBvh);

			float tBrute = 0.0f;
			Vector3 nBrute;
			uint32_t triBrute = 0;
			bool hitBrute = bvh.raycastBruteForce(origin, dir, maxDist, tBrute, nBrute, triBrute);

			CHECK(hitBvh == hitBrute);
			if (hitBvh && hitBrute)
			{
				CHECK(tBvh == doctest::Approx(tBrute).epsilon(1e-4f));
				++hitCount;
			}
		}
		CHECK(hitCount > 0);
	}

	void checkSerializationRoundTrip(const BVH& bvh)
	{
		// Binary serialization & deserialization
		std::vector<uint8_t> bytes;
		CHECK(bvh.serialize(bytes) == true);
		CHECK(!bytes.empty());

		BVH loadedBvh;
		CHECK(loadedBvh.deserialize(bytes.data(), bytes.size()) == true);
		CHECK(loadedBvh.getTriangles().size() == bvh.getTriangles().size());

		for (int i = 0; i < 20; ++i)
		{
			float angle = static_cast<float>(i) * 0.314f;
			Vector3 origin(std::cos(angle) * 2.5f, 5.0f, std::sin(angle) * 2.5f);
			Vector3 dir(0.0f, -1.0f, 0.0f);

			float tOrig = 0.0f;
			float tLoaded = 0.0f;
			Vector3 nOrig;
			Vector3 nLoaded;
			uint32_t triOrig = 0;
			uint32_t triLoaded = 0;

			bool hOrig = bvh.raycast(origin, dir, 20.0f, tOrig, nOrig, triOrig);
			bool hLoaded = loadedBvh.raycast(origin, dir, 20.0f, tLoaded, nLoaded, triLoaded);
			CHECK(hOrig == hLoaded);
			if (hOrig)
			{
				CHECK(tOrig == doctest::Approx(tLoaded).epsilon(1e-4f));
			}
		}

		// Verify corrupted magic bytes return false
		std::vector<uint8_t> corruptedBytes = bytes;
		corruptedBytes[0] = 'X';
		corruptedBytes[1] = 'Y';
		BVH badBvh;
		CHECK(badBvh.deserialize(corruptedBytes.data(), corruptedBytes.size()) == false);
	}
}

TEST_CASE("Milestone 3.3: BVH vs Brute-Force Differential Raycasts, Binary Serialization & Capsule/Convex Narrowphase")
{
	// Construct a wavy 8x8 grid of 128 triangles (9x9 vertices)
	std::vector<Vector3> vertices;
	std::vector<uint32_t> indices;

	buildWavyGrid(vertices, indices);

	BVH bvh;
	bvh.build(vertices, indices);
	REQUIRE(bvh.getTriangles().size() == 128);

	checkBvhMatchesBruteForce(bvh);

	checkSerializationRoundTrip(bvh);

	// Verify ComputeColliderWorldAABB for scaled/translated TriangleMesh collider computes full world AABB
	auto colMesh = std::make_shared<CollisionMesh>();
	colMesh->vertices = vertices;
	colMesh->indices = indices;
	colMesh->triangles = bvh.getTriangles();
	colMesh->bvh = std::make_shared<BVH>(bvh);
	colMesh->boundsMin = bvh.getBoundsMin();
	colMesh->boundsMax = bvh.getBoundsMax();

	ColliderComponent meshCol;
	meshCol.shape = ColliderShape::TriangleMesh;
	meshCol.collisionMesh = colMesh;

	TransformComponent meshTrans(Vector3(10.0f, 20.0f, 30.0f), Quaternion(0.0f, 0.0f, 0.0f, 1.0f),
		Vector3(2.0f, 2.0f, 2.0f));

	Vector3 worldMin;
	Vector3 worldMax;
	computeColliderWorldAABB(meshCol, meshTrans, worldMin, worldMax);

	CHECK(worldMin.x == doctest::Approx(2.0f));
	CHECK(worldMax.x == doctest::Approx(18.0f));
	CHECK((worldMax.x - worldMin.x) > 10.0f);
	CHECK((worldMax.z - worldMin.z) > 10.0f);

	// TestColliderPair: Capsule vs TriangleMesh
	ColliderComponent capCol;
	capCol.shape = ColliderShape::Capsule;
	capCol.radius = 0.5f;
	capCol.height = 2.0f;
	TransformComponent capTrans(Vector3(0.0f, 0.2f, 0.0f), Quaternion(0.0f, 0.0f, 0.0f, 1.0f),
		Vector3(1.0f, 1.0f, 1.0f));
	TransformComponent meshTransIdentity(Vector3(0.0f, 0.0f, 0.0f), Quaternion(0.0f, 0.0f, 0.0f, 1.0f),
		Vector3(1.0f, 1.0f, 1.0f));

	Vector3 capNormal;
	float capPen = 0.0f;
	bool capCollided = testColliderPair(capCol, capTrans, meshCol, meshTransIdentity, capNormal, capPen);
	CHECK(capCollided == true);
	CHECK(capPen > 0.0f);

	// TestColliderPair: ConvexMesh vs ConvexMesh
	std::vector<Vector3> convexVerts = {Vector3(-1.0f, -1.0f, -1.0f), Vector3(1.0f, -1.0f, -1.0f),
		Vector3(1.0f, 1.0f, -1.0f), Vector3(-1.0f, 1.0f, -1.0f), Vector3(0.0f, 0.0f, 1.0f)};
	auto convexMesh = std::make_shared<CollisionMesh>();
	convexMesh->vertices = convexVerts;

	ColliderComponent convA;
	convA.shape = ColliderShape::ConvexMesh;
	convA.collisionMesh = convexMesh;
	TransformComponent transConvA(Vector3(0.0f, 0.0f, 0.0f), Quaternion(0.0f, 0.0f, 0.0f, 1.0f),
		Vector3(1.0f, 1.0f, 1.0f));

	ColliderComponent convB;
	convB.shape = ColliderShape::ConvexMesh;
	convB.collisionMesh = convexMesh;
	TransformComponent transConvB(Vector3(0.5f, 0.0f, 0.0f), Quaternion(0.0f, 0.0f, 0.0f, 1.0f),
		Vector3(1.0f, 1.0f, 1.0f));

	Vector3 convNormal;
	float convPen = 0.0f;
	bool convCollided = testColliderPair(convA, transConvA, convB, transConvB, convNormal, convPen);
	CHECK(convCollided == true);
	CHECK(convPen > 0.0f);

	// TestColliderPair: Concave TriangleMesh vs TriangleMesh returns false
	ColliderComponent meshCol2 = meshCol;
	TransformComponent transMesh2(Vector3(0.0f, 0.0f, 0.0f), Quaternion(0.0f, 0.0f, 0.0f, 1.0f),
		Vector3(1.0f, 1.0f, 1.0f));
	Vector3 triTriNormal;
	float triTriPen = 0.0f;
	bool triTriCollided = testColliderPair(meshCol, meshTransIdentity, meshCol2, transMesh2, triTriNormal, triTriPen);
	CHECK(triTriCollided == false);
}
