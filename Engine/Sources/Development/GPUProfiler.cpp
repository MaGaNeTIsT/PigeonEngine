#include "GPUProfiler.h"

// The marker fallback reaches BeginDebugMarker / EndDebugMarker, so the command list interface
// is needed in every build rather than only the profiled one.
#include <RHI/IRCommandList.h>

#if ENGINE_ENABLE_GPU_PROFILER

#include <RHI/IRRHIDevice.h>
#include <Main/MainManager.h>
#include <EngineCore/Editor/EditorLogManager.h>

namespace PigeonEngine
{

	EGPUProfiler::EGPUProfiler()
	{
	}
	EGPUProfiler::~EGPUProfiler()
	{
	}
	void EGPUProfiler::Initialize()
	{
		// The heap is allocated lazily on the first BeginFrame: boot order can
		// run this Initialize before MainManager's render device exists. What
		// this does guarantee is a clean slate, so a second Initialize after a
		// device restart cannot inherit a stale slot or a pending record.
		ResetFrameRecords();
		Device				= nullptr;
		Heap				= nullptr;
		HeapFrameNum		= 0u;
		D3D11ReadbackDelay	= 0u;
		CurrentFrameSlot	= 0u;
		bAnyFrameStarted	= FALSE;
		DroppedResolveNum	= 0u;
		ClearPassStacks();
	}
	void EGPUProfiler::ShutDown()
	{
		if (Device)
		{
			// Drain the GPU before the heap goes away. The device owns the query
			// objects and the readback resource, and a frame may still be
			// executing against them; destroying the heap under that frame is
			// exactly the kind of shutdown-time crash the debug layer reports.
			Device->WaitForGPUIdle();
			if (Heap)
			{
				Device->DestroyTimestampHeap(Heap);
			}
		}
		Device				= nullptr;
		Heap				= nullptr;
		HeapFrameNum		= 0u;
		D3D11ReadbackDelay	= 0u;
		CurrentFrameSlot	= 0u;
		bAnyFrameStarted	= FALSE;
		DroppedResolveNum	= 0u;
		ResetFrameRecords();
		ClearPassStacks();
	}

	void EGPUProfiler::ResetFrameRecords()
	{
		for (UINT32 FrameIndex = 0u; FrameIndex < MAX_FRAMES_IN_FLIGHT; FrameIndex++)
		{
			Frames[FrameIndex]				= EFrameRecord();
			Frames[FrameIndex].SliceBegin	= FrameIndex * SLOTS_PER_FRAME;
		}
	}

	BOOL8 EGPUProfiler::EnsureHeap(IRRHIDevice* InDevice)
	{
		if (Heap)
		{
			return TRUE;
		}
		if (!InDevice)
		{
			return FALSE;
		}

		Device = InDevice;
		const UINT32 DeviceFrameInFlight = EMath::Clamp<UINT32>(InDevice->GetFrameInFlightCount(), 1u, MAX_FRAMES_IN_FLIGHT);
		const BOOL8 bIsD3D11 = (InDevice->GetBackendType() == ERHIBackendType::RHI_BACKEND_D3D11);
		D3D11ReadbackDelay = 0u;
		HeapFrameNum = DeviceFrameInFlight;
		if (bIsD3D11 != FALSE)
		{
			// Fixed delay, clamped so the ring always keeps at least one spare
			// slice for a retry: the delayed frame, the current one, and one
			// more before the delayed slice would be reused.
			D3D11ReadbackDelay = EMath::Clamp<UINT32>(EEngineSettings::ENGINE_PROFILER_GPU_D3D11_READBACK_DELAY, 1u, MAX_FRAMES_IN_FLIGHT - 2u);
			HeapFrameNum = EMath::Max(DeviceFrameInFlight, D3D11ReadbackDelay + 2u);
		}

		const UINT32 TotalSlotNum = HeapFrameNum * SLOTS_PER_FRAME;
		if (!InDevice->CreateTimestampHeap(TotalSlotNum, HeapFrameNum, &Heap))
		{
			// Reported once. The profiler is optional, but a silent failure is
			// indistinguishable from "the GPU produced no data", and that is the
			// harder symptom to chase.
			static BOOL32 bReportedHeapFailure = FALSE;
			if (bReportedHeapFailure == FALSE)
			{
				bReportedHeapFailure = TRUE;
				PE_LOG_ERROR(EString(PE_TEXT("[GPUProfiler] Could not create the GPU timestamp heap; GPU timings are unavailable.")));
			}
			Heap	= nullptr;
			Device	= nullptr;
			return FALSE;
		}

		ResetFrameRecords();
		bAnyFrameStarted	= FALSE;
		CurrentFrameSlot	= 0u;
		DroppedResolveNum	= 0u;
		ClearPassStacks();
		return TRUE;
	}

	void EGPUProfiler::BeginFrame(IRCommandList* InCmd)
	{
		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		if (!EnsureHeap(RenderDevice))
		{
			return;
		}

		if (Device->GetBackendType() == ERHIBackendType::RHI_BACKEND_D3D11)
		{
			// The profiler's own ring. The D3D11 heap holds delay + current +
			// retry slices, so this slot index is not the device frame index.
			CurrentFrameSlot = ((bAnyFrameStarted != FALSE) ? ((CurrentFrameSlot + 1u) % HeapFrameNum) : 0u);
			bAnyFrameStarted = TRUE;

			// Try every pending frame that is old enough, not just the one this
			// frame happens to point at: a readback that came back not-ready must
			// be retried, and the ring keeps one spare slice past the delay for
			// exactly that.
			for (UINT32 Age = D3D11ReadbackDelay; Age < HeapFrameNum; Age++)
			{
				const UINT32 PendingSlot = ((CurrentFrameSlot + HeapFrameNum - Age) % HeapFrameNum);
				if ((PendingSlot == CurrentFrameSlot) || (Frames[PendingSlot].bPendingResolve == FALSE))
				{
					continue;
				}
				TryResolveFrame(PendingSlot);
			}
		}
		else
		{
			// D3D12: the device's frame index names the slot whose fence
			// protected the prior occupant, and the slice count is the device's
			// frame-in-flight.
			CurrentFrameSlot = (RenderDevice->GetCurrentFrameIndex() % HeapFrameNum);
			bAnyFrameStarted = TRUE;
			TryResolveFrame(CurrentFrameSlot);
		}

		EFrameRecord& Frame = Frames[CurrentFrameSlot];

		// A pending record still sitting in this slot belonged to a frame that
		// was old enough to read but never came back ready. The slice is about
		// to be overwritten, so its samples are lost - count the frame once.
		if (Frame.bPendingResolve != FALSE)
		{
			DroppedResolveNum += 1u;
		}

		Frame				= EFrameRecord();
		Frame.SliceBegin	= CurrentFrameSlot * SLOTS_PER_FRAME;
		ClearPassStacks();

		// D3D11: open the disjoint before the first timestamp of the frame, so
		// the frame bracket and every pass timestamp fall inside it.
		// D3D12: no-op.
		Device->BeginTimestampFrame(Heap, CurrentFrameSlot);

		if (InCmd)
		{
			Frame.FrameBeginSlot	= Frame.SliceBegin + Frame.NextSlotInFrame;
			Frame.NextSlotInFrame	+= 1u;
			InCmd->WriteTimestamp(Heap, Frame.FrameBeginSlot);
			Frame.bHasFrameScope = TRUE;
		}
	}

	void EGPUProfiler::EndFrame(IRCommandList* InCmd)
	{
		if ((!Device) || (!Heap))
		{
			return;
		}

		EFrameRecord& Frame = Frames[CurrentFrameSlot];

		if ((Frame.bHasFrameScope != FALSE) && (InCmd) && (Frame.NextSlotInFrame < SLOTS_PER_FRAME))
		{
			Frame.FrameEndSlot		= Frame.SliceBegin + Frame.NextSlotInFrame;
			Frame.NextSlotInFrame	+= 1u;
			InCmd->WriteTimestamp(Heap, Frame.FrameEndSlot);
		}

		if ((Frame.NextSlotInFrame > 0u) && (InCmd))
		{
			// GPU-side copy: query heap -> readback buffer. D3D11 records a
			// no-op here; D3D12 emits ResolveQueryData so the readback is
			// populated by the time this frame's fence retires.
			InCmd->ResolveTimestampHeap(Heap, Frame.SliceBegin, Frame.NextSlotInFrame);
			Frame.bPendingResolve = TRUE;
		}

		// Disjoint End (D3D11) / no-op (D3D12).
		Device->EndTimestampFrame(Heap, CurrentFrameSlot);

		if (Frame.DroppedPassNum > 0u)
		{
			// Once per process: a renderer that overruns SLOTS_PER_FRAME does it
			// every frame, and a per-frame log would bury everything else.
			static BOOL32 bReportedSlotOverflow = FALSE;
			if (bReportedSlotOverflow == FALSE)
			{
				bReportedSlotOverflow = TRUE;
				PE_LOG_WARN(EString(PE_TEXT("[GPUProfiler] A frame overflowed its pass slot budget; some pass timings were dropped. Raise SLOTS_PER_FRAME or lower the pass count.")));
			}
		}

		ClearPassStacks();
	}

	BOOL8 EGPUProfiler::OnPassBegin(IRCommandList* InCmd, const CHAR* InName)
	{
		if ((!InCmd) || (!InName) || (!Heap) || (!bPassRecordingEnabled))
		{
			return FALSE;
		}

		EPassRecord Record;
		Record.Name	= EName(InName);

		BOOL8 bOverflow = FALSE;
		{
			EScopedLock ScopedLock(PassMutex);
			TArray<EPassRecord>* Stack = PassStacks.FindValueAsPtr(InCmd);
			if (!Stack)
			{
				PassStacks.Add(InCmd, TArray<EPassRecord>());
				Stack = PassStacks.FindValueAsPtr(InCmd);
			}
			EFrameRecord& Frame = Frames[CurrentFrameSlot];
			if ((!Stack) || ((Frame.NextSlotInFrame + 1u) > SLOTS_PER_FRAME))
			{
				Frame.DroppedPassNum += 1u;
				// A placeholder keeps the matching OnPassEnd popping this pass rather than
				// its parent; only the GPU event below survives.
				Record.SlotBegin	= INVALID_SLOT;
				Record.SlotEnd		= INVALID_SLOT;
				if (Stack)
				{
					Stack->Add(Record);
				}
				bOverflow = TRUE;
			}
			else
			{
				Record.SlotBegin = Frame.SliceBegin + Frame.NextSlotInFrame;
				Record.SlotEnd	 = Record.SlotBegin;
				Frame.NextSlotInFrame += 1u;
				Stack->Add(Record);
			}
		}

		if (bOverflow != FALSE)
		{
			InCmd->BeginGPUEvent(EString(InName));
			return TRUE;
		}

		InCmd->WriteTimestamp(Heap, Record.SlotBegin);
		InCmd->BeginGPUEvent(EString(InName));
		return TRUE;
	}

	BOOL8 EGPUProfiler::OnPassEnd(IRCommandList* InCmd)
	{
		if ((!InCmd) || (!Heap) || (!bPassRecordingEnabled))
		{
			return FALSE;
		}

		EPassRecord Record;
		BOOL8 bOverflow = FALSE;
		{
			EScopedLock ScopedLock(PassMutex);
			TArray<EPassRecord>* Stack = PassStacks.FindValueAsPtr(InCmd);
			if ((!Stack) || (Stack->Num<INT32>() <= 0))
			{
				return FALSE;	// stray End - silently drop
			}
			const INT32 StackNum = Stack->Num<INT32>();
			Record = (*Stack)[StackNum - 1];
			Stack->RemoveAt(StackNum - 1);

			if (Record.SlotBegin == INVALID_SLOT)
			{
				// Overflowed at Begin; only the GPU event is still open.
				bOverflow = TRUE;
			}
			else
			{
				EFrameRecord& Frame = Frames[CurrentFrameSlot];
				if ((Frame.NextSlotInFrame + 1u) > SLOTS_PER_FRAME)
				{
					Frame.DroppedPassNum += 1u;
					bOverflow = TRUE;
				}
				else
				{
					Record.SlotEnd = Frame.SliceBegin + Frame.NextSlotInFrame;
					Frame.NextSlotInFrame += 1u;
					Frame.Passes.Add(Record);
				}
			}
		}

		if (bOverflow != FALSE)
		{
			InCmd->EndGPUEvent();
			return TRUE;
		}

		InCmd->WriteTimestamp(Heap, Record.SlotEnd);
		InCmd->EndGPUEvent();
		return TRUE;
	}

	void EGPUProfiler::ClearPassStacks()
	{
		EScopedLock ScopedLock(PassMutex);
		PassStacks.Empty();
	}

	void EGPUProfiler::TryResolveFrame(UINT32 InFrameSlot)
	{
		if (InFrameSlot >= HeapFrameNum)
		{
			return;
		}
		EFrameRecord& Frame = Frames[InFrameSlot];
		if (Frame.bPendingResolve == FALSE)
		{
			return;
		}
		if (Frame.NextSlotInFrame == 0u)
		{
			Frame				= EFrameRecord();
			Frame.SliceBegin	= InFrameSlot * SLOTS_PER_FRAME;
			return;
		}

		// Pull every tick in this slice in one call to minimise GetData / Map
		// traffic.
		UINT64 Ticks[SLOTS_PER_FRAME] = {};
		const BOOL8 bResolved = Device->ResolveTimestamps(Heap, InFrameSlot, Frame.SliceBegin, Frame.NextSlotInFrame, Ticks);
		if (bResolved == FALSE)
		{
			// D3D11: the query is simply not ready yet. Keep the record so the
			// next BeginFrame retries before the slice is reused.
			// D3D12: a failed resolve is a real fault (its readback is protected
			// by the frame fence), so report it and drop rather than retry a
			// readback that will never become valid.
			if (Device->GetBackendType() != ERHIBackendType::RHI_BACKEND_D3D11)
			{
				static BOOL32 bReportedResolveFailure = FALSE;
				if (bReportedResolveFailure == FALSE)
				{
					bReportedResolveFailure = TRUE;
					PE_LOG_WARN(EString(PE_TEXT("[GPUProfiler] A D3D12 timestamp readback could not be resolved; GPU samples are being dropped.")));
				}
				DroppedResolveNum += 1u;
				Frame				= EFrameRecord();
				Frame.SliceBegin	= InFrameSlot * SLOTS_PER_FRAME;
			}
			return;
		}

		const UINT64 Frequency = Device->GetGPUTicksPerSecond(Heap);
		if (Frequency > 0u)
		{
			const DOUBLE InverseFrequency = 1.0 / static_cast<DOUBLE>(Frequency);
			// One sample per pass name: a pass split across recorders produces one record per
			// recorder, and the row the panel shows has to be their sum for the frame.
			TMap<EName, DOUBLE> PassSeconds;
			for (INT32 PassIndex = 0; PassIndex < Frame.Passes.Num<INT32>(); PassIndex++)
			{
				const EPassRecord& Pass = Frame.Passes[PassIndex];
				const UINT32 IndexBegin = Pass.SlotBegin - Frame.SliceBegin;
				const UINT32 IndexEnd   = Pass.SlotEnd   - Frame.SliceBegin;
				if ((IndexBegin >= Frame.NextSlotInFrame) || (IndexEnd >= Frame.NextSlotInFrame))
				{
					continue;
				}
				const UINT64 TickBegin = Ticks[IndexBegin];
				const UINT64 TickEnd   = Ticks[IndexEnd];
				if (TickEnd <= TickBegin)
				{
					continue;	// wrap / glitch
				}
				const DOUBLE Seconds = static_cast<DOUBLE>(TickEnd - TickBegin) * InverseFrequency;
				DOUBLE* Existing = PassSeconds.FindValueAsPtr(Pass.Name);
				if (Existing)
				{
					*Existing += Seconds;
				}
				else
				{
					PassSeconds.Add(Pass.Name, Seconds);
				}
			}
			for (TMap<EName, DOUBLE>::TIterator It = PassSeconds.Begin(); It != PassSeconds.End(); It++)
			{
				EProfiler::GetManagerSingleton()->RecordGPUSample(It->first, It->second);
			}

			if ((Frame.bHasFrameScope != FALSE)
				&& (Frame.FrameBeginSlot >= Frame.SliceBegin) && (Frame.FrameEndSlot >= Frame.SliceBegin))
			{
				const UINT32 IndexBegin = Frame.FrameBeginSlot - Frame.SliceBegin;
				const UINT32 IndexEnd   = Frame.FrameEndSlot - Frame.SliceBegin;
				if ((IndexBegin < Frame.NextSlotInFrame) && (IndexEnd < Frame.NextSlotInFrame) && (Ticks[IndexEnd] > Ticks[IndexBegin]))
				{
					EProfiler::GetManagerSingleton()->RecordGPUSample(
						EName(PROFILER_SCOPE_GPU_FRAME), static_cast<DOUBLE>(Ticks[IndexEnd] - Ticks[IndexBegin]) * InverseFrequency);
				}
			}
		}

		Frame				= EFrameRecord();
		Frame.SliceBegin	= InFrameSlot * SLOTS_PER_FRAME;
	}

};

#else

namespace PigeonEngine
{
	// Profiler disabled: empty out-of-line bodies so the singleton object
	// still has linkage for any vestigial references.
	EGPUProfiler::EGPUProfiler()
	{

	}
	EGPUProfiler::~EGPUProfiler()
	{

	}
	void EGPUProfiler::Initialize()
	{

	}
	void EGPUProfiler::ShutDown()
	{

	}
	void EGPUProfiler::BeginFrame(IRCommandList*)
	{

	}
	void EGPUProfiler::EndFrame(IRCommandList*)
	{

	}
	BOOL8 EGPUProfiler::OnPassBegin(IRCommandList*, const CHAR*)
	{
		return FALSE;
	}
	BOOL8 EGPUProfiler::OnPassEnd(IRCommandList*)
	{
		return FALSE;
	}
	BOOL8 EGPUProfiler::EnsureHeap(IRRHIDevice*)
	{
		return FALSE;
	}
	void EGPUProfiler::TryResolveFrame(UINT32)
	{

	}
	void EGPUProfiler::ResetFrameRecords()
	{

	}
};

#endif

namespace PigeonEngine
{

	BOOL8 EGPUProfiler::OpenPassEvent(IRCommandList* InCommandList, const CHAR* InName)
	{
		if ((!InCommandList) || (!InName))
		{
			return FALSE;
		}
#if ENGINE_ENABLE_GPU_PROFILER
		// The profiler writes the timestamps and opens the GPU event itself, so the marker below
		// must not duplicate it.
		if (EGPUProfiler::GetManagerSingleton()->OnPassBegin(InCommandList, InName) != FALSE)
		{
			return TRUE;
		}
#endif
#if ENGINE_ENABLE_GPU_MARKERS
		InCommandList->BeginDebugMarker(EString(InName));
		return TRUE;
#else
		return FALSE;
#endif
	}

	void EGPUProfiler::ClosePassEvent(IRCommandList* InCommandList, const BOOL8 InIsOpen)
	{
		if ((!InCommandList) || (InIsOpen == FALSE))
		{
			return;
		}
#if ENGINE_ENABLE_GPU_PROFILER
		// TRUE means the profiler closed its own record and its own GPU event.
		if (EGPUProfiler::GetManagerSingleton()->OnPassEnd(InCommandList) != FALSE)
		{
			return;
		}
#endif
#if ENGINE_ENABLE_GPU_MARKERS
		InCommandList->EndDebugMarker();
#endif
	}

}	// namespace PigeonEngine
