#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Runtime/Application.h"

namespace df::profiling
{
	using FramePacingTelemetry = df::runtime::LatencyTelemetry;
	using FramePacingStats = df::runtime::FrameLatencyStats;
	using FramePacingSample = df::runtime::FrameLatencySample;
}
