#ifdef _MSC_VER
#pragma warning(disable : 5285)
#endif
#include "doctest/doctest.h"

#include "Engine/Core/Memory/MemoryTypes.h"
#include "Engine/Core/Memory/TrackedAllocator.h"
#include "Engine/Core/Memory/MemorySystem.h"
#include "Engine/Core/Profiling/MemoryBenchmark.h"
#include "Engine/Core/Profiling/Profiler.h"
#include "Engine/Core/Console/CVar.h"
#include "Engine/Runtime/EngineContext.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>
#include <string>

TEST_SUITE("MemoryTracking")
{
	TEST_CASE("TrackedAllocator & MemorySystem - Scoped Tagging, Canaries, Clean/Dead Poison, Overflow "
			  "Detection/Repair, and Leaks")
	{
		SUBCASE("ScopedMemoryTag Stack Push and Pop")
		{
			CHECK(Core::MemorySystem::getActiveTag() == Core::MemoryTag::Default);
			{
				DF_SCOPED_MEMORY_TAG(Core::MemoryTag::Renderer);
				CHECK(Core::MemorySystem::getActiveTag() == Core::MemoryTag::Renderer);
				{
					DF_SCOPED_MEMORY_TAG(Core::MemoryTag::Physics);
					CHECK(Core::MemorySystem::getActiveTag() == Core::MemoryTag::Physics);
					{
						DF_SCOPED_MEMORY_TAG(Core::MemoryTag::UI);
						CHECK(Core::MemorySystem::getActiveTag() == Core::MemoryTag::UI);
					}
					CHECK(Core::MemorySystem::getActiveTag() == Core::MemoryTag::Physics);
				}
				CHECK(Core::MemorySystem::getActiveTag() == Core::MemoryTag::Renderer);
			}
			CHECK(Core::MemorySystem::getActiveTag() == Core::MemoryTag::Default);
		}

		SUBCASE("Canaries (0xCAFEBABE, 0xDEADBEEF) and Clean Memory Poison (0xCD)")
		{
			auto& tracked = Core::MemorySystem::getTrackedAllocator();
			const size_t allocBytes = 64;

			void* ptr = tracked.allocateTracked(allocBytes, 16, Core::MemoryTag::Core, __FILE__, __LINE__, false);
			REQUIRE(ptr != nullptr);

			const uint8_t* bytePtr = static_cast<const uint8_t*>(ptr);
			const auto* header =
				reinterpret_cast<const Core::AllocationHeader*>(bytePtr - sizeof(Core::AllocationHeader));

			CHECK(header->frontCanary == Core::TrackedAllocator::FRONT_CANARY); // 0xCAFEBABE
			CHECK(header->magic == 0x44464D4D);                                 // 'DFMM'
			CHECK(header->size == allocBytes);
			CHECK(header->tag == Core::MemoryTag::Core);

			// Verify clean memory poison (0xCD)
			bool clean = true;
			for (size_t i = 0; i < allocBytes; ++i)
			{
				if (bytePtr[i] != Core::TrackedAllocator::CLEAN_MEM_PATTERN)
				{
					clean = false;
					break;
				}
			}
			CHECK(clean);

			// Verify tail canary (0xDEADBEEF)
			uint32_t tailCanary = 0;
			std::memcpy(&tailCanary, bytePtr + allocBytes, sizeof(uint32_t));
			CHECK(tailCanary == Core::TrackedAllocator::TAIL_CANARY);

			CHECK(tracked.validateAllocation(ptr));

			tracked.deallocate(ptr);
		}

		SUBCASE("Tail Canary Overflow Detection, Suppress Assert, and Canary Repair")
		{
			auto& tracked = Core::MemorySystem::getTrackedAllocator();
			tracked.setSuppressCorruptionAssert(true);

			const size_t allocBytes = 128;
			void* ptr = tracked.allocateTracked(allocBytes, 16, Core::MemoryTag::Default, __FILE__, __LINE__, false);
			REQUIRE(ptr != nullptr);
			CHECK(tracked.validateAllocation(ptr));

			// Overwrite tail canary byte to simulate buffer overrun
			uint8_t* bytePtr = static_cast<uint8_t*>(ptr);
			bytePtr[allocBytes] = 0xAA;

			CHECK_FALSE(tracked.validateAllocation(ptr));

			// Repair canaries
			bool repaired = tracked.repairCanaries(ptr);
			CHECK(repaired);
			CHECK(tracked.validateAllocation(ptr));

			tracked.deallocate(ptr);
			tracked.setSuppressCorruptionAssert(false);
		}

		SUBCASE("Freed Memory Constants Verification")
		{
			CHECK(Core::TrackedAllocator::FRONT_CANARY == 0xCAFEBABE);
			CHECK(Core::TrackedAllocator::TAIL_CANARY == 0xDEADBEEF);
			CHECK(Core::TrackedAllocator::FREED_CANARY == 0xFEEEFEEE);
			CHECK(Core::TrackedAllocator::CLEAN_MEM_PATTERN == 0xCD);
			CHECK(Core::TrackedAllocator::DEAD_MEM_PATTERN == 0xDD);
		}

		SUBCASE("Intentional Leak Detection via MemorySystem::DumpLeaks()")
		{
			auto& tracked = Core::MemorySystem::getTrackedAllocator();
			void* leakPtr = tracked.allocateTracked(256, 16, Core::MemoryTag::ECS, __FILE__, __LINE__, true);
			REQUIRE(leakPtr != nullptr);

			size_t leaks = Core::MemorySystem::dumpLeaks();
			CHECK(leaks >= 1);

			// Deallocate leak block to restore zero leaks state
			tracked.deallocate(leakPtr);
		}
	}

	TEST_CASE("MemoryBenchmark - Full Suite Scenarios Execution")
	{
		SUBCASE("RunAll Fast Benchmark Execution and Validation")
		{
			// Run with fast iteration count
			auto summary = Core::Profiling::MemoryBenchmark::runAll(50, 1000, 10, 500);

			// Scenario 1: FrameArena bump churn vs CRT malloc/free
			CHECK(summary.frameChurn.frameCount == 50);
			CHECK(summary.frameChurn.allocsPerFrame == 1000);
			CHECK(summary.frameChurn.crtTotalMs > 0.0);
			CHECK(summary.frameChurn.arenaTotalMs >= 0.0);
			CHECK(summary.frameChurn.speedup > 0.0);

			// Scenario 2: PoolAllocator dynamic lifetime vs CRT
			CHECK(summary.dynamicLifetime.waveCount == 10);
			CHECK(summary.dynamicLifetime.entitiesPerWave == 500);
			CHECK(summary.dynamicLifetime.crtTotalMs > 0.0);
			CHECK(summary.dynamicLifetime.poolTotalMs >= 0.0);
			CHECK(summary.dynamicLifetime.speedup > 0.0);

			// Scenario 3: Validation checks
			CHECK(summary.validation.canaryCorruptionDetected);
			CHECK(summary.validation.canaryRepairedSuccessfully);
			CHECK(summary.validation.guardPageFaultCaught);
			CHECK(summary.validation.leakDetectedSuccessfully);
			CHECK(summary.validation.allPassed);
		}
	}

	TEST_CASE("CVarSystem - mem.stats, mem.dumpleaks, and mem.benchmark Commands")
	{
		auto& cvars = Core::CVarSystem::get();

		SUBCASE("mem.stats Execution")
		{
			CHECK(cvars.execute("mem.stats"));
		}

		SUBCASE("mem.dumpleaks Execution")
		{
			CHECK(cvars.execute("mem.dumpleaks"));
		}

		SUBCASE("mem.benchmark Execution")
		{
			CHECK(cvars.execute("mem.benchmark"));
		}
	}
}
