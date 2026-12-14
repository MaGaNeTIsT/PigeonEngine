#include "RHIThread.h"
#include <Development/Profiler.h>

namespace PigeonEngine
{

	RRHIThread::RRHIThread() noexcept
		: Worker(EString(PE_TEXT("PigeonRHIThread")))
	{
	}

	RRHIThread::~RRHIThread()
	{
		Stop();
	}

	void RRHIThread::Start(IRRHIFrameExecutor* InExecutor, const UINT32 InSlotNum)
	{
		PE_CHECK((ENGINE_RENDER_CORE_ERROR),
			(PE_TEXT("RHI thread started twice.")),
			(bStarted == FALSE));
		if (bStarted != FALSE)
		{
			return;
		}

		Executor = InExecutor;
		SlotNum = InSlotNum;
		Slots.SetNum(InSlotNum);
		for (UINT32 SlotIndex = 0u; SlotIndex < InSlotNum; SlotIndex++)
		{
			Slots[SlotIndex] = EMemory::MakeUnique<FSlotState>();
		}

		bStopRequested.Store(FALSE);
		bStarted = TRUE;
		Worker.Start([this]() -> void
		{
			this->WorkerEntry();
		});
	}

	void RRHIThread::Stop()
	{
		if (bStarted == FALSE)
		{
			return;
		}

		// The worker drains every queued packet before it observes the stop flag, so a frame
		// the render thread submitted last is still executed.
		bStopRequested.Store(TRUE);
		WorkEvent.Signal();
		Worker.Join();
		bStarted = FALSE;
		Executor = nullptr;
	}

	void RRHIThread::AcquireFrameSlot(const UINT32 InSlotIndex)
	{
		PE_CHECK((ENGINE_RENDER_CORE_ERROR),
			(PE_TEXT("RHI frame slot index is out of range.")),
			(InSlotIndex < Slots.Num<UINT32>()));
		if (InSlotIndex >= Slots.Num<UINT32>())
		{
			return;
		}
		Slots[InSlotIndex]->ReleasedEvent.WaitAndReset();
	}

	void RRHIThread::SubmitFrame(FRHIFramePacket InPacket)
	{
		if (bStopRequested.Load() != FALSE)
		{
			return;
		}
		FrameQueue.Enqueue(EMemory::Move(InPacket));
		WorkEvent.Signal();
	}

	void RRHIThread::RunSyncCommand(const TFunction<void()>& InCommand)
	{
		if ((bStarted == FALSE) || (!InCommand))
		{
			return;
		}

		// The event lives on this thread's stack until the command has run and signaled it,
		// so the lambda's reference cannot dangle.
		EEvent DoneEvent(FALSE);
		EEvent* DoneEventPtr = &DoneEvent;
		SyncQueue.Enqueue([InCommand, DoneEventPtr]() -> void
		{
			InCommand();
			DoneEventPtr->Signal();
		});
		WorkEvent.Signal();
		DoneEvent.Wait();
	}

	void RRHIThread::WorkerEntry()
	{
		for (;;)
		{
			WorkEvent.WaitAndReset();

			// Frames first: a sync command issued while frames are queued has to observe
			// them (resize and shutdown both need the device idle afterwards).
			FRHIFramePacket Packet;
			while (FrameQueue.TryDequeue(Packet))
			{
				ExecutePacket(Packet);
			}

			SyncQueue.DequeueAll([](TFunction<void()>&& InCommand) -> void
			{
				if (InCommand)
				{
					InCommand();
				}
			});

			if (bStopRequested.Load() != FALSE)
			{
				break;
			}
		}

		if (Executor)
		{
			Executor->WaitForIdle();
		}
	}

	void RRHIThread::ExecutePacket(FRHIFramePacket& InOutPacket)
	{
		if (!Executor)
		{
			return;
		}

		PE_PROFILE_SCOPE(PROFILER_SCOPE_RHI_THREAD);

		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_RHI_EXECUTE);
			Executor->ExecuteFramePacket(InOutPacket);
		}
		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_RHI_FENCE);
			Executor->WaitFrameSlot(InOutPacket.SlotIndex);
			Executor->ReleaseFrameSlot(InOutPacket.SlotIndex);
		}

		// The slot is safe to record into again. Present after the signal so the render
		// thread does not wait on the swap chain.
		if (InOutPacket.SlotIndex < Slots.Num<UINT32>())
		{
			Slots[InOutPacket.SlotIndex]->ReleasedEvent.Signal();
		}
		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_RHI_PRESENT);
			Executor->PresentFrame(InOutPacket.BackBufferIndex);
		}
	}

}	// namespace PigeonEngine
