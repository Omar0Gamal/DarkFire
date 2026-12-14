#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Core/Scene/Entity.h"
namespace Physics { class PhysicsWorld; }
#include <cstdint>

namespace Physics
{
	using Core::Vector3;
	using Core::Quaternion;

	struct DF_API CharacterControllerParams
	{
		float height = 1.8f;
		float radius = 0.4f;
		float stepHeight = 0.35f;
		float maxSlopeAngleRad = 0.785398f; // 45 degrees
		float skinWidth = 0.015f;
		float gravity = 9.81f;
		float groundAdhesionDistance = 0.4f;
		uint32_t maxSlideIterations = 4;
		float depenetrationMax = 0.05f;
		uint16_t layerMask = 0x7FFF; // Collides with layers 0..14 by default (layer 15 reserved for character)
		uint8_t characterLayer = 15;
	};

	class DF_API KinematicCharacterController
	{
	public:
		explicit KinematicCharacterController(const CharacterControllerParams& params = {});
		~KinematicCharacterController() = default;

		void move(Core::Scene& scene, PhysicsWorld& physics, Core::Entity characterEntity, const Vector3& displacement, float dt);

		[[nodiscard]] bool isGrounded() const noexcept { return m_isGrounded; }
		[[nodiscard]] Vector3 getGroundNormal() const noexcept { return m_groundNormal; }
		[[nodiscard]] Vector3 getVelocity() const noexcept { return m_velocity; }
		[[nodiscard]] Core::UUID getCurrentPlatformUuid() const noexcept { return m_currentPlatformUuid; }

		[[nodiscard]] const CharacterControllerParams& getParams() const noexcept { return m_params; }
		void setParams(const CharacterControllerParams& params) noexcept { m_params = params; }

	private:
		CharacterControllerParams m_params;
		bool m_isGrounded = false;
		Vector3 m_groundNormal{ 0.0f, 1.0f, 0.0f };
		Vector3 m_velocity{ 0.0f, 0.0f, 0.0f };
		Core::UUID m_currentPlatformUuid{};
	};
}
