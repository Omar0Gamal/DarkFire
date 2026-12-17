#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Core/Scene/UUID.h"
#include <entt/entt.hpp>
#include <string>
#include <vector>
#include <cstdint>

namespace Core
{
	// ==========================================
	// Core Identity & Hierarchy Components
	// ==========================================

	struct DF_API IdentityComponent
	{
		UUID id;
		std::string name = "Entity";
		std::string tag = "Default";
		bool isActive = true;

		IdentityComponent() = default;
		explicit IdentityComponent(UUID uuid, std::string n = "Entity", std::string t = "Default", bool active = true)
			: id(uuid)
			, name(std::move(n))
			, tag(std::move(t))
			, isActive(active)
		{
		}
	};

	struct DF_API HierarchyComponent
	{
		entt::entity parent = entt::null;
		std::vector<entt::entity> children;

		HierarchyComponent() = default;
	};

	// Authored local transform
	struct DF_API TransformComponent
	{
		Vector3 position = Vector3(0.0f, 0.0f, 0.0f);
		Quaternion rotation = Quaternion(0.0f, 0.0f, 0.0f, 1.0f);
		Vector3 scale = Vector3(1.0f, 1.0f, 1.0f);
		Vector3 eulerDegrees = Vector3(0.0f, 0.0f, 0.0f); // Authoring & Inspector presentation

		Vector3 prevPosition = Vector3(0.0f, 0.0f, 0.0f);
		Quaternion prevRotation = Quaternion(0.0f, 0.0f, 0.0f, 1.0f);
		bool interpolate = false; // Explicit simulation tick ownership for sub-frame interpolation
		uint32_t teleportGeneration = 0;

		TransformComponent() = default;
		TransformComponent(const Vector3& pos, const Quaternion& rot, const Vector3& scl)
			: position(pos)
			, rotation(rot)
			, scale(scl)
			, prevPosition(pos)
			, prevRotation(rot)
		{
			Vector3 rads = rot.ToEuler();
			eulerDegrees = Vector3(Math::toDegrees(rads.x), Math::toDegrees(rads.y), Math::toDegrees(rads.z));
		}

		void syncPreviousTransform() noexcept
		{
			prevPosition = position;
			prevRotation = rotation;
		}

		void teleport(const Vector3& newPos) noexcept
		{
			position = newPos;
			prevPosition = newPos;
			++teleportGeneration;
		}

		void teleport(const Vector3& newPos, const Quaternion& newRot) noexcept
		{
			position = newPos;
			prevPosition = newPos;
			rotation = newRot;
			prevRotation = newRot;
			Vector3 rads = newRot.ToEuler();
			eulerDegrees = Vector3(Math::toDegrees(rads.x), Math::toDegrees(rads.y), Math::toDegrees(rads.z));
			++teleportGeneration;
		}

		Matrix getInterpolatedMatrix(float alpha) const noexcept
		{
			Vector3 p = Vector3::Lerp(prevPosition, position, alpha);
			Quaternion q = Quaternion::Slerp(prevRotation, rotation, alpha);
			return Math::createTransformTRS(p, q, scale);
		}

		Matrix getLocalMatrix() const noexcept { return Math::createTransformTRS(position, rotation, scale); }

		void setEulerDegrees(const Vector3& degs) noexcept
		{
			eulerDegrees = degs;
			rotation =
				Math::eulerToQuaternion(Math::toRadians(degs.x), Math::toRadians(degs.y), Math::toRadians(degs.z));
		}

		Vector3 getForward() const noexcept { return Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), rotation); }

		Vector3 getUp() const noexcept { return Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), rotation); }

		Vector3 getRight() const noexcept { return Vector3::Transform(Vector3(1.0f, 0.0f, 0.0f), rotation); }
	};

	// ==========================================
	// Runtime-Only Components (Ignored by Serializer & Scene Copy)
	// ==========================================

	struct DF_API WorldTransform
	{
		Matrix worldMatrix = DirectX::XMMatrixIdentity();
		bool isDirty = true;
	};

	struct DF_API PrefabInstanceComponent
	{
		uint64_t prefabGuid = 0;
		std::string prefabPath;
	};
}
