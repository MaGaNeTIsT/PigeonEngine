#pragma once

#include <CoreMinimal.h>
#include <MultiThread/Atomic.h>
#include <MultiThread/Event.h>
#include <MultiThread/MpscQueue.h>
#include <MultiThread/Thread.h>
#include <RHI/RHIFrame.h>

namespace PigeonEngine
{

	/*
	* The thread that owns the native device's submission path.
	*
	* The render thread records a frame into command streams and hands the packet over; this
	* thread replays it, submits it, waits the frame fence, frees the slot and presents. That
	* is what keeps the GPU fence wait and the submission cost off the render thread.
	*
	* Slots are leased: Start signals every slot, AcquireFrameSlot consumes one signal, and
	* the executor signals it again once the slot's packet retired. The render thread
	* therefore blocks only when it wants a slot whose packet is still on the GPU.
	*/
	class RRHIThread final
	{
	public:
		RRHIThread() noexcept;
		~RRHIThread();

		RRHIThread(const RRHIThread&) = delete;
		RRHIThread& operator=(const RRHIThread&) = delete;

	public:
		void	Start(IRRHIFrameExecutor* InExecutor, UINT32 InSlotNum);
		void	Stop();
		PE_NODISCARD BOOL8 IsRunning() const noexcept { return bStarted; }

		// RenderThread. Blocks until the slot's previous packet retired.
		void	AcquireFrameSlot(UINT32 InSlotIndex);

		// RenderThread. Hands the packet over and returns; the executor consumes it later.
		void	SubmitFrame(FRHIFramePacket InPacket);

		// Any thread. Runs InCommand after the frames already queued and waits for it. A
		// command that needs the device to be idle therefore sees every earlier frame done.
		void	RunSyncCommand(const TFunction<void()>& InCommand);

	private:
		struct FSlotState
		{
			// Signaled while the slot may be recorded into. Start signals every slot, and the
			// executor signals it again after the slot's packet retired.
			EEvent	ReleasedEvent{ TRUE };
		};

	private:
		void	WorkerEntry();
		void	ExecutePacket(FRHIFramePacket& InOutPacket);

	private:
		IRRHIFrameExecutor*				Executor		= nullptr;
		UINT32							SlotNum			= 0u;
		EThread							Worker;
		TArray<TUniquePtr<FSlotState>>	Slots;
		EEvent							WorkEvent{ FALSE };
		TAtomic<BOOL8>					bStopRequested{ FALSE };
		BOOL8							bStarted		= FALSE;
		TMpscQueue<FRHIFramePacket>		FrameQueue;
		TMpscQueue<TFunction<void()>>	SyncQueue;
	};

}	// namespace PigeonEngine
