#include "Engine/Core/Profiling/MemoryBenchmark.h"
#include "Engine/Core/Memory/FrameArena.h"
#include "Engine/Core/Memory/PoolAllocator.h"
#include "Engine/Core/Memory/TrackedAllocator.h"
#include "Engine/Core/Memory/MemorySystem.h"
#include "Engine/Core/Memory/PlatformMemory.h"
#include "Engine/Core/Log/Log.h"

#include <chrono>
#include <vector>
#include <algorithm>
#include <iostream>
#include <iomanip>
#include <cstdlib>

namespace Core::Profiling
{
    FrameChurnResult MemoryBenchmark::RunFrameChurn(size_t frames, size_t allocsPerFrame)
    {
        FrameChurnResult res{};
        res.frameCount = frames;
        res.allocsPerFrame = allocsPerFrame;

        std::vector<void*> crtPtrs(allocsPerFrame);
        std::vector<double> crtFrameTimes(frames);

        // Warm up
        for (size_t i = 0; i < 100; ++i)
        {
            void* p = std::malloc(64);
            std::free(p);
        }

        // Calculate expected bytes per frame
        size_t totalBytesPerFrame = 0;
        for (size_t i = 0; i < allocsPerFrame; ++i)
        {
            totalBytesPerFrame += 16 + ((i * 37) % 496);
        }
        res.crtPeakMemoryKb = totalBytesPerFrame / 1024;

        // 1. Benchmark CRT malloc / free
        auto crtStart = std::chrono::high_resolution_clock::now();
        for (size_t f = 0; f < frames; ++f)
        {
            auto fStart = std::chrono::high_resolution_clock::now();
            for (size_t i = 0; i < allocsPerFrame; ++i)
            {
                size_t sz = 16 + ((i * 37) % 496);
                void* p = std::malloc(sz);
                *static_cast<volatile uint8_t*>(p) = 0xAA;
                crtPtrs[i] = p;
            }
            for (size_t i = 0; i < allocsPerFrame; ++i)
            {
                std::free(crtPtrs[i]);
            }
            auto fEnd = std::chrono::high_resolution_clock::now();
            crtFrameTimes[f] = std::chrono::duration<double, std::milli>(fEnd - fStart).count();
        }
        auto crtEnd = std::chrono::high_resolution_clock::now();
        res.crtTotalMs = std::chrono::duration<double, std::milli>(crtEnd - crtStart).count();
        res.crtAvgFrameMs = res.crtTotalMs / static_cast<double>(frames);
        res.crtAvgLatencyNs = (res.crtTotalMs * 1e6) / static_cast<double>(frames * allocsPerFrame);

        std::sort(crtFrameTimes.begin(), crtFrameTimes.end());
        size_t p99Idx = static_cast<size_t>(static_cast<double>(frames) * 0.99);
        res.crtP99FrameMs = crtFrameTimes[std::min(p99Idx, frames - 1)];

        // 2. Benchmark FrameArena bump allocation
        size_t arenaCapacity = PlatformMemory::AlignUp(totalBytesPerFrame * 2, 64 * 1024);
        FrameArena arena(arenaCapacity);
        res.arenaPeakMemoryKb = arenaCapacity / 1024;

        std::vector<double> arenaFrameTimes(frames);

        auto arenaStart = std::chrono::high_resolution_clock::now();
        for (size_t f = 0; f < frames; ++f)
        {
            auto fStart = std::chrono::high_resolution_clock::now();
            for (size_t i = 0; i < allocsPerFrame; ++i)
            {
                size_t sz = 16 + ((i * 37) % 496);
                void* p = arena.allocate(sz, 16);
                *static_cast<volatile uint8_t*>(p) = 0xAA;
            }
            arena.reset();
            auto fEnd = std::chrono::high_resolution_clock::now();
            arenaFrameTimes[f] = std::chrono::duration<double, std::milli>(fEnd - fStart).count();
        }
        auto arenaEnd = std::chrono::high_resolution_clock::now();
        res.arenaTotalMs = std::chrono::duration<double, std::milli>(arenaEnd - arenaStart).count();
        res.arenaAvgFrameMs = res.arenaTotalMs / static_cast<double>(frames);
        res.arenaAvgLatencyNs = (res.arenaTotalMs * 1e6) / static_cast<double>(frames * allocsPerFrame);

        std::sort(arenaFrameTimes.begin(), arenaFrameTimes.end());
        res.arenaP99FrameMs = arenaFrameTimes[std::min(p99Idx, frames - 1)];

        res.speedup = (res.arenaTotalMs > 0.0) ? (res.crtTotalMs / res.arenaTotalMs) : 1.0;
        return res;
    }

    DynamicLifetimeResult MemoryBenchmark::RunDynamicLifetime(size_t waves, size_t entitiesPerWave)
    {
        DynamicLifetimeResult res{};
        res.waveCount = waves;
        res.entitiesPerWave = entitiesPerWave;

        std::vector<double> crtWaveTimes(waves);
        std::vector<BenchmarkEntity*> crtEntities;
        crtEntities.reserve(entitiesPerWave * 2);

        size_t totalOps = 0;

        // 1. CRT new / delete
        auto crtStart = std::chrono::high_resolution_clock::now();
        for (size_t w = 0; w < waves; ++w)
        {
            auto wStart = std::chrono::high_resolution_clock::now();

            // Spawn entities
            for (size_t i = 0; i < entitiesPerWave; ++i)
            {
                auto* entity = new BenchmarkEntity();
                entity->id = w * entitiesPerWave + i;
                entity->transform[0] = 1.0f;
                crtEntities.push_back(entity);
                ++totalOps;
            }

            // Kill ~50%
            size_t toKill = crtEntities.size() / 2;
            for (size_t i = 0; i < toKill; ++i)
            {
                delete crtEntities.back();
                crtEntities.pop_back();
                ++totalOps;
            }

            auto wEnd = std::chrono::high_resolution_clock::now();
            crtWaveTimes[w] = std::chrono::duration<double, std::milli>(wEnd - wStart).count();
        }

        for (auto* entity : crtEntities)
        {
            delete entity;
            ++totalOps;
        }
        crtEntities.clear();

        auto crtEnd = std::chrono::high_resolution_clock::now();
        res.crtTotalMs = std::chrono::duration<double, std::milli>(crtEnd - crtStart).count();
        res.crtAvgLatencyNs = (res.crtTotalMs * 1e6) / static_cast<double>(totalOps);
        res.crtPeakMemoryKb = (entitiesPerWave * 2 * sizeof(BenchmarkEntity)) / 1024;

        std::sort(crtWaveTimes.begin(), crtWaveTimes.end());
        size_t p99Idx = static_cast<size_t>(static_cast<double>(waves) * 0.99);
        res.crtP99WaveMs = crtWaveTimes[std::min(p99Idx, waves - 1)];

        // 2. PoolAllocator
        PoolAllocator pool(sizeof(BenchmarkEntity), 4096, alignof(BenchmarkEntity));
        std::vector<double> poolWaveTimes(waves);
        std::vector<BenchmarkEntity*> poolEntities;
        poolEntities.reserve(entitiesPerWave * 2);
        size_t poolOps = 0;

        auto poolStart = std::chrono::high_resolution_clock::now();
        for (size_t w = 0; w < waves; ++w)
        {
            auto wStart = std::chrono::high_resolution_clock::now();

            // Spawn entities
            for (size_t i = 0; i < entitiesPerWave; ++i)
            {
                auto* entity = pool.create<BenchmarkEntity>();
                entity->id = w * entitiesPerWave + i;
                entity->transform[0] = 1.0f;
                poolEntities.push_back(entity);
                ++poolOps;
            }

            // Kill ~50%
            size_t toKill = poolEntities.size() / 2;
            for (size_t i = 0; i < toKill; ++i)
            {
                pool.destroy(poolEntities.back());
                poolEntities.pop_back();
                ++poolOps;
            }

            auto wEnd = std::chrono::high_resolution_clock::now();
            poolWaveTimes[w] = std::chrono::duration<double, std::milli>(wEnd - wStart).count();
        }

        for (auto* entity : poolEntities)
        {
            pool.destroy(entity);
            ++poolOps;
        }
        poolEntities.clear();

        auto poolEnd = std::chrono::high_resolution_clock::now();
        res.poolTotalMs = std::chrono::duration<double, std::milli>(poolEnd - poolStart).count();
        res.poolAvgLatencyNs = (res.poolTotalMs * 1e6) / static_cast<double>(poolOps);
        res.poolPeakMemoryKb = (pool.getPageCount() * pool.getBlocksPerPage() * pool.getBlockSize()) / 1024;

        std::sort(poolWaveTimes.begin(), poolWaveTimes.end());
        res.poolP99WaveMs = poolWaveTimes[std::min(p99Idx, waves - 1)];

        res.speedup = (res.poolTotalMs > 0.0) ? (res.crtTotalMs / res.poolTotalMs) : 1.0;
        return res;
    }

    ValidationResult MemoryBenchmark::RunValidationChecks()
    {
        ValidationResult res{};

        // 1. Boundary overflow on TrackedAllocator
        TrackedAllocator& tracked = MemorySystem::GetTrackedAllocator();
        tracked.setSuppressCorruptionAssert(true);
        void* overflowPtr = tracked.allocateTracked(128, 16, MemoryTag::Default, __FILE__, __LINE__, false);
        if (overflowPtr)
        {
            bool initiallyValid = tracked.validateAllocation(overflowPtr);

            // Intentionally overwrite the tail canary
            uint8_t* bytePtr = static_cast<uint8_t*>(overflowPtr);
            bytePtr[128] = 0xAA; // Corrupt first byte of 0xDEADBEEF

            bool detectedCorruption = !tracked.validateAllocation(overflowPtr);
            res.canaryCorruptionDetected = initiallyValid && detectedCorruption;

            // Repair canaries and cleanly deallocate
            res.canaryRepairedSuccessfully = tracked.repairCanaries(overflowPtr);
            tracked.deallocate(overflowPtr);
        }
        tracked.setSuppressCorruptionAssert(false);

        // 2. Hardware guard page SEH write check
        {
            FrameArena arena(64 * 1024);
            void* guardAddress = arena.getGuardPageAddress();
            res.guardPageFaultCaught = PlatformMemory::TestGuardPageFault(guardAddress);
        }

        // 3. Intentional leak check
        {
            void* leakPtr = tracked.allocateTracked(256, 16, MemoryTag::Physics, __FILE__, __LINE__, true);
            size_t leaks = MemorySystem::DumpLeaks();
            res.detectedLeakCount = leaks;
            res.leakDetectedSuccessfully = (leaks >= 1);

            // Free the intentional leak so 0 leaks remain
            tracked.deallocate(leakPtr);
        }

        res.allPassed = res.canaryCorruptionDetected &&
                        res.canaryRepairedSuccessfully &&
                        res.guardPageFaultCaught &&
                        res.leakDetectedSuccessfully;

        return res;
    }

    BenchmarkSummary MemoryBenchmark::RunAll(size_t frames, size_t allocsPerFrame, size_t waves, size_t entitiesPerWave)
    {
        BenchmarkSummary summary{};
        summary.frameChurn = RunFrameChurn(frames, allocsPerFrame);
        summary.dynamicLifetime = RunDynamicLifetime(waves, entitiesPerWave);
        summary.validation = RunValidationChecks();
        PrintReport(summary);
        return summary;
    }

    void MemoryBenchmark::PrintReport(const BenchmarkSummary& summary)
    {
        std::cout << "\n";
        std::cout << "====================================================================================================\n";
        std::cout << "                        DARKFIRE ENGINE MEMORY & PROFILING BENCHMARK REPORT                         \n";
        std::cout << "====================================================================================================\n";

        // Scenario 1
        std::cout << "Scenario 1: Transient Frame Churn (" << summary.frameChurn.frameCount << " Frames x "
                  << summary.frameChurn.allocsPerFrame << " Allocs/Frame = "
                  << (summary.frameChurn.frameCount * summary.frameChurn.allocsPerFrame) << " Allocs)\n";
        std::cout << "----------------------------------------------------------------------------------------------------\n";
        std::cout << std::left << std::setw(30) << "  Metric"
                  << std::setw(22) << "CRT malloc/free"
                  << std::setw(24) << "FrameArena (Bump)"
                  << "Improvement\n";
        std::cout << "----------------------------------------------------------------------------------------------------\n";

        std::cout << std::left << std::setw(30) << "  Total CPU Time"
                  << std::setw(22) << (std::to_string(summary.frameChurn.crtTotalMs) + " ms")
                  << std::setw(24) << (std::to_string(summary.frameChurn.arenaTotalMs) + " ms")
                  << std::fixed << std::setprecision(2) << summary.frameChurn.speedup << "x faster\n";

        std::cout << std::left << std::setw(30) << "  Average Frame Time"
                  << std::setw(22) << (std::to_string(summary.frameChurn.crtAvgFrameMs) + " ms")
                  << std::setw(24) << (std::to_string(summary.frameChurn.arenaAvgFrameMs) + " ms")
                  << std::fixed << std::setprecision(2) << (summary.frameChurn.crtAvgFrameMs / (summary.frameChurn.arenaAvgFrameMs > 0 ? summary.frameChurn.arenaAvgFrameMs : 1.0)) << "x faster\n";

        std::cout << std::left << std::setw(30) << "  1% Lows (P99 Frame Time)"
                  << std::setw(22) << (std::to_string(summary.frameChurn.crtP99FrameMs) + " ms")
                  << std::setw(24) << (std::to_string(summary.frameChurn.arenaP99FrameMs) + " ms")
                  << std::fixed << std::setprecision(2) << (summary.frameChurn.crtP99FrameMs / (summary.frameChurn.arenaP99FrameMs > 0 ? summary.frameChurn.arenaP99FrameMs : 1.0)) << "x faster\n";

        std::cout << std::left << std::setw(30) << "  Average Latency"
                  << std::setw(22) << (std::to_string(summary.frameChurn.crtAvgLatencyNs) + " ns")
                  << std::setw(24) << (std::to_string(summary.frameChurn.arenaAvgLatencyNs) + " ns")
                  << std::fixed << std::setprecision(2) << (summary.frameChurn.crtAvgLatencyNs / (summary.frameChurn.arenaAvgLatencyNs > 0 ? summary.frameChurn.arenaAvgLatencyNs : 1.0)) << "x faster\n";

        std::cout << std::left << std::setw(30) << "  Peak Memory Usage"
                  << std::setw(22) << (std::to_string(summary.frameChurn.crtPeakMemoryKb) + " KB")
                  << std::setw(24) << (std::to_string(summary.frameChurn.arenaPeakMemoryKb) + " KB")
                  << "Zero Fragmentation\n";

        // Scenario 2
        std::cout << "\n----------------------------------------------------------------------------------------------------\n";
        std::cout << "Scenario 2: Dynamic Lifetime Churn (" << summary.dynamicLifetime.waveCount << " Waves x "
                  << summary.dynamicLifetime.entitiesPerWave << " Entities = BenchmarkEntity [112 bytes])\n";
        std::cout << "----------------------------------------------------------------------------------------------------\n";
        std::cout << std::left << std::setw(30) << "  Metric"
                  << std::setw(22) << "Global new/delete"
                  << std::setw(24) << "PoolAllocator (Slab)"
                  << "Improvement\n";
        std::cout << "----------------------------------------------------------------------------------------------------\n";

        std::cout << std::left << std::setw(30) << "  Total CPU Time"
                  << std::setw(22) << (std::to_string(summary.dynamicLifetime.crtTotalMs) + " ms")
                  << std::setw(24) << (std::to_string(summary.dynamicLifetime.poolTotalMs) + " ms")
                  << std::fixed << std::setprecision(2) << summary.dynamicLifetime.speedup << "x faster\n";

        std::cout << std::left << std::setw(30) << "  1% Lows (P99 Wave Time)"
                  << std::setw(22) << (std::to_string(summary.dynamicLifetime.crtP99WaveMs) + " ms")
                  << std::setw(24) << (std::to_string(summary.dynamicLifetime.poolP99WaveMs) + " ms")
                  << std::fixed << std::setprecision(2) << (summary.dynamicLifetime.crtP99WaveMs / (summary.dynamicLifetime.poolP99WaveMs > 0 ? summary.dynamicLifetime.poolP99WaveMs : 1.0)) << "x faster\n";

        std::cout << std::left << std::setw(30) << "  Average Alloc/Free Latency"
                  << std::setw(22) << (std::to_string(summary.dynamicLifetime.crtAvgLatencyNs) + " ns")
                  << std::setw(24) << (std::to_string(summary.dynamicLifetime.poolAvgLatencyNs) + " ns")
                  << std::fixed << std::setprecision(2) << (summary.dynamicLifetime.crtAvgLatencyNs / (summary.dynamicLifetime.poolAvgLatencyNs > 0 ? summary.dynamicLifetime.poolAvgLatencyNs : 1.0)) << "x faster\n";

        std::cout << std::left << std::setw(30) << "  Peak Memory Usage"
                  << std::setw(22) << (std::to_string(summary.dynamicLifetime.crtPeakMemoryKb) + " KB")
                  << std::setw(24) << (std::to_string(summary.dynamicLifetime.poolPeakMemoryKb) + " KB")
                  << "Contiguous Slabs\n";

        // Scenario 3
        std::cout << "\n----------------------------------------------------------------------------------------------------\n";
        std::cout << "Scenario 3: Stress & Validation Checks\n";
        std::cout << "----------------------------------------------------------------------------------------------------\n";
        std::cout << (summary.validation.canaryCorruptionDetected ? "  [PASS] " : "  [FAIL] ")
                  << "Canary Corruption Detection (0xDEADBEEF corrupted and caught)\n";
        std::cout << (summary.validation.canaryRepairedSuccessfully ? "  [PASS] " : "  [FAIL] ")
                  << "Canary Repair & Clean Deallocation\n";
        std::cout << (summary.validation.guardPageFaultCaught ? "  [PASS] " : "  [FAIL] ")
                  << "Hardware Guard Page SEH Access Violation Interception\n";
        std::cout << (summary.validation.leakDetectedSuccessfully ? "  [PASS] " : "  [FAIL] ")
                  << "Symbol-Resolved Leak Dump Detection (" << summary.validation.detectedLeakCount << " leak(s) captured with DbgHelp stack traces)\n";

        std::cout << "====================================================================================================\n\n";

        // Also log summary via Core::Log
        Log::Get().info("MemoryBenchmark", "Benchmark complete: FrameArena is {:.2f}x faster, PoolAllocator is {:.2f}x faster. Validation {}",
            summary.frameChurn.speedup,
            summary.dynamicLifetime.speedup,
            summary.validation.allPassed ? "PASSED" : "FAILED");
    }
}
