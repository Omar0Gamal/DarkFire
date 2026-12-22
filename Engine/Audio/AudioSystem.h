#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include <memory>
#include <string_view>
#include <filesystem>

namespace df::audio
{
	struct AudioSystemImpl;

	class DF_API AudioSystem
	{
	public:
		AudioSystem();
		~AudioSystem();

		AudioSystem(const AudioSystem&) = delete;
		AudioSystem& operator=(const AudioSystem&) = delete;
		AudioSystem(AudioSystem&&) noexcept;
		AudioSystem& operator=(AudioSystem&&) noexcept;

		bool init();
		void shutdown();
		void update(df::Scene& scene, float deltaTime);
		bool isInitialized() const noexcept;

		void setBusVolume(df::AudioBus bus, float volume);
		float getBusVolume(df::AudioBus bus) const;

		// Data-driven mix buses
		bool registerBus(std::string_view busName, std::string_view parentBusName = "Master");
		void setBusVolume(std::string_view busName, float volume);
		float getBusVolume(std::string_view busName) const;
		void setBusMuted(std::string_view busName, bool muted);
		bool isBusMuted(std::string_view busName) const;
		void setBusSolo(std::string_view busName, bool solo);
		bool isBusSolo(std::string_view busName) const;
		[[nodiscard]] float getBusEffectiveVolume(std::string_view busName) const;

		// JSON Persistence for bus hierarchy
		bool saveBusConfiguration(const std::filesystem::path& path) const;
		bool loadBusConfiguration(const std::filesystem::path& path);

		// Velocity & smoothed parameter queries for telemetry
		[[nodiscard]] float getSourceVolume(entt::entity entity) const noexcept;
		[[nodiscard]] float getSourcePitch(entt::entity entity) const noexcept;
		[[nodiscard]] df::Vector3 getSourceVelocity(entt::entity entity) const noexcept;
		[[nodiscard]] df::Vector3 getListenerVelocity() const noexcept;
		// A world position in listener 0's space as miniaudio pans it: +X is the right ear, -Z is straight ahead.
		[[nodiscard]] df::Vector3 toListenerSpace(const df::Vector3& worldPos) const;

		static AudioSystem& get();

	private:
		std::unique_ptr<AudioSystemImpl> m_impl;
	};
}

namespace df
{
	using df::audio::AudioSystem;
}
