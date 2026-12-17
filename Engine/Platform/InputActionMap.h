#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Platform/KeyCodes.h"
#include <string>
#include <string_view>
#include <vector>
#include <filesystem>
#include <cstdint>

namespace df::platform
{
	enum class InputModifierFlags : uint8_t
	{
		None = 0,
		Ctrl = 1 << 0,
		Shift = 1 << 1,
		Alt = 1 << 2
	};

	inline InputModifierFlags operator|(InputModifierFlags a, InputModifierFlags b) noexcept
	{
		return static_cast<InputModifierFlags>(static_cast<uint8_t>(a) | static_cast<uint8_t>(b));
	}

	inline InputModifierFlags operator&(InputModifierFlags a, InputModifierFlags b) noexcept
	{
		return static_cast<InputModifierFlags>(static_cast<uint8_t>(a) & static_cast<uint8_t>(b));
	}

	inline InputModifierFlags& operator|=(InputModifierFlags& a, InputModifierFlags b) noexcept
	{
		a = a | b;
		return a;
	}

	struct ActionBindingDesc
	{
		KeyCode key = KeyCode::Unknown;
		GamepadButton gamepadBtn = GamepadButton::Count;
		InputModifierFlags modifiers = InputModifierFlags::None;
	};

	struct AxisBindingDesc
	{
		KeyCode positiveKey = KeyCode::Unknown;
		KeyCode negativeKey = KeyCode::Unknown;
		GamepadAxis gamepadAxis = GamepadAxis::Count;
		float deadzone = 0.15f;
		float sensitivity = 1.0f;
		float exponent = 1.0f;
		bool invert = false;
	};

	struct Composite2DAxisBindingDesc
	{
		KeyCode upKey = KeyCode::Unknown;
		KeyCode downKey = KeyCode::Unknown;
		KeyCode leftKey = KeyCode::Unknown;
		KeyCode rightKey = KeyCode::Unknown;
		GamepadAxis gamepadAxisX = GamepadAxis::Count;
		GamepadAxis gamepadAxisY = GamepadAxis::Count;
		float deadzone = 0.15f;
		float sensitivity = 1.0f;
		float exponent = 1.0f;
		bool invertY = false;
	};

	class DF_API InputActionMap
	{
	public:
		InputActionMap() = default;
		~InputActionMap() = default;

		void addAction(std::string_view actionName, const ActionBindingDesc& binding);
		void addAxis(std::string_view axisName, const AxisBindingDesc& binding);
		void addComposite2DAxis(std::string_view axisName, const Composite2DAxisBindingDesc& binding);

		[[nodiscard]] bool isActionPressed(std::string_view actionName, uint32_t playerIndex = 0) const noexcept;
		[[nodiscard]] bool isActionJustPressed(std::string_view actionName, uint32_t playerIndex = 0) const noexcept;
		[[nodiscard]] float getAxis(std::string_view axisName, uint32_t playerIndex = 0) const noexcept;
		[[nodiscard]] df::Vector2 getComposite2DAxis(std::string_view axisName,
			uint32_t playerIndex = 0) const noexcept;

		bool serializeJson(const std::filesystem::path& path) const;
		bool deserializeJson(const std::filesystem::path& path);

		void clear() noexcept;

	private:
		static InputModifierFlags getActiveModifiers() noexcept;
		static float applyAxisResponseCurve(float rawValue, float deadzone, float sensitivity, float exponent,
			bool invert) noexcept;

		struct ActionEntry
		{
			std::string name;
			std::vector<ActionBindingDesc> bindings;
		};

		struct AxisEntry
		{
			std::string name;
			std::vector<AxisBindingDesc> bindings;
		};

		struct Composite2DAxisEntry
		{
			std::string name;
			std::vector<Composite2DAxisBindingDesc> bindings;
		};

		std::vector<ActionEntry> m_actions;
		std::vector<AxisEntry> m_axes;
		std::vector<Composite2DAxisEntry> m_compositeAxes;
	};
}
