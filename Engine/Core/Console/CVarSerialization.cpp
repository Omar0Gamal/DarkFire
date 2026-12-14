#include "Engine/Core/Console/CVar.h"
#include "Engine/Core/Log/Log.h"
#include <fstream>
#include <sstream>
#include <algorithm>
#include <nlohmann/json.hpp>

namespace Core
{
	bool CVarSystem::saveToFile(const std::filesystem::path& path, std::string_view prefixFilter) const
	{
		std::error_code ec;
		if (path.has_parent_path())
		{
			std::filesystem::create_directories(path.parent_path(), ec);
		}

		std::vector<std::pair<std::string, const CVar*>> sortedVars;
		sortedVars.reserve(m_cvars.size());
		for (const auto& [name, cvar] : m_cvars)
		{
			if (prefixFilter.empty() || name.starts_with(prefixFilter))
			{
				sortedVars.emplace_back(name, &cvar);
			}
		}
		std::sort(sortedVars.begin(), sortedVars.end(), [](const auto& a, const auto& b) {
			return a.first < b.first;
		});

		if (path.extension() == ".json")
		{
			nlohmann::ordered_json j;
			for (const auto& [name, cvar] : sortedVars)
			{
				if (std::holds_alternative<int32_t>(cvar->value))
				{
					j[name] = std::get<int32_t>(cvar->value);
				}
				else if (std::holds_alternative<float>(cvar->value))
				{
					j[name] = std::get<float>(cvar->value);
				}
				else if (std::holds_alternative<bool>(cvar->value))
				{
					j[name] = std::get<bool>(cvar->value);
				}
				else
				{
					j[name] = std::get<std::string>(cvar->value);
				}
			}

			std::ofstream out(path, std::ios::out | std::ios::trunc);
			if (!out.is_open())
			{
				Core::Log::Get().error("CVar", "Failed to open file for writing: {}", path.string());
				return false;
			}
			out << j.dump(4);
			return true;
		}
		else
		{
			std::ofstream out(path, std::ios::out | std::ios::trunc);
			if (!out.is_open())
			{
				Core::Log::Get().error("CVar", "Failed to open file for writing: {}", path.string());
				return false;
			}

			out << "# DarkFire CVar Persistence Configuration\n\n";
			for (const auto& [name, cvar] : sortedVars)
			{
				out << name << " = " << cvar->asString() << "\n";
			}
			return true;
		}
	}

	bool CVarSystem::loadFromFile(const std::filesystem::path& path)
	{
		std::ifstream in(path);
		if (!in.is_open())
		{
			Core::Log::Get().warn("CVar", "Failed to open CVar file for reading: {}", path.string());
			return false;
		}

		std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

		size_t firstNonWs = content.find_first_not_of(" \t\r\n");
		if (firstNonWs != std::string::npos && content[firstNonWs] == '{')
		{
			try
			{
				nlohmann::json j = nlohmann::json::parse(content);
				for (auto& [key, val] : j.items())
				{
					auto* cvar = findCVar(key);
					if (cvar)
					{
						if (val.is_boolean())
						{
							cvar->set(val.get<bool>());
						}
						else if (val.is_number_integer())
						{
							cvar->set(val.get<int32_t>());
						}
						else if (val.is_number_float())
						{
							cvar->set(val.get<float>());
						}
						else if (val.is_string())
						{
							cvar->set(val.get<std::string>());
						}
					}
				}
				return true;
			}
			catch (const std::exception& e)
			{
				Core::Log::Get().error("CVar", "Failed to parse CVar JSON file '{}': {}", path.string(), e.what());
				return false;
			}
		}

		std::istringstream stream(content);
		std::string line;
		while (std::getline(stream, line))
		{
			size_t commentPos = line.find('#');
			if (commentPos != std::string::npos) line = line.substr(0, commentPos);
			commentPos = line.find("//");
			if (commentPos != std::string::npos) line = line.substr(0, commentPos);

			size_t eqPos = line.find('=');
			if (eqPos == std::string::npos) continue;

			std::string key = line.substr(0, eqPos);
			std::string val = line.substr(eqPos + 1);

			size_t keyStart = key.find_first_not_of(" \t\r\n");
			size_t keyEnd = key.find_last_not_of(" \t\r\n");
			if (keyStart == std::string::npos || keyEnd == std::string::npos) continue;
			key = key.substr(keyStart, keyEnd - keyStart + 1);

			size_t valStart = val.find_first_not_of(" \t\r\n");
			size_t valEnd = val.find_last_not_of(" \t\r\n");
			if (valStart == std::string::npos)
			{
				val = "";
			}
			else
			{
				val = val.substr(valStart, valEnd - valStart + 1);
			}

			if (val.size() >= 2 && ((val.front() == '"' && val.back() == '"') || (val.front() == '\'' && val.back() == '\'')))
			{
				val = val.substr(1, val.size() - 2);
			}

			auto* cvar = findCVar(key);
			if (cvar)
			{
				cvar->set(val);
			}
		}

		return true;
	}

}
