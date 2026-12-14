#include "Templates/GraphicsTest3D/Source/BenchmarkAllMilestones.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Profiling/Profiler.h"
#include "Engine/Runtime/EngineContext.h"
#include "Engine/Audio/AudioSystem.h"
#include <cmath>

namespace GraphicsTest3D
{
	void BenchmarkAllMilestones::initMilestonesEarly(Core::Scene& scene, Core::RHI::IRHIDevice& device)
	{
		(void)device;
		DF_PROFILE_SCOPE("BenchmarkAllMilestones::initMilestonesEarly");

		// M0-M2: Shadow Atlas Allocator & Environment Setup
		m_shadowAtlas = std::make_unique<Core::Renderer::ShadowAtlasAllocator>();
		m_shadowAtlas->initialize(2048, 2048);
		uint32_t outX = 0, outY = 0, outSize = 0;
		Core::Math::Vector4 uvRect{};
		(void)m_shadowAtlas->allocate(0, 512, outX, outY, outSize, uvRect);
		(void)m_shadowAtlas->allocate(1, 256, outX, outY, outSize, uvRect);

		// M3: Physics World, BVH & State Hash Verification
		m_physicsWorld.init(Core::Vector3(0.0f, -9.81f, 0.0f), 1.0f / 60.0f);

		auto ground = scene.createEntity("BenchmarkGroundPlane");
		ground.getTransform().position = Core::Vector3(0.0f, -1.0f, 0.0f);
		auto& gCol = ground.addComponent<Core::ColliderComponent>();
		gCol.shape = Core::ColliderShape::Box;
		gCol.size = Core::Vector3(200.0f, 1.0f, 200.0f);

		m_physicsSphereEntity = scene.createEntity("BenchmarkPhysicsSphere");
		m_physicsSphereEntity.getTransform().position = Core::Vector3(0.0f, 5.0f, 0.0f);
		auto& sCol = m_physicsSphereEntity.addComponent<Core::ColliderComponent>();
		sCol.shape = Core::ColliderShape::Sphere;
		sCol.radius = 0.5f;
		auto& sRb = m_physicsSphereEntity.addComponent<Core::RigidbodyComponent>();
		sRb.mass = 2.0f;
		sRb.isKinematic = false;

		std::vector<Core::Vector3> bvhVerts = {
			Core::Vector3(-1.0f, 0.0f, -1.0f), Core::Vector3(1.0f, 0.0f, -1.0f), Core::Vector3(0.0f, 1.0f, 1.0f)
		};
		std::vector<uint32_t> bvhIndices = { 0, 1, 2 };
		m_testBvh = std::make_shared<Physics::BVH>();
		m_testBvh->build(bvhVerts, bvhIndices);

		m_lastPhysicsStateHash = m_physicsWorld.computeStateHash(scene);

		// M4: Frame Pacing Telemetry & Audio System Initialization
		m_pacingTelemetry.clear();

		auto& audio = Audio::AudioSystem::Get();
		if (!audio.isInitialized())
		{
			audio.init();
		}
		audio.setBusVolume("Master", 1.0f);
		audio.setBusVolume("SFX", 0.9f);
	}

	void BenchmarkAllMilestones::updateMilestonesEarly(Core::Scene& scene, float dt, const Core::Vector3& cameraPos)
	{
		DF_PROFILE_SCOPE("BenchmarkAllMilestones::updateMilestonesEarly");

		// M0-M2: Shadow Atlas Dynamic Light Tile Allocation
		if (m_shadowAtlas)
		{
			m_shadowAtlas->reset();
			uint32_t outX = 0, outY = 0, outSize = 0;
			Core::Math::Vector4 uvRect{};
			(void)m_shadowAtlas->allocate(0, 512, outX, outY, outSize, uvRect);
			(void)m_shadowAtlas->allocate(1, 256, outX, outY, outSize, uvRect);
		}

		// M3: Fixed-step PhysicsWorld Simulation & Queries
		m_physicsWorld.step(scene, dt);
		Core::EngineContext::Get().frameArena.reset();

		Physics::RaycastHit rayHit{};
		(void)m_physicsWorld.raycast(scene, cameraPos, Core::Vector3(0.0f, -1.0f, 0.0f), 50.0f, rayHit);

		Physics::SweepHit sweepHit{};
		(void)m_physicsWorld.sphereCast(scene, cameraPos, 0.4f, Core::Vector3(0.0f, -1.0f, 0.0f), 10.0f, sweepHit);

		if (m_testBvh)
		{
			float bvhT = 0.0f;
			Core::Vector3 bvhNormal{};
			uint32_t bvhTri = 0;
			(void)m_testBvh->raycast(cameraPos, Core::Vector3(0.0f, -1.0f, 0.0f), 100.0f, bvhT, bvhNormal, bvhTri);
		}

		m_lastPhysicsStateHash = m_physicsWorld.computeStateHash(scene);

		// M4: Telemetry Sample & Audio Parameter Update
		Runtime::FrameLatencySample sample{};
		sample.waitCompleteTimeMs = 0.0;
		sample.inputSampleTimeMs = 0.5;
		sample.simStartTimeMs = 1.0;
		sample.simEndTimeMs = 1.0 + static_cast<double>(dt) * 1000.0;
		sample.renderSubmitTimeMs = sample.simEndTimeMs + 1.0;
		sample.presentCompleteTimeMs = sample.renderSubmitTimeMs + 1.0;
		m_pacingTelemetry.pushSample(sample);
		(void)m_pacingTelemetry.getTotalSampleCount();

		Audio::AudioSystem::Get().setBusVolume(Core::AudioBus::SFX, 0.85f + 0.05f * std::sin(dt));
	}
}
