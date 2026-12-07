#include <doctest/doctest.h>
#include "Core/Containers/Array.h"
#include "Core/Memory/ArenaAllocator.h"
#include "Core/Memory/HeapAllocator.h"
#include "Core/Memory/PageAllocator.h"
#include "Core/Memory/PoolAllocator.h"
#include "Core/Memory/SizeClassAllocator.h"

#include <cstring>

using namespace FP;

TEST_CASE("Memory_HeapReportsUsableSize")
{
	HeapAllocator heap;
	MemoryBlock block = heap.Allocate(13, 32);
	CHECK(block.Size >= 13);
	CHECK(IsAligned(block.Ptr, 32));
	std::memset(block.Ptr, 1, block.Size);
	block = heap.Reallocate(block, 4000);
	CHECK(block.Size >= 4000);
	heap.Free(block.Ptr, block.Size);
}

TEST_CASE("Memory_PageAllocatorGivesWholePages")
{
	const usize page = PlatformMemory::GetPageSize();
	MemoryBlock block = PageAllocator::Get().Allocate(page + 1);
	CHECK(block.Size == page * 2);
	std::memset(block.Ptr, 0, block.Size);
	PageAllocator::Get().Free(block.Ptr, block.Size);
}

TEST_CASE("Memory_ArenaBumpsAndAligns")
{
	ArenaAllocator arena(1024 * 1024);
	CHECK(arena.GetCommitted() == 0);

	MemoryBlock a = arena.Allocate(3, 1);
	MemoryBlock b = arena.Allocate(8, 64);
	CHECK(IsAligned(b.Ptr, 64));
	CHECK(static_cast<uint8*>(b.Ptr) > static_cast<uint8*>(a.Ptr));
	CHECK(arena.GetCommitted() % PlatformMemory::GetPageSize() == 0);
	CHECK(arena.GetCommitted() >= arena.GetUsed());
}

TEST_CASE("Memory_ArenaCommitsOnDemand")
{
	ArenaAllocator arena(8 * 1024 * 1024);
	MemoryBlock big = arena.Allocate(3 * 1024 * 1024);
	std::memset(big.Ptr, 0xCD, big.Size);
	CHECK(arena.GetCommitted() >= 3 * 1024 * 1024);
	CHECK(arena.GetCommitted() < 4 * 1024 * 1024);
}

TEST_CASE("Memory_ArenaMarkersAndReset")
{
	ArenaAllocator arena(1024 * 1024);
	arena.Allocate(100);
	auto marker = arena.GetMarker();
	arena.Allocate(500);
	arena.ResetToMarker(marker);
	CHECK(arena.GetUsed() == marker);
	arena.Reset();
	CHECK(arena.GetUsed() == 0);
	arena.Reset(true);
	CHECK(arena.GetCommitted() == 0);
}

TEST_CASE("Memory_ArenaGrowsLastAllocationInPlace")
{
	ArenaAllocator arena(1024 * 1024);
	MemoryBlock block = arena.Allocate(64);
	MemoryBlock grown = arena.Reallocate(block, 256);
	CHECK(grown.Ptr == block.Ptr);
	CHECK(grown.Size == 256);
	CHECK(arena.GetUsed() == 256);
}

TEST_CASE("Memory_PoolFillsWholePage")
{
	const usize page = PlatformMemory::GetPageSize();
	PoolAllocator pool(48, 16);
	CHECK(pool.GetSlotSize() == 48);

	MemoryBlock first = pool.Allocate(40);
	CHECK(first.Size == 48);
	CHECK(pool.GetCapacity() == pool.GetSlotsPerChunk());
	// Everything after the chunk header is slots, minus less than one slot of tail.
	CHECK(pool.GetSlotsPerChunk() * 48 + 48 > page - 16);
	CHECK(pool.Owns(first.Ptr));
	pool.Free(first.Ptr, 40);
	CHECK(pool.GetNumAllocated() == 0);
}

TEST_CASE("Memory_PoolReusesFreedSlots")
{
	PoolAllocator pool(32);
	void* a = pool.Allocate(32).Ptr;
	pool.Free(a, 32);
	void* b = pool.Allocate(32).Ptr;
	CHECK(a == b);

	const usize perChunk = pool.GetSlotsPerChunk();
	for (usize i = 0; i < perChunk; ++i)
		pool.Allocate(32);
	CHECK(pool.GetCapacity() == perChunk * 2);
}

TEST_CASE("Memory_SizeClassRoutesBySize")
{
	SizeClassAllocator alloc;
	MemoryBlock small = alloc.Allocate(20);
	CHECK(small.Size == 32);
	MemoryBlock big = alloc.Allocate(5000);
	CHECK(big.Size % PlatformMemory::GetPageSize() == 0);
	alloc.Free(small.Ptr, 20);
	alloc.Free(big.Ptr, 5000);
}

TEST_CASE("Memory_ArrayShrinkToFitFreesToTheRightSizeClass")
{
	SizeClassAllocator alloc;
	void* oldBlock = nullptr;
	{
		Array<int> items(alloc);
		items.Reserve(100); // 400 bytes: the 512 byte class
		for (int i = 0; i < 5; ++i)
			items.Add(i);
		oldBlock = items.Data();
		items.ShrinkToFit();
		CHECK(items.Capacity() == 5);
		CHECK((items[0] == 0 && items[4] == 4));
	}
	// The old 512 byte block must be back in its own pool, not on the 32 byte list.
	MemoryBlock small = alloc.Allocate(20);
	CHECK(small.Ptr != oldBlock);
	alloc.Free(small.Ptr, 20);
}
