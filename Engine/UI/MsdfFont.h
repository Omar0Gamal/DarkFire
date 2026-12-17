#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/RHI/IRHI.h"
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Core::UI
{
	struct GlyphMetric
	{
		uint32_t codepoint = 0;
		float advance = 0.0f;
		Vector2 uvMin{0.0f, 0.0f};
		Vector2 uvMax{0.0f, 0.0f};
		Vector2 planeMin{0.0f, 0.0f};
		Vector2 planeMax{0.0f, 0.0f};
	};

	class DF_API MsdfFont
	{
	public:
		MsdfFont() = default;
		~MsdfFont() = default;

		static std::shared_ptr<MsdfFont> load(const std::filesystem::path& atlasPath,
			const std::filesystem::path& metricsPath);

		void registerGlyph(const GlyphMetric& metric);
		void addFallbackFont(std::shared_ptr<MsdfFont> fallback);
		[[nodiscard]] const GlyphMetric* getGlyph(uint32_t codepoint) const noexcept;

		[[nodiscard]] std::shared_ptr<RHI::IGpuTexture> getAtlasTexture() const noexcept { return m_atlasTexture; }
		void setAtlasTexture(std::shared_ptr<RHI::IGpuTexture> texture) noexcept
		{
			m_atlasTexture = std::move(texture);
		}

		[[nodiscard]] static float evaluateMsdfMedian(float r, float g, float b) noexcept;
		[[nodiscard]] static float computeMsdfAlpha(float r, float g, float b, float screenPxRange) noexcept;
		static void decodeUtf8(std::string_view utf8Text, std::vector<uint32_t>& outCodepoints);

	private:
		std::unordered_map<uint32_t, GlyphMetric> m_glyphs;
		std::shared_ptr<RHI::IGpuTexture> m_atlasTexture;
		std::vector<std::shared_ptr<MsdfFont>> m_fallbacks;
	};
}
