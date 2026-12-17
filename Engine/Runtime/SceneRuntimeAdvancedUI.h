#pragma once
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components/RenderingComponents.h"
#include "Engine/Core/Scene/Components/WorldAuthoringComponents.h"
#include <memory>

namespace df::runtime
{
	/// Draws 3D world-space gizmos for DDGI probe grids and Baked Reflection Probe boxes.
	void drawProbePlacementGizmos(df::Scene& scene, bool showDDGIProbesGizmo, bool showReflectionProbeGizmo);

	/// Renders live-editing UI controls for Baked Reflection Probes, DDGI probe grids, and scene saving.
	void renderProbeLiveEditingControls(std::shared_ptr<df::Scene>& scene, df::PostProcessingComponent* pp,
		bool& showDDGIProbesGizmo, bool& showReflectionProbeGizmo, bool includeFineTuning);

	void renderAdvancedDeveloperToolsTab(std::shared_ptr<df::Scene>& scene, df::PostProcessingComponent* pp,
		df::EnvironmentComponent* env, bool& showDDGIProbesGizmo, bool& showReflectionProbeGizmo);
}
