#ifdef _MSC_VER
#pragma warning(disable : 5285)
#endif
#include "doctest/doctest.h"
#include "Engine/Renderer/Validation/ImageMetrics.h"
#include <cstdint>
#include <vector>

using namespace Core::Renderer::Validation;

namespace
{
	std::vector<uint8_t> solidImage(uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b)
	{
		std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4);
		for (size_t i = 0; i < px.size(); i += 4)
		{
			px[i + 0] = r;
			px[i + 1] = g;
			px[i + 2] = b;
			px[i + 3] = 255;
		}
		return px;
	}

	ImageStats stats(const std::vector<uint8_t>& px, uint32_t w, uint32_t h)
	{
		return ImageMetrics::compute(px.data(), w, h, static_cast<size_t>(w) * 4);
	}

	bool allPassed(const std::vector<ValidationCheckResult>& checks)
	{
		for (const auto& c : checks)
			if (!c.passed) return false;
		return true;
	}
}

TEST_CASE("ImageMetrics: sRGB decode and luminance of solid colors")
{
	const auto white = stats(solidImage(24, 16, 255, 255, 255), 24, 16);
	CHECK(white.meanLuminance == doctest::Approx(1.0).epsilon(1e-4));
	CHECK(white.p50 == doctest::Approx(1.0).epsilon(1e-4));
	CHECK(white.nearBlackPercent == doctest::Approx(0.0));
	CHECK(white.meanSaturation == doctest::Approx(0.0));

	// sRGB 188 ~= linear 0.5
	const auto mid = stats(solidImage(24, 16, 188, 188, 188), 24, 16);
	CHECK(mid.meanLuminance == doctest::Approx(0.5).epsilon(0.01));

	const auto black = stats(solidImage(24, 16, 0, 0, 0), 24, 16);
	CHECK(black.nearBlackPercent == doctest::Approx(100.0));

	const auto red = stats(solidImage(24, 16, 255, 0, 0), 24, 16);
	CHECK(red.meanLuminance == doctest::Approx(0.2126).epsilon(1e-3));
	CHECK(red.meanSaturation == doctest::Approx(1.0));
}

TEST_CASE("ImageMetrics: region grid and sky rect")
{
	constexpr uint32_t w = 60, h = 40;
	auto px = solidImage(w, h, 0, 0, 0);
	// Paint the left half white: left 3 grid columns bright, right 3 dark.
	for (uint32_t y = 0; y < h; ++y)
		for (uint32_t x = 0; x < w / 2; ++x)
			for (int c = 0; c < 3; ++c) px[(static_cast<size_t>(y) * w + x) * 4 + c] = 255;

	ImageStatsOptions opt;
	opt.skyRect = {0.0f, 0.0f, 0.25f, 0.25f}; // inside the white half
	const auto s = ImageMetrics::compute(px.data(), w, h, static_cast<size_t>(w) * 4, opt);
	REQUIRE(s.regionLuminance.size() == 24u);
	for (uint32_t r = 0; r < 4; ++r)
	{
		CHECK(s.regionLuminance[r * 6 + 0] == doctest::Approx(1.0).epsilon(1e-4));
		CHECK(s.regionLuminance[r * 6 + 5] == doctest::Approx(0.0));
	}
	CHECK(s.skyLuminance == doctest::Approx(1.0).epsilon(1e-4));
	CHECK(s.skySrgb[0] == doctest::Approx(255.0));
	CHECK(s.nearBlackPercent == doctest::Approx(50.0));
}

TEST_CASE("ImageMetrics: identical images pass, darker image fails the gate")
{
	constexpr uint32_t w = 48, h = 32;
	const auto ref = stats(solidImage(w, h, 180, 170, 160), w, h);

	const auto same = ImageMetrics::compare(ref, ref);
	CHECK(same.medianRatio == doctest::Approx(1.0));
	CHECK(same.skyRatio == doctest::Approx(1.0));
	CHECK(allPassed(ImageMetrics::evaluate(same)));

	const auto dark = stats(solidImage(w, h, 60, 55, 50), w, h);
	const auto cmp = ImageMetrics::compare(dark, ref);
	CHECK(cmp.medianRatio < 0.2);
	CHECK_FALSE(allPassed(ImageMetrics::evaluate(cmp)));

	const std::string json = ImageMetrics::toJson(cmp, ImageMetrics::evaluate(cmp));
	CHECK(json.find("\"passed\": false") != std::string::npos);
}
