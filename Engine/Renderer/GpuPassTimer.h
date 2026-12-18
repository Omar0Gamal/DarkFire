#pragma once

#include "Engine/Core/Defines.h"
#include <cstdint>
#include <string>
#include <vector>

namespace df::renderer
{
	// Per-pass GPU time from D3D11 timestamp queries. Off by default; when enabled it times the top-level pass
	// zones of each frame, reads results back three frames later and keeps running averages per pass name.
	class DF_API GpuPassTimer
	{
	public:
		struct PassAverage
		{
			std::string name;
			double averageMs = 0.0;
			uint32_t samples = 0;
		};

		GpuPassTimer() = default;
		~GpuPassTimer();
		GpuPassTimer(const GpuPassTimer&) = delete;
		GpuPassTimer& operator=(const GpuPassTimer&) = delete;

		// nativeDevice / nativeContext are ID3D11Device* / ID3D11DeviceContext*. Returns false when timing is
		// unavailable (no native device, e.g. the null RHI).
		bool enable(void* nativeDevice, void* nativeContext);
		[[nodiscard]] bool isEnabled() const noexcept { return m_device != nullptr; }

		// Frames before this index are not averaged (warm-up, shader compiles, history fill).
		void setSkipFrames(uint32_t frames) noexcept { m_skipFrames = frames; }

		void beginFrame();
		void endFrame();
		void beginPass(const char* name);
		void endPass();

		// Blocks until every frame still in flight is resolved.
		void flush();

		[[nodiscard]] const std::vector<PassAverage>& getPassAverages() const noexcept { return m_averages; }
		[[nodiscard]] double getAverageFrameMs() const noexcept;
		[[nodiscard]] uint32_t getResolvedFrameCount() const noexcept { return m_frameSamples; }

	private:
		static constexpr uint32_t kFramesInFlight = 4;
		static constexpr uint32_t kMaxPassesPerFrame = 64;

		struct PassQueries
		{
			const char* name = nullptr;
			void* begin = nullptr;
			void* end = nullptr;
		};

		struct FrameQueries
		{
			void* disjoint = nullptr;
			void* frameBegin = nullptr;
			void* frameEnd = nullptr;
			PassQueries passes[kMaxPassesPerFrame];
			uint32_t passCount = 0;
			uint32_t frameIndex = 0;
			bool pending = false;
		};

		void* createTimestampQuery() const;
		void resolve(FrameQueries& frame, bool wait);
		void addSample(const char* name, double ms);
		void release();

		void* m_device = nullptr;
		void* m_context = nullptr;
		FrameQueries m_frames[kFramesInFlight];
		uint32_t m_frameCounter = 0;
		uint32_t m_current = 0;
		uint32_t m_depth = 0;
		bool m_inFrame = false;
		uint32_t m_skipFrames = 0;
		std::vector<PassAverage> m_averages;
		double m_frameMsSum = 0.0;
		uint32_t m_frameSamples = 0;
	};
}
