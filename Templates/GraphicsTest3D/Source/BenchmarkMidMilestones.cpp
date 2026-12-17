#include "Templates/GraphicsTest3D/Source/BenchmarkAllMilestones.h"
#include "Engine/Physics/AdvancedSolvers.h"
#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Core/Console/CVar.h"
#include "Engine/Core/Profiling/Profiler.h"
#include <cmath>

namespace GraphicsTest3D
{
	void BenchmarkAllMilestones::initMilestonesMid(Core::Scene& scene, Core::RHI::IRHIDevice& device)
	{
		(void)scene;
		DF_PROFILE_SCOPE("BenchmarkAllMilestones::initMilestonesMid");

		// M5: Networking Initialization
		for (size_t i = 0; i < 32; ++i)
		{
			m_sessionKeyObj.key[i] = static_cast<uint8_t>(i * 7 + 13);
		}
		m_cipherBuffer.resize(64);
		m_replicatedEntities.resize(1);

		static const uint8_t warmupPlain[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
		Core::Network::PacketCipherAEAD::encrypt(m_sessionKeyObj, 1, nullptr, 0, warmupPlain, 16, m_cipherBuffer,
			m_cipherTag);
		(void)Core::Network::PacketCipherAEAD::decrypt(m_sessionKeyObj, 1, nullptr, 0, m_cipherBuffer.data(), 16,
			m_cipherTag);

		Core::Network::InterestManager::ClientInterestContext clientCtx{1, Core::Vector3(0.0f, 0.0f, 0.0f), 100.0f,
			256};
		std::vector<Core::Network::InterestManager::EntityInterestData> interestData = {
			{1, Core::Vector3(0.0f, 0.0f, 0.0f), 1.0f}};
		(void)m_interestMgr.selectEntitiesForClient(clientCtx, interestData, 24);

		m_remoteInterpolator.setInterpolationDelayMs(100.0);
		m_remoteInterpolator.setMaxExtrapolationMs(50.0);
		m_remoteInterpolator.setTeleportSnapThreshold(10.0f);
		Core::Network::RemoteEntityInterpolator::RemoteSnapshotSample s0{};
		s0.timestampMs = 0.0;
		m_remoteInterpolator.addSample(s0);
		Core::Network::RemoteEntityInterpolator::RemoteSnapshotSample s1{};
		s1.timestampMs = 50.0;
		s1.position = Core::Vector3(1.0f, 0.0f, 0.0f);
		s1.rotation = Core::Quaternion(0.0f, 0.0f, 0.0f, 1.0f);
		m_remoteInterpolator.addSample(s1);
		Core::Network::RemoteEntityInterpolator::RemoteSnapshotSample s2{};
		s2.timestampMs = 100.0;
		s2.position = Core::Vector3(2.0f, 0.0f, 0.0f);
		s2.rotation = Core::Quaternion(0.0f, 0.0f, 0.0f, 1.0f);
		m_remoteInterpolator.addSample(s2);

		// M7: RenderGraph & ShaderLibrary Setup
		m_shaderLib = std::make_unique<Core::Renderer::ShaderLibrary>(device);
		m_renderGraph = std::make_unique<Core::Renderer::RenderGraph>(device);

		// M8: CVar Registration & Profiler Plots
		Core::CVarSystem::get().registerCVar("benchmark.all_milestones", "All milestones active in benchmark", 1);
		m_cvarAllMilestones = Core::CVarSystem::get().findCVar("benchmark.all_milestones");
		Core::Profiler::plot("BenchmarkReady", 1);
	}

	void BenchmarkAllMilestones::updateMilestonesMid(Core::Scene& scene, float dt, const Core::Vector3& cameraPos)
	{
		(void)scene;
		DF_PROFILE_SCOPE("BenchmarkAllMilestones::updateMilestonesMid");

		// M5: Authoritative Networking, Security & Interpolation
		{
			m_bitWriter.clear();
			m_bitWriter.writeBits(0xAB, 8);
			m_bitWriter.writeFloat(dt);
			m_bitWriter.flushBits();

			Core::Network::NetBitReader reader(m_bitWriter.getBuffer().data(), m_bitWriter.getByteSize());
			(void)reader.readBits(8);
			(void)reader.readFloat();

			static const uint8_t plain[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
			Core::Network::PacketCipherAEAD::encrypt(m_sessionKeyObj, 1, nullptr, 0, plain, 16, m_cipherBuffer,
				m_cipherTag);

			static uint32_t s_seq = 1;
			if (m_replayWindow.checkSequence(s_seq))
			{
				m_replayWindow.updateWindow(s_seq++);
			}

			m_clockSync.addSample(1000.0, 1020.0, 1025.0, 1045.0);
			(void)m_clockSync.getEstimatedRTT();

			m_replicatedEntities[0].entityUuid = 1;
			m_replicatedEntities[0].position = cameraPos;
			m_snapshotBitWriter.clear();
			Core::Network::SnapshotDeltaCompressor::compressWorldSnapshot(m_snapshotBitWriter, m_replicatedEntities,
				nullptr);
			m_snapshotBitWriter.flushBits();

			(void)m_remoteInterpolator.getInterpolatedPosition(50.0 + static_cast<double>(dt) * 10.0, dt);
			(void)m_remoteInterpolator.getInterpolatedRotation(50.0 + static_cast<double>(dt) * 10.0);
			m_predictionEngine.updateVisualErrorDecay(dt, 15.0f);
		}

		// M6: Advanced Solvers (Suspension, Anti-Roll, Pacejka, Aerodynamics)
		{
			Physics::SpringDamperParams sp{};
			sp.linearStiffness = 25000.0f;
			sp.bumpDamping = 3500.0f;
			sp.reboundDamping = 4500.0f;
			(void)Physics::computeSpringDamperForce(sp, 0.45f, 0.05f);

			float lForce = 0.0f, rForce = 0.0f;
			Physics::computeAntiRollForces(0.18f, 0.12f, 8000.0f, lForce, rForce);

			Physics::TireSlipParams tireParams{};
			(void)Physics::computeCombinedTireForces(tireParams, 4000.0f, 0.08f, 0.02f, 1.0f);

			Physics::AerodynamicsParams aeroParams{};
			(void)Physics::computeAerodynamicWrench(aeroParams, Core::Vector3(0.0f, 0.0f, 20.0f),
				Core::Quaternion(0.0f, 0.0f, 0.0f, 1.0f));
		}

		// M7: Permutations, Bayer Dither & LOD Evaluation
		{
			(void)Core::Renderer::ShaderLibrary::canonicalizePermutationKey(
				static_cast<uint32_t>(Core::Renderer::ShaderPermutationFlags::AlphaCutout),
				Core::Renderer::ShaderPassStage::DepthPrepass);

			(void)Core::Renderer::SceneRenderer::computeBayerDither4x4(1, 1);

			const float dist = cameraPos.Length();
			(void)Core::Renderer::SceneRenderer::evaluateLodWithHysteresis(3, dist, 0, 0, 0.0f, 2.0f);

			Core::Math::BoundingBox box(Core::Vector3(0.0f, 0.0f, 0.0f), Core::Vector3(1.0f, 1.0f, 1.0f));
			Core::Math::Vector4 frustumPlanes[6]{};
			const Core::Matrix4x4 identMat{};
			(void)Core::Renderer::SceneRenderer::testInstanceVisibilityHiZ(box, identMat, frustumPlanes, identMat,
				nullptr, true);
		}

		// M8: CVar System Query & Profiler Plot
		{
			if (m_cvarAllMilestones)
			{
				(void)m_cvarAllMilestones->asInt();
			}
			DF_PROFILE_PLOT("CameraDistance", static_cast<int64_t>(cameraPos.Length()));
		}
	}
}
