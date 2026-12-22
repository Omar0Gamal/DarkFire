#pragma once

#include "Engine/Audio/AudioSystem.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/VFS/AssetPathResolver.h"

#include <unordered_map>
#include <unordered_set>
#include <cmath>
#include <filesystem>
#include <algorithm>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#if defined(_MSC_VER)
#pragma warning(push, 0)
#pragma warning(disable : 4100 4244 4245 4267 4310 4701 4706 4996 4189)
#endif

#include <miniaudio.h>

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace df::audio
{
	enum class SoundSourceType
	{
		Unknown,
		ProceduralOceanWaves,
		ProceduralWind,
		File
	};

	inline std::string_view busEnumToName(df::AudioBus bus) noexcept
	{
		switch (bus)
		{
			case df::AudioBus::Master:
				return "Master";
			case df::AudioBus::SFX:
				return "SFX";
			case df::AudioBus::Ambient:
				return "Ambient";
			case df::AudioBus::Engine:
				return "Engine";
			case df::AudioBus::Music:
				return "Music";
			default:
				return "SFX";
		}
	}

	struct ActiveSound
	{
		SoundSourceType type = SoundSourceType::Unknown;
		std::string clipPath;
		std::string busName;
		ma_sound sound{};
		ma_noise noise{};
		bool isNoiseInit = false;
		bool isSoundInit = false;
		bool isPlaying = false;
		float accumulatedTime = 0.0f;
		float currentVolume = 0.8f;
		float currentPitch = 1.0f;
		df::Vector3 prevPosition = df::Vector3(0.0f, 0.0f, 0.0f);
		bool hasPrevPos = false;
		uint32_t prevTeleportGen = 0;
		df::Vector3 currentVelocity = df::Vector3(0.0f, 0.0f, 0.0f);
	};

	struct AudioBusNode
	{
		std::string name;
		std::string parentName;
		ma_sound_group group{};
		bool isGroupInit = false;
		float volume = 1.0f;
		bool isMuted = false;
		bool isSolo = false;
	};

	struct AudioSystemImpl
	{
		static constexpr float kMaxAudioVelocity = 300.0f; // m/s, below speed of sound (343 m/s)

		ma_engine engine{};
		bool isInitialized = false;
		bool noDevice = false;
		float globalTime = 0.0f;

		std::unordered_map<std::string, AudioBusNode> buses;

		df::Vector3 prevListenerPos = df::Vector3(0.0f, 0.0f, 0.0f);
		bool hasPrevListenerPos = false;
		uint32_t prevListenerTeleportGen = 0;
		df::Vector3 currentListenerVelocity = df::Vector3(0.0f, 0.0f, 0.0f);

		std::unordered_map<uint64_t, std::unique_ptr<ActiveSound>> activeSounds;

		AudioSystemImpl();
		~AudioSystemImpl() = default;

		bool init();
		void shutdown();
		void update(df::Scene& scene, float deltaTime);
		void configureListenerHandedness();
		df::Vector3 toListenerSpace(const df::Vector3& worldPos) const;

		// Mix Bus management
		void initBusSoundGroup(AudioBusNode& node);
		bool registerBus(std::string_view busName, std::string_view parentBusName = "Master");
		void updateEffectiveBusGains();
		void setBusVolume(std::string_view busName, float volume);
		float getBusVolume(std::string_view busName) const;
		void setBusVolume(df::AudioBus bus, float volume);
		float getBusVolume(df::AudioBus bus) const;
		void setBusMuted(std::string_view busName, bool muted);
		bool isBusMuted(std::string_view busName) const;
		void setBusSolo(std::string_view busName, bool solo);
		bool isBusSolo(std::string_view busName) const;
		float getBusEffectiveVolume(std::string_view busName) const;
		bool saveBusConfiguration(const std::filesystem::path& path) const;
		bool loadBusConfiguration(const std::filesystem::path& path);

		// Voice manager
		void cleanupSound(ActiveSound& s);
		bool setupSound(ActiveSound& s, const df::AudioSourceComponent& comp);
		ma_sound_group* findBusGroup(const std::string& busName);
		bool initNoiseSound(ActiveSound& s, ma_noise_type noiseType, ma_int32 seed, double amplitude, ma_uint32 flags,
			ma_sound_group* parentGroup);
		void initFileSound(ActiveSound& s, const std::string& clipPath, ma_uint32 flags, ma_sound_group* parentGroup);
		void applySoundSettings(ActiveSound& s, const df::AudioSourceComponent& comp);

		// Spatializer & listener/source queries
		void updateListener(df::Scene& scene, float deltaTime);
		void updateSpatialSource(entt::entity handle, ActiveSound& active, df::AudioSourceComponent& comp,
			df::Scene& scene, float deltaTime);
		float getSourceVolume(entt::entity entity) const noexcept;
		float getSourcePitch(entt::entity entity) const noexcept;
		df::Vector3 getSourceVelocity(entt::entity entity) const noexcept;
		df::Vector3 getListenerVelocity() const noexcept;
	};
}
