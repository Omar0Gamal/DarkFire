#pragma once

#include "Engine/Core/Math/Math.h"
#include <DirectXCollision.h>

namespace df::renderer
{
	// True when all eight corners of the local box lie outside the same clip plane of worldViewProj (reversed-Z,
	// so 0 <= z <= w is inside). Conservative: a box that straddles planes is kept.
	inline bool isOutsideClipVolume(const DirectX::BoundingBox& localBounds, const math::Matrix& worldViewProj)
	{
		DirectX::XMFLOAT3 corners[8];
		localBounds.GetCorners(corners);
		bool allNegX = true, allPosX = true;
		bool allNegY = true, allPosY = true;
		bool allNegZ = true, allPosZ = true;

		for (int i = 0; i < 8; ++i)
		{
			math::Vector4 p(corners[i].x, corners[i].y, corners[i].z, 1.0f);
			math::Vector4 clip = math::Vector4::Transform(p, worldViewProj);
			if (clip.x >= -clip.w) allNegX = false;
			if (clip.x <= clip.w) allPosX = false;
			if (clip.y >= -clip.w) allNegY = false;
			if (clip.y <= clip.w) allPosY = false;
			if (clip.z >= 0.0f) allNegZ = false;
			if (clip.z <= clip.w) allPosZ = false;
		}

		return allNegX || allPosX || allNegY || allPosY || allNegZ || allPosZ;
	}
}
