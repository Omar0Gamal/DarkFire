#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/RHI/IRHI.h"
#include "Editor/SelectionContext.h"
#include <imgui.h>
#include <memory>

namespace df::editor
{
	namespace ViewportOverlays
	{
		bool projectClippedSegment(const df::Vector3& p0, const df::Vector3& p1, const df::Matrix& viewProj,
			float startX, float startY, float vpW, float vpH, ImVec2& out0, ImVec2& out1);

		void drawGrid3D(const df::Matrix& viewProj, const df::Vector3& cameraPos, float startX, float startY,
			float vpW, float vpH);

		void drawViewportIcons(df::Scene* scene, SelectionContext& selection, const df::Matrix& viewProj,
			float startX, float startY, float vpW, float vpH, bool viewportHovered);

		void drawSelectionWireframes(const SelectionContext& selection, const df::Matrix& viewProj, float startX,
			float startY, float vpW, float vpH);

		void drawOrientationGizmo(const df::Matrix& viewMat, const df::Vector2& viewportPos,
			const df::Vector2& viewportSize);

		void drawCameraPiP(std::shared_ptr<df::rhi::IGpuTexture> gameViewportTexture,
			const df::Vector2& viewportPos, const df::Vector2& viewportSize);
	}
}
