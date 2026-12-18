#include "Engine/Platform/InputActionMap.h"
#include "Engine/Platform/Input.h"
#include "Engine/Core/Profiling/Profiler.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <cmath>
#include <algorithm>
#include "Engine/Core/Log/Log.h"

namespace df::platform
{
	InputModifierFlags InputActionMap::getActiveModifiers() noexcept
	{
		InputModifierFlags mods = InputModifierFlags::None;
		if (Input::isKeyPressed(KeyCode::LeftControl) || Input::isKeyPressed(KeyCode::RightControl))
		{
			mods |= InputModifierFlags::Ctrl;
		}
		if (Input::isKeyPressed(KeyCode::LeftShift) || Input::isKeyPressed(KeyCode::RightShift))
		{
			mods |= InputModifierFlags::Shift;
		}
		if (Input::isKeyPressed(KeyCode::LeftAlt) || Input::isKeyPressed(KeyCode::RightAlt))
		{
			mods |= InputModifierFlags::Alt;
		}
		return mods;
	}

	float InputActionMap::applyAxisResponseCurve(float rawValue, float deadzone, float sensitivity, float exponent,
		bool invert) noexcept
	{
		float absVal = std::abs(rawValue);
		if (absVal <= deadzone)
		{
			return 0.0f;
		}

		float sign = (rawValue >= 0.0f) ? 1.0f : -1.0f;
		float norm = (absVal - deadzone) / std::max(1.0f - deadzone, 0.0001f);
		norm = std::clamp(norm, 0.0f, 1.0f);

		float exp = (exponent > 0.0f) ? exponent : 1.0f;
		float curved = std::pow(norm, exp);
		float result = sign * curved * sensitivity;
		if (invert)
		{
			result = -result;
		}
		return std::clamp(result, -1.0f, 1.0f);
	}

	void InputActionMap::addAction(std::string_view actionName, const ActionBindingDesc& binding)
	{
		for (auto& entry : m_actions)
		{
			if (entry.name == actionName)
			{
				entry.bindings.push_back(binding);
				return;
			}
		}
		ActionEntry newEntry;
		newEntry.name = std::string(actionName);
		newEntry.bindings.push_back(binding);
		m_actions.push_back(std::move(newEntry));
	}

	void InputActionMap::addAxis(std::string_view axisName, const AxisBindingDesc& binding)
	{
		for (auto& entry : m_axes)
		{
			if (entry.name == axisName)
			{
				entry.bindings.push_back(binding);
				return;
			}
		}
		AxisEntry newEntry;
		newEntry.name = std::string(axisName);
		newEntry.bindings.push_back(binding);
		m_axes.push_back(std::move(newEntry));
	}

	void InputActionMap::addComposite2DAxis(std::string_view axisName, const Composite2DAxisBindingDesc& binding)
	{
		for (auto& entry : m_compositeAxes)
		{
			if (entry.name == axisName)
			{
				entry.bindings.push_back(binding);
				return;
			}
		}
		Composite2DAxisEntry newEntry;
		newEntry.name = std::string(axisName);
		newEntry.bindings.push_back(binding);
		m_compositeAxes.push_back(std::move(newEntry));
	}

	bool InputActionMap::isActionPressed(std::string_view actionName, uint32_t playerIndex) const noexcept
	{
		DF_PROFILE_SCOPE("InputActionMap::isActionPressed");
		InputModifierFlags activeMods = getActiveModifiers();
		for (size_t i = 0; i < m_actions.size(); ++i)
		{
			if (m_actions[i].name == actionName)
			{
				for (size_t b = 0; b < m_actions[i].bindings.size(); ++b)
				{
					const auto& binding = m_actions[i].bindings[b];
					if (binding.modifiers != InputModifierFlags::None)
					{
						if ((activeMods & binding.modifiers) != binding.modifiers)
						{
							continue;
						}
					}

					if (binding.key != KeyCode::Unknown && Input::isKeyPressed(binding.key))
					{
						return true;
					}
					if (binding.gamepadBtn != GamepadButton::Count &&
						Input::isGamepadButtonPressed(binding.gamepadBtn, playerIndex))
					{
						return true;
					}
				}
				return false;
			}
		}
		return false;
	}

	bool InputActionMap::isActionJustPressed(std::string_view actionName, uint32_t playerIndex) const noexcept
	{
		DF_PROFILE_SCOPE("InputActionMap::isActionJustPressed");
		InputModifierFlags activeMods = getActiveModifiers();
		for (size_t i = 0; i < m_actions.size(); ++i)
		{
			if (m_actions[i].name == actionName)
			{
				for (size_t b = 0; b < m_actions[i].bindings.size(); ++b)
				{
					const auto& binding = m_actions[i].bindings[b];
					if (binding.modifiers != InputModifierFlags::None)
					{
						if ((activeMods & binding.modifiers) != binding.modifiers)
						{
							continue;
						}
					}

					if (binding.key != KeyCode::Unknown && Input::isKeyJustPressed(binding.key))
					{
						return true;
					}
					if (binding.gamepadBtn != GamepadButton::Count &&
						Input::isGamepadButtonJustPressed(binding.gamepadBtn, playerIndex))
					{
						return true;
					}
				}
				return false;
			}
		}
		return false;
	}

	float InputActionMap::getAxis(std::string_view axisName, uint32_t playerIndex) const noexcept
	{
		DF_PROFILE_SCOPE("InputActionMap::getAxis");
		for (size_t i = 0; i < m_axes.size(); ++i)
		{
			if (m_axes[i].name == axisName)
			{
				float total = 0.0f;
				for (size_t b = 0; b < m_axes[i].bindings.size(); ++b)
				{
					const auto& binding = m_axes[i].bindings[b];
					float raw = 0.0f;
					if (binding.positiveKey != KeyCode::Unknown && Input::isKeyPressed(binding.positiveKey))
					{
						raw += 1.0f;
					}
					if (binding.negativeKey != KeyCode::Unknown && Input::isKeyPressed(binding.negativeKey))
					{
						raw -= 1.0f;
					}
					if (binding.gamepadAxis != GamepadAxis::Count)
					{
						raw += Input::getGamepadAxis(binding.gamepadAxis, playerIndex);
					}

					total += applyAxisResponseCurve(raw, binding.deadzone, binding.sensitivity, binding.exponent,
						binding.invert);
				}
				return std::clamp(total, -1.0f, 1.0f);
			}
		}
		return 0.0f;
	}

	df::Vector2 InputActionMap::getComposite2DAxis(std::string_view axisName, uint32_t playerIndex) const noexcept
	{
		DF_PROFILE_SCOPE("InputActionMap::getComposite2DAxis");
		for (size_t i = 0; i < m_compositeAxes.size(); ++i)
		{
			if (m_compositeAxes[i].name == axisName)
			{
				df::Vector2 result(0.0f, 0.0f);
				for (size_t b = 0; b < m_compositeAxes[i].bindings.size(); ++b)
				{
					const auto& binding = m_compositeAxes[i].bindings[b];
					float x = 0.0f;
					float y = 0.0f;
					if (binding.rightKey != KeyCode::Unknown && Input::isKeyPressed(binding.rightKey))
					{
						x += 1.0f;
					}
					if (binding.leftKey != KeyCode::Unknown && Input::isKeyPressed(binding.leftKey))
					{
						x -= 1.0f;
					}
					if (binding.upKey != KeyCode::Unknown && Input::isKeyPressed(binding.upKey))
					{
						y += 1.0f;
					}
					if (binding.downKey != KeyCode::Unknown && Input::isKeyPressed(binding.downKey))
					{
						y -= 1.0f;
					}

					if (binding.gamepadAxisX != GamepadAxis::Count)
					{
						x += Input::getGamepadAxis(binding.gamepadAxisX, playerIndex);
					}
					if (binding.gamepadAxisY != GamepadAxis::Count)
					{
						y += Input::getGamepadAxis(binding.gamepadAxisY, playerIndex);
					}

					if (binding.invertY)
					{
						y = -y;
					}

					float mag = std::sqrt(x * x + y * y);
					if (mag > binding.deadzone)
					{
						float normMag = (mag - binding.deadzone) / std::max(1.0f - binding.deadzone, 0.0001f);
						normMag = std::clamp(normMag, 0.0f, 1.0f);
						float exp = (binding.exponent > 0.0f) ? binding.exponent : 1.0f;
						float curvedMag = std::pow(normMag, exp) * binding.sensitivity;
						curvedMag = std::clamp(curvedMag, 0.0f, 1.0f);
						result.x += (x / mag) * curvedMag;
						result.y += (y / mag) * curvedMag;
					}
				}

				float totalMag = result.Length();
				if (totalMag > 1.0f)
				{
					result.Normalize();
				}
				return result;
			}
		}
		return df::Vector2(0.0f, 0.0f);
	}

	void InputActionMap::clear() noexcept
	{
		m_actions.clear();
		m_axes.clear();
		m_compositeAxes.clear();
	}

	bool InputActionMap::serializeJson(const std::filesystem::path& path) const
	{
		nlohmann::json root;
		root["actions"] = nlohmann::json::object();
		for (const auto& a : m_actions)
		{
			nlohmann::json arr = nlohmann::json::array();
			for (const auto& b : a.bindings)
			{
				nlohmann::json item;
				item["key"] = static_cast<uint16_t>(b.key);
				item["gamepadBtn"] = static_cast<uint8_t>(b.gamepadBtn);
				item["modifiers"] = static_cast<uint8_t>(b.modifiers);
				arr.push_back(item);
			}
			root["actions"][a.name] = arr;
		}

		root["axes"] = nlohmann::json::object();
		for (const auto& a : m_axes)
		{
			nlohmann::json arr = nlohmann::json::array();
			for (const auto& b : a.bindings)
			{
				nlohmann::json item;
				item["positiveKey"] = static_cast<uint16_t>(b.positiveKey);
				item["negativeKey"] = static_cast<uint16_t>(b.negativeKey);
				item["gamepadAxis"] = static_cast<uint8_t>(b.gamepadAxis);
				item["deadzone"] = b.deadzone;
				item["sensitivity"] = b.sensitivity;
				item["exponent"] = b.exponent;
				item["invert"] = b.invert;
				arr.push_back(item);
			}
			root["axes"][a.name] = arr;
		}

		if (path.has_parent_path())
		{
			std::filesystem::create_directories(path.parent_path());
		}

		std::ofstream out(path);
		if (!out.is_open()) return false;
		out << root.dump(4);
		return true;
	}

	bool InputActionMap::deserializeJson(const std::filesystem::path& path)
	{
		std::ifstream in(path);
		if (!in.is_open()) return false;

		nlohmann::json root = nlohmann::json::parse(in, nullptr, false);
		if (root.is_discarded())
		{
			DF_LOG_ERROR("Input", "Input action map is not valid JSON: {}", path.string());
			return false;
		}

		clear();

		if (root.contains("actions") && root["actions"].is_object())
		{
			for (auto it = root["actions"].begin(); it != root["actions"].end(); ++it)
			{
				std::string name = it.key();
				if (it.value().is_array())
				{
					for (const auto& item : it.value())
					{
						ActionBindingDesc desc{};
						desc.key = static_cast<KeyCode>(item.value("key", (uint16_t)0));
						desc.gamepadBtn =
							static_cast<GamepadButton>(item.value("gamepadBtn", (uint8_t)GamepadButton::Count));
						desc.modifiers = static_cast<InputModifierFlags>(item.value("modifiers", (uint8_t)0));
						addAction(name, desc);
					}
				}
			}
		}

		if (root.contains("axes") && root["axes"].is_object())
		{
			for (auto it = root["axes"].begin(); it != root["axes"].end(); ++it)
			{
				std::string name = it.key();
				if (it.value().is_array())
				{
					for (const auto& item : it.value())
					{
						AxisBindingDesc desc{};
						desc.positiveKey = static_cast<KeyCode>(item.value("positiveKey", (uint16_t)0));
						desc.negativeKey = static_cast<KeyCode>(item.value("negativeKey", (uint16_t)0));
						desc.gamepadAxis =
							static_cast<GamepadAxis>(item.value("gamepadAxis", (uint8_t)GamepadAxis::Count));
						desc.deadzone = item.value("deadzone", 0.15f);
						desc.sensitivity = item.value("sensitivity", 1.0f);
						desc.exponent = item.value("exponent", 1.0f);
						desc.invert = item.value("invert", false);
						addAxis(name, desc);
					}
				}
			}
		}

		return true;
	}
}
