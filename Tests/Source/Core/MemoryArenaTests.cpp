#ifdef _MSC_VER
#pragma warning(disable : 5285)
#endif
#include "doctest/doctest.h"

#include "Engine/Core/Memory/MemoryTypes.h"
#include "Engine/Core/Memory/PlatformMemory.h"
#include "Engine/Core/Memory/IAllocator.h"
#include "Engine/Core/Memory/FrameArena.h"
#include "Engine/Core/Memory/DoubleBufferedArena.h"
#include "Engine/Core/Memory/PoolAllocator.h"
#include "Engine/Core/Memory/TrackedAllocator.h"
#include "Engine/Core/Memory/MemorySystem.h"
#include "Engine/Core/Profiling/MemoryBenchmark.h"
#include "Engine/Core/Profiling/Profiler.h"
#include "Engine/Core/Console/CVar.h"
#include "Engine/Core/EngineContext.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>
#include <string>
#include <memory_resource>
#include <type_traits>

TEST_SUITE("Memory Subsystem & Profiling Architecture")
{
	TEST_CASE("PlatformMemory - Queries, Virtual Memory Lifecycle, Guard Pages")
	{
		SUBCASE("Page Size & Allocation Granularity Queries")
		{
			size_t pageSize = df::PlatformMemory::getPageSize();
			CHECK(pageSize > 0);
			CHECK((pageSize & (pageSize - 1)) == 0);
			CHECK(pageSize == df::PlatformMemory::getPageSize());

			size_t allocGran = df::PlatformMemory::getAllocationGranularity();
			CHECK(allocGran >= pageSize);
			CHECK((allocGran & (allocGran - 1)) == 0);
			CHECK(allocGran == df::PlatformMemory::getAllocationGranularity());
		}

		SUBCASE("AlignUp Mathematical Correctness")
		{
			CHECK(df::PlatformMemory::alignUp(0, 16) == 0);
			CHECK(df::PlatformMemory::alignUp(1, 16) == 16);
			CHECK(df::PlatformMemory::alignUp(15, 16) == 16);
			CHECK(df::PlatformMemory::alignUp(16, 16) == 16);
			CHECK(df::PlatformMemory::alignUp(17, 16) == 32);
			CHECK(df::PlatformMemory::alignUp(100, 64) == 128);
			CHECK(df::PlatformMemory::alignUp(4095, 4096) == 4096);
			CHECK(df::PlatformMemory::alignUp(4096, 4096) == 4096);
			CHECK(df::PlatformMemory::alignUp(4097, 4096) == 8192);

			CHECK(df::PlatformMemory::alignUp(33, 32) == 64);
		}

		SUBCASE("Virtual Memory Reserve, Commit, Decommit, and Release")
		{
			size_t pageSize = df::PlatformMemory::getPageSize();
			size_t allocGran = df::PlatformMemory::getAllocationGranularity();
			size_t reserveBytes = df::PlatformMemory::alignUp(pageSize * 4, allocGran);

			void* reserved = df::PlatformMemory::reserve(reserveBytes);
			REQUIRE(reserved != nullptr);

			// Commit first page
			bool commitOk = df::PlatformMemory::commit(reserved, pageSize);
			CHECK(commitOk);

			// Verify read/write
			uint8_t* bytePtr = static_cast<uint8_t*>(reserved);
			bytePtr[0] = 0xAA;
			bytePtr[pageSize - 1] = 0x55;
			CHECK(bytePtr[0] == 0xAA);
			CHECK(bytePtr[pageSize - 1] == 0x55);

			// Decommit page
			df::PlatformMemory::decommit(reserved, pageSize);

			// Release address space
			df::PlatformMemory::release(reserved);
		}

		SUBCASE("Guard Page Allocation and Hardware STATUS_ACCESS_VIOLATION Fault Interception")
		{
			size_t pageSize = df::PlatformMemory::getPageSize();
			size_t allocGran = df::PlatformMemory::getAllocationGranularity();
			size_t totalBytes = df::PlatformMemory::alignUp(pageSize * 2, allocGran);

			void* block = df::PlatformMemory::reserve(totalBytes);
			REQUIRE(block != nullptr);

			// Commit page 0 as read/write
			CHECK(df::PlatformMemory::commit(block, pageSize));

			// Guard page right after page 0
			void* guardAddr = static_cast<uint8_t*>(block) + pageSize;
			CHECK(df::PlatformMemory::setGuardPage(guardAddr));

			// Intercept hardware SEH fault
			bool faultCaught = df::PlatformMemory::testGuardPageFault(guardAddr);
			CHECK(faultCaught);

			df::PlatformMemory::release(block);
		}
	}

	TEST_CASE(
		"FrameArena - Monotonic Bump Allocation, Power-of-2 & DX12 Alignments, create<T>, PMR, and High-Water Mark")
	{
		SUBCASE("Monotonic Bump Allocation and Power-of-2 Alignments")
		{
			df::FrameArena arena(1024 * 1024); // 1 MB
			CHECK(arena.getUsedBytes() == 0);
			CHECK(arena.getHighWaterMark() == 0);
			CHECK(arena.getCapacity() >= 1024 * 1024);

			for (size_t align : {1ULL, 2ULL, 4ULL, 8ULL, 16ULL, 32ULL, 64ULL, 128ULL})
			{
				void* p = arena.allocate(24, align);
				REQUIRE(p != nullptr);
				CHECK((reinterpret_cast<uintptr_t>(p) % align) == 0);
			}

			CHECK(arena.getUsedBytes() > 0);
			CHECK(arena.getHighWaterMark() >= arena.getUsedBytes());
		}

		SUBCASE("DX12 Constant Buffer (256-byte) and Texture Pitch (512-byte) Alignments")
		{
			df::FrameArena arena(1024 * 1024);

			void* cb = arena.allocate(128, df::FrameArena::DX12_CONSTANT_BUFFER_ALIGNMENT);
			REQUIRE(cb != nullptr);
			CHECK((reinterpret_cast<uintptr_t>(cb) % 256) == 0);

			void* tex = arena.allocate(2048, df::FrameArena::DX12_TEXTURE_PITCH_ALIGNMENT);
			REQUIRE(tex != nullptr);
			CHECK((reinterpret_cast<uintptr_t>(tex) % 512) == 0);
		}

		SUBCASE("create<T>() Trivially-Destructible Factory")
		{
			struct PODVertex
			{
				float x;
				float y;
				float z;
				uint32_t color;
			};
			static_assert(std::is_trivially_destructible_v<PODVertex>, "PODVertex must be trivially destructible");

			df::FrameArena arena(256 * 1024);
			PODVertex* v = arena.create<PODVertex>(1.5f, 2.5f, 3.5f, 0xFF00FF00);
			REQUIRE(v != nullptr);
			CHECK(v->x == 1.5f);
			CHECK(v->y == 2.5f);
			CHECK(v->z == 3.5f);
			CHECK(v->color == 0xFF00FF00);
		}

		SUBCASE("std::pmr Container Integration (vector & string)")
		{
			df::FrameArena arena(512 * 1024);

			std::pmr::polymorphic_allocator<int> intAlloc(arena.resource());
			std::pmr::vector<int> numbers(intAlloc);
			for (int i = 0; i < 200; ++i)
			{
				numbers.push_back(i * 5);
			}

			CHECK(numbers.size() == 200);
			CHECK(numbers[100] == 500);

			std::pmr::string msg("DarkFire FrameArena PMR String", arena.resource());
			CHECK(msg == "DarkFire FrameArena PMR String");
		}

		SUBCASE("High-Water Mark Retention Across Resets")
		{
			df::FrameArena arena(256 * 1024);

			void* p = arena.allocate(4096, 16);
			REQUIRE(p != nullptr);
			size_t used = arena.getUsedBytes();
			size_t hwm = arena.getHighWaterMark();
			CHECK(used >= 4096);
			CHECK(hwm == used);

			arena.reset();
			CHECK(arena.getUsedBytes() == 0);
			CHECK(arena.getHighWaterMark() == hwm);

			// Allocating smaller amount preserves peak HWM
			void* p2 = arena.allocate(512, 16);
			REQUIRE(p2 != nullptr);
			CHECK(arena.getUsedBytes() >= 512);
			CHECK(arena.getHighWaterMark() == hwm);
		}
	}

	TEST_CASE("DoubleBufferedArena - Alternating Even/Odd Frame Buffers and Independent Resets")
	{
		SUBCASE("Even/Odd Buffer Flipping and Allocation Survival")
		{
			df::DoubleBufferedArena dbArena(256 * 1024);
			CHECK(dbArena.getCurrentBufferIndex() == 0);

			// Frame 0: Allocate in buffer 0
			uint64_t* frame0Val = dbArena.create<uint64_t>(0xFEDCBA9876543210ULL);
			REQUIRE(frame0Val != nullptr);
			CHECK(*frame0Val == 0xFEDCBA9876543210ULL);
			CHECK(dbArena.getCurrentArena().getUsedBytes() >= sizeof(uint64_t));

			// Flip to Frame 1 (swaps to buffer 1 and resets buffer 1)
			dbArena.swapAndReset();
			CHECK(dbArena.getCurrentBufferIndex() == 1);

			// Data allocated in Frame 0 MUST still survive in previous arena!
			CHECK(dbArena.getPreviousArena().getUsedBytes() >= sizeof(uint64_t));
			CHECK(*frame0Val == 0xFEDCBA9876543210ULL);

			// Buffer 1 starts cleanly reset
			CHECK(dbArena.getCurrentArena().getUsedBytes() == 0);

			// Frame 1: Allocate in buffer 1
			uint64_t* frame1Val = dbArena.create<uint64_t>(0x0123456789ABCDEFULL);
			REQUIRE(frame1Val != nullptr);
			CHECK(*frame1Val == 0x0123456789ABCDEFULL);

			// Both allocations coexist safely across buffer boundary
			CHECK(*frame0Val == 0xFEDCBA9876543210ULL);
			CHECK(*frame1Val == 0x0123456789ABCDEFULL);

			// Flip to Frame 2 (swaps back to buffer 0, buffer 0 is reset)
			dbArena.swapAndReset();
			CHECK(dbArena.getCurrentBufferIndex() == 0);
			CHECK(dbArena.getCurrentArena().getUsedBytes() == 0);

			// Frame 1 value survives in previous arena (buffer 1)
			CHECK(*frame1Val == 0x0123456789ABCDEFULL);

			// Reset all buffers
			dbArena.resetAll();
			CHECK(dbArena.getCurrentArena().getUsedBytes() == 0);
			CHECK(dbArena.getPreviousArena().getUsedBytes() == 0);
		}
	}

	namespace
	{
		// O(1) Intrusive Free-List Allocation and Block Reuse Without Fragmentation
		void checkOIntrusiveFreeListAllocationBlock()
		{
			df::PoolAllocator pool(64, 4, 16);
			CHECK(pool.getUsedBlocks() == 0);
			CHECK(pool.getPageCount() == 1);

			void* b1 = pool.allocate();
			void* b2 = pool.allocate();
			REQUIRE(b1 != nullptr);
			REQUIRE(b2 != nullptr);
			REQUIRE(b1 != b2);
			CHECK(pool.getUsedBlocks() == 2);

			// Free b2, then allocate again; LIFO order guarantees b2 is returned
			pool.deallocate(b2);
			CHECK(pool.getUsedBlocks() == 1);

			void* b2_reused = pool.allocate();
			CHECK(b2_reused == b2);
			CHECK(pool.getUsedBlocks() == 2);

			pool.deallocate(b1);
			pool.deallocate(b2_reused);
			CHECK(pool.getUsedBlocks() == 0);
		}

		// Dynamic Slab Growth
		void checkDynamicSlabGrowth()
		{
			df::PoolAllocator pool(64, 4, 16);
			size_t blocksPerPg = pool.getBlocksPerPage();
			size_t totalAllocs = blocksPerPg * 3 + 2;

			std::vector<void*> allocated;
			allocated.reserve(totalAllocs);

			for (size_t i = 0; i < totalAllocs; ++i)
			{
				void* p = pool.allocate();
				REQUIRE(p != nullptr);
				allocated.push_back(p);
			}

			CHECK(pool.getUsedBlocks() == totalAllocs);
			CHECK(pool.getPageCount() >= 4);

			for (void* p : allocated)
			{
				pool.deallocate(p);
			}
			CHECK(pool.getUsedBlocks() == 0);
		}

		// create<T> and destroy<T> Non-Trivial Object Lifecycle
		void checkCreateTDestroyTNonTrivial()
		{
			struct TestObject
			{
				int* dtorTracker;
				int payload;

				TestObject(int* tracker, int val)
					: dtorTracker(tracker)
					, payload(val)
				{
				}
				~TestObject()
				{
					if (dtorTracker)
					{
						(*dtorTracker)++;
					}
				}
			};

			df::PoolAllocator pool(sizeof(TestObject), 8, alignof(TestObject));
			int dtorCount = 0;

			TestObject* obj = pool.create<TestObject>(&dtorCount, 1337);
			REQUIRE(obj != nullptr);
			CHECK(obj->payload == 1337);
			CHECK(dtorCount == 0);

			pool.destroy(obj);
			CHECK(dtorCount == 1);
			CHECK(pool.getUsedBlocks() == 0);
		}

		// Debug Poisoning Pattern (0xDD)
		void checkDebugPoisoningPatternXDD()
		{
			df::PoolAllocator pool(128, 4, 16);
			void* p = pool.allocate();
			REQUIRE(p != nullptr);
			std::memset(p, 0x5A, 128);

			pool.deallocate(p);

#if defined(DF_DEBUG)
			uint8_t* bytePtr = static_cast<uint8_t*>(p);
			bool poisoned = true;
			for (size_t i = sizeof(void*); i < pool.getBlockSize(); ++i)
			{
				if (bytePtr[i] != 0xDD)
				{
					poisoned = false;
					break;
				}
			}
			CHECK(poisoned);
#endif
		}

		// std::pmr Container with PoolAllocator Resource
		void checkStdPmrContainerPoolAllocatorResource()
		{
			struct Item
			{
				uint32_t a;
				uint32_t b;
			};
			df::PoolAllocator pool(sizeof(Item) * 16, 4, 16);

			std::pmr::vector<Item> items(pool.resource());
			for (uint32_t i = 0; i < 10; ++i)
			{
				items.push_back({i, i * 2});
			}
			CHECK(items.size() == 10);
			CHECK(items[5].b == 10);
		}
	}

	TEST_CASE("PoolAllocator - O(1) Intrusive Free-List, Block Reuse, Dynamic Growth, create/destroy, Poisoning, and "
			  "PMR Adapter")
	{
		SUBCASE("O(1) Intrusive Free-List Allocation and Block Reuse Without Fragmentation")
		{
			checkOIntrusiveFreeListAllocationBlock();
		}

		SUBCASE("Dynamic Slab Growth")
		{
			checkDynamicSlabGrowth();
		}

		SUBCASE("create<T> and destroy<T> Non-Trivial Object Lifecycle")
		{
			checkCreateTDestroyTNonTrivial();
		}

		SUBCASE("Debug Poisoning Pattern (0xDD)")
		{
			checkDebugPoisoningPatternXDD();
		}

		SUBCASE("std::pmr Container with PoolAllocator Resource")
		{
			checkStdPmrContainerPoolAllocatorResource();
		}
	}
}
