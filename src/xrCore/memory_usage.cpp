#include "stdafx.h"
#include <malloc.h>
#include <errno.h>

XRCORE_API void vminfo(size_t* _free, size_t* reserved, size_t* committed)
{
	MEMORY_BASIC_INFORMATION memory_info;
	memory_info.BaseAddress = 0;
	*_free = *reserved = *committed = 0;
	while (VirtualQuery(memory_info.BaseAddress, &memory_info, sizeof(memory_info)))
	{
		switch (memory_info.State)
		{
		case MEM_FREE:
			*_free += memory_info.RegionSize;
			break;
		case MEM_RESERVE:
			*reserved += memory_info.RegionSize;
			break;
		case MEM_COMMIT:
			*committed += memory_info.RegionSize;
			break;
		}
		memory_info.BaseAddress = (char*)memory_info.BaseAddress + memory_info.RegionSize;
	}
}

xrCriticalSection mem_lock;
XRCORE_API void log_vminfo()
{
    xrCriticalSectionGuard g(mem_lock);
	PROF_EVENT("log_vminfo", PROF_CAT(Debug));
	size_t w_free, w_reserved, w_committed;
	vminfo(&w_free, &w_reserved, &w_committed);
	Msg(
		"* [win32]: free[%lld K], reserved[%lld K], committed[%lld K]",
		w_free / 1024,
		w_reserved / 1024,
		w_committed / 1024
	);
}

// PS (08.12): mem_usage() walked the CRT heap with _heapwalk while other threads kept allocating -> random FATAL "bad node in heap"
// at load. MT keeps mem_lock, but that guards only xrMemory, not CRT allocations of other threads. Lock the CRT heap for the walk;
// a failed walk is a log warning, not a crash ("assert" kept for the MT signature, unused).
size_t xrMemory::mem_usage(bool assert)
{
    xrCriticalSectionGuard g(mem_lock);
	PROF_EVENT("mem_usage", PROF_CAT(Debug));
	HANDLE heap = (HANDLE)_get_heap_handle();
	size_t bytesUsed = 0;
	if (!heap || !HeapLock(heap))
		return 0;
	PROCESS_HEAP_ENTRY entry;
	entry.lpData = nullptr;
	while (HeapWalk(heap, &entry))
	{
		if (entry.wFlags & PROCESS_HEAP_ENTRY_BUSY)
			bytesUsed += entry.cbData;
	}
	const DWORD err = GetLastError();
	HeapUnlock(heap);
	if (err != ERROR_NO_MORE_ITEMS)
		Msg("! [PS] mem_usage: heap walk stopped early (error %u), the value is partial", err);
	return bytesUsed;
}
