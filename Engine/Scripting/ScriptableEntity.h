#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Scene/ScriptableEntityBase.h"
#include "Engine/Platform/Input.h"
#include "Engine/Platform/KeyCodes.h"

namespace df
{
	// Base class for gameplay scripts: ScriptableEntityBase plus input helpers.
	class DF_API ScriptableEntity : public ScriptableEntityBase
	{
	public:
		// Input Helpers
		bool isKeyDown(df::platform::KeyCode key) const { return df::platform::Input::isKeyPressed(key); }

		bool isKeyJustPressed(df::platform::KeyCode key) const { return df::platform::Input::isKeyJustPressed(key); }

		bool isKeyJustReleased(df::platform::KeyCode key) const { return df::platform::Input::isKeyJustReleased(key); }

		bool isMouseButtonDown(df::platform::MouseCode button) const
		{
			return df::platform::Input::isMouseButtonPressed(button);
		}

		Vector2 getMovementInput2D() const
		{
			Vector2 move(0.0f, 0.0f);
			if (isKeyDown(df::platform::KeyCode::W) || isKeyDown(df::platform::KeyCode::Up)) move.y += 1.0f;
			if (isKeyDown(df::platform::KeyCode::S) || isKeyDown(df::platform::KeyCode::Down)) move.y -= 1.0f;
			if (isKeyDown(df::platform::KeyCode::D) || isKeyDown(df::platform::KeyCode::Right)) move.x += 1.0f;
			if (isKeyDown(df::platform::KeyCode::A) || isKeyDown(df::platform::KeyCode::Left)) move.x -= 1.0f;
			if (move.LengthSquared() > 0.0f)
			{
				move.Normalize();
			}
			return move;
		}
	};
}
