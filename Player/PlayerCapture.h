#pragma once

#include "PlayerOptions.h"

namespace df::runtime
{
	class Application;
}

// Measurement captures for graphics work: frame sequences for Scripts/temporal_metrics.py and per-pass GPU
// timings. Both are opt-in through PlayerOptions and do nothing otherwise.
struct PlayerCaptureState
{
	int sequenceRequested = 0;
	int sequenceCaptured = 0;
};

// Queues the --sequence-dir screenshots and enables the GPU pass timer for --profile-out. Call before Application::run.
void beginPlayerCaptures(df::runtime::Application& app, const PlayerOptions& opts, PlayerCaptureState& state);

// Writes the --profile-out JSON and checks the sequence. Returns false when a requested capture failed.
bool finishPlayerCaptures(df::runtime::Application& app, const PlayerOptions& opts, const PlayerCaptureState& state);
