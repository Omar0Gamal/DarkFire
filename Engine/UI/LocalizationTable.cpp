#include "Engine/UI/LocalizationTable.h"
#include <fstream>
#include <sstream>
#include <nlohmann/json.hpp>
#include "Engine/Core/Log/Log.h"

namespace df::ui
{
	bool LocalizationTable::loadFromFile(const std::filesystem::path& path, std::string_view culture)
	{
		if (!std::filesystem::exists(path))
		{
			return false;
		}

		std::ifstream file(path);
		if (!file.is_open())
		{
			return false;
		}

		std::string cultureStr(culture);
		auto& table = m_stringTables[cultureStr];

		if (path.extension() == ".json")
		{
			try
			{
				nlohmann::json j;
				file >> j;
				if (j.is_object())
				{
					for (auto& [k, v] : j.items())
					{
						if (v.is_string())
						{
							table[k] = v.get<std::string>();
						}
					}
					return true;
				}
			}
			catch (const nlohmann::json::exception& e)
			{
				DF_LOG_WARN("UI", "Invalid localization table: {}", e.what());
				return false;
			}
		}
		else // CSV or plain key=value
		{
			std::string line;
			while (std::getline(file, line))
			{
				if (line.empty() || line[0] == '#') continue;

				size_t sep = line.find(',');
				if (sep == std::string::npos) sep = line.find('=');

				if (sep != std::string::npos)
				{
					std::string key = line.substr(0, sep);
					std::string val = line.substr(sep + 1);

					// Trim whitespace
					auto trim = [](std::string& s)
					{
						while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r'))
							s.erase(s.begin());
						while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.pop_back();
					};
					trim(key);
					trim(val);

					if (!key.empty())
					{
						table[key] = val;
					}
				}
			}
			return true;
		}

		return false;
	}

	void LocalizationTable::setEntry(std::string_view culture, std::string_view key, std::string_view value)
	{
		m_stringTables[std::string(culture)][std::string(key)] = std::string(value);
	}

	void LocalizationTable::setCulture(std::string_view culture)
	{
		m_currentCulture = std::string(culture);
	}

	std::string LocalizationTable::getString(std::string_view key) const
	{
		const std::string keyStr(key);

		// 1. Current culture lookup
		auto cultIt = m_stringTables.find(m_currentCulture);
		if (cultIt != m_stringTables.end())
		{
			auto valIt = cultIt->second.find(keyStr);
			if (valIt != cultIt->second.end())
			{
				return valIt->second;
			}
		}

		// 2. Primary fallback culture (en-US)
		if (m_currentCulture != "en-US")
		{
			auto fallbackIt = m_stringTables.find("en-US");
			if (fallbackIt != m_stringTables.end())
			{
				auto valIt = fallbackIt->second.find(keyStr);
				if (valIt != fallbackIt->second.end())
				{
					return valIt->second;
				}
			}
		}

		// 3. Raw key fallback
		return keyStr;
	}

	std::string LocalizationTable::format(std::string_view key, std::span<const std::string> args) const
	{
		std::string text = getString(key);
		for (size_t i = 0; i < args.size(); ++i)
		{
			std::string placeholder = "{" + std::to_string(i) + "}";
			size_t pos = 0;
			while ((pos = text.find(placeholder, pos)) != std::string::npos)
			{
				text.replace(pos, placeholder.length(), args[i]);
				pos += args[i].length();
			}
		}
		return text;
	}

	void LocalizationTable::clear() noexcept
	{
		m_stringTables.clear();
	}
}
