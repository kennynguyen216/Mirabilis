#include <doctest/doctest.h>
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformMisc.h"

#include <cstring>

using namespace FP;

TEST_CASE("HAL_PageSizeIsPowerOfTwo")
{
	const usize page = PlatformMemory::GetPageSize();
	CHECK(page >= 4096);
	CHECK((page & (page - 1)) == 0);
	CHECK(PlatformMemory::RoundUpToPage(1) == page);
	CHECK(PlatformMemory::RoundUpToPage(page + 1) == page * 2);
}

TEST_CASE("HAL_AllocatePagesReturnsWholePages")
{
	const usize page = PlatformMemory::GetPageSize();
	MemoryBlock block = PlatformMemory::AllocatePages(100);
	CHECK(block.Ptr != nullptr);
	CHECK(block.Size == page);
	std::memset(block.Ptr, 0xAB, block.Size); // the whole page is usable
	PlatformMemory::FreePages(block);
}

TEST_CASE("HAL_ReserveThenCommit")
{
	const usize page = PlatformMemory::GetPageSize();
	MemoryBlock range = PlatformMemory::Reserve(page * 16);
	CHECK(range.Size == page * 16);
	CHECK(PlatformMemory::Commit(range.Ptr, page * 2));
	std::memset(range.Ptr, 0, page * 2);
	PlatformMemory::Decommit(range.Ptr, page * 2);
	PlatformMemory::Release(range.Ptr, range.Size);
}

TEST_CASE("HAL_RandomBytesAreNotAllZero")
{
	uint8 bytes[32] = {};
	PlatformMisc::GetRandomBytes(bytes, sizeof(bytes));
	bool anyNonZero = false;
	for (uint8 b : bytes)
		anyNonZero |= b != 0;
	CHECK(anyNonZero);
}
