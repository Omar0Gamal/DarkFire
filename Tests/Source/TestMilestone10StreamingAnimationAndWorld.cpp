#include <doctest/doctest.h>

#include "Engine/Core/Defines.h"
#include "Engine/Core/Memory/MemoryTracker.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Physics/PhysicsWorld.h"
#include "Engine/Physics/CharacterController.h"
#include "Engine/Renderer/TextureStreamer.h"
#include "Engine/Renderer/Animation/Skeleton.h"
#include "Engine/Renderer/Animation/AnimationClip.h"
#include "Engine/Renderer/Animation/AnimationStateMachine.h"
#include "Engine/Renderer/GpuParticleSimulator.h"
#include "Engine/Renderer/SplineMeshExtruder.h"
#include "Engine/Renderer/TerrainSculptor.h"
#include "Engine/Renderer/FoliagePainter.h"
#include "Engine/RHI/Null/NullRHI.h"

#include <vector>
#include <array>

TEST_SUITE("Milestone 10: Streaming, Animation, Characters, VFX & World Authoring")
{
	TEST_CASE("M10.1: Texture Streamer Mip Calculation & Zero-Allocation Updates")
	{
		// 1.1 calculateDesiredMipLevel verification
		CHECK(Core::Renderer::TextureStreamer::calculateDesiredMipLevel(5.0f, 10.0f, 10) == 0);
		CHECK(Core::Renderer::TextureStreamer::calculateDesiredMipLevel(10.0f, 10.0f, 10) == 0);
		CHECK(Core::Renderer::TextureStreamer::calculateDesiredMipLevel(20.0f, 10.0f, 10) == 1);
		CHECK(Core::Renderer::TextureStreamer::calculateDesiredMipLevel(40.0f, 10.0f, 10) == 2);
		CHECK(Core::Renderer::TextureStreamer::calculateDesiredMipLevel(80.0f, 10.0f, 10) == 3);
		CHECK(Core::Renderer::TextureStreamer::calculateDesiredMipLevel(5000.0f, 10.0f, 8) == 7);

		// Fallback resident mips
		CHECK(Core::Renderer::TextureStreamer::isFallbackMip(7, 10));
		CHECK(Core::Renderer::TextureStreamer::isFallbackMip(8, 10));
		CHECK(Core::Renderer::TextureStreamer::isFallbackMip(9, 10));
		CHECK_FALSE(Core::Renderer::TextureStreamer::isFallbackMip(0, 10));

		Core::RHI::NullRHIDevice nullDevice;
		Core::Renderer::TextureStreamer streamer(nullDevice, 2 * 1024 * 1024);

		// Request residency
		streamer.requestMipResidency("Textures/Wood.dds", 1, 5.0f, Core::Vector3(0.0f, 0.0f, 15.0f), 512 * 1024);
		CHECK(streamer.getPendingRequestCount() == 1);

		// Cancel out of view (maxDistance = 10.0f, but wood is at 15.0f)
		streamer.cancelOutOfViewRequests(Core::Vector3::Zero, Core::Vector3(0.0f, 0.0f, 1.0f), 10.0f);
		CHECK(streamer.getPendingRequestCount() == 0);

		// Queue requests and process
		streamer.requestMipResidency("Textures/Stone.dds", 0, 8.0f, Core::Vector3(0.0f, 0.0f, 5.0f), 1024 * 1024);
		streamer.update(Core::Vector3::Zero, 0.016f);
		CHECK(streamer.getActiveTransferBytes() == 1024 * 1024);

		// Warm up for zero steady-state heap allocations
		for (int i = 0; i < 5; ++i)
		{
			streamer.update(Core::Vector3::Zero, 0.016f);
		}

		// Steady-state zero allocation verification
		for (int frame = 0; frame < 10; ++frame)
		{
			Core::ScopedZeroHeapScope zeroHeap(false);
			streamer.update(Core::Vector3::Zero, 0.016f);
			CHECK_MESSAGE(zeroHeap.getAllocationDelta() == 0,
				"TextureStreamer::update allocated heap memory in steady state!");
			CHECK_FALSE(zeroHeap.hasAllocations());
		}
	}

	TEST_CASE("M10.2: Skeletal Animation, 4-Weight Skinning & Zero-Allocation State Machine")
	{
		// 2.1 Skeleton hierarchy & global bind poses
		Core::Renderer::Skeleton skeleton;
		uint32_t rootBone = skeleton.addBone("Root", -1, Core::Matrix4x4::CreateTranslation(0.0f, 1.0f, 0.0f));
		uint32_t spineBone = skeleton.addBone("Spine", static_cast<int32_t>(rootBone),
			Core::Matrix4x4::CreateTranslation(0.0f, 1.0f, 0.0f));
		CHECK(spineBone == 1);

		CHECK(skeleton.getBoneCount() == 2);
		CHECK(skeleton.findBoneIndex("Root") == 0);
		CHECK(skeleton.findBoneIndex("Spine") == 1);

		const auto& bones = skeleton.getBones();
		CHECK(bones[0].globalBindPose.m[3][1] == doctest::Approx(1.0f));
		CHECK(bones[1].globalBindPose.m[3][1] == doctest::Approx(2.0f));

		// Inverse bind pose identity check
		Core::Matrix4x4 spineIdentity = bones[1].inverseBindPose * bones[1].globalBindPose;
		CHECK(spineIdentity.m[3][1] == doctest::Approx(0.0f));

		// 2.2 4-Weight Normalization & Fallback
		Core::Vector4 badWeights(0.0f, 0.0f, 0.0f, 0.0f);
		Core::Renderer::normalizeSkinWeights(badWeights);
		CHECK(badWeights.x == 1.0f);
		CHECK(badWeights.y == 0.0f);

		Core::Vector4 validWeights(0.6f, 0.2f, 0.2f, 0.0f);
		Core::Renderer::normalizeSkinWeights(validWeights);
		CHECK(doctest::Approx(validWeights.x + validWeights.y + validWeights.z) == 1.0f);

		// 2.3 CPU Reference Skinning
		Core::Renderer::SkinnedVertexCPU inV;
		inV.position = Core::Vector3(0.0f, 0.0f, 0.0f);
		inV.normal = Core::Vector3(0.0f, 1.0f, 0.0f);
		inV.weights = Core::Vector4(1.0f, 0.0f, 0.0f, 0.0f);
		inV.boneIndices[0] = 1;

		std::vector<Core::Matrix4x4> palette = {Core::Matrix4x4::Identity,
			Core::Matrix4x4::CreateTranslation(10.0f, 0.0f, 0.0f)};

		Core::Vector3 outPos, outNorm, outTan;
		Core::Renderer::skinVertexCPU(inV, palette, outPos, outNorm, outTan);
		CHECK(outPos.x == doctest::Approx(10.0f));

		// 2.4 AnimationStateMachine & Zero Steady-State Allocations
		auto clipA = std::make_shared<Core::Renderer::AnimationClip>("Idle", 1.0f);
		clipA->addPositionKey(0, 0.0f, Core::Vector3(0.0f, 1.0f, 0.0f));
		clipA->addPositionKey(0, 1.0f, Core::Vector3(0.0f, 1.0f, 0.0f));

		auto clipB = std::make_shared<Core::Renderer::AnimationClip>("Walk", 1.0f);
		clipB->addPositionKey(0, 0.0f, Core::Vector3(0.0f, 1.2f, 0.0f));
		clipB->addPositionKey(0, 1.0f, Core::Vector3(0.0f, 1.2f, 0.0f));

		Core::Renderer::AnimationStateMachine asmController;
		asmController.addState({"Idle", clipA, true, 1.0f});
		asmController.addState({"Walk", clipB, true, 1.0f});
		asmController.setState("Idle", 0.0f);

		std::vector<Core::Matrix4x4> outPalette(skeleton.getBoneCount());

		// Warm up state machine
		for (int i = 0; i < 5; ++i)
		{
			asmController.update(0.016f, outPalette, skeleton);
		}

		// Verify zero steady-state heap allocations
		for (int frame = 0; frame < 10; ++frame)
		{
			Core::ScopedZeroHeapScope zeroHeap(false);
			asmController.update(0.016f, outPalette, skeleton);
			CHECK_MESSAGE(zeroHeap.getAllocationDelta() == 0,
				"AnimationStateMachine::update allocated memory on heap!");
			CHECK_FALSE(zeroHeap.hasAllocations());
		}
	}

	TEST_CASE("M10.3: Kinematic Character Controller Move-and-Slide & Zero Allocations")
	{
		Physics::PhysicsWorld physics;
		physics.init(Core::Vector3(0.0f, -9.81f, 0.0f), 1.0f / 60.0f);

		Core::Scene scene;

		// Static ground box
		auto ground = scene.createEntity("GroundPlane");
		auto& gTrans = ground.getComponent<Core::TransformComponent>();
		gTrans.position = Core::Vector3(0.0f, 0.0f, 0.0f);
		auto& gCol = ground.addComponent<Core::ColliderComponent>();
		gCol.shape = Core::ColliderShape::Box;
		gCol.size = Core::Vector3(100.0f, 1.0f, 100.0f);

		// Character Entity (at height Y=1.5f, radius 0.4f, box top is at Y=0.5f)
		auto player = scene.createEntity("PlayerCharacter");
		auto& pTrans = player.getComponent<Core::TransformComponent>();
		pTrans.position = Core::Vector3(0.0f, 1.5f, 0.0f);

		Physics::CharacterControllerParams params;
		params.radius = 0.4f;
		params.height = 1.8f;
		params.stepHeight = 0.35f;
		params.groundAdhesionDistance = 0.5f;

		Physics::KinematicCharacterController controller(params);

		// Move downwards onto ground
		controller.move(scene, physics, player, Core::Vector3(0.0f, -0.6f, 0.0f), 1.0f / 60.0f);
		CHECK(controller.isGrounded());
		CHECK(controller.getGroundNormal().y == doctest::Approx(1.0f));

		// Move horizontally along ground plane
		controller.move(scene, physics, player, Core::Vector3(1.0f, 0.0f, 0.0f), 1.0f / 60.0f);
		CHECK(controller.isGrounded());
		CHECK(pTrans.position.x > 0.5f);

		// Warm up controller
		for (int i = 0; i < 5; ++i)
		{
			controller.move(scene, physics, player, Core::Vector3(0.05f, 0.0f, 0.0f), 1.0f / 60.0f);
		}

		// Verify zero steady-state heap allocations
		for (int frame = 0; frame < 10; ++frame)
		{
			Core::ScopedZeroHeapScope zeroHeap(false);
			controller.move(scene, physics, player, Core::Vector3(0.05f, 0.0f, 0.0f), 1.0f / 60.0f);
		}

		// Verify zero steady-state heap allocations
		for (int frame = 0; frame < 10; ++frame)
		{
			Core::ScopedZeroHeapScope zeroHeap(false);
			controller.move(scene, physics, player, Core::Vector3(0.05f, 0.0f, 0.0f), 1.0f / 60.0f);
			CHECK_MESSAGE(zeroHeap.getAllocationDelta() == 0,
				"KinematicCharacterController::move allocated memory on heap!");
			CHECK_FALSE(zeroHeap.hasAllocations());
		}
	}

	TEST_CASE("M10.4: GPU Compute Particles, Curl Noise, Bouncing & Ribbon Generation")
	{
		// 4.1 Divergence-Free Curl Noise Check
		const Core::Vector3 samplePos(2.0f, 3.0f, 4.0f);
		const Core::Vector3 curl = Core::Renderer::GpuParticleSimulator::evaluateCurlNoise3D(samplePos, 1.0f);
		CHECK(curl.LengthSquared() > 0.0f);

		// Numerical divergence check: div(v) = dVx/dx + dVy/dy + dVz/dz ~= 0
		constexpr float eps = 1e-4f;
		const Core::Vector3 cPx =
			Core::Renderer::GpuParticleSimulator::evaluateCurlNoise3D(samplePos + Core::Vector3(eps, 0, 0), 1.0f);
		const Core::Vector3 cMx =
			Core::Renderer::GpuParticleSimulator::evaluateCurlNoise3D(samplePos - Core::Vector3(eps, 0, 0), 1.0f);
		const Core::Vector3 cPy =
			Core::Renderer::GpuParticleSimulator::evaluateCurlNoise3D(samplePos + Core::Vector3(0, eps, 0), 1.0f);
		const Core::Vector3 cMy =
			Core::Renderer::GpuParticleSimulator::evaluateCurlNoise3D(samplePos - Core::Vector3(0, eps, 0), 1.0f);
		const Core::Vector3 cPz =
			Core::Renderer::GpuParticleSimulator::evaluateCurlNoise3D(samplePos + Core::Vector3(0, 0, eps), 1.0f);
		const Core::Vector3 cMz =
			Core::Renderer::GpuParticleSimulator::evaluateCurlNoise3D(samplePos - Core::Vector3(0, 0, eps), 1.0f);

		const float div =
			(cPx.x - cMx.x) / (2.0f * eps) + (cPy.y - cMy.y) / (2.0f * eps) + (cPz.z - cMz.z) / (2.0f * eps);
		CHECK(std::abs(div) < 1e-3f);

		// 4.2 Reflection off surface
		const Core::Vector3 vel(0.0f, -10.0f, 0.0f);
		const Core::Vector3 norm(0.0f, 1.0f, 0.0f);
		const Core::Vector3 rebound =
			Core::Renderer::GpuParticleSimulator::computeDepthCollisionReflection(vel, norm, 0.5f);
		CHECK(rebound.y == doctest::Approx(5.0f));

		// 4.3 Ribbon Strip Generation
		std::vector<Core::Vector3> trail = {Core::Vector3(0.0f, 0.0f, 0.0f), Core::Vector3(0.0f, 0.0f, 5.0f),
			Core::Vector3(0.0f, 0.0f, 10.0f)};
		std::vector<Core::Renderer::RibbonVertex> ribbonVerts;
		std::vector<uint32_t> ribbonIndices;
		Core::Renderer::GpuParticleSimulator::generateRibbonStrip(trail, Core::Vector3(0.0f, 10.0f, 5.0f), 0.5f,
			ribbonVerts, ribbonIndices);
		CHECK(ribbonVerts.size() == 6);
		CHECK(ribbonIndices.size() == 12);

		// 4.4 CPU Simulation Step & Zero-Allocation
		Core::RHI::NullRHIDevice nullDev;
		Core::Renderer::ShaderLibrary shaderLib(nullDev);
		Core::Renderer::GpuParticleSimulator simulator(nullDev, shaderLib, 1024);

		Core::Renderer::GpuParticleParams pParams;
		pParams.emissionRate = 100.0f;
		pParams.lifetime = 2.0f;
		pParams.emitVelocity = Core::Vector3(0.0f, 2.0f, 0.0f);

		// Warm up simulator
		for (int i = 0; i < 5; ++i)
		{
			simulator.simulateStepCPU(0.016f, pParams);
		}
		CHECK(simulator.getActiveParticleCount() > 0);

		// Verify zero steady-state heap allocations
		for (int frame = 0; frame < 10; ++frame)
		{
			Core::ScopedZeroHeapScope zeroHeap(false);
			simulator.simulateStepCPU(0.016f, pParams);
			CHECK_MESSAGE(zeroHeap.getAllocationDelta() == 0,
				"GpuParticleSimulator::simulateStepCPU allocated heap memory!");
			CHECK_FALSE(zeroHeap.hasAllocations());
		}
	}

	TEST_CASE("M10.5: Spline Extrusion, Terrain Sculptor & Foliage Painter")
	{
		// 5.1 Spline Extrusion
		auto circle = Core::Renderer::SplineCrossSection::createCircle(0.5f, 8);
		std::vector<Core::Vector3> splinePoints = {Core::Vector3(0.0f, 0.0f, 0.0f), Core::Vector3(0.0f, 2.0f, 5.0f),
			Core::Vector3(0.0f, 4.0f, 10.0f)};

		auto mesh = Core::Renderer::SplineMeshExtruder::extrude(splinePoints, circle, false, 8);
		CHECK(mesh.vertices.size() > 0);
		CHECK(mesh.indices.size() > 0);

		auto colBvh = Core::Renderer::SplineMeshExtruder::generateCollision(mesh);
		CHECK(colBvh != nullptr);
		CHECK(colBvh->getNodes().size() > 0);

		// 5.2 Terrain Heightfield Sculpting
		std::vector<float> heights(32 * 32, 10.0f);
		Core::Renderer::TerrainBrushSettings brush;
		brush.radius = 4.0f;
		brush.strength = 5.0f;
		brush.falloff = 0.5f;

		// Raise at center
		brush.mode = Core::Renderer::TerrainBrushMode::Raise;
		Core::Renderer::TerrainSculptor::applyBrush(heights, 32, 32, 1.0f, Core::Vector3::Zero, brush, 1.0f);
		const size_t centerIdx = 16 * 32 + 16;
		CHECK(heights[centerIdx] > 10.0f);

		// Lower at center
		brush.mode = Core::Renderer::TerrainBrushMode::Lower;
		brush.strength = 10.0f;
		Core::Renderer::TerrainSculptor::applyBrush(heights, 32, 32, 1.0f, Core::Vector3::Zero, brush, 1.0f);
		CHECK(heights[centerIdx] < 12.0f);

		// 5.3 Foliage Painter
		Core::Renderer::FoliagePaintSettings fSettings;
		fSettings.radius = 8.0f;
		fSettings.density = 1.0f;
		fSettings.maxSlopeAngleDeg = 45.0f;

		auto query = [](const Core::Vector3& testPos, Core::Vector3& outSurface, Core::Vector3& outNormal) -> bool
		{
			outSurface = Core::Vector3(testPos.x, 0.0f, testPos.z);
			outNormal = Core::Vector3::Up;
			return true;
		};

		auto instances = Core::Renderer::FoliagePainter::paintInstances(Core::Vector3::Zero, fSettings, query);
		CHECK(instances.size() > 0);

		auto clusterBounds = Core::Renderer::FoliagePainter::computeClusterBounds(instances);
		CHECK(clusterBounds.Extents.x > 0.0f);
	}
}
