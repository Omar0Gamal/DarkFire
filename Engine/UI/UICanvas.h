#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace Core::UI
{
	enum class CanvasScaleMode : uint8_t
	{
		ConstantPixelSize = 0,
		ScaleWithScreenSize,
		Expand
	};

	struct RectTransform
	{
		Vector2 anchorMin{ 0.5f, 0.5f };
		Vector2 anchorMax{ 0.5f, 0.5f };
		Vector2 pivot{ 0.5f, 0.5f };
		Vector2 anchoredPosition{ 0.0f, 0.0f };
		Vector2 sizeDelta{ 100.0f, 100.0f };
	};

	struct ComputedRect
	{
		float x = 0.0f;
		float y = 0.0f;
		float width = 0.0f;
		float height = 0.0f;

		[[nodiscard]] constexpr bool operator==(const ComputedRect& other) const noexcept
		{
			return x == other.x && y == other.y && width == other.width && height == other.height;
		}

		[[nodiscard]] constexpr bool operator!=(const ComputedRect& other) const noexcept
		{
			return !(*this == other);
		}

		[[nodiscard]] ComputedRect intersect(const ComputedRect& other) const noexcept
		{
			float left = (std::max)(x, other.x);
			float top = (std::max)(y, other.y);
			float right = (std::min)(x + width, other.x + other.width);
			float bottom = (std::min)(y + height, other.y + other.height);
			if (right <= left || bottom <= top)
			{
				return ComputedRect{ left, top, 0.0f, 0.0f };
			}
			return ComputedRect{ left, top, right - left, bottom - top };
		}

		[[nodiscard]] constexpr bool contains(float px, float py) const noexcept
		{
			return px >= x && px <= (x + width) && py >= y && py <= (y + height);
		}
	};

	class DF_API UICanvas
	{
	public:
		UICanvas() noexcept = default;
		~UICanvas() noexcept = default;

		void setReferenceResolution(uint32_t width, uint32_t height) noexcept;
		[[nodiscard]] Vector2 getReferenceResolution() const noexcept { return m_referenceResolution; }

		void setScaleMode(CanvasScaleMode mode, float matchWidthOrHeight = 0.5f) noexcept;
		[[nodiscard]] CanvasScaleMode getScaleMode() const noexcept { return m_scaleMode; }
		[[nodiscard]] float getMatchWidthOrHeight() const noexcept { return m_matchFactor; }

		void setSafeAreaMargins(float left, float right, float top, float bottom) noexcept;
		[[nodiscard]] Vector4 getSafeAreaMargins() const noexcept { return m_safeAreaMargins; }

		[[nodiscard]] ComputedRect getSafeAreaRect(uint32_t screenWidth, uint32_t screenHeight) const noexcept;
		[[nodiscard]] ComputedRect solveRect(const RectTransform& transform, const ComputedRect& parentRect) const noexcept;
		[[nodiscard]] float getCanvasScale(uint32_t screenWidth, uint32_t screenHeight) const noexcept;

	private:
		Vector2 m_referenceResolution{ 1920.0f, 1080.0f };
		CanvasScaleMode m_scaleMode = CanvasScaleMode::ScaleWithScreenSize;
		float m_matchFactor = 0.5f;
		Vector4 m_safeAreaMargins{ 0.0f, 0.0f, 0.0f, 0.0f };
	};
}
