#include "Engine/UI/UICanvas.h"
#include "Engine/Core/Profiling/Profiler.h"

namespace Core::UI
{
	void UICanvas::setReferenceResolution(uint32_t width, uint32_t height) noexcept
	{
		m_referenceResolution = Vector2(static_cast<float>(width), static_cast<float>(height));
	}

	void UICanvas::setScaleMode(CanvasScaleMode mode, float matchWidthOrHeight) noexcept
	{
		m_scaleMode = mode;
		m_matchFactor = std::clamp(matchWidthOrHeight, 0.0f, 1.0f);
	}

	void UICanvas::setSafeAreaMargins(float left, float right, float top, float bottom) noexcept
	{
		m_safeAreaMargins = Vector4(left, right, top, bottom);
	}

	ComputedRect UICanvas::getSafeAreaRect(uint32_t screenWidth, uint32_t screenHeight) const noexcept
	{
		const float sw = static_cast<float>(screenWidth);
		const float sh = static_cast<float>(screenHeight);

		// Interpret <= 1.0f as normalized fraction, > 1.0f as absolute pixels
		const float left = (m_safeAreaMargins.x <= 1.0f && m_safeAreaMargins.x > 0.0f) ? (m_safeAreaMargins.x * sw)
																					   : m_safeAreaMargins.x;
		const float right = (m_safeAreaMargins.y <= 1.0f && m_safeAreaMargins.y > 0.0f) ? (m_safeAreaMargins.y * sw)
																						: m_safeAreaMargins.y;
		const float top = (m_safeAreaMargins.z <= 1.0f && m_safeAreaMargins.z > 0.0f) ? (m_safeAreaMargins.z * sh)
																					  : m_safeAreaMargins.z;
		const float bottom = (m_safeAreaMargins.w <= 1.0f && m_safeAreaMargins.w > 0.0f) ? (m_safeAreaMargins.w * sh)
																						 : m_safeAreaMargins.w;

		ComputedRect r{};
		r.x = left;
		r.y = top;
		r.width = (std::max)(0.0f, sw - left - right);
		r.height = (std::max)(0.0f, sh - top - bottom);
		return r;
	}

	ComputedRect UICanvas::solveRect(const RectTransform& transform, const ComputedRect& parentRect) const noexcept
	{
		DF_PROFILE_SCOPE("UICanvas::solveRect");
		// Compute parent anchor bounds in absolute coordinates
		const float parentAnchorMinX = parentRect.x + transform.anchorMin.x * parentRect.width;
		const float parentAnchorMaxX = parentRect.x + transform.anchorMax.x * parentRect.width;
		const float parentAnchorMinY = parentRect.y + transform.anchorMin.y * parentRect.height;
		const float parentAnchorMaxY = parentRect.y + transform.anchorMax.y * parentRect.height;

		const float anchorSpanX = parentAnchorMaxX - parentAnchorMinX;
		const float anchorSpanY = parentAnchorMaxY - parentAnchorMinY;

		ComputedRect resolved{};
		resolved.width = anchorSpanX + transform.sizeDelta.x;
		resolved.height = anchorSpanY + transform.sizeDelta.y;

		const float anchorPivotX = parentAnchorMinX + anchorSpanX * transform.pivot.x;
		const float anchorPivotY = parentAnchorMinY + anchorSpanY * transform.pivot.y;

		resolved.x = anchorPivotX + transform.anchoredPosition.x - transform.pivot.x * resolved.width;
		resolved.y = anchorPivotY + transform.anchoredPosition.y - transform.pivot.y * resolved.height;

		return resolved;
	}

	float UICanvas::getCanvasScale(uint32_t screenWidth, uint32_t screenHeight) const noexcept
	{
		const float wActual = static_cast<float>(screenWidth);
		const float hActual = static_cast<float>(screenHeight);

		if (m_scaleMode == CanvasScaleMode::ConstantPixelSize)
		{
			return 1.0f;
		}

		if (m_referenceResolution.x <= 0.0f || m_referenceResolution.y <= 0.0f)
		{
			return 1.0f;
		}

		if (m_scaleMode == CanvasScaleMode::ScaleWithScreenSize)
		{
			// S = (W_actual^(1-w) * H_actual^w) / (W_ref^(1-w) * H_ref^w)
			const float logW = std::log2(wActual / m_referenceResolution.x);
			const float logH = std::log2(hActual / m_referenceResolution.y);
			const float logScale = (1.0f - m_matchFactor) * logW + m_matchFactor * logH;
			return std::exp2(logScale);
		}

		// Expand: min(scaleX, scaleY)
		const float scaleX = wActual / m_referenceResolution.x;
		const float scaleY = hActual / m_referenceResolution.y;
		return (std::min)(scaleX, scaleY);
	}
}
