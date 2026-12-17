#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Renderer/Validation/GraphicsValidationSuite.h"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Numeric comparison of a rendered frame against a reference image (e.g. the Unity Sponza capture).
// Pure CPU code: works on RGBA8 sRGB pixels so it can be unit-tested without a GPU.
namespace Core::Renderer::Validation
{
	// Normalized [0,1] rectangle in image space.
	struct DF_API NormalizedRect
	{
		float x0 = 0.0f;
		float y0 = 0.0f;
		float x1 = 1.0f;
		float y1 = 1.0f;
	};

	struct DF_API ImageStatsOptions
	{
		uint32_t gridRows = 4;
		uint32_t gridCols = 6;
		// Sky patch visible through the Sponza roof opening at the reference camera.
		NormalizedRect skyRect{0.453f, 0.0f, 0.547f, 0.12f};
		// Linear-luminance threshold under which a pixel counts as "near black".
		float nearBlackThreshold = 0.01f;
	};

	struct DF_API ImageStats
	{
		uint32_t width = 0;
		uint32_t height = 0;
		double meanLuminance = 0.0; // linear (Rec.709 weights)
		double p5 = 0.0, p25 = 0.0, p50 = 0.0, p75 = 0.0, p95 = 0.0;
		double nearBlackPercent = 0.0;       // 0..100
		double meanSaturation = 0.0;         // HSV saturation on sRGB values, 0..1
		double skyLuminance = 0.0;           // linear mean luminance inside skyRect
		double skySrgb[3] = {0.0, 0.0, 0.0}; // mean sRGB 0..255 inside skyRect
		uint32_t gridRows = 0;
		uint32_t gridCols = 0;
		std::vector<double> regionLuminance; // row-major gridRows x gridCols, linear mean
	};

	// All ratios are ours / reference: 1.0 = match, < 1 = ours darker.
	struct DF_API ImageComparison
	{
		ImageStats ours;
		ImageStats reference;
		double meanRatio = 0.0;
		double medianRatio = 0.0;
		double p25Ratio = 0.0;
		double p95Ratio = 0.0;
		double skyRatio = 0.0;
		std::vector<double> regionRatio;
	};

	struct DF_API ReferenceMatchThresholds
	{
		double medianRatioMin = 0.80;
		double medianRatioMax = 1.25;
		double p25RatioMin = 0.67;
		double p25RatioMax = 1.50;
		double nearBlackPercentMax = 5.0;
		double regionRatioMin = 0.67;
		double regionRatioMax = 1.50;
		double skyRatioMin = 0.85;
		double skyRatioMax = 1.15;
	};

	class DF_API ImageMetrics
	{
	public:
		// pixels: RGBA8 sRGB, rowPitch in bytes.
		static ImageStats compute(const uint8_t* pixels, uint32_t width, uint32_t height, size_t rowPitch,
			const ImageStatsOptions& options = {});

		// Loads any WIC-readable image (PNG/JPG) as tightly packed RGBA8.
		static bool loadRGBA8(const std::string& path, std::vector<uint8_t>& outPixels, uint32_t& outWidth,
			uint32_t& outHeight);

		static ImageComparison compare(const ImageStats& ours, const ImageStats& reference);

		// Loads both files, requires identical dimensions. Returns nullopt (and fills error) on failure.
		static std::optional<ImageComparison> compareFiles(const std::string& oursPath,
			const std::string& referencePath, std::string* error = nullptr, const ImageStatsOptions& options = {});

		static std::vector<ValidationCheckResult> evaluate(const ImageComparison& comparison,
			const ReferenceMatchThresholds& thresholds = {});

		static std::string toJson(const ImageComparison& comparison, const std::vector<ValidationCheckResult>& checks);
		static std::string toTextReport(const ImageComparison& comparison,
			const std::vector<ValidationCheckResult>& checks);
	};
}
