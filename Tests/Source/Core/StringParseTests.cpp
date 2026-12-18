#include "Engine/Core/StringParse.h"

#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>

#ifdef _MSC_VER
#pragma warning(disable : 5285)
#endif
#include "doctest/doctest.h"

namespace
{
	// Reference results from the standard functions parseInt/parseFloat replace.
	std::optional<int> referenceInt(const std::string& text)
	{
		try
		{
			return std::stoi(text);
		}
		catch (const std::invalid_argument&)
		{
			return std::nullopt;
		}
		catch (const std::out_of_range&)
		{
			return std::nullopt;
		}
	}

	std::optional<float> referenceFloat(const std::string& text)
	{
		try
		{
			return std::stof(text);
		}
		catch (const std::invalid_argument&)
		{
			return std::nullopt;
		}
		catch (const std::out_of_range&)
		{
			return std::nullopt;
		}
	}
}

TEST_SUITE("Core: string parsing")
{
	TEST_CASE("parseInt accepts exactly what std::stoi accepts")
	{
		for (const std::string text : {"0", "42", "-17", "+5", "  12", "\t-3", "12abc", "abc", "", " ", "2147483647",
				 "2147483648", "-2147483648", "-2147483649", "99999999999999999999", "0x10", "1e3"})
		{
			CAPTURE(text);
			CHECK(df::parseInt(text) == referenceInt(text));
		}
	}

	TEST_CASE("parseFloat accepts exactly what std::stof accepts")
	{
		for (const std::string text : {"0", "1.5", "-2.25", "+3", "  4.5", "1e3", "1e-3", "6.5abc", "abc", "", ".5",
				 "inf", "nan", "1e40", "-1e40", "1e-50", "0x1p3"})
		{
			CAPTURE(text);
			const auto expected = referenceFloat(text);
			const auto actual = df::parseFloat(text);
			REQUIRE(actual.has_value() == expected.has_value());
			if (expected && !std::isnan(*expected))
			{
				CHECK(*actual == *expected);
			}
		}
	}
}
