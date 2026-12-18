#include "Engine/Audio/AudioSystemInternal.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <algorithm>
#include <vector>
#include "Engine/Core/Log/Log.h"

namespace df::audio
{
	void AudioSystemImpl::initBusSoundGroup(AudioBusNode& node)
	{
		if (node.isGroupInit || !isInitialized)
		{
			return;
		}

		ma_sound_group* parentGroup = nullptr;
		if (!node.parentName.empty())
		{
			auto pIt = buses.find(node.parentName);
			if (pIt != buses.end())
			{
				if (!pIt->second.isGroupInit)
				{
					initBusSoundGroup(pIt->second);
				}
				if (pIt->second.isGroupInit)
				{
					parentGroup = &pIt->second.group;
				}
			}
		}

		ma_result res = ma_sound_group_init(&engine, 0, parentGroup, &node.group);
		if (res == MA_SUCCESS)
		{
			node.isGroupInit = true;
			updateEffectiveBusGains();
		}
		else
		{
			df::Log::get().warn("Audio", "Failed to init ma_sound_group for bus '{}': code = {}", node.name,
				static_cast<int>(res));
		}
	}

	bool AudioSystemImpl::registerBus(std::string_view busName, std::string_view parentBusName)
	{
		if (busName.empty())
		{
			return false;
		}

		std::string name(busName);
		std::string parent(parentBusName);

		// Self-parenting check
		if (name == parent)
		{
			return false;
		}

		// Master is the root bus and cannot have a parent
		if (name == "Master" && !parent.empty())
		{
			return false;
		}

		if (!parent.empty())
		{
			auto pIt = buses.find(parent);
			if (pIt == buses.end())
			{
				return false;
			}

			// Cycle detection: walk upwards from parent to root
			std::string curr = parent;
			while (!curr.empty())
			{
				if (curr == name)
				{
					return false;
				}
				auto it = buses.find(curr);
				if (it == buses.end())
				{
					break;
				}
				curr = it->second.parentName;
			}
		}

		auto it = buses.find(name);
		if (it != buses.end())
		{
			it->second.parentName = parent;
			return true;
		}

		AudioBusNode newNode;
		newNode.name = name;
		newNode.parentName = parent;
		newNode.volume = 1.0f;
		newNode.isMuted = false;
		newNode.isSolo = false;

		buses[name] = std::move(newNode);
		if (isInitialized)
		{
			initBusSoundGroup(buses[name]);
		}
		return true;
	}

	void AudioSystemImpl::updateEffectiveBusGains()
	{
		bool anySolo = false;
		for (const auto& [name, node] : buses)
		{
			if (node.isSolo)
			{
				anySolo = true;
				break;
			}
		}

		for (auto& [name, node] : buses)
		{
			float eff = getBusEffectiveVolume(name);
			if (node.isGroupInit)
			{
				ma_sound_group_set_volume(&node.group, eff);
			}
		}
	}

	void AudioSystemImpl::setBusVolume(std::string_view busName, float volume)
	{
		auto it = buses.find(std::string(busName));
		if (it != buses.end())
		{
			it->second.volume = std::clamp(volume, 0.0f, 10.0f);
			updateEffectiveBusGains();
		}
	}

	float AudioSystemImpl::getBusVolume(std::string_view busName) const
	{
		auto it = buses.find(std::string(busName));
		if (it != buses.end())
		{
			return it->second.volume;
		}
		return 1.0f;
	}

	void AudioSystemImpl::setBusVolume(df::AudioBus bus, float volume)
	{
		setBusVolume(busEnumToName(bus), volume);
	}

	float AudioSystemImpl::getBusVolume(df::AudioBus bus) const
	{
		return getBusVolume(busEnumToName(bus));
	}

	void AudioSystemImpl::setBusMuted(std::string_view busName, bool muted)
	{
		auto it = buses.find(std::string(busName));
		if (it != buses.end())
		{
			it->second.isMuted = muted;
			updateEffectiveBusGains();
		}
	}

	bool AudioSystemImpl::isBusMuted(std::string_view busName) const
	{
		auto it = buses.find(std::string(busName));
		if (it != buses.end())
		{
			return it->second.isMuted;
		}
		return false;
	}

	void AudioSystemImpl::setBusSolo(std::string_view busName, bool solo)
	{
		auto it = buses.find(std::string(busName));
		if (it != buses.end())
		{
			it->second.isSolo = solo;
			updateEffectiveBusGains();
		}
	}

	bool AudioSystemImpl::isBusSolo(std::string_view busName) const
	{
		auto it = buses.find(std::string(busName));
		if (it != buses.end())
		{
			return it->second.isSolo;
		}
		return false;
	}

	float AudioSystemImpl::getBusEffectiveVolume(std::string_view busName) const
	{
		auto it = buses.find(std::string(busName));
		if (it == buses.end())
		{
			return 0.0f;
		}

		// Check if this bus or any ancestor is muted
		std::string muteWalk = it->second.name;
		while (!muteWalk.empty())
		{
			auto mIt = buses.find(muteWalk);
			if (mIt != buses.end())
			{
				if (mIt->second.isMuted)
				{
					return 0.0f;
				}
				muteWalk = mIt->second.parentName;
			}
			else
			{
				break;
			}
		}

		bool anySolo = false;
		for (const auto& [bName, node] : buses)
		{
			if (node.isSolo)
			{
				anySolo = true;
				break;
			}
		}

		if (anySolo)
		{
			bool isInSoloPath = false;

			// 1. Is this bus or any of its ancestors soloed?
			std::string curr = it->second.name;
			while (!curr.empty())
			{
				auto currIt = buses.find(curr);
				if (currIt != buses.end())
				{
					if (currIt->second.isSolo)
					{
						isInSoloPath = true;
						break;
					}
					curr = currIt->second.parentName;
				}
				else
				{
					break;
				}
			}

			// 2. Is this bus an ancestor of any soloed bus?
			if (!isInSoloPath)
			{
				for (const auto& [sName, sNode] : buses)
				{
					if (!sNode.isSolo) continue;
					std::string walk = sNode.parentName;
					while (!walk.empty())
					{
						if (walk == it->second.name)
						{
							isInSoloPath = true;
							break;
						}
						auto wIt = buses.find(walk);
						if (wIt != buses.end())
						{
							walk = wIt->second.parentName;
						}
						else
						{
							break;
						}
					}
					if (isInSoloPath) break;
				}
			}

			if (!isInSoloPath)
			{
				return 0.0f;
			}
		}

		return it->second.volume;
	}

	bool AudioSystemImpl::saveBusConfiguration(const std::filesystem::path& path) const
	{
		try
		{
			nlohmann::json j;
			j["buses"] = nlohmann::json::array();

			for (const auto& [name, node] : buses)
			{
				nlohmann::json bJson;
				bJson["name"] = node.name;
				bJson["parent"] = node.parentName;
				bJson["volume"] = node.volume;
				bJson["muted"] = node.isMuted;
				bJson["solo"] = node.isSolo;
				j["buses"].push_back(bJson);
			}

			if (path.has_parent_path())
			{
				std::error_code ec;
				std::filesystem::create_directories(path.parent_path(), ec);
				if (ec)
				{
					DF_LOG_WARN("Audio", "Could not create {}: {}", path.parent_path().string(), ec.message());
					return false;
				}
			}

			std::ofstream outFile(path);
			if (!outFile.is_open())
			{
				return false;
			}
			outFile << j.dump(4);
			return true;
		}
		catch (const nlohmann::json::exception& e)
		{
			DF_LOG_WARN("Audio", "Could not save audio buses to {}: {}", path.string(), e.what());
			return false;
		}
	}

	bool AudioSystemImpl::loadBusConfiguration(const std::filesystem::path& path)
	{
		try
		{
			std::error_code ec;
			if (!std::filesystem::exists(path, ec))
			{
				return false;
			}

			std::ifstream inFile(path);
			if (!inFile.is_open())
			{
				return false;
			}

			std::string content((std::istreambuf_iterator<char>(inFile)), std::istreambuf_iterator<char>());
			auto j = nlohmann::json::parse(content, nullptr, false);
			if (j.is_discarded())
			{
				return false;
			}

			const nlohmann::json* busesArray = nullptr;
			if (j.is_object() && j.contains("buses") && j["buses"].is_array())
			{
				busesArray = &j["buses"];
			}
			else if (j.is_array())
			{
				busesArray = &j;
			}

			if (!busesArray)
			{
				df::Log::get().warn("Audio", "Bus configuration JSON does not contain valid buses array.");
				return false;
			}

			struct PendingBus
			{
				std::string name;
				std::string parent;
				float volume = 1.0f;
				bool muted = false;
				bool solo = false;
			};

			std::vector<PendingBus> pending;
			for (const auto& item : *busesArray)
			{
				if (!item.is_object() || !item.contains("name"))
				{
					continue;
				}
				PendingBus pb;
				pb.name = item["name"].get<std::string>();
				pb.parent = item.value("parent", "");
				pb.volume = item.value("volume", 1.0f);
				pb.muted = item.value("muted", false);
				pb.solo = item.value("solo", false);
				pending.push_back(std::move(pb));
			}

			size_t lastCount = 0;
			std::vector<PendingBus> unparented = pending;
			while (!unparented.empty() && unparented.size() != lastCount)
			{
				lastCount = unparented.size();
				std::vector<PendingBus> nextUnparented;
				for (auto& pb : unparented)
				{
					if (pb.parent.empty() || buses.count(pb.parent) > 0)
					{
						registerBus(pb.name, pb.parent);
						setBusVolume(pb.name, pb.volume);
						setBusMuted(pb.name, pb.muted);
						setBusSolo(pb.name, pb.solo);
					}
					else
					{
						nextUnparented.push_back(std::move(pb));
					}
				}
				unparented = std::move(nextUnparented);
			}

			for (const auto& pb : unparented)
			{
				df::Log::get().warn("Audio",
					"Could not resolve parent bus '{}' for bus '{}'. Registering under Master.", pb.parent, pb.name);
				registerBus(pb.name, "Master");
				setBusVolume(pb.name, pb.volume);
				setBusMuted(pb.name, pb.muted);
				setBusSolo(pb.name, pb.solo);
			}

			updateEffectiveBusGains();
			return true;
		}
		catch (const nlohmann::json::exception& e)
		{
			DF_LOG_WARN("Audio", "Could not load audio buses from {}: {}", path.string(), e.what());
			return false;
		}
	}
}
