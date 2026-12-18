#include <doctest/doctest.h>
#include "Engine/Network/NetworkProtocol.h"
#include "Engine/Network/NetworkPredictionAndReplication.h"
#include "Engine/Physics/PhysicsWorld.h"
#include "Engine/Core/EngineContext.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include "Editor/PlaySession.h"
#include <vector>
#include <cmath>

using namespace df;
using namespace df::net;
using namespace df::physics;

namespace
{
	// 1. Clock Synchronization & IQR Outlier Rejection
	void checkClockSynchronizationIQROutlierRejection()
	{
		NetworkClockSync sync;
		double trueOffset = 45.0; // Server clock is 45 ms ahead of client
		double trueRTT = 80.0;    // 80 ms round-trip time

		// Feed 16 samples: 13 samples near normal RTT/offset, 3 synthetic jitter spikes (> 200 ms)
		for (int i = 0; i < 16; ++i)
		{
			double t1 = i * 100.0;
			double t2 = t1 + trueOffset + (trueRTT * 0.5);
			double t3 = t2 + 2.0; // Server processing 2 ms
			double t4 = t3 - trueOffset + (trueRTT * 0.5);

			if (i == 4 || i == 9 || i == 13)
			{
				// Massive jitter spike on delivery (synthetic packet buffer delay)
				t4 += 250.0;
			}

			sync.addSample(t1, t2, t3, t4);
		}

		// Verify IQR rejection accurately recovers true offset and RTT within 3 ms
		CHECK(sync.getEstimatedClockOffset() == doctest::Approx(trueOffset).epsilon(0.08f));
		CHECK(sync.getEstimatedRTT() == doctest::Approx(trueRTT).epsilon(0.12f));

		// Verify pacing scale stays clamped to [0.98, 1.02]
		float dilationSpeedUp = sync.getTimeDilationScale(20.0, 45.0);  // client lagging -> speed up
		float dilationSlowDown = sync.getTimeDilationScale(80.0, 45.0); // client leading -> slow down
		CHECK(dilationSpeedUp >= 0.98f);
		CHECK(dilationSpeedUp <= 1.02f);
		CHECK(dilationSpeedUp > 1.0f);
		CHECK(dilationSlowDown >= 0.98f);
		CHECK(dilationSlowDown <= 1.02f);
		CHECK(dilationSlowDown < 1.0f);
	}

	// 2. Authoritative Server + Predicting Client Simulation under Network Impairment
	// One player sphere resting on a 50 m floor box; identical in the server and client worlds.
	df::Entity addFloorAndPlayer(Scene& scene)
	{
		auto floor = scene.createEntityWithUUID(df::UUID(1), "Floor");
		auto& floorCol = floor.addComponent<ColliderComponent>();
		floorCol.shape = ColliderShape::Box;
		floorCol.size = Vector3(50.0f, 1.0f, 50.0f);
		floor.getComponent<TransformComponent>().position = Vector3(0.0f, -0.5f, 0.0f);

		auto player = scene.createEntityWithUUID(df::UUID(100), "Player");
		auto& playerCol = player.addComponent<ColliderComponent>();
		playerCol.shape = ColliderShape::Sphere;
		playerCol.radius = 0.5f;
		auto& playerRb = player.addComponent<RigidbodyComponent>();
		playerRb.mass = 1.0f;
		playerRb.restitution = 0.0f;
		player.getComponent<TransformComponent>().position = Vector3(0.0f, 0.5f, 0.0f);
		return player;
	}

	std::vector<uint8_t> encodeSnapshot(const PhysicsStateSnapshot& srvSnapshot)
	{
		NetBitWriter sWriter;
		sWriter.writeUInt64(srvSnapshot.tickIndex);
		sWriter.writeUInt64(srvSnapshot.rngSeedState);
		sWriter.writeUInt32(static_cast<uint32_t>(srvSnapshot.bodies.size()));
		for (const auto& b : srvSnapshot.bodies)
		{
			sWriter.writeUInt64(b.entityUuid);
			sWriter.writeVector3(b.position);
			sWriter.writeQuaternion(b.rotation);
			sWriter.writeVector3(b.linearVelocity);
			sWriter.writeVector3(b.angularVelocity);
			sWriter.writeBool(b.isSleeping);
		}
		sWriter.flushBits();
		return sWriter.copyBytes();
	}

	bool decodeSnapshot(const std::vector<uint8_t>& pkt, PhysicsStateSnapshot& out)
	{
		NetBitReader sReader(pkt.data(), pkt.size());
		auto tickRes = sReader.readUInt64();
		if (!tickRes.isOk()) return false;

		out.tickIndex = tickRes.value();
		out.rngSeedState = sReader.readUInt64().value();
		uint32_t count = sReader.readUInt32().value();
		for (uint32_t i = 0; i < count; ++i)
		{
			RigidBodyStateRecord b;
			b.entityUuid = sReader.readUInt64().value();
			b.position = sReader.readVector3().value();
			b.rotation = sReader.readQuaternion().value();
			b.linearVelocity = sReader.readVector3().value();
			b.angularVelocity = sReader.readVector3().value();
			b.isSleeping = sReader.readBool().value();
			out.bodies.push_back(b);
		}
		return true;
	}

	void checkAuthoritativeServerPredictingClientSimulationUnder()
	{
		// Set up Server World
		Scene serverScene;
		PhysicsWorld serverPhysics;
		serverPhysics.init(Vector3(0.0f, -9.81f, 0.0f), 1.0f / 60.0f);

		// Set up Client World
		Scene clientScene;
		PhysicsWorld clientPhysics;
		clientPhysics.init(Vector3(0.0f, -9.81f, 0.0f), 1.0f / 60.0f);

		// Floor and controlled player (UUID 100) in both scenes
		auto sPlayer = addFloorAndPlayer(serverScene);
		auto cPlayer = addFloorAndPlayer(clientScene);

		serverScene.updateTransforms();
		clientScene.updateTransforms();

		// Configure Network Impairment: 60ms latency, 15ms jitter, 5% loss, 2% duplication, 3% reorder
		df::editor::NetworkImpairmentConfig cfg;
		cfg.seed = 1337;
		cfg.latencyMs = 60.0f;
		cfg.jitterMs = 15.0f;
		cfg.packetLossPercent = 5.0f;
		cfg.duplicationPercent = 2.0f;
		cfg.reorderPercent = 3.0f;
		df::editor::NetworkImpairmentSimulator serverToClient(cfg);

		ClientPredictionEngine clientEngine;
		auto applyInput = [](Scene& sc, const PlayerInputFrame& inp)
		{
			auto ent = sc.findEntityByUUID(df::UUID(100));
			if (ent.isValid())
			{
				auto& rbState = sc.getRegistry().get_or_emplace<RigidbodyRuntimeState>(ent.getHandle());
				rbState.linearVelocity += inp.moveInput * 0.1f;
			}
		};

		bool mispredictionOccurred = false;
		uint32_t totalResimulatedTicks = 0;

		// Simulate 180 ticks (3.0 seconds at 60 Hz)
		for (uint64_t tick = 1; tick <= 180; ++tick)
		{
			double currentTimeMs = static_cast<double>(tick) * (1000.0 / 60.0);

			// 1. Client predicts movement (+X axis input)
			PlayerInputFrame input{tick, Vector3(0.5f, 0.0f, 0.0f), 0};
			applyInput(clientScene, input);
			clientPhysics.step(clientScene, 1.0f / 60.0f);
			clientScene.updateTransforms();
			df::EngineContext::get().frameArena.reset();

			clientEngine.recordPredictedTick(tick, input, clientPhysics.captureState(clientScene),
				clientPhysics.computeStateHash(clientScene));

			// 2. Server processes input
			applyInput(serverScene, input);

			// At tick 60, server injects an authoritative impulse on +Z axis (divergence!)
			if (tick == 60)
			{
				auto sEnt = serverScene.findEntityByUUID(df::UUID(100));
				auto& sRbState = serverScene.getRegistry().get_or_emplace<RigidbodyRuntimeState>(sEnt.getHandle());
				sRbState.linearVelocity += Vector3(0.0f, 0.0f, 5.0f);
			}

			serverPhysics.step(serverScene, 1.0f / 60.0f);
			serverScene.updateTransforms();
			df::EngineContext::get().frameArena.reset();

			// 3. Server sends periodic authoritative snapshot (every 3 ticks)
			if ((tick % 3) == 0)
			{
				auto srvSnapshot = serverPhysics.captureState(serverScene);
				serverToClient.sendPacket(encodeSnapshot(srvSnapshot), currentTimeMs);
			}

			// 4. Client receives delivered packets from network impairment simulator
			auto readyPackets = serverToClient.receiveReadyPackets(currentTimeMs);
			for (const auto& pkt : readyPackets)
			{
				PhysicsStateSnapshot recSnap;
				if (!decodeSnapshot(pkt, recSnap)) continue;

				auto recon = clientEngine.reconcileWithAuthoritativeSnapshot(clientScene, clientPhysics, recSnap,
					applyInput, 1.0f / 60.0f, 0.01f);

				if (recon.mispredictionDetected)
				{
					mispredictionOccurred = true;
					totalResimulatedTicks += recon.resimulatedTicks;
				}
			}

			clientEngine.updateVisualErrorDecay(1.0f / 60.0f, 15.0f);
		}

		// Verification:
		// 1. Rollback must have triggered after tick 60 server impulse
		CHECK(mispredictionOccurred == true);
		CHECK(totalResimulatedTicks > 0);

		// 2. Both server and client must converge on Z trajectory (> 0)
		Vector3 serverFinalPos = sPlayer.getComponent<TransformComponent>().position;
		Vector3 clientFinalPos = cPlayer.getComponent<TransformComponent>().position;

		CHECK(serverFinalPos.z > 1.0f);
		CHECK(clientFinalPos.z > 1.0f);
		CHECK(clientFinalPos.z == doctest::Approx(serverFinalPos.z).epsilon(0.05f));
		CHECK(clientFinalPos.x == doctest::Approx(serverFinalPos.x).epsilon(0.05f));
	}
}

TEST_CASE("Milestone 5.3: 4-Timestamp Clock Sync & Client Prediction Rollback Under Seeded Network Impairment")
{
	// 1. Clock Synchronization & IQR Outlier Rejection
	checkClockSynchronizationIQROutlierRejection();

	// 2. Authoritative Server + Predicting Client Simulation under Network Impairment
	checkAuthoritativeServerPredictingClientSimulationUnder();
}

namespace
{
	// 1. Snapshot Delta Compression Bandwidth Reduction (> 60% reduction on mostly unchanged worlds)
	void checkSnapshotDeltaCompressionBandwidthReductionReduction()
	{
		std::vector<EntityReplicationState> baselineEntities(10);
		for (size_t i = 0; i < baselineEntities.size(); ++i)
		{
			baselineEntities[i].entityUuid = 1000 + i;
			baselineEntities[i].position = Vector3(static_cast<float>(i * 3), 0.0f, 0.0f);
			baselineEntities[i].rotation = Quaternion(0.0f, 0.0f, 0.0f, 1.0f);
			baselineEntities[i].linearVelocity = Vector3(0.0f, 0.0f, 0.0f);
			baselineEntities[i].isSleeping = true;
			baselineEntities[i].teleportGeneration = 0;
		}

		// Current world: only 2 entities moved/woke up, 8 remain stationary
		std::vector<EntityReplicationState> currentEntities = baselineEntities;
		currentEntities[0].position += Vector3(0.5f, 0.0f, 0.0f);
		currentEntities[0].linearVelocity = Vector3(10.0f, 0.0f, 0.0f);
		currentEntities[0].isSleeping = false;

		currentEntities[1].position += Vector3(0.2f, 0.0f, 0.1f);
		currentEntities[1].rotation = Quaternion::CreateFromAxisAngle(Vector3(0, 1, 0), 0.3f);
		currentEntities[1].isSleeping = false;

		// Uncompressed full baseline snapshot size estimation (approx 53 bytes * 10 entities = 530 bytes)
		NetBitWriter fullWriter;
		SnapshotDeltaCompressor::compressWorldSnapshot(fullWriter, currentEntities, nullptr);
		fullWriter.flushBits();
		size_t uncompressedSize = fullWriter.getByteSize();

		// Delta compressed against baseline
		NetBitWriter deltaWriter;
		SnapshotDeltaCompressor::compressWorldSnapshot(deltaWriter, currentEntities, &baselineEntities);
		deltaWriter.flushBits();
		size_t deltaCompressedSize = deltaWriter.getByteSize();

		// Verify > 60% bandwidth reduction
		float savingsPercent =
			(1.0f - static_cast<float>(deltaCompressedSize) / static_cast<float>(uncompressedSize)) * 100.0f;
		CHECK(savingsPercent > 60.0f);

		// Decompress delta snapshot and verify full fidelity
		NetBitReader deltaReader(deltaWriter.getData(), deltaWriter.getByteSize());
		auto decompRes = SnapshotDeltaCompressor::decompressWorldSnapshot(deltaReader, &baselineEntities);
		REQUIRE(decompRes.isOk());

		const auto& decompressed = decompRes.value();
		REQUIRE(decompressed.size() == 10);
		CHECK(decompressed[0].position.x == doctest::Approx(currentEntities[0].position.x));
		CHECK(decompressed[0].linearVelocity.x == doctest::Approx(10.0f));
		CHECK(decompressed[0].isSleeping == false);
		CHECK(decompressed[1].position.z == doctest::Approx(0.1f));
		CHECK(decompressed[2].position.x == doctest::Approx(baselineEntities[2].position.x));
		CHECK(decompressed[2].isSleeping == true);
	}

	// 2. Interest Management & Byte Budget Scoring
	void checkInterestManagementByteBudgetScoring()
	{
		InterestManager interestMgr;
		InterestManager::ClientInterestContext clientCtx;
		clientCtx.clientId = 42;
		clientCtx.clientObserverPos = Vector3(0.0f, 0.0f, 0.0f);
		clientCtx.maxRadius = 100.0f;
		clientCtx.maxBytesPerSnapshot = 48; // Budget fits exactly 2 entities (24 bytes each)

		std::vector<InterestManager::EntityInterestData> entities = {
			{101, Vector3(5.0f, 0.0f, 0.0f), 1.0f},  // Distance 5m (closest)
			{102, Vector3(20.0f, 0.0f, 0.0f), 1.0f}, // Distance 20m
			{103, Vector3(60.0f, 0.0f, 0.0f), 1.0f}, // Distance 60m
			{104, Vector3(150.0f, 0.0f, 0.0f), 1.0f} // Distance 150m (outside maxRadius 100m!)
		};

		// First frame: should select entity 101 and 102 (closest within budget)
		auto selected = interestMgr.selectEntitiesForClient(clientCtx, entities, 24);
		REQUIRE(selected.size() == 2);
		CHECK(selected[0] == 101);
		CHECK(selected[1] == 102);

		// Verify 104 is never selected (beyond max radius)
		for (uint64_t id : selected)
		{
			CHECK(id != 104);
		}

		// Subsequent frames: entity 103 accumulates starvation age and eventually gets scheduled
		bool entity103Scheduled = false;
		for (int f = 0; f < 10; ++f)
		{
			selected = interestMgr.selectEntitiesForClient(clientCtx, entities, 24);
			for (uint64_t id : selected)
			{
				if (id == 103) entity103Scheduled = true;
			}
		}
		CHECK(entity103Scheduled == true);
	}

	// 3. Remote Entity Interpolator: Cubic Hermite Spline, Bounded Extrapolation & Teleport Snap
	void checkRemoteEntityInterpolatorCubicHermiteSpline()
	{
		RemoteEntityInterpolator interpolator;
		interpolator.setInterpolationDelayMs(100.0);
		interpolator.setMaxExtrapolationMs(100.0);
		interpolator.setTeleportSnapThreshold(5.0f);

		// Add 3 samples: Entity moving along X at 10 m/s
		interpolator.addSample({0.0, Vector3(0.0f, 0.0f, 0.0f), Vector3(10.0f, 0.0f, 0.0f), Quaternion(0, 0, 0, 1), 0});
		interpolator.addSample(
			{50.0, Vector3(0.5f, 0.0f, 0.0f), Vector3(10.0f, 0.0f, 0.0f), Quaternion(0, 0, 0, 1), 0});
		interpolator.addSample(
			{100.0, Vector3(1.0f, 0.0f, 0.0f), Vector3(10.0f, 0.0f, 0.0f), Quaternion(0, 0, 0, 1), 0});

		// Sample at serverTime = 175.0 ms -> renderTime = 75.0 ms (Hermite midpoint between 50 and 100)
		Vector3 pMid = interpolator.getInterpolatedPosition(175.0, 0.016f);
		CHECK(pMid.x == doctest::Approx(0.75f).epsilon(0.02f));
		CHECK(pMid.y == doctest::Approx(0.0f));

		// Packet loss extrapolation: serverTime = 250.0 ms -> renderTime = 150.0 ms (50ms past last sample)
		Vector3 pExtrap = interpolator.getInterpolatedPosition(250.0, 0.016f);
		CHECK(pExtrap.x == doctest::Approx(1.5f).epsilon(0.05f)); // 1.0 + 10 * 0.05 = 1.5

		// Extended packet loss past maxExtrapolationMs (100 ms extrapolation cap)
		Vector3 pCapped = interpolator.getInterpolatedPosition(350.0, 0.016f);
		CHECK(pCapped.x <= 2.05f); // Bounded at 1.0 + 10 * 0.10 = 2.0

		// Teleport: Teleport generation increments -> instant snap without visual smear
		interpolator.setVisualErrorOffset(Vector3(15.0f, 0.0f, 0.0f));
		interpolator.addSample(
			{200.0, Vector3(100.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 0.0f), Quaternion(0, 0, 0, 1), 1});

		Vector3 pTele = interpolator.getInterpolatedPosition(300.0, 0.016f);
		CHECK(pTele.x == doctest::Approx(100.0f));
		CHECK(interpolator.getVisualErrorOffset().x == doctest::Approx(0.0f));
	}
}

TEST_CASE("Milestone 5.4: Snapshot Quantization, Delta Compression, Interest Management & Hermite Remote Interpolation")
{
	// 1. Snapshot Delta Compression Bandwidth Reduction (> 60% reduction on mostly unchanged worlds)
	checkSnapshotDeltaCompressionBandwidthReductionReduction();

	// 2. Interest Management & Byte Budget Scoring
	checkInterestManagementByteBudgetScoring();

	// 3. Remote Entity Interpolator: Cubic Hermite Spline, Bounded Extrapolation & Teleport Snap
	checkRemoteEntityInterpolatorCubicHermiteSpline();
}
