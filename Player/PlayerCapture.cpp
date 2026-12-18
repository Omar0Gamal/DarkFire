#include "PlayerCapture.h"
#include "Engine/Core/EngineContext.h"
#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Runtime/Application.h"
#include <cstdio>
#include <filesystem>
#include <fstream>

void beginPlayerCaptures(df::runtime::Application& app, const PlayerOptions& opts, PlayerCaptureState& state)
{
	auto& log = df::EngineContext::get().log;
	if (!opts.sequenceDir.empty())
	{
		std::error_code ec;
		std::filesystem::create_directories(opts.sequenceDir, ec);
		for (int i = 0; i < opts.sequenceCount; ++i)
		{
			const int frame = opts.sequenceStart + i * opts.sequenceStep;
			char name[32];
			std::snprintf(name, sizeof(name), "frame_%05d.png", frame);
			const std::string path = (std::filesystem::path(opts.sequenceDir) / name).string();
			app.requestScreenshot(
				path, [&state](bool ok, const std::string&) { state.sequenceCaptured += ok ? 1 : 0; }, frame);
			++state.sequenceRequested;
		}
		log.info("Player", "Capturing {} frames from {} (step {}) into '{}'", opts.sequenceCount, opts.sequenceStart,
			opts.sequenceStep, opts.sequenceDir);
	}

	if (!opts.profileOutPath.empty())
	{
		const auto skip = static_cast<uint32_t>(std::max(opts.profileSkipFrames, 0));
		if (!app.getRenderer().enableGpuPassTimer(skip))
		{
			log.warn("Player", "GPU pass timing is not available on this device; --profile-out is ignored.");
		}
	}
	if (!opts.giReferenceDir.empty())
	{
		app.getRenderer().enableGIReference(static_cast<uint32_t>(std::max(opts.giReferenceStride, 1)));
	}
}

bool finishPlayerCaptures(df::runtime::Application& app, const PlayerOptions& opts, const PlayerCaptureState& state)
{
	auto& log = df::EngineContext::get().log;
	bool ok = true;
	if (state.sequenceRequested > 0 && state.sequenceCaptured != state.sequenceRequested)
	{
		log.error("Player", "Captured {} of {} sequence frames.", state.sequenceCaptured, state.sequenceRequested);
		ok = false;
	}

	auto& timer = app.getRenderer().getGpuPassTimer();
	if (!opts.profileOutPath.empty() && timer.isEnabled())
	{
		timer.flush();
		std::error_code ec;
		const std::filesystem::path out(opts.profileOutPath);
		if (out.has_parent_path()) std::filesystem::create_directories(out.parent_path(), ec);
		std::ofstream json(out);
		json << "{\n  \"frames\": " << timer.getResolvedFrameCount()
			 << ",\n  \"frameMs\": " << timer.getAverageFrameMs() << ",\n  \"passes\": {";
		const auto& passes = timer.getPassAverages();
		for (size_t i = 0; i < passes.size(); ++i)
		{
			json << (i ? ",\n" : "\n") << "    \"" << passes[i].name << "\": " << passes[i].averageMs;
		}
		json << "\n  }\n}\n";
		log.info("Player", "GPU frame {:.3f} ms over {} frames; profile written to '{}'", timer.getAverageFrameMs(),
			timer.getResolvedFrameCount(), opts.profileOutPath);
		ok = ok && timer.getResolvedFrameCount() > 0;
	}
	if (!opts.giReferenceDir.empty() && !app.getRenderer().saveGIReference(opts.giReferenceDir))
	{
		log.error("Player", "GI reference was not written (DDGI disabled or the shader failed to compile?).");
		ok = false;
	}
	return ok;
}
