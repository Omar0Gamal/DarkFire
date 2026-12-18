#pragma once

#include "Engine/Core/Defines.h"
#include <string>
#include <vector>
#include <memory>
#include <cstdint>

namespace df
{
	// ==========================================
	// Scripting Component
	// ==========================================

	class ScriptableEntityBase;

	struct DF_API ScriptInstance
	{
		std::string scriptName;
		std::shared_ptr<ScriptableEntityBase> instance = nullptr;
		bool isEnabled = true;
		bool isStarted = false;
		std::string serializedFieldsJson = "{}";
	};

	struct DF_API MissingScriptData
	{
		std::string scriptName;
		std::string rawJson;
	};

	struct DF_API ScriptsComponent
	{
		std::vector<ScriptInstance> scripts;
		std::vector<MissingScriptData> missingScripts;

		ScriptsComponent() = default;

		template<typename T>
		T* getScript()
		{
			for (auto& s : scripts)
			{
				if (s.instance)
				{
					if (auto casted = dynamic_cast<T*>(s.instance.get()))
					{
						return casted;
					}
				}
			}
			return nullptr;
		}

		void addScript(const std::string& name, std::shared_ptr<ScriptableEntityBase> inst = nullptr)
		{
			scripts.push_back(ScriptInstance{name, std::move(inst), true, false});
		}
	};

	// ==========================================
	// Audio & HUD Telemetry Components (Phase 8)
	// ==========================================

	enum class AudioBus : uint8_t
	{
		Master = 0,
		SFX,
		Ambient,
		Engine,
		Music,
		Count
	};

	struct DF_API AudioSourceComponent
	{
		std::string clipPath =
			"builtin:ocean_waves"; // "builtin:ocean_waves", "builtin:wind", or file path (.wav/.mp3/.flac)
		float volume = 0.8f;
		float pitch = 1.0f;
		bool loop = true;
		bool spatialize3D = true;
		float minDistance = 2.0f;
		float maxDistance = 80.0f;
		bool playOnStart = true;
		AudioBus bus = AudioBus::SFX;
		std::string customBusName; // If non-empty, routes to that named bus; otherwise falls back to bus enum
		float dopplerFactor = 1.0f;

		// Parameter smoothing API
		float targetVolume = 0.8f;
		float volumeSlewRateHz = 10.0f;
		float targetPitch = 1.0f;
		float pitchSlewRateHz = 10.0f;

		AudioSourceComponent& setVolumeSmooth(float target, float slewRate = 10.0f) noexcept
		{
			targetVolume = target;
			volumeSlewRateHz = slewRate;
			return *this;
		}

		AudioSourceComponent& setPitchSmooth(float target, float slewRate = 10.0f) noexcept
		{
			targetPitch = target;
			pitchSlewRateHz = slewRate;
			return *this;
		}
	};

	struct DF_API AudioListenerComponent
	{
		bool active = true;
		float masterVolume = 1.0f;
	};

	struct DF_API HUDTelemetryComponent
	{
		bool showOverlay = true;
		bool showHotkeys = true;
		std::string customBannerText = "DarkFire Engine 2.0 - Graphics Benchmark";
	};
}
