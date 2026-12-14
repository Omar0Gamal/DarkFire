#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Runtime/Application.h"

namespace Core::Profiling
{
	using FramePacingTelemetry = Runtime::LatencyTelemetry;
	using FramePacingStats = Runtime::FrameLatencyStats;
	using FramePacingSample = Runtime::FrameLatencySample;
}
