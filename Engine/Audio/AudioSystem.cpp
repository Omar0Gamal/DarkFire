#include "Engine/Audio/AudioSystemInternal.h"
#include <algorithm>
#include <vector>

namespace Audio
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
			Core::Log::Get().info("Audio", "AudioSystem initialized with hardware playback device.");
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
				Core::Log::Get().info("Audio", "AudioSystem initialized with no-device fallback (headless/CI).");
			}
			else
			{
				Core::Log::Get().warn("Audio", "Failed to initialize miniaudio engine: code = {}",
					static_cast<int>(result));
				isInitialized = false;
				return false;
			}
		}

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
		currentListenerVelocity = Core::Vector3(0.0f, 0.0f, 0.0f);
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
		currentListenerVelocity = Core::Vector3(0.0f, 0.0f, 0.0f);
		Core::Log::Get().info("Audio", "AudioSystem shut down cleanly.");
	}

	void AudioSystemImpl::update(Core::Scene& scene, float deltaTime)
	{
		if (!isInitialized) return;

		globalTime += deltaTime;

		// 1. Update Listener
		updateListener(scene, deltaTime);

		// 2. Update Audio Sources
		std::unordered_set<uint64_t> currentEntities;
		auto sourceView = scene.view<Core::AudioSourceComponent>();
		for (auto handle : sourceView)
		{
			uint64_t entId = static_cast<uint64_t>(handle);
			currentEntities.insert(entId);

			auto& comp = sourceView.get<Core::AudioSourceComponent>(handle);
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

	void AudioSystem::update(Core::Scene& scene, float deltaTime)
	{
		m_impl->update(scene, deltaTime);
	}

	bool AudioSystem::isInitialized() const noexcept
	{
		return m_impl->isInitialized;
	}

	void AudioSystem::setBusVolume(Core::AudioBus bus, float volume)
	{
		m_impl->setBusVolume(bus, volume);
	}

	float AudioSystem::getBusVolume(Core::AudioBus bus) const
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

	Core::Vector3 AudioSystem::getSourceVelocity(entt::entity entity) const noexcept
	{
		return m_impl->getSourceVelocity(entity);
	}

	Core::Vector3 AudioSystem::getListenerVelocity() const noexcept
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

	AudioSystem& AudioSystem::Get()
	{
		static AudioSystem instance;
		return instance;
	}
}

namespace Core
{
}
