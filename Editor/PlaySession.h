#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Scene/Scene.h"
#include <memory>
#include <functional>
#include <vector>
#include <filesystem>
#include <random>
#include <cstdint>
#include <algorithm>
#include <cmath>

namespace df::editor
{
	enum class EditorMode
	{
		Edit = 0,
		Play,
		Simulate,
		ProjectManager
	};

	enum class PlayState
	{
		Stopped = 0,
		Playing,
		Paused
	};

	enum class PIEMode : uint8_t
	{
		SinglePlayer = 0,
		ServerAnd1Client,
		ServerAnd2Clients
	};

	struct NetworkImpairmentConfig
	{
		uint32_t seed = 1337;
		float latencyMs = 0.0f;
		float jitterMs = 0.0f;
		float packetLossPercent = 0.0f;
		float duplicationPercent = 0.0f;
		float reorderPercent = 0.0f;
		uint32_t bandwidthLimitBytesPerSec = 0;
	};

	class NetworkImpairmentSimulator
	{
	public:
		NetworkImpairmentSimulator() { configure(NetworkImpairmentConfig{}); }

		explicit NetworkImpairmentSimulator(const NetworkImpairmentConfig& cfg) { configure(cfg); }

		void configure(const NetworkImpairmentConfig& cfg)
		{
			m_config = cfg;
			m_rng.seed(m_config.seed);
			m_inFlightPackets.clear();
			m_sequenceCounter = 0;
			m_nextBandwidthAvailableTimeMs = 0.0;
		}

		const NetworkImpairmentConfig& getConfig() const noexcept { return m_config; }

		void sendPacket(const std::vector<uint8_t>& payload, double currentTimeMs)
		{
			std::uniform_real_distribution<float> dist100(0.0f, 100.0f);

			// 1. Packet Loss check
			if (m_config.packetLossPercent > 0.0f)
			{
				if (m_config.packetLossPercent >= 100.0f || dist100(m_rng) < m_config.packetLossPercent)
				{
					return; // Dropped
				}
			}

			// 2. Latency & Jitter calculation
			double delayMs = static_cast<double>(m_config.latencyMs);
			if (m_config.jitterMs > 0.0f)
			{
				std::uniform_real_distribution<float> jitterDist(-m_config.jitterMs, m_config.jitterMs);
				delayMs += static_cast<double>(jitterDist(m_rng));
				if (delayMs < 0.0)
				{
					delayMs = 0.0;
				}
			}

			// 3. Bandwidth throttling serialization delay
			double sendStartTime = currentTimeMs;
			if (m_config.bandwidthLimitBytesPerSec > 0 && !payload.empty())
			{
				double txDurationMs =
					(static_cast<double>(payload.size()) / static_cast<double>(m_config.bandwidthLimitBytesPerSec)) *
					1000.0;
				sendStartTime = std::max(currentTimeMs, m_nextBandwidthAvailableTimeMs);
				m_nextBandwidthAvailableTimeMs = sendStartTime + txDurationMs;
			}

			double deliveryTime = sendStartTime + delayMs;

			// 4. Reorder check
			if (m_config.reorderPercent > 0.0f && dist100(m_rng) < m_config.reorderPercent)
			{
				double reorderDelay =
					(m_config.latencyMs > 0.0f) ? (static_cast<double>(m_config.latencyMs) * 0.75 + 10.0) : 25.0;
				deliveryTime += reorderDelay;
			}

			// 5. Duplication check
			bool duplicate = false;
			if (m_config.duplicationPercent > 0.0f && dist100(m_rng) < m_config.duplicationPercent)
			{
				duplicate = true;
			}

			m_inFlightPackets.push_back(InFlightPacket{payload, deliveryTime, ++m_sequenceCounter});

			if (duplicate)
			{
				m_inFlightPackets.push_back(InFlightPacket{payload, deliveryTime + 1.0, ++m_sequenceCounter});
			}
		}

		std::vector<std::vector<uint8_t>> receiveReadyPackets(double currentTimeMs)
		{
			std::vector<InFlightPacket> ready;
			std::vector<InFlightPacket> remaining;

			for (auto& pkt : m_inFlightPackets)
			{
				if (pkt.deliveryTimeMs <= currentTimeMs)
				{
					ready.push_back(std::move(pkt));
				}
				else
				{
					remaining.push_back(std::move(pkt));
				}
			}

			m_inFlightPackets = std::move(remaining);

			std::sort(ready.begin(), ready.end(),
				[](const InFlightPacket& a, const InFlightPacket& b)
				{
					if (a.deliveryTimeMs != b.deliveryTimeMs) return a.deliveryTimeMs < b.deliveryTimeMs;
					return a.sequenceNumber < b.sequenceNumber;
				});

			std::vector<std::vector<uint8_t>> result;
			result.reserve(ready.size());
			for (auto& pkt : ready)
			{
				result.push_back(std::move(pkt.payload));
			}
			return result;
		}

		void reset() { configure(m_config); }

	private:
		struct InFlightPacket
		{
			std::vector<uint8_t> payload;
			double deliveryTimeMs = 0.0;
			uint64_t sequenceNumber = 0;
		};

		NetworkImpairmentConfig m_config;
		std::mt19937 m_rng;
		std::vector<InFlightPacket> m_inFlightPackets;
		uint64_t m_sequenceCounter = 0;
		double m_nextBandwidthAvailableTimeMs = 0.0;
	};

	class PlaySession
	{
	public:
		PlaySession();
		~PlaySession();

		EditorMode getEditorMode() const noexcept { return m_editorMode; }
		PlayState getPlayState() const noexcept { return m_playState; }
		bool isPlaying() const noexcept { return m_playState == PlayState::Playing; }
		bool isPaused() const noexcept { return m_playState == PlayState::Paused; }
		bool isStopped() const noexcept { return m_playState == PlayState::Stopped; }

		void setMode(EditorMode mode) noexcept { m_editorMode = mode; }

		// State transitions
		void onPlay(std::shared_ptr<df::Scene>& activeScene, std::function<void()> onSceneChanged);
		void onPause(std::function<void()> onStateChanged = nullptr);
		void onStep(std::shared_ptr<df::Scene>& activeScene);
		void onSimulate(std::shared_ptr<df::Scene>& activeScene, std::function<void()> onSceneChanged);
		void onStop(std::shared_ptr<df::Scene>& activeScene, std::function<void()> onSceneChanged);

		// Multi-Instance PIE Launcher (Milestone 8.3 & 8.5)
		void launchMultiInstance(const std::filesystem::path& projectPath, PIEMode mode);
		void stopMultiInstances();
		bool hasRunningInstances() const;
		const std::vector<std::filesystem::path>& getInstanceUserDirs() const noexcept { return m_instanceUserDirs; }

		static std::vector<std::string> buildInstanceLaunchArgs(const std::filesystem::path& projectPath, PIEMode mode,
			std::vector<std::filesystem::path>& outUserDirs);

		// Network impairment simulation
		NetworkImpairmentSimulator& getNetworkSimulator() noexcept { return m_networkSimulator; }
		const NetworkImpairmentSimulator& getNetworkSimulator() const noexcept { return m_networkSimulator; }

		// Simulation ticks
		void onFixedUpdate(std::shared_ptr<df::Scene>& activeScene, float fixedDeltaTime);
		void onUpdate(std::shared_ptr<df::Scene>& activeScene, float deltaTime);

		// The authored scene saved while Play/Simulate runs on a copy (null in Edit mode).
		df::Scene* getEditScene() const noexcept { return m_editScene.get(); }

	private:
		EditorMode m_editorMode = EditorMode::Edit;
		PlayState m_playState = PlayState::Stopped;
		std::shared_ptr<df::Scene> m_editScene;

		std::vector<void*> m_spawnedProcessHandles;
		void* m_jobObjectHandle = nullptr;
		std::vector<std::filesystem::path> m_instanceUserDirs;
		NetworkImpairmentSimulator m_networkSimulator;
	};

	inline std::vector<std::string> PlaySession::buildInstanceLaunchArgs(const std::filesystem::path& projectPath,
		PIEMode mode, std::vector<std::filesystem::path>& outUserDirs)
	{
		outUserDirs.clear();
		std::vector<std::string> launchArgs;

		if (mode == PIEMode::SinglePlayer)
		{
			return launchArgs;
		}

		int instanceCount = (mode == PIEMode::ServerAnd1Client) ? 2 : ((mode == PIEMode::ServerAnd2Clients) ? 3 : 0);
		if (instanceCount == 0) return launchArgs;

		std::filesystem::path baseDir;
		if (projectPath.has_parent_path() && !projectPath.parent_path().empty())
		{
			baseDir = projectPath.parent_path() / "Saved" / "PIE";
		}
		else
		{
			baseDir = "Saved/PIE";
		}

		launchArgs.reserve(instanceCount);
		outUserDirs.reserve(instanceCount);

		for (int i = 0; i < instanceCount; ++i)
		{
			std::filesystem::path userDir = baseDir / ("Instance_" + std::to_string(i));
			outUserDirs.push_back(userDir);

			std::string args = "--project \"" + projectPath.string() + "\"";
			if (i == 0)
			{
				args += " --server";
			}
			args += " --instance-id " + std::to_string(i);
			args += " --user-dir \"" + userDir.string() + "\"";

			launchArgs.push_back(args);
		}

		return launchArgs;
	}
}

namespace df
{
	using df::editor::NetworkImpairmentConfig;
	using df::editor::NetworkImpairmentSimulator;
}
