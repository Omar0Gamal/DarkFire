#include "Engine/Audio/AudioSystemInternal.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include <algorithm>
#include <cmath>

namespace Audio
{
	void AudioSystemImpl::updateListener(Core::Scene& scene, float deltaTime)
	{
		bool foundListener = false;
		auto listenerView = scene.view<Core::AudioListenerComponent, Core::TransformComponent>();
		for (auto e : listenerView)
		{
			const auto& lComp = listenerView.get<Core::AudioListenerComponent>(e);
			if (!lComp.active) continue;

			const auto& tc = listenerView.get<Core::TransformComponent>(e);
			Core::Vector3 pos = tc.position;
			Core::Vector3 fwd = tc.getForward();

			Core::Vector3 listenerVel(0.0f, 0.0f, 0.0f);
			if (!hasPrevListenerPos || tc.teleportGeneration != prevListenerTeleportGen)
			{
				listenerVel = Core::Vector3(0.0f, 0.0f, 0.0f);
				prevListenerPos = pos;
				prevListenerTeleportGen = tc.teleportGeneration;
				hasPrevListenerPos = true;
			}
			else if (deltaTime > 0.0001f)
			{
				listenerVel = (pos - prevListenerPos) / deltaTime;
				float speed = listenerVel.Length();
				if (speed > kMaxAudioVelocity && speed > 0.0001f)
				{
					listenerVel = listenerVel * (kMaxAudioVelocity / speed);
				}
				prevListenerPos = pos;
			}
			currentListenerVelocity = listenerVel;

			ma_engine_listener_set_position(&engine, 0, pos.x, pos.y, pos.z);
			ma_engine_listener_set_direction(&engine, 0, fwd.x, fwd.y, fwd.z);
			ma_engine_listener_set_velocity(&engine, 0, listenerVel.x, listenerVel.y, listenerVel.z);
			ma_engine_listener_set_world_up(&engine, 0, 0.0f, 1.0f, 0.0f);
			ma_engine_listener_set_enabled(&engine, 0, MA_TRUE);
			ma_engine_set_volume(&engine, lComp.masterVolume);

			foundListener = true;
			break;
		}

		if (!foundListener)
		{
			auto camView = scene.view<Core::CameraComponent, Core::TransformComponent>();
			for (auto e : camView)
			{
				const auto& cam = camView.get<Core::CameraComponent>(e);
				if (cam.isPrimary || !foundListener)
				{
					const auto& tc = camView.get<Core::TransformComponent>(e);
					Core::Vector3 pos = tc.position;
					Core::Vector3 fwd = tc.getForward();

					Core::Vector3 listenerVel(0.0f, 0.0f, 0.0f);
					if (!hasPrevListenerPos || tc.teleportGeneration != prevListenerTeleportGen)
					{
						listenerVel = Core::Vector3(0.0f, 0.0f, 0.0f);
						prevListenerPos = pos;
						prevListenerTeleportGen = tc.teleportGeneration;
						hasPrevListenerPos = true;
					}
					else if (deltaTime > 0.0001f)
					{
						listenerVel = (pos - prevListenerPos) / deltaTime;
						float speed = listenerVel.Length();
						if (speed > kMaxAudioVelocity && speed > 0.0001f)
						{
							listenerVel = listenerVel * (kMaxAudioVelocity / speed);
						}
						prevListenerPos = pos;
					}
					currentListenerVelocity = listenerVel;

					ma_engine_listener_set_position(&engine, 0, pos.x, pos.y, pos.z);
					ma_engine_listener_set_direction(&engine, 0, fwd.x, fwd.y, fwd.z);
					ma_engine_listener_set_velocity(&engine, 0, listenerVel.x, listenerVel.y, listenerVel.z);
					ma_engine_listener_set_world_up(&engine, 0, 0.0f, 1.0f, 0.0f);
					ma_engine_listener_set_enabled(&engine, 0, MA_TRUE);

					foundListener = true;
					if (cam.isPrimary) break;
				}
			}
		}
	}

	void AudioSystemImpl::updateSpatialSource(entt::entity handle, ActiveSound& active,
		Core::AudioSourceComponent& comp, Core::Scene& scene, float deltaTime)
	{
		active.accumulatedTime += deltaTime;

		// Spatial 3D positioning & velocity tracking
		if (scene.getRegistry().all_of<Core::TransformComponent>(handle))
		{
			const auto& tc = scene.getRegistry().get<Core::TransformComponent>(handle);
			ma_sound_set_position(&active.sound, tc.position.x, tc.position.y, tc.position.z);

			Core::Vector3 srcVel(0.0f, 0.0f, 0.0f);
			if (!active.hasPrevPos || tc.teleportGeneration != active.prevTeleportGen)
			{
				srcVel = Core::Vector3(0.0f, 0.0f, 0.0f);
				active.prevPosition = tc.position;
				active.prevTeleportGen = tc.teleportGeneration;
				active.hasPrevPos = true;
			}
			else if (const auto* rbState = scene.getRegistry().try_get<Core::RigidbodyRuntimeState>(handle))
			{
				srcVel = rbState->linearVelocity;
				active.prevPosition = tc.position;
			}
			else if (deltaTime > 0.0001f)
			{
				srcVel = (tc.position - active.prevPosition) / deltaTime;
				active.prevPosition = tc.position;
			}

			float speed = srcVel.Length();
			if (speed > kMaxAudioVelocity && speed > 0.0001f)
			{
				srcVel = srcVel * (kMaxAudioVelocity / speed);
			}
			active.currentVelocity = srcVel;

			ma_sound_set_velocity(&active.sound, srcVel.x, srcVel.y, srcVel.z);
			ma_sound_set_doppler_factor(&active.sound, comp.dopplerFactor);
		}

		if (comp.spatialize3D)
		{
			ma_sound_set_spatialization_enabled(&active.sound, MA_TRUE);
			ma_sound_set_min_distance(&active.sound, comp.minDistance);
			ma_sound_set_max_distance(&active.sound, comp.maxDistance);
		}
		else
		{
			ma_sound_set_spatialization_enabled(&active.sound, MA_FALSE);
		}

		// Parameter smoothing (exponential slew rate)
		float vAlpha = (comp.volumeSlewRateHz > 0.0f && deltaTime > 0.0f)
						   ? (1.0f - std::exp(-deltaTime * comp.volumeSlewRateHz))
						   : 1.0f;
		active.currentVolume += (comp.targetVolume - active.currentVolume) * std::clamp(vAlpha, 0.0f, 1.0f);
		if (!std::isfinite(active.currentVolume))
		{
			active.currentVolume = comp.targetVolume;
		}
		active.currentVolume = std::clamp(active.currentVolume, 0.0f, 10.0f);
		comp.volume = active.currentVolume;

		float pAlpha = (comp.pitchSlewRateHz > 0.0f && deltaTime > 0.0f)
						   ? (1.0f - std::exp(-deltaTime * comp.pitchSlewRateHz))
						   : 1.0f;
		active.currentPitch += (comp.targetPitch - active.currentPitch) * std::clamp(pAlpha, 0.0f, 1.0f);
		if (!std::isfinite(active.currentPitch))
		{
			active.currentPitch = comp.targetPitch;
		}
		active.currentPitch = std::clamp(active.currentPitch, 0.01f, 10.0f);
		comp.pitch = active.currentPitch;

		// Dynamic volume modulation for procedural wave swells & wind gusts
		float modVolume = active.currentVolume;
		if (active.type == SoundSourceType::ProceduralOceanWaves)
		{
			float swell = 0.6f + 0.4f * std::sin(active.accumulatedTime * 0.8f);
			modVolume *= swell;
		}
		else if (active.type == SoundSourceType::ProceduralWind)
		{
			float gust =
				0.75f + 0.25f * std::sin(active.accumulatedTime * 1.3f) * std::cos(active.accumulatedTime * 0.5f);
			modVolume *= gust;
		}

		ma_sound_set_volume(&active.sound, modVolume);
		ma_sound_set_pitch(&active.sound, active.currentPitch);
		ma_sound_set_looping(&active.sound, comp.loop ? MA_TRUE : MA_FALSE);

		if (comp.playOnStart && !active.isPlaying)
		{
			ma_sound_start(&active.sound);
			active.isPlaying = true;
		}
	}

	float AudioSystemImpl::getSourceVolume(entt::entity entity) const noexcept
	{
		uint64_t entId = static_cast<uint64_t>(entity);
		auto it = activeSounds.find(entId);
		if (it != activeSounds.end())
		{
			return it->second->currentVolume;
		}
		return 0.0f;
	}

	float AudioSystemImpl::getSourcePitch(entt::entity entity) const noexcept
	{
		uint64_t entId = static_cast<uint64_t>(entity);
		auto it = activeSounds.find(entId);
		if (it != activeSounds.end())
		{
			return it->second->currentPitch;
		}
		return 1.0f;
	}

	Core::Vector3 AudioSystemImpl::getSourceVelocity(entt::entity entity) const noexcept
	{
		uint64_t entId = static_cast<uint64_t>(entity);
		auto it = activeSounds.find(entId);
		if (it != activeSounds.end())
		{
			return it->second->currentVelocity;
		}
		return Core::Vector3(0.0f, 0.0f, 0.0f);
	}

	Core::Vector3 AudioSystemImpl::getListenerVelocity() const noexcept
	{
		return currentListenerVelocity;
	}
}
