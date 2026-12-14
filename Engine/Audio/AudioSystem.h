#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include <memory>
#include <string_view>
#include <filesystem>

namespace Audio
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
		void update(Core::Scene& scene, float deltaTime);
		bool isInitialized() const noexcept;

		void setBusVolume(Core::AudioBus bus, float volume);
		float getBusVolume(Core::AudioBus bus) const;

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
		[[nodiscard]] Core::Vector3 getSourceVelocity(entt::entity entity) const noexcept;
		[[nodiscard]] Core::Vector3 getListenerVelocity() const noexcept;

		static AudioSystem& Get();

	private:
		std::unique_ptr<AudioSystemImpl> m_impl;
	};
}

namespace Core
{
	using Audio::AudioSystem;
}
