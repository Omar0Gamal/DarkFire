#pragma once

#include "Engine/Core/Defines.h"
#include <cstddef>
#include <cstdint>

namespace Core::Profiling
{
    struct BenchmarkEntity
    {
        float transform[16] = {};
        float velocity[4] = {};
        uint64_t id = 0;
        uint32_t flags[6] = {};
    };

    struct FrameChurnResult
    {
        size_t frameCount = 0;
        size_t allocsPerFrame = 0;

        double crtTotalMs = 0.0;
        double crtAvgFrameMs = 0.0;
        double crtP99FrameMs = 0.0;
        double crtAvgLatencyNs = 0.0;
        size_t crtPeakMemoryKb = 0;

        double arenaTotalMs = 0.0;
        double arenaAvgFrameMs = 0.0;
        double arenaP99FrameMs = 0.0;
        double arenaAvgLatencyNs = 0.0;
        size_t arenaPeakMemoryKb = 0;

        double speedup = 0.0;
    };

    struct DynamicLifetimeResult
    {
        size_t waveCount = 0;
        size_t entitiesPerWave = 0;

        double crtTotalMs = 0.0;
        double crtAvgLatencyNs = 0.0;
        double crtP99WaveMs = 0.0;
        size_t crtPeakMemoryKb = 0;

        double poolTotalMs = 0.0;
        double poolAvgLatencyNs = 0.0;
        double poolP99WaveMs = 0.0;
        size_t poolPeakMemoryKb = 0;

        double speedup = 0.0;
    };

    struct ValidationResult
    {
        bool canaryCorruptionDetected = false;
        bool canaryRepairedSuccessfully = false;
        bool guardPageFaultCaught = false;
        bool leakDetectedSuccessfully = false;
        size_t detectedLeakCount = 0;
        bool allPassed = false;
    };

    struct BenchmarkSummary
    {
        FrameChurnResult frameChurn;
        DynamicLifetimeResult dynamicLifetime;
        ValidationResult validation;
    };

    class DF_API MemoryBenchmark
    {
    public:
        static FrameChurnResult RunFrameChurn(size_t frames = 1000, size_t allocsPerFrame = 10000);
        static DynamicLifetimeResult RunDynamicLifetime(size_t waves = 100, size_t entitiesPerWave = 5000);
        static ValidationResult RunValidationChecks();
        static BenchmarkSummary RunAll(size_t frames = 1000, size_t allocsPerFrame = 10000, size_t waves = 100, size_t entitiesPerWave = 5000);

        static void PrintReport(const BenchmarkSummary& summary);

        // camelCase aliases
        static FrameChurnResult runFrameChurn(size_t frames = 1000, size_t allocsPerFrame = 10000)
        {
            return RunFrameChurn(frames, allocsPerFrame);
        }
        static DynamicLifetimeResult runDynamicLifetime(size_t waves = 100, size_t entitiesPerWave = 5000)
        {
            return RunDynamicLifetime(waves, entitiesPerWave);
        }
        static ValidationResult runValidationChecks()
        {
            return RunValidationChecks();
        }
        static BenchmarkSummary runAll(size_t frames = 1000, size_t allocsPerFrame = 10000, size_t waves = 100, size_t entitiesPerWave = 5000)
        {
            return RunAll(frames, allocsPerFrame, waves, entitiesPerWave);
        }
        static void printReport(const BenchmarkSummary& summary)
        {
            PrintReport(summary);
        }
    };
}

namespace Core
{
    using MemoryBenchmark = Profiling::MemoryBenchmark;
}
