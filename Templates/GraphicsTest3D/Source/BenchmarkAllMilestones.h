#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Entity.h"
#include "Engine/Runtime/FramePacingTelemetry.h"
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

namespace df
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

		void init(df::Scene& scene, df::rhi::IRHIDevice* device);
		void update(df::Scene& scene, float dt, const df::Vector3& cameraPos);
		void renderUI(df::rhi::IDeviceContext* ctx, uint32_t screenWidth, uint32_t screenHeight);

		// Milestone Subsystem Initialization & Updates
		void initMilestonesEarly(df::Scene& scene, df::rhi::IRHIDevice& device);
		void updateMilestonesEarly(df::Scene& scene, float dt, const df::Vector3& cameraPos);

		void initMilestonesMid(df::Scene& scene, df::rhi::IRHIDevice& device);
		void updateMilestonesMid(df::Scene& scene, float dt, const df::Vector3& cameraPos);

		void initMilestonesLate(df::Scene& scene, df::rhi::IRHIDevice& device);
		void initInputAndPrefabs(df::Scene& scene);
		void initStreamingAnimationAndParticles(df::Scene& scene, df::rhi::IRHIDevice& device);
		void initUi(df::rhi::IRHIDevice& device);
		void updateMilestonesLate(df::Scene& scene, float dt, const df::Vector3& cameraPos);
		void renderMilestonesUI(df::rhi::IDeviceContext* ctx, uint32_t screenWidth, uint32_t screenHeight);

		[[nodiscard]] df::platform::InputActionMap& getInputMap() noexcept { return m_inputMap; }
		[[nodiscard]] const df::platform::InputActionMap& getInputMap() const noexcept { return m_inputMap; }
		[[nodiscard]] df::ui::LocalizationTable& getLocalization() noexcept { return m_localization; }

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
		std::unique_ptr<df::renderer::ShadowAtlasAllocator> m_shadowAtlas;

		// M3: Physics Core, BVH & State Hash
		df::physics::PhysicsWorld m_physicsWorld;
		std::shared_ptr<df::physics::BVH> m_testBvh;
		uint64_t m_lastPhysicsStateHash = 0;
		df::Entity m_physicsSphereEntity;

		// M4: Frame Pacing Telemetry & Audio
		df::profiling::FramePacingTelemetry m_pacingTelemetry;

		// M5: Authoritative Networking & Prediction
		df::net::ReplayWindow m_replayWindow;
		df::net::NetworkClockSync m_clockSync;
		df::net::ClientPredictionEngine m_predictionEngine;
		df::net::InterestManager m_interestMgr;
		df::net::RemoteEntityInterpolator m_remoteInterpolator;
		df::net::SessionKey256 m_sessionKeyObj{};
		std::vector<uint8_t> m_cipherBuffer;
		std::array<uint8_t, 16> m_cipherTag{};
		std::vector<df::net::EntityReplicationState> m_replicatedEntities;
		df::net::NetBitWriter m_bitWriter;
		df::net::NetBitWriter m_snapshotBitWriter;

		// M7: RenderGraph & Permutations
		std::unique_ptr<df::renderer::ShaderLibrary> m_shaderLib;
		std::unique_ptr<df::renderer::RenderGraph> m_renderGraph;
		df::CVar* m_cvarAllMilestones = nullptr;

		// M9: Nested Prefabs & Input
		df::platform::InputActionMap m_inputMap;
		df::Entity m_prefabInstance;

		// M10: Streaming, Animation, KCC & Particles
		std::unique_ptr<df::renderer::TextureStreamer> m_textureStreamer;
		df::renderer::Skeleton m_skeleton;
		df::renderer::AnimationStateMachine m_animStateMachine;
		std::vector<df::Matrix4x4> m_bonePalette;
		df::physics::KinematicCharacterController m_characterController;
		df::Entity m_characterEntity;
		std::unique_ptr<df::renderer::GpuParticleSimulator> m_gpuParticles;
		df::renderer::GpuParticleParams m_particleParams;
		std::vector<df::renderer::RibbonVertex> m_ribbonVertices;
		std::vector<uint32_t> m_ribbonIndices;
		std::vector<df::Vector3> m_trailPoints;

		// M11: UI Canvas, Batcher & Typography
		df::ui::UICanvas m_uiCanvas;
		std::unique_ptr<df::ui::UIBatcher> m_uiBatcher;
		std::shared_ptr<df::rhi::IGpuTexture> m_dummyTexture;
		std::shared_ptr<df::ui::MsdfFont> m_msdfFont;
		df::ui::LocalizationTable m_localization;
		df::ui::UIFocusNavigator m_focusNavigator;
		std::vector<uint32_t> m_cachedCodepoints;

		bool m_initialized = false;
	};
}
