#pragma once
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components/RenderingComponents.h"
#include "Engine/Core/Scene/Components/WorldAuthoringComponents.h"
#include <memory>

namespace Runtime
{
	/// Draws 3D world-space gizmos for DDGI probe grids and Baked Reflection Probe boxes.
	void DrawProbePlacementGizmos(
		Core::Scene& scene,
		bool showDDGIProbesGizmo,
		bool showReflectionProbeGizmo
	);

	/// Renders live-editing UI controls for Baked Reflection Probes, DDGI probe grids, and scene saving.
	void RenderProbeLiveEditingControls(
		std::shared_ptr<Core::Scene>& scene,
		Core::PostProcessingComponent* pp,
		bool& showDDGIProbesGizmo,
		bool& showReflectionProbeGizmo,
		bool includeFineTuning
	);

	void RenderAdvancedDeveloperToolsTab(
		std::shared_ptr<Core::Scene>& scene,
		Core::PostProcessingComponent* pp,
		Core::EnvironmentComponent* env,
		bool& showDDGIProbesGizmo,
		bool& showReflectionProbeGizmo
	);
}
