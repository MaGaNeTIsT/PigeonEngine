#pragma once

#include <CoreMinimal.h>

namespace PigeonEngine
{

	class IRCommandList;

	/*
	* One frame's recorded work, handed from the render thread to the RHI thread.
	*
	* Recorders are in submit order. Each one already owns its command stream and the native
	* list it is replayed into; the packet only names them, so handing it over costs nothing
	* and every recorder stays valid until its slot is released.
	*/
	struct FRHIFramePacket
	{
		UINT32					SlotIndex		= 0u;
		UINT64					FrameIndex		= 0ull;
		// The swap-chain buffer this frame recorded into. The render thread predicts it by
		// advancing once per frame; the executor checks it against the real index on present.
		UINT32					BackBufferIndex	= 0u;
		TArray<IRCommandList*>	Recorders;
	};

	/*
	* What the RHI thread drives. Implemented by the back-end device, which owns the queue,
	* the fences and the native lists. Every call runs on the RHI thread.
	*/
	class IRRHIFrameExecutor
	{
	public:
		virtual ~IRRHIFrameExecutor() = default;

		// Replays the packet's upload stream and recorders, then submits them.
		virtual void	ExecuteFramePacket(const FRHIFramePacket& InPacket) = 0;
		// Blocks until the work submitted for this slot retired.
		virtual void	WaitFrameSlot(UINT32 InSlotIndex) = 0;
		// Marks the packet retired after WaitFrameSlot. Per-slot state that the render thread
		// owns - deferred deletes, descriptor slots - is drained at its next slot lease.
		virtual void	ReleaseFrameSlot(UINT32 InSlotIndex) = 0;
		// Presents the main swap chain. InBackBufferIndex is the index the frame recorded
		// into; a mismatch means the recording prediction and the swap chain disagree.
		virtual void	PresentFrame(UINT32 InBackBufferIndex) = 0;
		// Blocks until everything submitted so far retired.
		virtual void	WaitForIdle() = 0;
	};

}	// namespace PigeonEngine
