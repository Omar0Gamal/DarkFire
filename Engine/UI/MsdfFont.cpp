#include "Engine/UI/MsdfFont.h"
#include <fstream>
#include <nlohmann/json.hpp>
#include "Engine/Core/Log/Log.h"

namespace df::ui
{
	std::shared_ptr<MsdfFont> MsdfFont::load(const std::filesystem::path& atlasPath,
		const std::filesystem::path& metricsPath)
	{
		(void)atlasPath;
		auto font = std::make_shared<MsdfFont>();

		if (std::filesystem::exists(metricsPath))
		{
			std::ifstream file(metricsPath);
			if (file.is_open())
			{
				try
				{
					nlohmann::json j;
					file >> j;
					if (j.contains("glyphs") && j["glyphs"].is_array())
					{
						for (const auto& item : j["glyphs"])
						{
							GlyphMetric gm{};
							if (item.contains("unicode")) gm.codepoint = item["unicode"].get<uint32_t>();
							if (item.contains("advance")) gm.advance = item["advance"].get<float>();

							if (item.contains("planeBounds") && item["planeBounds"].is_object())
							{
								const auto& pb = item["planeBounds"];
								gm.planeMin = Vector2(pb.value("left", 0.0f), pb.value("bottom", 0.0f));
								gm.planeMax = Vector2(pb.value("right", 0.0f), pb.value("top", 0.0f));
							}
							if (item.contains("atlasBounds") && item["atlasBounds"].is_object())
							{
								const auto& ab = item["atlasBounds"];
								gm.uvMin = Vector2(ab.value("left", 0.0f), ab.value("bottom", 0.0f));
								gm.uvMax = Vector2(ab.value("right", 0.0f), ab.value("top", 0.0f));
							}
							font->registerGlyph(gm);
						}
					}
				}
				catch (const nlohmann::json::exception& e)
				{
					DF_LOG_WARN("UI", "Invalid MSDF font metrics: {}", e.what());
					// Ignore parse errors, return font with whatever was parsed
				}
			}
		}

		return font;
	}

	void MsdfFont::registerGlyph(const GlyphMetric& metric)
	{
		m_glyphs[metric.codepoint] = metric;
	}

	void MsdfFont::addFallbackFont(std::shared_ptr<MsdfFont> fallback)
	{
		if (fallback && fallback.get() != this)
		{
			m_fallbacks.push_back(std::move(fallback));
		}
	}

	const GlyphMetric* MsdfFont::getGlyph(uint32_t codepoint) const noexcept
	{
		auto it = m_glyphs.find(codepoint);
		if (it != m_glyphs.end())
		{
			return &it->second;
		}

		for (const auto& fallback : m_fallbacks)
		{
			if (fallback)
			{
				const GlyphMetric* glyph = fallback->getGlyph(codepoint);
				if (glyph)
				{
					return glyph;
				}
			}
		}

		return nullptr;
	}

	float MsdfFont::evaluateMsdfMedian(float r, float g, float b) noexcept
	{
		return (std::max)((std::min)(r, g), (std::min)((std::max)(r, g), b));
	}

	float MsdfFont::computeMsdfAlpha(float r, float g, float b, float screenPxRange) noexcept
	{
		const float med = evaluateMsdfMedian(r, g, b);
		const float sd = med - 0.5f;
		return std::clamp(sd * screenPxRange + 0.5f, 0.0f, 1.0f);
	}

	void MsdfFont::decodeUtf8(std::string_view utf8Text, std::vector<uint32_t>& outCodepoints)
	{
		outCodepoints.clear();
		const size_t len = utf8Text.size();
		size_t i = 0;

		while (i < len)
		{
			const uint8_t b0 = static_cast<uint8_t>(utf8Text[i]);

			// 1-byte sequence: ASCII 0x00..0x7F
			if ((b0 & 0x80) == 0)
			{
				outCodepoints.push_back(b0);
				i += 1;
			}
			// 2-byte sequence: 0xC0..0xDF
			else if ((b0 & 0xE0) == 0xC0)
			{
				if (i + 1 < len)
				{
					const uint8_t b1 = static_cast<uint8_t>(utf8Text[i + 1]);
					if ((b1 & 0xC0) == 0x80)
					{
						const uint32_t cp = ((b0 & 0x1F) << 6) | (b1 & 0x3F);
						if (cp >= 0x80)
						{
							outCodepoints.push_back(cp);
							i += 2;
							continue;
						}
					}
				}
				outCodepoints.push_back(0xFFFD);
				i += 1;
			}
			// 3-byte sequence: 0xE0..0xEF
			else if ((b0 & 0xF0) == 0xE0)
			{
				if (i + 2 < len)
				{
					const uint8_t b1 = static_cast<uint8_t>(utf8Text[i + 1]);
					const uint8_t b2 = static_cast<uint8_t>(utf8Text[i + 2]);
					if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80)
					{
						const uint32_t cp = ((b0 & 0x0F) << 12) | ((b1 & 0x3F) << 6) | (b2 & 0x3F);
						if (cp >= 0x800 && (cp < 0xD800 || cp > 0xDFFF))
						{
							outCodepoints.push_back(cp);
							i += 3;
							continue;
						}
					}
				}
				outCodepoints.push_back(0xFFFD);
				i += 1;
			}
			// 4-byte sequence: 0xF0..0xF7
			else if ((b0 & 0xF8) == 0xF0)
			{
				if (i + 3 < len)
				{
					const uint8_t b1 = static_cast<uint8_t>(utf8Text[i + 1]);
					const uint8_t b2 = static_cast<uint8_t>(utf8Text[i + 2]);
					const uint8_t b3 = static_cast<uint8_t>(utf8Text[i + 3]);
					if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80 && (b3 & 0xC0) == 0x80)
					{
						const uint32_t cp =
							((b0 & 0x07) << 18) | ((b1 & 0x3F) << 12) | ((b2 & 0x3F) << 6) | (b3 & 0x3F);
						if (cp >= 0x10000 && cp <= 0x10FFFF)
						{
							outCodepoints.push_back(cp);
							i += 4;
							continue;
						}
					}
				}
				outCodepoints.push_back(0xFFFD);
				i += 1;
			}
			else
			{
				// Invalid initial byte
				outCodepoints.push_back(0xFFFD);
				i += 1;
			}
		}
	}
}
