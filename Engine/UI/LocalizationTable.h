#pragma once

#include "Engine/Core/Defines.h"
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>

namespace Core::UI
{
	class DF_API LocalizationTable
	{
	public:
		LocalizationTable() = default;
		~LocalizationTable() = default;

		bool loadFromFile(const std::filesystem::path& path, std::string_view culture);
		void setEntry(std::string_view culture, std::string_view key, std::string_view value);
		void setCulture(std::string_view culture);
		[[nodiscard]] std::string_view getCulture() const noexcept { return m_currentCulture; }
		[[nodiscard]] std::string getString(std::string_view key) const;
		[[nodiscard]] std::string format(std::string_view key, std::span<const std::string> args) const;
		void clear() noexcept;

	private:
		std::string m_currentCulture = "en-US";
		std::unordered_map<std::string, std::unordered_map<std::string, std::string>> m_stringTables;
	};
}
