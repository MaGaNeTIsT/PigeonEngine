#include "Memory.h"
#include <cstdlib>
#include <new>

#if ENGINE_EDITOR_ONLY
/*
* Thread-local allocation accounting used by the animation hot-path checks. It counts
* calls into the global operator new on the current thread only; a background loader's
* allocations do not pollute the measurement. The increment is a single TLS add.
*/
static thread_local PigeonEngine::UINT64 GThreadAllocationCount = 0u;
static thread_local PigeonEngine::UINT64 GThreadAllocatedBytes = 0u;
static thread_local PigeonEngine::UINT64 GThreadNonProxyAllocationCount = 0u;
// MSVC debug iterators allocate a 16-byte proxy object for every std::string/container
// construction. It is fixed per object, not a buffer the hot paths can avoid.
static constexpr PigeonEngine::UINT64 GDebugContainerProxySize = 16u;

static void RecordThreadAllocation(std::size_t InSize)
{
	GThreadAllocationCount += 1u;
	GThreadAllocatedBytes += static_cast<PigeonEngine::UINT64>(InSize);
	if (InSize > GDebugContainerProxySize)
	{
		GThreadNonProxyAllocationCount += 1u;
	}
}
#define PE_RECORD_THREAD_ALLOCATION(__Size) RecordThreadAllocation(__Size)
#else
#define PE_RECORD_THREAD_ALLOCATION(__Size) ((void)0)
#endif

void* operator new(std::size_t InSize)
{
	if (InSize == 0)
	{
		InSize = 1;
	}
	PE_RECORD_THREAD_ALLOCATION(InSize);
	void* Ptr = std::malloc(InSize);
	if (!Ptr)
	{
		throw std::bad_alloc{};
	}
	return Ptr;
}

void* operator new[](std::size_t InSize)
{
	// Forwards to operator new(std::size_t), which already accounts the allocation.
	return operator new(InSize);
}

void operator delete(void* InPtr) noexcept
{
	std::free(InPtr);
}

void operator delete[](void* InPtr) noexcept
{
	operator delete(InPtr);
}

void* operator new(std::size_t InSize, std::align_val_t InAlign)
{
	if (InSize == 0)
	{
		InSize = 1;
	}
	PE_RECORD_THREAD_ALLOCATION(InSize);
	void* Ptr = nullptr;
	std::size_t Alignment = static_cast<std::size_t>(InAlign);

#if defined(_MSC_VER)
	Ptr = ::_aligned_malloc(InSize, Alignment);
#elif defined(__APPLE__) || defined(__linux__)
	if (posix_memalign(&Ptr, Alignment, InSize) != 0)
	{
		Ptr = nullptr;
	}
#else
	std::size_t AdjustedSize = ((InSize + Alignment - 1) / Alignment) * Alignment;
	Ptr = std::aligned_alloc(Alignment, AdjustedSize);
#endif

	if (!Ptr)
	{
		throw std::bad_alloc{};
	}
	return Ptr;
}

void* operator new[](std::size_t InSize, std::align_val_t InAlign)
{
	return operator new(InSize, InAlign);
}

void operator delete(void* InPtr, std::align_val_t InAlign) noexcept
{
#if defined(_MSC_VER)
	::_aligned_free(InPtr);
#else
	std::free(InPtr);
#endif
}

void operator delete[](void* InPtr, std::align_val_t InAlign) noexcept
{
	operator delete(InPtr, InAlign);
}

void* operator new(std::size_t InSize, const std::nothrow_t&) noexcept
{
	if (InSize == 0)
	{
		InSize = 1;
	}
	PE_RECORD_THREAD_ALLOCATION(InSize);
	return std::malloc(InSize);
}

void* operator new[](std::size_t InSize, const std::nothrow_t&) noexcept
{
	return operator new(InSize, std::nothrow);
}

void operator delete(void* InPtr, const std::nothrow_t&) noexcept
{
	std::free(InPtr);
}

void operator delete[](void* InPtr, const std::nothrow_t&) noexcept
{
	operator delete(InPtr, std::nothrow);
}

void* operator new(std::size_t InSize, std::align_val_t InAlign, const std::nothrow_t&) noexcept
{
	if (InSize == 0)
	{
		InSize = 1;
	}
	PE_RECORD_THREAD_ALLOCATION(InSize);
	void* Ptr = nullptr;
	std::size_t Alignment = static_cast<std::size_t>(InAlign);

#if defined(_MSC_VER)
	Ptr = ::_aligned_malloc(InSize, Alignment);
#elif defined(__APPLE__) || defined(__linux__)
	if (posix_memalign(&Ptr, Alignment, InSize) != 0)
	{
		Ptr = nullptr;
	}
#else
	std::size_t AdjustedSize = ((InSize + Alignment - 1) / Alignment) * Alignment;
	Ptr = std::aligned_alloc(Alignment, AdjustedSize);
#endif

	return Ptr;
}

void* operator new[](std::size_t InSize, std::align_val_t InAlign, const std::nothrow_t&) noexcept
{
	return operator new(InSize, InAlign, std::nothrow);
}

void operator delete(void* InPtr, std::align_val_t InAlign, const std::nothrow_t&) noexcept
{
#if defined(_MSC_VER)
	::_aligned_free(InPtr);
#else
	std::free(InPtr);
#endif
}

void operator delete[](void* InPtr, std::align_val_t InAlign, const std::nothrow_t&) noexcept
{
	operator delete(InPtr, InAlign, std::nothrow);
}

namespace PigeonEngine
{

	namespace EMemoryStats
	{
#if ENGINE_EDITOR_ONLY
		UINT64 GetThreadAllocationCount()
		{
			return GThreadAllocationCount;
		}

		UINT64 GetThreadAllocatedBytes()
		{
			return GThreadAllocatedBytes;
		}

		void ResetThreadAllocationCount()
		{
			GThreadAllocationCount = 0u;
			GThreadAllocatedBytes = 0u;
			GThreadNonProxyAllocationCount = 0u;
		}

		UINT64 GetThreadNonProxyAllocationCount()
		{
			return GThreadNonProxyAllocationCount;
		}
#else
		UINT64 GetThreadAllocationCount()
		{
			return 0u;
		}

		UINT64 GetThreadAllocatedBytes()
		{
			return 0u;
		}

		void ResetThreadAllocationCount()
		{
		}

		UINT64 GetThreadNonProxyAllocationCount()
		{
			return 0u;
		}
#endif
	}

}

#undef PE_RECORD_THREAD_ALLOCATION
