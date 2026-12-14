#include "Engine/Renderer/Validation/ImageMetrics.h"
#include <DirectXTex.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <sstream>

#ifdef _WIN32
#include <objbase.h>
#endif

namespace Core::Renderer::Validation
{
	namespace
	{
		const std::array<float, 256>& SrgbToLinearLut()
		{
			static const std::array<float, 256> lut = []
			{
				std::array<float, 256> t{};
				for (int i = 0; i < 256; ++i)
				{
					const double c = i / 255.0;
					t[i] = static_cast<float>(c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4));
				}
				return t;
			}();
			return lut;
		}

		double Percentile(std::vector<float>& values, double p)
		{
			if (values.empty()) return 0.0;
			const size_t idx = static_cast<size_t>(p / 100.0 * static_cast<double>(values.size() - 1));
			std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(idx), values.end());
			return values[idx];
		}

		double SafeRatio(double ours, double reference)
		{
			return reference > 1e-9 ? ours / reference : (ours > 1e-9 ? 1e9 : 1.0);
		}

		std::string Fmt(double v, int precision = 3)
		{
			char buf[64];
			std::snprintf(buf, sizeof(buf), "%.*f", precision, v);
			return buf;
		}

		ValidationCheckResult RangeCheck(const std::string& name, double value, double lo, double hi, int precision = 3)
		{
			ValidationCheckResult r;
			r.name = name;
			r.passed = value >= lo && value <= hi;
			r.measuredValue = Fmt(value, precision);
			r.expectedRange = "[" + Fmt(lo, precision) + ", " + Fmt(hi, precision) + "]";
			return r;
		}

		void EnsureComInitialized()
		{
#ifdef _WIN32
			thread_local bool initialized = false;
			if (!initialized)
			{
				const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
				initialized = SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
			}
#endif
		}
	}

	ImageStats ImageMetrics::Compute(const uint8_t* pixels, uint32_t width, uint32_t height, size_t rowPitch,
		const ImageStatsOptions& options)
	{
		ImageStats s;
		s.width = width;
		s.height = height;
		s.gridRows = std::max(options.gridRows, 1u);
		s.gridCols = std::max(options.gridCols, 1u);
		s.regionLuminance.assign(static_cast<size_t>(s.gridRows) * s.gridCols, 0.0);
		if (!pixels || width == 0 || height == 0)
		{
			return s;
		}

		const auto& lut = SrgbToLinearLut();
		std::vector<float> lum(static_cast<size_t>(width) * height);
		std::vector<uint64_t> regionCount(s.regionLuminance.size(), 0);

		const uint32_t skyX0 = static_cast<uint32_t>(options.skyRect.x0 * width);
		const uint32_t skyX1 = static_cast<uint32_t>(options.skyRect.x1 * width);
		const uint32_t skyY0 = static_cast<uint32_t>(options.skyRect.y0 * height);
		const uint32_t skyY1 = static_cast<uint32_t>(options.skyRect.y1 * height);
		double skySum = 0.0;
		double skyRgbSum[3] = { 0.0, 0.0, 0.0 };
		uint64_t skyCount = 0;

		double lumSum = 0.0;
		double satSum = 0.0;
		uint64_t nearBlack = 0;

		for (uint32_t y = 0; y < height; ++y)
		{
			const uint8_t* row = pixels + static_cast<size_t>(y) * rowPitch;
			const uint32_t gy = std::min(y * s.gridRows / height, s.gridRows - 1);
			for (uint32_t x = 0; x < width; ++x)
			{
				const uint8_t r = row[x * 4 + 0];
				const uint8_t g = row[x * 4 + 1];
				const uint8_t b = row[x * 4 + 2];
				const float l = 0.2126f * lut[r] + 0.7152f * lut[g] + 0.0722f * lut[b];
				lum[static_cast<size_t>(y) * width + x] = l;
				lumSum += l;
				if (l < options.nearBlackThreshold) ++nearBlack;

				const uint8_t mx = std::max(r, std::max(g, b));
				const uint8_t mn = std::min(r, std::min(g, b));
				satSum += mx > 0 ? static_cast<double>(mx - mn) / mx : 0.0;

				const uint32_t gx = std::min(x * s.gridCols / width, s.gridCols - 1);
				const size_t cell = static_cast<size_t>(gy) * s.gridCols + gx;
				s.regionLuminance[cell] += l;
				++regionCount[cell];

				if (x >= skyX0 && x < skyX1 && y >= skyY0 && y < skyY1)
				{
					skySum += l;
					skyRgbSum[0] += r;
					skyRgbSum[1] += g;
					skyRgbSum[2] += b;
					++skyCount;
				}
			}
		}

		const double n = static_cast<double>(lum.size());
		s.meanLuminance = lumSum / n;
		s.meanSaturation = satSum / n;
		s.nearBlackPercent = 100.0 * static_cast<double>(nearBlack) / n;
		for (size_t i = 0; i < s.regionLuminance.size(); ++i)
		{
			s.regionLuminance[i] = regionCount[i] ? s.regionLuminance[i] / static_cast<double>(regionCount[i]) : 0.0;
		}
		if (skyCount > 0)
		{
			s.skyLuminance = skySum / static_cast<double>(skyCount);
			for (int c = 0; c < 3; ++c) s.skySrgb[c] = skyRgbSum[c] / static_cast<double>(skyCount);
		}

		s.p5 = Percentile(lum, 5.0);
		s.p25 = Percentile(lum, 25.0);
		s.p50 = Percentile(lum, 50.0);
		s.p75 = Percentile(lum, 75.0);
		s.p95 = Percentile(lum, 95.0);
		return s;
	}

	bool ImageMetrics::LoadRGBA8(const std::string& path, std::vector<uint8_t>& outPixels, uint32_t& outWidth, uint32_t& outHeight)
	{
#ifdef _WIN32
		EnsureComInitialized();
		DirectX::ScratchImage loaded;
		// IGNORE_SRGB: keep the stored 8-bit sRGB code values untouched (no colorspace conversion).
		HRESULT hr = DirectX::LoadFromWICFile(std::filesystem::path(path).wstring().c_str(),
			DirectX::WIC_FLAGS_IGNORE_SRGB, nullptr, loaded);
		if (FAILED(hr) || loaded.GetImageCount() == 0)
		{
			return false;
		}

		const DirectX::Image* img = loaded.GetImage(0, 0, 0);
		DirectX::ScratchImage converted;
		if (img->format != DXGI_FORMAT_R8G8B8A8_UNORM)
		{
			hr = DirectX::Convert(*img, DXGI_FORMAT_R8G8B8A8_UNORM, DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, converted);
			if (FAILED(hr))
			{
				return false;
			}
			img = converted.GetImage(0, 0, 0);
		}

		outWidth = static_cast<uint32_t>(img->width);
		outHeight = static_cast<uint32_t>(img->height);
		outPixels.resize(static_cast<size_t>(outWidth) * outHeight * 4);
		for (uint32_t y = 0; y < outHeight; ++y)
		{
			std::copy_n(img->pixels + y * img->rowPitch, static_cast<size_t>(outWidth) * 4,
				outPixels.data() + static_cast<size_t>(y) * outWidth * 4);
		}
		return true;
#else
		(void)path; (void)outPixels; (void)outWidth; (void)outHeight;
		return false;
#endif
	}

	ImageComparison ImageMetrics::Compare(const ImageStats& ours, const ImageStats& reference)
	{
		ImageComparison c;
		c.ours = ours;
		c.reference = reference;
		c.meanRatio = SafeRatio(ours.meanLuminance, reference.meanLuminance);
		c.medianRatio = SafeRatio(ours.p50, reference.p50);
		c.p25Ratio = SafeRatio(ours.p25, reference.p25);
		c.p95Ratio = SafeRatio(ours.p95, reference.p95);
		c.skyRatio = SafeRatio(ours.skyLuminance, reference.skyLuminance);
		const size_t cells = std::min(ours.regionLuminance.size(), reference.regionLuminance.size());
		c.regionRatio.resize(cells);
		for (size_t i = 0; i < cells; ++i)
		{
			c.regionRatio[i] = SafeRatio(ours.regionLuminance[i], reference.regionLuminance[i]);
		}
		return c;
	}

	std::optional<ImageComparison> ImageMetrics::CompareFiles(const std::string& oursPath, const std::string& referencePath,
		std::string* error, const ImageStatsOptions& options)
	{
		std::vector<uint8_t> a, b;
		uint32_t aw = 0, ah = 0, bw = 0, bh = 0;
		if (!LoadRGBA8(oursPath, a, aw, ah))
		{
			if (error) *error = "failed to load image: " + oursPath;
			return std::nullopt;
		}
		if (!LoadRGBA8(referencePath, b, bw, bh))
		{
			if (error) *error = "failed to load reference: " + referencePath;
			return std::nullopt;
		}
		if (aw != bw || ah != bh)
		{
			if (error) *error = "size mismatch: " + std::to_string(aw) + "x" + std::to_string(ah) + " vs " + std::to_string(bw) + "x" + std::to_string(bh);
			return std::nullopt;
		}
		return Compare(Compute(a.data(), aw, ah, static_cast<size_t>(aw) * 4, options),
			Compute(b.data(), bw, bh, static_cast<size_t>(bw) * 4, options));
	}

	std::vector<ValidationCheckResult> ImageMetrics::Evaluate(const ImageComparison& c, const ReferenceMatchThresholds& t)
	{
		std::vector<ValidationCheckResult> checks;
		checks.push_back(RangeCheck("Median luminance ratio", c.medianRatio, t.medianRatioMin, t.medianRatioMax));
		checks.push_back(RangeCheck("P25 (shadow) luminance ratio", c.p25Ratio, t.p25RatioMin, t.p25RatioMax));
		checks.push_back(RangeCheck("Near-black pixels %", c.ours.nearBlackPercent, 0.0, t.nearBlackPercentMax, 1));
		checks.push_back(RangeCheck("Sky luminance ratio", c.skyRatio, t.skyRatioMin, t.skyRatioMax));

		double worst = 1.0;
		size_t worstIdx = 0;
		size_t outOfRange = 0;
		for (size_t i = 0; i < c.regionRatio.size(); ++i)
		{
			const double r = c.regionRatio[i];
			if (r < t.regionRatioMin || r > t.regionRatioMax) ++outOfRange;
			if (std::abs(std::log(std::max(r, 1e-9))) > std::abs(std::log(std::max(worst, 1e-9))))
			{
				worst = r;
				worstIdx = i;
			}
		}
		ValidationCheckResult regions = RangeCheck("Worst region luminance ratio", worst, t.regionRatioMin, t.regionRatioMax);
		const uint32_t cols = std::max(c.ours.gridCols, 1u);
		regions.details = std::to_string(outOfRange) + " of " + std::to_string(c.regionRatio.size()) +
			" regions out of range; worst at row " + std::to_string(worstIdx / cols) + ", col " + std::to_string(worstIdx % cols);
		checks.push_back(regions);
		return checks;
	}

	std::string ImageMetrics::ToJson(const ImageComparison& c, const std::vector<ValidationCheckResult>& checks)
	{
		auto statsJson = [](const ImageStats& s)
		{
			return nlohmann::json{
				{ "width", s.width }, { "height", s.height },
				{ "meanLuminance", s.meanLuminance },
				{ "p5", s.p5 }, { "p25", s.p25 }, { "p50", s.p50 }, { "p75", s.p75 }, { "p95", s.p95 },
				{ "nearBlackPercent", s.nearBlackPercent },
				{ "meanSaturation", s.meanSaturation },
				{ "skyLuminance", s.skyLuminance },
				{ "skySrgb", { s.skySrgb[0], s.skySrgb[1], s.skySrgb[2] } },
				{ "gridRows", s.gridRows }, { "gridCols", s.gridCols },
				{ "regionLuminance", s.regionLuminance }
			};
		};

		nlohmann::json j;
		j["ours"] = statsJson(c.ours);
		j["reference"] = statsJson(c.reference);
		j["ratios"] = {
			{ "mean", c.meanRatio }, { "median", c.medianRatio }, { "p25", c.p25Ratio },
			{ "p95", c.p95Ratio }, { "sky", c.skyRatio }, { "regions", c.regionRatio }
		};
		bool allPassed = true;
		nlohmann::json checksJson = nlohmann::json::array();
		for (const auto& chk : checks)
		{
			allPassed = allPassed && chk.passed;
			checksJson.push_back({ { "name", chk.name }, { "passed", chk.passed },
				{ "measured", chk.measuredValue }, { "expected", chk.expectedRange }, { "details", chk.details } });
		}
		j["checks"] = checksJson;
		j["passed"] = allPassed;
		return j.dump(2);
	}

	std::string ImageMetrics::ToTextReport(const ImageComparison& c, const std::vector<ValidationCheckResult>& checks)
	{
		std::ostringstream o;
		o << "Reference comparison (ratios are ours/reference; 1.00 = match)\n";
		o << "  mean lum     ours " << Fmt(c.ours.meanLuminance, 4) << "  ref " << Fmt(c.reference.meanLuminance, 4) << "  ratio " << Fmt(c.meanRatio, 2) << "\n";
		o << "  median lum   ours " << Fmt(c.ours.p50, 4) << "  ref " << Fmt(c.reference.p50, 4) << "  ratio " << Fmt(c.medianRatio, 2) << "\n";
		o << "  p25 lum      ours " << Fmt(c.ours.p25, 4) << "  ref " << Fmt(c.reference.p25, 4) << "  ratio " << Fmt(c.p25Ratio, 2) << "\n";
		o << "  p95 lum      ours " << Fmt(c.ours.p95, 4) << "  ref " << Fmt(c.reference.p95, 4) << "  ratio " << Fmt(c.p95Ratio, 2) << "\n";
		o << "  near-black%  ours " << Fmt(c.ours.nearBlackPercent, 1) << "  ref " << Fmt(c.reference.nearBlackPercent, 1) << "\n";
		o << "  saturation   ours " << Fmt(c.ours.meanSaturation, 3) << "  ref " << Fmt(c.reference.meanSaturation, 3) << "\n";
		o << "  sky lum      ours " << Fmt(c.ours.skyLuminance, 4) << "  ref " << Fmt(c.reference.skyLuminance, 4) << "  ratio " << Fmt(c.skyRatio, 2) << "\n";
		o << "  region ratios (" << c.ours.gridRows << "x" << c.ours.gridCols << "):\n";
		const uint32_t cols = std::max(c.ours.gridCols, 1u);
		for (size_t i = 0; i < c.regionRatio.size(); ++i)
		{
			o << (i % cols == 0 ? "    " : " ") << Fmt(c.regionRatio[i], 2);
			if (i % cols == cols - 1) o << "\n";
		}
		bool allPassed = true;
		for (const auto& chk : checks)
		{
			allPassed = allPassed && chk.passed;
			o << "  [" << (chk.passed ? "PASS" : "FAIL") << "] " << chk.name << ": " << chk.measuredValue
				<< " expected " << chk.expectedRange << (chk.details.empty() ? "" : " (" + chk.details + ")") << "\n";
		}
		o << "  RESULT: " << (allPassed ? "PASS" : "FAIL") << "\n";
		return o.str();
	}
}
