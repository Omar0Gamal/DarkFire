#include "Engine/UI/UIFocusNavigator.h"
#include "Engine/Core/Profiling/Profiler.h"
#include <cmath>
#include <limits>

namespace df::ui
{
	UIFocusNavigator::UIFocusNavigator()
	{
		m_widgets.reserve(256);
	}

	void UIFocusNavigator::registerWidget(const FocusWidget& widget)
	{
		for (auto& w : m_widgets)
		{
			if (w.widgetId == widget.widgetId)
			{
				w = widget;
				return;
			}
		}
		m_widgets.push_back(widget);
	}

	void UIFocusNavigator::clearWidgets() noexcept
	{
		m_widgets.clear();
		m_focusedWidgetId = 0;
	}

	namespace
	{
		const FocusWidget* findWidget(const std::vector<FocusWidget>& widgets, uint64_t widgetId) noexcept
		{
			for (const auto& w : widgets)
			{
				if (w.widgetId == widgetId)
				{
					return &w;
				}
			}
			return nullptr;
		}

		// Spatial navigation score, deltaPrimary + 2 * deltaPerpendicular, or a negative value when the offset
		// (dx, dy) from the current widget does not point in the requested direction.
		float directionalScore(NavDirection direction, float dx, float dy) noexcept
		{
			switch (direction)
			{
				case NavDirection::Up:
					return dy < -0.001f ? -dy + 2.0f * std::abs(dx) : -1.0f;
				case NavDirection::Down:
					return dy > 0.001f ? dy + 2.0f * std::abs(dx) : -1.0f;
				case NavDirection::Left:
					return dx < -0.001f ? -dx + 2.0f * std::abs(dy) : -1.0f;
				case NavDirection::Right:
					return dx > 0.001f ? dx + 2.0f * std::abs(dy) : -1.0f;
			}
			return -1.0f;
		}
	}

	bool UIFocusNavigator::navigate(NavDirection direction) noexcept
	{
		DF_PROFILE_SCOPE("UIFocusNavigator::navigate");
		if (m_widgets.empty()) return false;

		// 1. Locate currently focused widget; with none, focus the first focusable one.
		const FocusWidget* current = m_focusedWidgetId != 0 ? findWidget(m_widgets, m_focusedWidgetId) : nullptr;
		if (!current)
		{
			for (const auto& w : m_widgets)
			{
				if (w.isFocusable)
				{
					m_focusedWidgetId = w.widgetId;
					return true;
				}
			}
			return false;
		}

		// 2. Explicit link override
		const size_t dirIdx = static_cast<size_t>(direction);
		if (dirIdx < 4 && current->explicitLinks[dirIdx] != 0)
		{
			const uint64_t targetId = current->explicitLinks[dirIdx];
			for (const auto& w : m_widgets)
			{
				if (w.widgetId == targetId && w.isFocusable)
				{
					m_focusedWidgetId = targetId;
					return true;
				}
			}
		}

		// 3. Closest focusable widget in that direction by spatial score.
		const float currentCenterX = current->bounds.x + current->bounds.width * 0.5f;
		const float currentCenterY = current->bounds.y + current->bounds.height * 0.5f;

		float bestScore = (std::numeric_limits<float>::max)();
		uint64_t bestCandidateId = 0;
		for (const auto& candidate : m_widgets)
		{
			if (candidate.widgetId == current->widgetId || !candidate.isFocusable) continue;

			const float dx = candidate.bounds.x + candidate.bounds.width * 0.5f - currentCenterX;
			const float dy = candidate.bounds.y + candidate.bounds.height * 0.5f - currentCenterY;
			const float score = directionalScore(direction, dx, dy);
			if (score >= 0.0f && score < bestScore)
			{
				bestScore = score;
				bestCandidateId = candidate.widgetId;
			}
		}

		if (bestCandidateId != 0)
		{
			m_focusedWidgetId = bestCandidateId;
			return true;
		}
		return false;
	}

	void UIFocusNavigator::onMouseHover(float mouseX, float mouseY) noexcept
	{
		for (const auto& widget : m_widgets)
		{
			if (widget.isFocusable && widget.bounds.contains(mouseX, mouseY))
			{
				m_focusedWidgetId = widget.widgetId;
				break;
			}
		}
	}

	void UIFocusNavigator::setAccessibilitySettings(const AccessibilitySettings& settings) noexcept
	{
		m_accessibility = settings;
		m_accessibility.textScaleMultiplier = std::clamp(settings.textScaleMultiplier, 1.0f, 2.0f);
	}

	Color UIFocusNavigator::applyColorblindFilter(const Color& input, ColorblindMode mode) noexcept
	{
		switch (mode)
		{
			case ColorblindMode::None:
				return input;
			case ColorblindMode::Protanopia:
			{
				const float r = input.x * 0.56667f + input.y * 0.43333f;
				const float g = input.x * 0.55833f + input.y * 0.44167f;
				const float b = input.y * 0.24167f + input.z * 0.75833f;
				return Color(r, g, b, input.w);
			}
			case ColorblindMode::Deuteranopia:
			{
				const float r = input.x * 0.62500f + input.y * 0.37500f;
				const float g = input.x * 0.70000f + input.y * 0.30000f;
				const float b = input.y * 0.30000f + input.z * 0.70000f;
				return Color(r, g, b, input.w);
			}
			case ColorblindMode::Tritanopia:
			{
				const float r = input.x * 0.95000f + input.y * 0.05000f;
				const float g = input.y * 0.43333f + input.z * 0.56667f;
				const float b = input.y * 0.47500f + input.z * 0.52500f;
				return Color(r, g, b, input.w);
			}
		}
		return input;
	}
}
