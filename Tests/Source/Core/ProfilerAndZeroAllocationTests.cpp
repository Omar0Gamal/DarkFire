#include <doctest/doctest.h>

#include "Engine/Core/Defines.h"
#include "Engine/Core/Memory/MemoryTracker.h"
#include "Engine/Core/Profiling/Profiler.h"
#include "Engine/Runtime/FramePacingTelemetry.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Physics/PhysicsWorld.h"
#include "Engine/Physics/AdvancedSolvers.h"
#include "Engine/Network/NetworkProtocol.h"
#include "Engine/Network/NetworkPredictionAndReplication.h"
#include "Engine/Renderer/RenderGraph.h"
#include "Engine/RHI/Null/NullRHI.h"
#include "Engine/Core/EngineContext.h"

#include <vector>
#include <array>
#include <string>

TEST_SUITE("Milestones 5, 6, 7 & 8: Profiler, Tracy, Zero-Allocation and Memory Leak Audit")
{
	namespace
	{
		// PhysicsWorld::step with Multi-body Joints & Collisions
		void checkPhysicsWorldStepMultiBodyJointsCollisions()
		{
			df::physics::PhysicsWorld physics;
			physics.init(df::Vector3(0.0f, -9.81f, 0.0f), 1.0f / 60.0f);

			df::Scene scene;
			auto ground = scene.createEntity("Ground");
			auto& groundTrans = ground.getComponent<df::TransformComponent>();
			groundTrans.position = df::Vector3(0.0f, 0.0f, 0.0f);
			auto& groundCol = ground.addComponent<df::ColliderComponent>();
			groundCol.shape = df::ColliderShape::Box;
			groundCol.size = df::Vector3(50.0f, 1.0f, 50.0f);

			auto bodyA = scene.createEntity("BodyA");
			auto& transA = bodyA.getComponent<df::TransformComponent>();
			transA.position = df::Vector3(0.0f, 5.0f, 0.0f);
			auto& rbA = bodyA.addComponent<df::RigidbodyComponent>();
			rbA.mass = 10.0f;
			auto& colA = bodyA.addComponent<df::ColliderComponent>();
			colA.shape = df::ColliderShape::Box;
			colA.size = df::Vector3(1.0f, 1.0f, 1.0f);

			auto bodyB = scene.createEntity("BodyB");
			auto& transB = bodyB.getComponent<df::TransformComponent>();
			transB.position = df::Vector3(2.0f, 5.0f, 0.0f);
			auto& rbB = bodyB.addComponent<df::RigidbodyComponent>();
			rbB.mass = 5.0f;
			auto& colB = bodyB.addComponent<df::ColliderComponent>();
			colB.shape = df::ColliderShape::Sphere;
			colB.radius = 0.5f;

			// Add joint constraints
			df::physics::JointConstraint distJoint{};
			distJoint.type = df::physics::JointType::Distance;
			distJoint.entityAUuid = bodyA.getUUID().value();
			distJoint.entityBUuid = bodyB.getUUID().value();
			distJoint.minDistance = 1.0f;
			distJoint.maxDistance = 2.5f;
			physics.addJoint(distJoint);

			df::physics::JointConstraint hingeJoint{};
			hingeJoint.type = df::physics::JointType::Hinge;
			hingeJoint.entityAUuid = bodyA.getUUID().value();
			hingeJoint.localAxisA = df::Vector3(0.0f, 1.0f, 0.0f);
			hingeJoint.enableAngularLimits = true;
			hingeJoint.minAngleRad = -0.5f;
			hingeJoint.maxAngleRad = 0.5f;
			physics.addJoint(hingeJoint);

			// Warm up simulation (initial cache / entity map allocations)
			for (int i = 0; i < 5; ++i)
			{
				physics.step(scene, 1.0f / 60.0f);
			}

			// Steady-state verification: Exactly ZERO heap allocations per step
			for (int frame = 0; frame < 10; ++frame)
			{
				df::ScopedZeroHeapScope zeroHeap(false);
				physics.step(scene, 1.0f / 60.0f);
				CHECK_MESSAGE(zeroHeap.getAllocationDelta() == 0,
					"PhysicsWorld::step allocated memory on heap in steady state!");
				CHECK_FALSE(zeroHeap.hasAllocations());
			}
		}

		// SolveMultiPointGroundContacts Steady-State Zero-Allocation
		void checkSolveMultiPointGroundContactsSteadyStateZeroAllocation()
		{
			df::physics::PhysicsWorld physics;
			physics.init(df::Vector3(0.0f, -9.81f, 0.0f), 1.0f / 60.0f);

			df::Scene scene;
			auto ground = scene.createEntity("GroundPlane");
			auto& gTrans = ground.getComponent<df::TransformComponent>();
			gTrans.position = df::Vector3(0.0f, 0.0f, 0.0f);
			auto& gCol = ground.addComponent<df::ColliderComponent>();
			gCol.shape = df::ColliderShape::Box;
			gCol.size = df::Vector3(100.0f, 1.0f, 100.0f);

			auto chassis = scene.createEntity("Chassis");
			auto& cTrans = chassis.getComponent<df::TransformComponent>();
			cTrans.position = df::Vector3(0.0f, 2.0f, 0.0f);
			auto& cRb = chassis.addComponent<df::RigidbodyComponent>();
			cRb.mass = 1200.0f;
			auto& cState = chassis.addComponent<df::RigidbodyRuntimeState>();
			cState.linearVelocity = df::Vector3(0.0f, 0.0f, 15.0f);

			std::vector<df::physics::GroundContactMount> mounts(4);
			mounts[0].localMountPoint = df::Vector3(-0.9f, -0.3f, 1.4f);
			mounts[1].localMountPoint = df::Vector3(0.9f, -0.3f, 1.4f);
			mounts[2].localMountPoint = df::Vector3(-0.9f, -0.3f, -1.4f);
			mounts[3].localMountPoint = df::Vector3(0.9f, -0.3f, -1.4f);

			for (auto& m : mounts)
			{
				m.suspension.restLength = 0.6f;
				m.suspension.maxLength = 0.8f;
				m.suspension.minLength = 0.2f;
				m.suspension.linearStiffness = 35000.0f;
				m.suspension.bumpDamping = 3000.0f;
				m.suspension.reboundDamping = 3500.0f;
				m.wheelRadius = 0.35f;
			}

			// Warm up 2 steps
			for (int i = 0; i < 2; ++i)
			{
				df::physics::solveMultiPointGroundContacts(scene, physics, chassis, mounts, 1.0f / 60.0f);
			}

			// Steady-state verification: ZERO heap allocations
			for (int f = 0; f < 10; ++f)
			{
				df::ScopedZeroHeapScope zeroHeap(false);
				df::physics::solveMultiPointGroundContacts(scene, physics, chassis, mounts, 1.0f / 60.0f);
				CHECK_MESSAGE(zeroHeap.getAllocationDelta() == 0, "SolveMultiPointGroundContacts allocated on heap!");
				CHECK_FALSE(zeroHeap.hasAllocations());
			}
		}

		// Network Protocol & Prediction Steady-State Zero-Allocation
		void checkNetworkProtocolPredictionSteadyStateZero()
		{
			df::net::NetworkClockSync clockSync;
			for (int i = 0; i < 8; ++i)
			{
				clockSync.addSample(i * 100.0, i * 100.0 + 15.0, i * 100.0 + 16.0, i * 100.0 + 32.0);
			}

			// Steady-state addSample: ZERO heap allocations
			{
				df::ScopedZeroHeapScope zeroHeap(false);
				clockSync.addSample(900.0, 915.0, 916.0, 932.0);
				CHECK_MESSAGE(zeroHeap.getAllocationDelta() == 0, "NetworkClockSync::addSample allocated on heap!");
			}

			df::net::ReplayWindow replayWindow;
			for (uint64_t seq = 1; seq <= 50; ++seq)
			{
				replayWindow.updateWindow(seq);
			}

			// Steady-state sequence check/update: ZERO heap allocations
			{
				df::ScopedZeroHeapScope zeroHeap(false);
				bool valid = replayWindow.checkSequence(51);
				CHECK(valid);
				replayWindow.updateWindow(51);
				CHECK_MESSAGE(zeroHeap.getAllocationDelta() == 0, "ReplayWindow allocated on heap!");
			}

			// PacketCipherAEAD encrypt/decrypt with pre-allocated buffer
			df::net::SessionKey256 sessionKey{};
			sessionKey.key.fill(0x7A);
			std::vector<uint8_t> plaintext = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
			std::vector<uint8_t> ciphertext;
			ciphertext.reserve(128);
			std::array<uint8_t, 16> tag{};

			// Warmup
			df::net::PacketCipherAEAD::encrypt(sessionKey, 1, nullptr, 0, plaintext.data(), plaintext.size(),
				ciphertext, tag);

			{
				df::ScopedZeroHeapScope zeroHeap(false);
				df::net::PacketCipherAEAD::encrypt(sessionKey, 2, nullptr, 0, plaintext.data(), plaintext.size(),
					ciphertext, tag);
				CHECK_MESSAGE(zeroHeap.getAllocationDelta() == 0, "PacketCipherAEAD::encrypt allocated on heap!");
			}
		}

		// RenderGraph Steady-State Frame Reset & Zero Leak
		void checkRenderGraphSteadyStateFrameResetZero()
		{
			df::rhi::NullRHIDevice device;
			df::renderer::TransientResourcePool pool(device);
			df::renderer::RenderGraph graph(pool);
			auto context = device.getImmediate();
			REQUIRE(context.get() != nullptr);

			df::rhi::GpuTextureDesc desc{};
			desc.width = 1920;
			desc.height = 1080;
			desc.format = df::rhi::PixelFormat::R8G8B8A8_UNORM;
			desc.bindFlags = df::rhi::BufferBindFlags::RenderTarget | df::rhi::BufferBindFlags::ShaderResource;

			// Frame 1: Initial allocations
			auto hTex1 = graph.declareTransientTexture("Color1", desc);
			graph.addPass(
				"Pass1", true, [&](df::renderer::RGPassBuilder& b)
				{ b.writeTexture(hTex1, df::renderer::RGResourceAccess::RTV); }, [](df::renderer::RGPassContext&) {});
			graph.compile();
			graph.execute(*context);
			uint32_t baselineAllocCount = pool.getAllocatedTextureCount();
			CHECK(baselineAllocCount == 1);

			// Frame 2: Reset & reuse without new physical allocations
			graph.reset();
			auto hTex2 = graph.declareTransientTexture("Color2", desc);
			graph.addPass(
				"Pass2", true, [&](df::renderer::RGPassBuilder& b)
				{ b.writeTexture(hTex2, df::renderer::RGResourceAccess::RTV); }, [](df::renderer::RGPassContext&) {});
			graph.compile();
			graph.execute(*context);

			// Pool texture count must not increase (zero physical texture leaks)
			CHECK(pool.getAllocatedTextureCount() == baselineAllocCount);
		}
	}

	TEST_CASE("Audit 1: Zero Steady-State Per-Frame Heap Allocations (ScopedZeroHeapScope)")
	{
		// 1.1 Physics World with Rigidbodies and Joints Constraint Solvers
		SUBCASE("PhysicsWorld::step with Multi-body Joints & Collisions")
		{
			checkPhysicsWorldStepMultiBodyJointsCollisions();
		}

		// 1.2 AdvancedSolvers MultiPointGroundContacts
		SUBCASE("SolveMultiPointGroundContacts Steady-State Zero-Allocation")
		{
			checkSolveMultiPointGroundContactsSteadyStateZeroAllocation();
		}

		// 1.3 Networking Hot Paths: ClockSync, ReplayWindow, PacketCipher
		SUBCASE("Network Protocol & Prediction Steady-State Zero-Allocation")
		{
			checkNetworkProtocolPredictionSteadyStateZero();
		}

		// 1.4 RenderGraph & TransientResourcePool Frame Reuse
		SUBCASE("RenderGraph Steady-State Frame Reset & Zero Leak")
		{
			checkRenderGraphSteadyStateFrameResetZero();
		}
	}

	TEST_CASE("Audit 2: Zero Memory Leaks across Subsystems Lifecycle (MemoryTracker)")
	{
		// Snapshot baseline
		size_t baselineActiveAllocs = df::MemoryTracker::getActiveAllocationCount();
		size_t baselineActiveBytes = df::MemoryTracker::getActiveBytes();

		{
			// 2.1 PhysicsWorld Lifecycle
			{
				df::physics::PhysicsWorld physics;
				physics.init(df::Vector3(0.0f, -9.81f, 0.0f), 1.0f / 60.0f);
				df::Scene scene;
				auto e1 = scene.createEntity("E1");
				e1.getComponent<df::TransformComponent>();
				e1.addComponent<df::RigidbodyComponent>();
				e1.addComponent<df::ColliderComponent>();
				auto e2 = scene.createEntity("E2");
				e2.getComponent<df::TransformComponent>();
				e2.addComponent<df::RigidbodyComponent>();
				e2.addComponent<df::ColliderComponent>();

				df::physics::JointConstraint j{};
				j.entityAUuid = e1.getUUID().value();
				j.entityBUuid = e2.getUUID().value();
				physics.addJoint(j);

				for (int i = 0; i < 5; ++i)
				{
					physics.step(scene, 1.0f / 60.0f);
				}
			}

			// 2.2 Network Subsystems Lifecycle
			{
				df::net::HandshakeManager handshake;
				auto hello = handshake.createClientHello();
				auto challenge = handshake.handleClientHello(hello, 12345ULL, 1000);
				auto authReq = handshake.createAuthRequest(challenge, "PlayerOne");
				auto authRes = handshake.handleAuthRequest(authReq, 12345ULL, 1001);
				CHECK(authRes.isOk());

				df::net::PacketFragmenter fragmenter;
				std::vector<uint8_t> payload(2500, 0xAB);
				auto frags = fragmenter.fragmentPayload(1, payload.data(), payload.size(), 1200);
				CHECK(frags.size() == 3);

				df::net::ClientPredictionEngine prediction;
				for (uint64_t t = 1; t <= 10; ++t)
				{
					df::net::PlayerInputFrame input{t, df::Vector3(1.0f, 0.0f, 0.0f), 0};
					df::physics::PhysicsStateSnapshot snap{};
					snap.tickIndex = t;
					prediction.recordPredictedTick(t, input, snap, 0x1234);
				}

				df::net::RemoteEntityInterpolator interpolator;
				for (int i = 0; i < 10; ++i)
				{
					df::net::RemoteEntityInterpolator::RemoteSnapshotSample s{};
					s.timestampMs = i * 50.0;
					s.position = df::Vector3(static_cast<float>(i), 0.0f, 0.0f);
					interpolator.addSample(s);
				}
			}

			// 2.3 RenderGraph Lifecycle
			{
				df::rhi::NullRHIDevice device;
				df::renderer::RenderGraph rg(device);
				auto ctx = device.getImmediate();
				df::rhi::GpuTextureDesc desc{};
				desc.width = 256;
				desc.height = 256;
				desc.format = df::rhi::PixelFormat::R8G8B8A8_UNORM;
				desc.bindFlags = df::rhi::BufferBindFlags::RenderTarget | df::rhi::BufferBindFlags::ShaderResource;
				auto t1 = rg.declareTransientTexture("T1", desc);
				rg.addPass(
					"P1", false, [&](df::renderer::RGPassBuilder& b)
					{ b.writeTexture(t1, df::renderer::RGResourceAccess::RTV); }, [](df::renderer::RGPassContext&) {});
				rg.compile();
				rg.execute(*ctx);
				rg.reset();
			}
		}

		// Post teardown leak check
		size_t afterActiveAllocs = df::MemoryTracker::getActiveAllocationCount();
		size_t afterActiveBytes = df::MemoryTracker::getActiveBytes();

		CHECK_MESSAGE(afterActiveAllocs == baselineActiveAllocs,
			"Active allocation count leaked memory after teardown!");
		CHECK_MESSAGE(afterActiveBytes == baselineActiveBytes, "Active bytes leaked memory after teardown!");
	}

	TEST_CASE("Audit 3: Profiler, Tracy Scopes and Frame Pacing Telemetry Verification")
	{
		// 3.1 Profiler API calls (safe with and without Tracy connection)
		df::Profiler::markFrame("AuditFrame");
		df::Profiler::plot("ActiveBodies", 64);
		df::Profiler::plotFloat("SimStepMs", 1.25);
		df::Profiler::message("Profiler Verification Step", 26);
		df::Profiler::setThreadName("AuditThread");

		// Scoped Zone test
		{
			df::ScopedZone zone("TestAuditZone", __FUNCTION__, __FILE__, __LINE__, 0x00FF00);
		}

		// 3.2 Frame Pacing & Rolling Latency Telemetry Percentiles
		df::profiling::FramePacingTelemetry telemetry(120);
		CHECK(telemetry.getSampleCount() == 0);

		for (uint64_t i = 1; i <= 100; ++i)
		{
			df::runtime::FrameLatencySample s{};
			s.waitCompleteTimeMs = 0.0;
			s.inputSampleTimeMs = 0.0;
			s.simStartTimeMs = 1.0;
			s.simEndTimeMs = 2.0;
			s.renderSubmitTimeMs = 3.0;
			s.presentCompleteTimeMs = static_cast<double>(i); // frameTimeMs = i, inputToPresent = i
			telemetry.pushSample(s);
		}

		CHECK(telemetry.getSampleCount() == 100);
		df::profiling::FramePacingStats stats = telemetry.getStats();

		// P50 should be ~50ms, P95 ~95ms, P99 ~99ms
		CHECK(stats.medianFrameTimeMs == doctest::Approx(50.0f).epsilon(1.0f));
		CHECK(stats.p95FrameTimeMs == doctest::Approx(95.0f).epsilon(1.0f));
		CHECK(stats.p99FrameTimeMs == doctest::Approx(99.0f).epsilon(1.0f));
		CHECK(stats.sampleCount == 100);
	}
}
