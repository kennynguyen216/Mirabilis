#include "Core/Jobs/FiberPool.h"
#include "Core/Log.h"

namespace FP
{
	bool FiberPool::Initialize(int32 count, usize stackSize, PlatformFiber::EntryFn entry, int32 maxCount)
	{
		Shutdown();
		m_Entry = entry;
		m_RequestedStackSize = stackSize;
		m_MaxCount = maxCount > count ? maxCount : count;
		m_Fibers.Reserve(count);
		m_Free.Reserve(count);
		for (int32 i = 0; i < count; ++i)
		{
			PooledFiber* fiber = new PooledFiber();
			fiber->Index = i;
			if (!PlatformFibers::Create(fiber->Platform, stackSize, entry, fiber))
			{
				FP_LOG_ERROR("Could not create fiber %d of %d", i, count);
				delete fiber;
				Shutdown();
				return false;
			}
			m_Fibers.Add(fiber);
			m_Free.Add(fiber);
		}
		m_StackSize = count > 0 ? m_Fibers[0]->Platform.StackSize : 0;
		return true;
	}

	void FiberPool::Shutdown()
	{
		std::lock_guard lock(m_Mutex);
		for (PooledFiber* fiber : m_Fibers)
		{
			PlatformFibers::Destroy(fiber->Platform);
			delete fiber;
		}
		m_Fibers.Clear();
		m_Free.Clear();
	}

	PooledFiber* FiberPool::Acquire(bool* createFailed)
	{
		if (createFailed)
			*createFailed = false;
		std::lock_guard lock(m_Mutex);
		if (!m_Free.IsEmpty())
			return m_Free.Pop();
		if (m_Fibers.Num() >= m_MaxCount)
			return nullptr;

		PooledFiber* fiber = new PooledFiber();
		fiber->Index = m_Fibers.Num();
		if (!PlatformFibers::Create(fiber->Platform, m_RequestedStackSize, m_Entry, fiber))
		{
			delete fiber;
			if (createFailed)
				*createFailed = true;
			return nullptr;
		}
		m_Fibers.Add(fiber);
		return fiber;
	}

	int32 FiberPool::GetCapacity()
	{
		std::lock_guard lock(m_Mutex);
		return m_Fibers.Num();
	}

	void FiberPool::Release(PooledFiber* fiber)
	{
		std::lock_guard lock(m_Mutex);
		fiber->UserData = nullptr;
		m_Free.Add(fiber);
	}

	int32 FiberPool::GetFreeCount()
	{
		std::lock_guard lock(m_Mutex);
		return m_Free.Num();
	}
}
