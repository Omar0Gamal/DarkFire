#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/UI/UICanvas.h"
#include <algorithm>
#include <cstdint>
#include <vector>

namespace Core::UI
{
	enum class NavDirection : uint8_t
	{
		Up = 0,
		Down,
		Left,
		Right
	};

	enum class ColorblindMode : uint8_t
	{
		None = 0,
		Protanopia,
		Deuteranopia,
		Tritanopia
	};

	struct AccessibilitySettings
	{
		float textScaleMultiplier = 1.0f; // Clamped to [1.0f, 2.0f]
		bool highContrastMode = false;
		ColorblindMode colorblindMode = ColorblindMode::None;
	};

	struct FocusWidget
	{
		uint64_t widgetId = 0;
		ComputedRect bounds{};
		bool isFocusable = true;
		uint64_t explicitLinks[4]{ 0, 0, 0, 0 }; // [0]=Up, [1]=Down, [2]=Left, [3]=Right
	};

	class DF_API UIFocusNavigator
	{
	public:
		UIFocusNavigator();
		~UIFocusNavigator() = default;

		UIFocusNavigator(const UIFocusNavigator&) = delete;
		UIFocusNavigator& operator=(const UIFocusNavigator&) = delete;
		UIFocusNavigator(UIFocusNavigator&&) noexcept = default;
		UIFocusNavigator& operator=(UIFocusNavigator&&) noexcept = default;

		void registerWidget(const FocusWidget& widget);
		void clearWidgets() noexcept;

		bool navigate(NavDirection direction) noexcept;
		void onMouseHover(float mouseX, float mouseY) noexcept;

		void setFocusedWidget(uint64_t widgetId) noexcept { m_focusedWidgetId = widgetId; }
		[[nodiscard]] uint64_t getFocusedWidget() const noexcept { return m_focusedWidgetId; }
		[[nodiscard]] size_t getWidgetCount() const noexcept { return m_widgets.size(); }

		void setAccessibilitySettings(const AccessibilitySettings& settings) noexcept;
		[[nodiscard]] const AccessibilitySettings& getAccessibilitySettings() const noexcept { return m_accessibility; }

		[[nodiscard]] static Color applyColorblindFilter(const Color& input, ColorblindMode mode) noexcept;

	private:
		std::vector<FocusWidget> m_widgets;
		uint64_t m_focusedWidgetId = 0;
		AccessibilitySettings m_accessibility{};
	};
}
