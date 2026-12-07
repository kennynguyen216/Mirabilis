#pragma once

#include "HAL/PlatformFiber.h"
#include "Core/Containers/Array.h"

#include <mutex>

namespace FP
{
	// A fiber owned by a pool. UserData belongs to whoever runs work on it.
	struct PooledFiber
	{
		PlatformFiber Platform;
		int32 Index = 0;
		void* UserData = nullptr;
	};

	// Fibers made up front so starting work usually never allocates a stack. When all are in use
	// the pool makes more, one at a time, up to maxCount. Fibers are never destroyed before Shutdown.
	// Every fiber runs the same entry function with its PooledFiber as the argument.
	// Acquire and Release are thread safe.
	class FiberPool
	{
	public:
		FiberPool() = default;
		~FiberPool() { Shutdown(); }

		FiberPool(const FiberPool&) = delete;
		FiberPool& operator=(const FiberPool&) = delete;

		// maxCount below count means count.
		bool Initialize(int32 count, usize stackSize, PlatformFiber::EntryFn entry, int32 maxCount = 0);
		void Shutdown();

		// Null when every fiber is in use and the pool is at maxCount, or when making a new fiber
		// failed; createFailed (optional) is set true only for the latter.
		PooledFiber* Acquire(bool* createFailed = nullptr);
		void Release(PooledFiber* fiber);

		int32 GetCapacity();
		int32 GetMaxCount() const { return m_MaxCount; }
		int32 GetFreeCount();
		usize GetStackSize() const { return m_StackSize; }

	private:
		Array<PooledFiber*> m_Fibers;
		Array<PooledFiber*> m_Free;
		std::mutex m_Mutex;
		usize m_StackSize = 0;
		usize m_RequestedStackSize = 0;
		int32 m_MaxCount = 0;
		PlatformFiber::EntryFn m_Entry = nullptr;
	};
}
