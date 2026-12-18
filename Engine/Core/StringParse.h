#pragma once

#include <cerrno>
#include <climits>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>

namespace df
{
	// Non-throwing replacements for std::stoi / std::stof. They accept exactly what those accept (leading
	// whitespace, an optional sign, a valid prefix such as "12abc") and return std::nullopt where those would throw
	// std::invalid_argument or std::out_of_range.
	inline std::optional<int> parseInt(std::string_view text)
	{
		const std::string buffer(text);
		const char* begin = buffer.c_str();
		char* end = nullptr;
		errno = 0;
		const long value = std::strtol(begin, &end, 10);
		if (end == begin || errno == ERANGE || value < INT_MIN || value > INT_MAX)
		{
			return std::nullopt;
		}
		return static_cast<int>(value);
	}

	inline std::optional<float> parseFloat(std::string_view text)
	{
		const std::string buffer(text);
		const char* begin = buffer.c_str();
		char* end = nullptr;
		errno = 0;
		const float value = std::strtof(begin, &end);
		if (end == begin || errno == ERANGE)
		{
			return std::nullopt;
		}
		return value;
	}
}
