#include "Engine/Audio/AudioSystemInternal.h"
#include <algorithm>
#include <vector>

namespace df::audio
{
	AudioSystemImpl::AudioSystemImpl()
	{
		registerBus("Master", "");
		registerBus("SFX", "Master");
		registerBus("Ambient", "Master");
		registerBus("Engine", "Master");
		registerBus("Music", "Master");
	}

	bool AudioSystemImpl::init()
	{
		if (isInitialized) return true;

		// 1. Try standard playback hardware device
		ma_result result = ma_engine_init(nullptr, &engine);
		if (result == MA_SUCCESS)
		{
			isInitialized = true;
			noDevice = false;
			df::Log::get().info("Audio", "AudioSystem initialized with hardware playback device.");
		}
		else
		{
			// 2. Headless / CI fallback: initialize with noDevice = true
			ma_engine_config config = ma_engine_config_init();
			config.noDevice = MA_TRUE;
			config.channels = 2;
			config.sampleRate = 48000;
			result = ma_engine_init(&config, &engine);
			if (result == MA_SUCCESS)
			{
				isInitialized = true;
				noDevice = true;
				df::Log::get().info("Audio", "AudioSystem initialized with no-device fallback (headless/CI).");
			}
			else
			{
				df::Log::get().warn("Audio", "Failed to initialize miniaudio engine: code = {}",
					static_cast<int>(result));
				isInitialized = false;
				return false;
			}
		}

		// ma_engine_init (re)initializes the listeners, so the handedness must be set after it.
		configureListenerHandedness();

		registerBus("Master", "");
		registerBus("SFX", "Master");
		registerBus("Ambient", "Master");
		registerBus("Engine", "Master");
		registerBus("Music", "Master");

		for (auto& [bName, bNode] : buses)
		{
			initBusSoundGroup(bNode);
		}

		hasPrevListenerPos = false;
		prevListenerTeleportGen = 0;
		currentListenerVelocity = df::Vector3(0.0f, 0.0f, 0.0f);
		return true;
	}

	void AudioSystemImpl::shutdown()
	{
		if (!isInitialized) return;

		for (auto& [id, s] : activeSounds)
		{
			cleanupSound(*s);
		}
		activeSounds.clear();

		auto getDepth = [this](const std::string& name) -> int
		{
			int d = 0;
			std::string curr = name;
			while (!curr.empty())
			{
				auto it = buses.find(curr);
				if (it == buses.end() || it->second.parentName.empty())
				{
					break;
				}
				curr = it->second.parentName;
				++d;
			}
			return d;
		};

		std::vector<std::pair<int, AudioBusNode*>> sortedBuses;
		for (auto& [name, node] : buses)
		{
			if (node.isGroupInit)
			{
				sortedBuses.emplace_back(getDepth(name), &node);
			}
		}
		std::sort(sortedBuses.begin(), sortedBuses.end(),
			[](const auto& a, const auto& b) { return a.first > b.first; });

		for (auto& [depth, node] : sortedBuses)
		{
			ma_sound_group_uninit(&node->group);
			node->isGroupInit = false;
		}

		ma_engine_uninit(&engine);
		isInitialized = false;
		hasPrevListenerPos = false;
		prevListenerTeleportGen = 0;
		currentListenerVelocity = df::Vector3(0.0f, 0.0f, 0.0f);
		df::Log::get().info("Audio", "AudioSystem shut down cleanly.");
	}

	void AudioSystemImpl::update(df::Scene& scene, float deltaTime)
	{
		if (!isInitialized) return;

		globalTime += deltaTime;

		// 1. Update Listener
		updateListener(scene, deltaTime);

		// 2. Update Audio Sources
		std::unordered_set<uint64_t> currentEntities;
		auto sourceView = scene.view<df::AudioSourceComponent>();
		for (auto handle : sourceView)
		{
			uint64_t entId = static_cast<uint64_t>(handle);
			currentEntities.insert(entId);

			auto& comp = sourceView.get<df::AudioSourceComponent>(handle);
			std::string desiredBus =
				!comp.customBusName.empty() ? comp.customBusName : std::string(busEnumToName(comp.bus));
			auto it = activeSounds.find(entId);
			if (it == activeSounds.end())
			{
				auto newSound = std::make_unique<ActiveSound>();
				if (setupSound(*newSound, comp))
				{
					activeSounds[entId] = std::move(newSound);
				}
			}
			else
			{
				auto& active = *it->second;
				if (active.clipPath != comp.clipPath || active.busName != desiredBus)
				{
					setupSound(active, comp);
				}
			}

			it = activeSounds.find(entId);
			if (it != activeSounds.end() && it->second->isSoundInit)
			{
				updateSpatialSource(handle, *it->second, comp, scene, deltaTime);
			}
		}

		// Clean up removed audio source entities
		for (auto it = activeSounds.begin(); it != activeSounds.end();)
		{
			if (currentEntities.find(it->first) == currentEntities.end())
			{
				cleanupSound(*it->second);
				it = activeSounds.erase(it);
			}
			else
			{
				++it;
			}
		}
	}

	// -------------------------------------------------------------------------
	// AudioSystem Public API
	// -------------------------------------------------------------------------
	AudioSystem::AudioSystem()
		: m_impl(std::make_unique<AudioSystemImpl>())
	{
	}

	AudioSystem::~AudioSystem() = default;
	AudioSystem::AudioSystem(AudioSystem&&) noexcept = default;
	AudioSystem& AudioSystem::operator=(AudioSystem&&) noexcept = default;

	bool AudioSystem::init()
	{
		return m_impl->init();
	}

	void AudioSystem::shutdown()
	{
		m_impl->shutdown();
	}

	void AudioSystem::update(df::Scene& scene, float deltaTime)
	{
		m_impl->update(scene, deltaTime);
	}

	bool AudioSystem::isInitialized() const noexcept
	{
		return m_impl->isInitialized;
	}

	void AudioSystem::setBusVolume(df::AudioBus bus, float volume)
	{
		m_impl->setBusVolume(bus, volume);
	}

	float AudioSystem::getBusVolume(df::AudioBus bus) const
	{
		return m_impl->getBusVolume(bus);
	}

	bool AudioSystem::registerBus(std::string_view busName, std::string_view parentBusName)
	{
		return m_impl->registerBus(busName, parentBusName);
	}

	void AudioSystem::setBusVolume(std::string_view busName, float volume)
	{
		m_impl->setBusVolume(busName, volume);
	}

	float AudioSystem::getBusVolume(std::string_view busName) const
	{
		return m_impl->getBusVolume(busName);
	}

	void AudioSystem::setBusMuted(std::string_view busName, bool muted)
	{
		m_impl->setBusMuted(busName, muted);
	}

	bool AudioSystem::isBusMuted(std::string_view busName) const
	{
		return m_impl->isBusMuted(busName);
	}

	df::Vector3 AudioSystem::getSourceVelocity(entt::entity entity) const noexcept
	{
		return m_impl->getSourceVelocity(entity);
	}

	df::Vector3 AudioSystem::getListenerVelocity() const noexcept
	{
		return m_impl->getListenerVelocity();
	}

	void AudioSystem::setBusSolo(std::string_view busName, bool solo)
	{
		m_impl->setBusSolo(busName, solo);
	}

	bool AudioSystem::isBusSolo(std::string_view busName) const
	{
		return m_impl->isBusSolo(busName);
	}

	float AudioSystem::getBusEffectiveVolume(std::string_view busName) const
	{
		return m_impl->getBusEffectiveVolume(busName);
	}

	bool AudioSystem::saveBusConfiguration(const std::filesystem::path& path) const
	{
		return m_impl->saveBusConfiguration(path);
	}

	bool AudioSystem::loadBusConfiguration(const std::filesystem::path& path)
	{
		return m_impl->loadBusConfiguration(path);
	}

	float AudioSystem::getSourceVolume(entt::entity entity) const noexcept
	{
		return m_impl->getSourceVolume(entity);
	}

	float AudioSystem::getSourcePitch(entt::entity entity) const noexcept
	{
		return m_impl->getSourcePitch(entity);
	}

	df::Vector3 AudioSystem::toListenerSpace(const df::Vector3& worldPos) const
	{
		return m_impl->toListenerSpace(worldPos);
	}

	// The engine is left-handed (+X right, +Y up, +Z forward). miniaudio listeners default to right-handed, which
	// derives the right ear as cross(forward, up) = -X and mirrors every spatialized sound left/right.
	void AudioSystemImpl::configureListenerHandedness()
	{
		const ma_uint32 count = ma_engine_get_listener_count(&engine);
		for (ma_uint32 i = 0; i < count; ++i)
		{
			engine.listeners[i].config.handedness = ma_handedness_left;
		}
	}

	df::Vector3 AudioSystemImpl::toListenerSpace(const df::Vector3& worldPos) const
	{
		if (!isInitialized)
		{
			return worldPos;
		}
		ma_spatializer_config cfg = ma_spatializer_config_init(1, 2);
		ma_spatializer probe;
		if (ma_spatializer_init(&cfg, nullptr, &probe) != MA_SUCCESS)
		{
			return worldPos;
		}
		ma_spatializer_set_position(&probe, worldPos.x, worldPos.y, worldPos.z);
		ma_vec3f rel{};
		ma_spatializer_get_relative_position_and_direction(&probe, &engine.listeners[0], &rel, nullptr);
		ma_spatializer_uninit(&probe, nullptr);
		return df::Vector3(rel.x, rel.y, rel.z);
	}

	AudioSystem& AudioSystem::get()
	{
		static AudioSystem instance;
		return instance;
	}
}

namespace df
{
}
