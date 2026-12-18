#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#if defined(_MSC_VER)
#pragma warning(push, 0)
#pragma warning(disable : 4100 4244 4245 4267 4310 4701 4706 4996 4189)
#endif

#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>

#if defined(_MSC_VER)
#pragma warning(pop)
#if defined(CLSCTX_ALL)
#undef CLSCTX_ALL
#endif
#endif

#include "Engine/Audio/AudioSystemInternal.h"
#include "Engine/Core/VFS/AssetPathResolver.h"
#include <filesystem>

namespace df::audio
{
	void AudioSystemImpl::cleanupSound(ActiveSound& s)
	{
		if (s.isSoundInit)
		{
			ma_sound_uninit(&s.sound);
			s.isSoundInit = false;
		}
		if (s.isNoiseInit)
		{
			ma_noise_uninit(&s.noise, nullptr);
			s.isNoiseInit = false;
		}
		s.isPlaying = false;
		s.hasPrevPos = false;
		s.prevTeleportGen = 0;
		s.currentVelocity = df::Vector3(0.0f, 0.0f, 0.0f);
	}

	bool AudioSystemImpl::setupSound(ActiveSound& s, const df::AudioSourceComponent& comp)
	{
		cleanupSound(s);
		s.clipPath = comp.clipPath;
		s.accumulatedTime = 0.0f;
		s.currentVolume = comp.volume;
		s.currentPitch = comp.pitch;

		ma_uint32 flags = 0;
		if (!comp.spatialize3D)
		{
			flags |= MA_SOUND_FLAG_NO_SPATIALIZATION;
		}

		const std::string targetBusName =
			!comp.customBusName.empty() ? comp.customBusName : std::string(busEnumToName(comp.bus));
		ma_sound_group* parentGroup = findBusGroup(targetBusName);
		s.busName = targetBusName;

		if (comp.clipPath == "builtin:ocean_waves")
		{
			s.type = SoundSourceType::ProceduralOceanWaves;
			if (!initNoiseSound(s, ma_noise_type_pink, 1337, 0.4, flags, parentGroup)) return false;
		}
		else if (comp.clipPath == "builtin:wind")
		{
			s.type = SoundSourceType::ProceduralWind;
			if (!initNoiseSound(s, ma_noise_type_brownian, 4242, 0.3, flags, parentGroup)) return false;
		}
		else
		{
			s.type = SoundSourceType::File;
			initFileSound(s, comp.clipPath, flags, parentGroup);
		}

		if (!s.isSoundInit) return false;
		applySoundSettings(s, comp);
		return true;
	}

	// The named bus's group, else the master bus's, else none.
	ma_sound_group* AudioSystemImpl::findBusGroup(const std::string& busName)
	{
		auto bIt = buses.find(busName);
		if (bIt != buses.end() && bIt->second.isGroupInit)
		{
			return &bIt->second.group;
		}
		auto mIt = buses.find("Master");
		if (mIt != buses.end() && mIt->second.isGroupInit)
		{
			return &mIt->second.group;
		}
		return nullptr;
	}

	bool AudioSystemImpl::initNoiseSound(ActiveSound& s, ma_noise_type noiseType, ma_int32 seed, double amplitude,
		ma_uint32 flags, ma_sound_group* parentGroup)
	{
		ma_noise_config nCfg = ma_noise_config_init(ma_format_f32, 2, noiseType, seed, amplitude);
		if (ma_noise_init(&nCfg, nullptr, &s.noise) != MA_SUCCESS)
		{
			return false;
		}
		s.isNoiseInit = true;

		if (ma_sound_init_from_data_source(&engine, reinterpret_cast<ma_data_source*>(&s.noise.ds), flags, parentGroup,
				&s.sound) != MA_SUCCESS)
		{
			cleanupSound(s);
			return false;
		}
		s.isSoundInit = true;
		return true;
	}

	// Streams the clip from disk; a clip that fails to load plays pink noise instead so the source stays audible.
	void AudioSystemImpl::initFileSound(ActiveSound& s, const std::string& clipPath, ma_uint32 flags,
		ma_sound_group* parentGroup)
	{
		std::string resolvedPath = clipPath;
		if (!std::filesystem::exists(resolvedPath))
		{
			auto res = df::AssetPathResolver::resolve(clipPath);
			if (res.has_value() && !res->physicalPath.empty() && std::filesystem::exists(res->physicalPath))
			{
				resolvedPath = res->physicalPath.string();
			}
		}

		ma_result sRes = ma_sound_init_from_file(&engine, resolvedPath.c_str(), flags, parentGroup, nullptr, &s.sound);
		if (sRes != MA_SUCCESS)
		{
			// Fallback to procedural pink noise
			ma_noise_config nCfg = ma_noise_config_init(ma_format_f32, 2, ma_noise_type_pink, 0, 0.3);
			if (ma_noise_init(&nCfg, nullptr, &s.noise) == MA_SUCCESS)
			{
				s.isNoiseInit = true;
				if (ma_sound_init_from_data_source(&engine, reinterpret_cast<ma_data_source*>(&s.noise.ds), flags,
						parentGroup, &s.sound) == MA_SUCCESS)
				{
					s.isSoundInit = true;
				}
			}
		}
		else
		{
			s.isSoundInit = true;
		}
	}

	void AudioSystemImpl::applySoundSettings(ActiveSound& s, const df::AudioSourceComponent& comp)
	{
		ma_sound_set_looping(&s.sound, comp.loop ? MA_TRUE : MA_FALSE);
		ma_sound_set_volume(&s.sound, comp.volume);
		ma_sound_set_pitch(&s.sound, comp.pitch);
		ma_sound_set_doppler_factor(&s.sound, comp.dopplerFactor);

		if (comp.spatialize3D)
		{
			ma_sound_set_spatialization_enabled(&s.sound, MA_TRUE);
			ma_sound_set_min_distance(&s.sound, comp.minDistance);
			ma_sound_set_max_distance(&s.sound, comp.maxDistance);
			ma_sound_set_attenuation_model(&s.sound, ma_attenuation_model_inverse);
		}
		else
		{
			ma_sound_set_spatialization_enabled(&s.sound, MA_FALSE);
		}

		if (comp.playOnStart)
		{
			ma_sound_start(&s.sound);
			s.isPlaying = true;
		}
	}
}
