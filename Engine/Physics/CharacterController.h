#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Core/Scene/Entity.h"
#include "Engine/Core/Scene/Components/WorldAuthoringComponents.h"
namespace df::physics
{
	class PhysicsWorld;
}
#include <cstdint>

namespace df::physics
{
	using df::Quaternion;
	using df::Vector3;

	using df::CharacterControllerParams;

	class DF_API KinematicCharacterController
	{
	public:
		explicit KinematicCharacterController(const CharacterControllerParams& params = {});
		~KinematicCharacterController() = default;

		void move(df::Scene& scene, PhysicsWorld& physics, df::Entity characterEntity, const Vector3& displacement,
			float dt);

		[[nodiscard]] bool isGrounded() const noexcept { return m_isGrounded; }
		[[nodiscard]] Vector3 getGroundNormal() const noexcept { return m_groundNormal; }
		[[nodiscard]] Vector3 getVelocity() const noexcept { return m_velocity; }
		[[nodiscard]] df::UUID getCurrentPlatformUuid() const noexcept { return m_currentPlatformUuid; }

		[[nodiscard]] const CharacterControllerParams& getParams() const noexcept { return m_params; }
		void setParams(const CharacterControllerParams& params) noexcept { m_params = params; }

	private:
		CharacterControllerParams m_params;
		bool m_isGrounded = false;
		Vector3 m_groundNormal{0.0f, 1.0f, 0.0f};
		Vector3 m_velocity{0.0f, 0.0f, 0.0f};
		df::UUID m_currentPlatformUuid{};
	};
}
