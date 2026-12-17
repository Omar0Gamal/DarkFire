#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Entity.h"
#include "Engine/Core/Profiling/FramePacingTelemetry.h"
#include "Engine/Platform/InputActionMap.h"
#include "Engine/Physics/PhysicsWorld.h"
#include "Engine/Physics/CharacterController.h"
#include "Engine/Physics/BVH.h"
#include "Engine/Renderer/TextureStreamer.h"
#include "Engine/Renderer/Animation/Skeleton.h"
#include "Engine/Renderer/Animation/AnimationClip.h"
#include "Engine/Renderer/Animation/AnimationStateMachine.h"
#include "Engine/Renderer/GpuParticleSimulator.h"
#include "Engine/Renderer/ShadowAtlasAllocator.h"
#include "Engine/Renderer/RenderGraph.h"
#include "Engine/Renderer/ShaderLibrary.h"
#include "Engine/UI/UICanvas.h"
#include "Engine/UI/UIBatcher.h"
#include "Engine/UI/MsdfFont.h"
#include "Engine/UI/LocalizationTable.h"
#include "Engine/UI/UIFocusNavigator.h"
#include "Engine/Network/NetworkProtocol.h"
#include "Engine/Network/NetworkPredictionAndReplication.h"

#include <memory>
#include <vector>

namespace Core
{
	struct CVar;
}

namespace GraphicsTest3D
{
	class BenchmarkAllMilestones
	{
	public:
		BenchmarkAllMilestones();
		~BenchmarkAllMilestones() = default;

		void init(Core::Scene& scene, Core::RHI::IRHIDevice* device);
		void update(Core::Scene& scene, float dt, const Core::Vector3& cameraPos);
		void renderUI(Core::RHI::IDeviceContext* ctx, uint32_t screenWidth, uint32_t screenHeight);

		// Milestone Subsystem Initialization & Updates
		void initMilestonesEarly(Core::Scene& scene, Core::RHI::IRHIDevice& device);
		void updateMilestonesEarly(Core::Scene& scene, float dt, const Core::Vector3& cameraPos);

		void initMilestonesMid(Core::Scene& scene, Core::RHI::IRHIDevice& device);
		void updateMilestonesMid(Core::Scene& scene, float dt, const Core::Vector3& cameraPos);

		void initMilestonesLate(Core::Scene& scene, Core::RHI::IRHIDevice& device);
		void updateMilestonesLate(Core::Scene& scene, float dt, const Core::Vector3& cameraPos);
		void renderMilestonesUI(Core::RHI::IDeviceContext* ctx, uint32_t screenWidth, uint32_t screenHeight);

		[[nodiscard]] Platform::InputActionMap& getInputMap() noexcept { return m_inputMap; }
		[[nodiscard]] const Platform::InputActionMap& getInputMap() const noexcept { return m_inputMap; }
		[[nodiscard]] Core::UI::LocalizationTable& getLocalization() noexcept { return m_localization; }

		[[nodiscard]] bool isCharacterGrounded() const noexcept { return m_characterController.isGrounded(); }
		[[nodiscard]] uint32_t getActiveParticleCount() const noexcept
		{
			return m_gpuParticles ? m_gpuParticles->getActiveParticleCount() : 0;
		}
		[[nodiscard]] size_t getActiveStreamBytes() const noexcept
		{
			return m_textureStreamer ? m_textureStreamer->getActiveTransferBytes() : 0;
		}
		[[nodiscard]] uint64_t getPhysicsStateHash() const noexcept { return m_lastPhysicsStateHash; }

	private:
		// M0-M2: Rendering, Shadows & Atmospherics
		std::unique_ptr<Core::Renderer::ShadowAtlasAllocator> m_shadowAtlas;

		// M3: Physics Core, BVH & State Hash
		Physics::PhysicsWorld m_physicsWorld;
		std::shared_ptr<Physics::BVH> m_testBvh;
		uint64_t m_lastPhysicsStateHash = 0;
		Core::Entity m_physicsSphereEntity;

		// M4: Frame Pacing Telemetry & Audio
		Core::Profiling::FramePacingTelemetry m_pacingTelemetry;

		// M5: Authoritative Networking & Prediction
		Core::Network::ReplayWindow m_replayWindow;
		Core::Network::NetworkClockSync m_clockSync;
		Core::Network::ClientPredictionEngine m_predictionEngine;
		Core::Network::InterestManager m_interestMgr;
		Core::Network::RemoteEntityInterpolator m_remoteInterpolator;
		Core::Network::SessionKey256 m_sessionKeyObj{};
		std::vector<uint8_t> m_cipherBuffer;
		std::array<uint8_t, 16> m_cipherTag{};
		std::vector<Core::Network::EntityReplicationState> m_replicatedEntities;
		Core::Network::NetBitWriter m_bitWriter;
		Core::Network::NetBitWriter m_snapshotBitWriter;

		// M7: RenderGraph & Permutations
		std::unique_ptr<Core::Renderer::ShaderLibrary> m_shaderLib;
		std::unique_ptr<Core::Renderer::RenderGraph> m_renderGraph;
		Core::CVar* m_cvarAllMilestones = nullptr;

		// M9: Nested Prefabs & Input
		Platform::InputActionMap m_inputMap;
		Core::Entity m_prefabInstance;

		// M10: Streaming, Animation, KCC & Particles
		std::unique_ptr<Core::Renderer::TextureStreamer> m_textureStreamer;
		Core::Renderer::Skeleton m_skeleton;
		Core::Renderer::AnimationStateMachine m_animStateMachine;
		std::vector<Core::Matrix4x4> m_bonePalette;
		Physics::KinematicCharacterController m_characterController;
		Core::Entity m_characterEntity;
		std::unique_ptr<Core::Renderer::GpuParticleSimulator> m_gpuParticles;
		Core::Renderer::GpuParticleParams m_particleParams;
		std::vector<Core::Renderer::RibbonVertex> m_ribbonVertices;
		std::vector<uint32_t> m_ribbonIndices;
		std::vector<Core::Vector3> m_trailPoints;

		// M11: UI Canvas, Batcher & Typography
		Core::UI::UICanvas m_uiCanvas;
		std::unique_ptr<Core::UI::UIBatcher> m_uiBatcher;
		std::shared_ptr<Core::RHI::IGpuTexture> m_dummyTexture;
		std::shared_ptr<Core::UI::MsdfFont> m_msdfFont;
		Core::UI::LocalizationTable m_localization;
		Core::UI::UIFocusNavigator m_focusNavigator;
		std::vector<uint32_t> m_cachedCodepoints;

		bool m_initialized = false;
	};
}
