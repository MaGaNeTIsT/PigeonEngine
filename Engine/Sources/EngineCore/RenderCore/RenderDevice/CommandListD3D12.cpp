#include "CommandListD3D12.h"
#include "CommandPacketsD3D12.h"
#include "DeviceD3D12.h"
#include "D3D12Native.h"
#include <CoreMinimal.h>
#include <Development/EditorLogManager.h>
#include <Development/GPUProfiler.h>

namespace PigeonEngine
{

// CD3DX12 replacements (d3dx12.h not available in this SDK)
static inline D3D12_CPU_DESCRIPTOR_HANDLE OffsetCPUHandle(D3D12_CPU_DESCRIPTOR_HANDLE Base, INT32 Offset, UINT32 DescriptorSize)
{
	D3D12_CPU_DESCRIPTOR_HANDLE Result = Base;
	Result.ptr += static_cast<SIZE_T>(Offset) * static_cast<SIZE_T>(DescriptorSize);
	return Result;
}
static inline D3D12_GPU_DESCRIPTOR_HANDLE OffsetGPUHandle(D3D12_GPU_DESCRIPTOR_HANDLE Base, INT32 Offset, UINT32 DescriptorSize)
{
	D3D12_GPU_DESCRIPTOR_HANDLE Result = Base;
	Result.ptr += static_cast<UINT64>(Offset) * static_cast<UINT64>(DescriptorSize);
	return Result;
}

RCommandListD3D12::RCommandListD3D12(RDeviceD3D12* InOwnerDevice)
	: OwnerDevice(InOwnerDevice)
	, CommandStream(nullptr)
	, NativeCommandList(nullptr)
	, RecorderIndex(0u)
	, RecordMode(ERHIRecordModeType::RHI_RECORD_MODE_IMMEDIATE)
	, GraphicsSignature{}
	, ComputeSignature{}
	, CurrentSRVTableBase(0u)
	, CurrentUAVTableBase(0u)
	, CurrentSamplerTableBase(0u)
	, SetArenaNext(0u)
	, SetArenaEnd(0u)
	, LiveSetSRVWidth(0u)
	, LiveSetUAVWidth(0u)
	, bResourceSetLive(FALSE)
	, bResourceSetSealed(FALSE)
	, bSetArenaWrapped(FALSE)
	, bTableRegionKnown(FALSE)
	, CurrentPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST)
	, HasBoundPipeline(FALSE)
	, BoundPipelineState(nullptr)
	, bPassEventOpen(FALSE)
	, BoundRenderTargetFormats{}
	, BoundRenderTargetCount(0u)
	, BoundDepthStencilFormat(RFormatType::FORMAT_UNKNOWN)
{
}

RCommandListD3D12::~RCommandListD3D12()
{
}

void RCommandListD3D12::SetCommandStream(RRHICommandStream* InStream, const UINT32 InRecorderIndex)
{
	CommandStream               = InStream;
	RecorderIndex              = InRecorderIndex;
	RecordMode                 = ERHIRecordModeType::RHI_RECORD_MODE_IMMEDIATE;
	GraphicsSignature          = RBoundSignature{};
	ComputeSignature           = RBoundSignature{};
	CurrentSRVTableBase        = 0u;
	CurrentUAVTableBase        = 0u;
	CurrentSamplerTableBase    = 0u;
	SetArenaNext               = 0u;
	SetArenaEnd                = 0u;
	LiveSetSRVWidth            = 0u;
	LiveSetUAVWidth            = 0u;
	bResourceSetLive           = FALSE;
	bResourceSetSealed         = FALSE;
	bSetArenaWrapped           = FALSE;
	bTableRegionKnown          = FALSE;
	bPassEventOpen             = FALSE;
	CurrentPrimitiveTopology   = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
	HasBoundPipeline           = FALSE;
	BoundPipelineState         = nullptr;
	// Nothing is bound before the recording begins a pass, and the format comparison reads these
	// as "unknown" until one does.
	BoundRenderTargetCount     = 0u;
	BoundDepthStencilFormat    = RFormatType::FORMAT_UNKNOWN;
	for (UINT32 i = 0u; i < D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT; i++)
	{
		BoundRenderTargetFormats[i] = RFormatType::FORMAT_UNKNOWN;
	}

	// No root signature is bound here. Every pipeline state carries the signature its own
	// program's reflection generated, so the first SetPipelineState of the recording binds
	// the right one and re-points the tables from that signature's layout.
	//
	// The frame's descriptor arena, on the other hand, is a device constant and is known
	// before any signature is: a descriptor write only needs the arena, and becomes
	// visible once a pipeline state points its tables at the set holding it. The arena
	// follows the frame slot and the recorder, and it continues where the recorder's
	// previous list in this frame stopped: every list of a frame is executed in one
	// batch, so a list that restarted at the slice base would overwrite descriptors an
	// earlier list already pointed its draws at.
	if (CommandStream && OwnerDevice)
	{
		const UINT32 ArenaBase = OwnerDevice->GetSlotSetArenaBase(RecorderIndex);
		SetArenaNext               = ArenaBase + OwnerDevice->GetSlotSetArenaUsed(RecorderIndex);
		SetArenaEnd                = ArenaBase + OwnerDevice->GetSlotSetArenaCapacity();
		CurrentSRVTableBase        = SetArenaNext;
		CurrentUAVTableBase        = SetArenaNext;
		CurrentSamplerTableBase    = OwnerDevice->GetSlotSamplerTableBase();
		bTableRegionKnown          = TRUE;
	}
}

void RCommandListD3D12::BindLayoutTables(const RRHIPipelineLayoutInfo& InLayoutInfo, BOOL8 InIsCompute)
{
	if (!CommandStream || !OwnerDevice)
	{
		return;
	}

	// Every table of the layout is bound at the live resource set. Which descriptors that
	// set holds is the recorder's answer, not a fixed frame offset: the set is what the
	// slot bindings of the current draw wrote into. A layout that has no table of some kind
	// leaves that root unbound.
	if (InLayoutInfo.SRVTableRoot != RHI_INVALID_ROOT_INDEX)
	{
		FRHID3D12BindRootTableCommand& Command = CommandStream->Push<FRHID3D12BindRootTableCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_BIND_ROOT_TABLE));
		Command.RootIndex  = InLayoutInfo.SRVTableRoot;
		Command.Table      = OffsetGPUHandle(
			OwnerDevice->GetCBVSRVUAVHeapGPUStart(),
			static_cast<INT32>(CurrentSRVTableBase),
			static_cast<INT32>(OwnerDevice->GetCBVSRVUAVDescriptorSize()));
		Command.bIsCompute = InIsCompute;
	}
	if (InLayoutInfo.UAVTableRoot != RHI_INVALID_ROOT_INDEX)
	{
		FRHID3D12BindRootTableCommand& Command = CommandStream->Push<FRHID3D12BindRootTableCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_BIND_ROOT_TABLE));
		Command.RootIndex  = InLayoutInfo.UAVTableRoot;
		Command.Table      = OffsetGPUHandle(
			OwnerDevice->GetCBVSRVUAVHeapGPUStart(),
			static_cast<INT32>(CurrentUAVTableBase),
			static_cast<INT32>(OwnerDevice->GetCBVSRVUAVDescriptorSize()));
		Command.bIsCompute = InIsCompute;
	}
	if ((InLayoutInfo.SamplerTableRoot != RHI_INVALID_ROOT_INDEX) && OwnerDevice->GetSamplerHeap())
	{
		// Samplers are a fixed region rather than part of the set: every program samples
		// through the renderer wide samplers, which are written once per frame at their own
		// registers, so no draw can disagree with another about them.
		FRHID3D12BindRootTableCommand& Command = CommandStream->Push<FRHID3D12BindRootTableCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_BIND_ROOT_TABLE));
		Command.RootIndex  = InLayoutInfo.SamplerTableRoot;
		Command.Table      = OffsetGPUHandle(
			OwnerDevice->GetSamplerHeap()->GetGPUDescriptorHandleForHeapStart(),
			static_cast<INT32>(CurrentSamplerTableBase),
			static_cast<INT32>(OwnerDevice->GetSamplerDescriptorSize()));
		Command.bIsCompute = InIsCompute;
	}
}

void RCommandListD3D12::SealResourceSet() noexcept
{
	// A draw has read the live set now, and a descriptor is read by the GPU when the draw
	// executes rather than when it is recorded: writing that set again would change what the
	// draw reads. Sealing it is what makes the next write open a set of its own.
	bResourceSetSealed = TRUE;
}

BOOL32 RCommandListD3D12::AcquireTransientDescriptor(D3D12_CPU_DESCRIPTOR_HANDLE& OutCPU, D3D12_GPU_DESCRIPTOR_HANDLE& OutGPU)
{
	OutCPU = D3D12_CPU_DESCRIPTOR_HANDLE{};
	OutGPU = D3D12_GPU_DESCRIPTOR_HANDLE{};
	if ((!CommandStream) || (!OwnerDevice) || (bTableRegionKnown == FALSE))
	{
		return FALSE;
	}
	if (SetArenaNext >= SetArenaEnd)
	{
		PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("[CommandListD3D12] The recorder's descriptor set arena is exhausted by a transient descriptor.")));
		return FALSE;
	}
	const UINT32 HeapIndex = SetArenaNext;
	SetArenaNext++;
	OutCPU = OffsetCPUHandle(
		OwnerDevice->GetCBVSRVUAVHeapStart(),
		static_cast<INT32>(HeapIndex),
		static_cast<INT32>(OwnerDevice->GetCBVSRVUAVDescriptorSize()));
	OutGPU = OffsetGPUHandle(
		OwnerDevice->GetCBVSRVUAVHeapGPUStart(),
		static_cast<INT32>(HeapIndex),
		static_cast<INT32>(OwnerDevice->GetCBVSRVUAVDescriptorSize()));
	return TRUE;
}

BOOL32 RCommandListD3D12::OpenResourceSet(const RRHIPipelineLayoutInfo& InLayout, const UINT32 InSlot, const BOOL8 InIsUAV)
{
	// One set is an SRV table followed by a UAV table, sized to cover what the bound
	// program's signature declares and never less than the slot being written: a write has
	// to land inside the range this set owns, or it would edit the next set's descriptors.
	const UINT32 SRVWidth = ((InIsUAV != FALSE) ? EMath::Max(InLayout.SRVTableSize, 1u)
		: EMath::Max(InLayout.SRVTableSize, static_cast<UINT32>(InSlot + 1u)));
	const UINT32 UAVWidth = ((InIsUAV != FALSE) ? EMath::Max(InLayout.UAVTableSize, static_cast<UINT32>(InSlot + 1u))
		: EMath::Max(InLayout.UAVTableSize, 1u));

	if ((SetArenaNext + SRVWidth + UAVWidth) > SetArenaEnd)
	{
		// Wrapping would hand the first sets' descriptors out again, which makes the draws
		// recorded with them read these resources instead. With several recorders in one
		// frame that is a silent cross-draw corruption, so the arena is a hard budget: the
		// caller drops the set and the recorder reports the exhaustion.
		PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("[CommandListD3D12] The recorder's descriptor set arena is exhausted.")));
		return FALSE;
	}

	CurrentSRVTableBase = SetArenaNext;
	SetArenaNext += SRVWidth;
	CurrentUAVTableBase = SetArenaNext;
	SetArenaNext += UAVWidth;
	// The device keeps the session's high water mark, which is what the arena budget is
	// sized from and what the shutdown report prints. The base is this recorder's own slice,
	// so the difference is exactly what this recording has handed out so far.
	OwnerDevice->NoteSlotSetArenaUsage(SetArenaNext - OwnerDevice->GetSlotSetArenaBase(RecorderIndex));
	LiveSetSRVWidth = SRVWidth;
	LiveSetUAVWidth = UAVWidth;
	bResourceSetLive = TRUE;
	bResourceSetSealed = FALSE;

	// Every descriptor of the new set starts as a null view. A program's table range covers
	// registers it declares, culled ones included, and a register this frame never binds would
	// otherwise hold whatever the previous frame's set left there - the final blit's source in
	// the lighting pass's t0, for one, which reads as a resource that is also the draw's own
	// render target.
	for (UINT32 SlotIndex = 0u; SlotIndex < SRVWidth; SlotIndex++)
	{
		OwnerDevice->WriteNullShaderResourceView(CurrentSRVTableBase + SlotIndex);
	}
	for (UINT32 SlotIndex = 0u; SlotIndex < UAVWidth; SlotIndex++)
	{
		OwnerDevice->WriteNullUnorderedAccessView(CurrentUAVTableBase + SlotIndex);
	}

	// Point the bound signatures' tables at the new set. A root table binding is an ordered
	// command, so it only affects the draws recorded after it; the descriptors of the
	// previous set stay exactly what its own draws were recorded with. Both stages are
	// re-pointed because they share the arena: a set opened while recording one stage would
	// otherwise leave the other stage's roots on a set that is no longer the live one.
	if (GraphicsSignature.NativeSignature)
	{
		BindLayoutTables(GraphicsSignature.LayoutInfo, FALSE);
	}
	if (ComputeSignature.NativeSignature)
	{
		BindLayoutTables(ComputeSignature.LayoutInfo, TRUE);
	}
	return TRUE;
}

void RCommandListD3D12::ReserveResourceSetWidth(const RRHIPipelineLayoutInfo& InLayout)
{
	// A program reads the tables its own layout declares, whether or not this frame's binds
	// fill every register in them, so a set narrower than the layout would have that program
	// read the next set's descriptors. Sizing one here keeps that from depending on binding
	// discipline, and it only happens when the live set is too narrow: a run of programs with
	// the same table shape shares a set.
	//
	// A sealed set is still readable: sealing only says its descriptors may not be written
	// again. A program that declares no descriptor table at all cannot read a stale slot, so
	// its draw can reuse the sealed set - and a depth only pass (the shadow atlas) is exactly
	// that program. Opening a fresh set for it would make every caster pay a set worth of null
	// descriptors and root table writes it never uses. A program that does declare a table
	// still opens a new set here: its unbound slots rely on the null fill, and reusing the
	// previous draw's descriptors in those slots would bind another draw's resources.
	if ((bTableRegionKnown == FALSE) || (!OwnerDevice))
	{
		return;
	}
	if (bResourceSetLive != FALSE)
	{
		const BOOL32 bTablesFit = ((InLayout.SRVTableSize <= LiveSetSRVWidth) && (InLayout.UAVTableSize <= LiveSetUAVWidth)) ? TRUE : FALSE;
		if ((bTablesFit != FALSE)
			&& ((bResourceSetSealed == FALSE)
				|| ((InLayout.SRVTableSize == 0u) && (InLayout.UAVTableSize == 0u))))
		{
			return;
		}
	}
	OpenResourceSet(InLayout, 0u, FALSE);
}

BOOL32 RCommandListD3D12::EnsureResourceSet(ERHIShaderStage InStage, UINT32 InSlot, BOOL8 InIsUAV)
{
	if ((bTableRegionKnown == FALSE) || (!OwnerDevice))
	{
		return FALSE;
	}

	const BOOL8 bIsCompute = ((InStage == ERHIShaderStage::RHI_SHADER_STAGE_COMPUTE) ? TRUE : FALSE);
	const RRHIPipelineLayoutInfo& Layout = (bIsCompute ? ComputeSignature.LayoutInfo : GraphicsSignature.LayoutInfo);

	// The live set takes the write when no draw has read it yet and it was sized for the bound
	// program's tables. Anything else opens a fresh set, so the descriptors a draw reads are
	// never written after the draw was recorded.
	//
	// The width test is against the bound program's tables, not only against the slot: a
	// program whose table is wider than the live set could read past the set's descriptors
	// into the next one's, even for a register this write does not touch.
	const BOOL8 bWideEnough = ((InIsUAV != FALSE)
		? (((Layout.UAVTableSize <= LiveSetUAVWidth) && (InSlot < LiveSetUAVWidth)) ? TRUE : FALSE)
		: (((Layout.SRVTableSize <= LiveSetSRVWidth) && (InSlot < LiveSetSRVWidth)) ? TRUE : FALSE));
	if ((bResourceSetLive != FALSE) && (bResourceSetSealed == FALSE) && (bWideEnough != FALSE))
	{
		return TRUE;
	}
	return OpenResourceSet(Layout, InSlot, InIsUAV);
}

UINT32 RCommandListD3D12::GetRootParameterBound(const RBoundSignature& InBound) const
{
	// The bound signature decides its own parameter count, zero included: a signature without
	// root parameters has no root index to write to, and with nothing bound there is no root
	// signature at all, so no root index is valid. A root write is only meaningful after the
	// pipeline state that carries the signature its roots live in.
	return InBound.LayoutInfo.ParameterCount;
}

// =========================================================================
// IRCommandList lifecycle
// =========================================================================

void RCommandListD3D12::Reset()
{
	CommandStream              = nullptr;
	NativeCommandList          = nullptr;
	GraphicsSignature          = RBoundSignature{};
	ComputeSignature           = RBoundSignature{};
	CurrentSRVTableBase        = 0u;
	CurrentUAVTableBase        = 0u;
	CurrentSamplerTableBase    = 0u;
	SetArenaNext               = 0u;
	SetArenaEnd                = 0u;
	LiveSetSRVWidth            = 0u;
	LiveSetUAVWidth            = 0u;
	bResourceSetLive           = FALSE;
	bResourceSetSealed         = FALSE;
	bSetArenaWrapped           = FALSE;
	bTableRegionKnown          = FALSE;
	bPassEventOpen             = FALSE;
	CurrentPrimitiveTopology   = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
	HasBoundPipeline           = FALSE;
	BoundPipelineState         = nullptr;
	BoundRenderTargetCount     = 0u;
	BoundDepthStencilFormat    = RFormatType::FORMAT_UNKNOWN;
	for (UINT32 i = 0u; i < D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT; i++)
	{
		BoundRenderTargetFormats[i] = RFormatType::FORMAT_UNKNOWN;
	}
}

void RCommandListD3D12::Close()
{
	if (CommandStream && OwnerDevice && bTableRegionKnown)
	{
		// The next stream this recorder records in the frame starts after the sets this one
		// handed out. Committed at close, which happens before the next stream is acquired.
		const UINT32 ArenaBase = OwnerDevice->GetSlotSetArenaBase(RecorderIndex);
		const UINT32 ArenaUsed = ((SetArenaNext > ArenaBase) ? (SetArenaNext - ArenaBase) : 0u);
		OwnerDevice->CommitSlotSetArenaUsed(RecorderIndex, ArenaUsed);
	}
}

void RCommandListD3D12::SetRecordMode(const ERHIRecordModeType InMode)
{
	// The mode decides whether every later render pass reads resource state. Switching it
	// after the first command would leave a half tracked recording, so the contract is that
	// a caller leases a recorder, sets the mode, and records. The scheduler follows that order.
	PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: the record mode is set after recording started.")),
		(BoundPipelineState == nullptr));
	RecordMode = InMode;
}

// =========================================================================
// IRCommandList render passes
// =========================================================================

void RCommandListD3D12::BeginRenderPass(const RRHIRenderPassDesc& InDesc)
{
	if (!CommandStream || !OwnerDevice)
	{
		return;
	}

	// Pass event: a profiler record when it is recording, a debug marker otherwise. The flag
	// is what makes EndRenderPass close only an event this recording opened.
	bPassEventOpen = EGPUProfiler::OpenPassEvent(this, InDesc.PassName);

	// A worker stream runs with EXTERNAL state: the stage sync stream has already recorded the
	// transitions this pass depends on, so the pass binds the attachments without adding any.
	const BOOL32 bExternalState = ((RecordMode == ERHIRecordModeType::RHI_RECORD_MODE_EXTERNAL) ? TRUE : FALSE);

	// OMSetRenderTargets (and the barrier array below) only cover
	// D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT views; the RHI desc allows more, so a caller
	// asking for extra targets has to be told rather than silently served fewer.
	PE_CHECK((ENGINE_RENDER_CORE_ERROR),
		(PE_TEXT("D3D12: RenderTargetCount exceeds the simultaneous render-target limit.")),
		(InDesc.RenderTargetCount <= D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT));

	// Auto-insert transition barriers. Each render target goes to RENDER_TARGET; the
	// depth-stencil goes to DEPTH_WRITE (or DEPTH_READ when the binding is read-only).
	// Resources already in the requested state get skipped.
	FRHID3D12BeginRenderPassCommand& Packet = CommandStream->Push<FRHID3D12BeginRenderPassCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_BEGIN_RENDER_PASS));
	UINT32 BarrierCount = 0u;

	// The formats of what this pass binds, recorded for the pipeline state comparison: a pass
	// that binds a target whose format its state does not declare is a device removed at the
	// first draw, and the only place that can see both is here and SetPipelineState.
	BoundRenderTargetCount  = 0u;
	BoundDepthStencilFormat = RFormatType::FORMAT_UNKNOWN;
	for (UINT32 i = 0u; i < D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT; i++)
	{
		BoundRenderTargetFormats[i] = RFormatType::FORMAT_UNKNOWN;
	}

	UINT32 RTVCount = 0u;
	for (UINT32 i = 0u; i < InDesc.RenderTargetCount && i < D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT; i++)
	{
		const RRHIRenderTargetBinding& RT = InDesc.RenderTargets[i];
		if (!RT.Target)
		{
			continue;
		}
		IRD3D12Texture* Tex = static_cast<IRD3D12Texture*>(RT.Target);
		const D3D12_CPU_DESCRIPTOR_HANDLE TargetView = Tex->GetD3D12RTVHandle();
		if (TargetView.ptr == 0u)
		{
			// A target whose view was never created would bind nothing - the slot would be
			// unbound and every draw of the pass would land nowhere - and handing the API a
			// null view is an error on its own. The pass is named so the missing view can be
			// traced back to whatever created the texture.
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: a render pass target carries no render target view.")));
			continue;
		}
		Packet.RenderTargets[i].View       = TargetView;
		Packet.RenderTargets[i].LoadOp     = static_cast<UINT8>(RT.LoadOp);
		Packet.RenderTargets[i].ClearColor = RT.ClearColor;
		RTVCount = i + 1u;
		BoundRenderTargetFormats[i] = RT.Target->GetViewFormat(ERHIViewFormatType::RHI_VIEW_FORMAT_RTV);
		BoundRenderTargetCount = i + 1u;

		ERHIResourceState CurrentState = RT.Target->GetCurrentState();
		if ((bExternalState == FALSE) && (CurrentState != ERHIResourceState::RHI_RESOURCE_STATE_RENDER_TARGET))
		{
			D3D12_RESOURCE_STATES Before, After;
			RDeviceD3D12::TranslateResourceStates(Before, CurrentState);
			RDeviceD3D12::TranslateResourceStates(After, ERHIResourceState::RHI_RESOURCE_STATE_RENDER_TARGET);
			Packet.Barriers[BarrierCount].Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
			Packet.Barriers[BarrierCount].Transition.pResource   = Tex->GetD3D12Resource();
			Packet.Barriers[BarrierCount].Transition.StateBefore = Before;
			Packet.Barriers[BarrierCount].Transition.StateAfter  = After;
			Packet.Barriers[BarrierCount].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
			BarrierCount++;
			RT.Target->SetCurrentState(ERHIResourceState::RHI_RESOURCE_STATE_RENDER_TARGET);
		}
	}
	Packet.RenderTargetCount = RTVCount;

	// A pass that asked for targets and got none has nothing to write into: OMSetRenderTargets
	// with a count of zero unbinds every slot, and the draws of that pass would be recorded
	// against no render target at all. Saying so here names the pass instead of leaving a black
	// frame behind.
	PE_CHECK((ENGINE_RENDER_CORE_ERROR),
		(PE_TEXT("D3D12: a render pass has no target it can write into.")),
		((InDesc.RenderTargetCount == 0u) || (RTVCount > 0u)));

	if (InDesc.DepthStencil.Target)
	{
		IRD3D12Texture* Tex = static_cast<IRD3D12Texture*>(InDesc.DepthStencil.Target);
		Packet.DepthView = Tex->GetD3D12DSVHandle();
		// A depth target without a view would be passed to the API as a null handle: the pass
		// would then run with its depth test and depth write switched off, against a pipeline
		// state that declares both, which shows up as geometry drawing without occlusion. The
		// binding is dropped rather than handed over in that shape, and the missing view is
		// named so it can be traced back to whatever created the texture.
		Packet.bHasDepth = ((Packet.DepthView.ptr != 0u) ? TRUE : FALSE);
		PE_CHECK((ENGINE_RENDER_CORE_ERROR),
			(PE_TEXT("D3D12: a render pass depth target carries no depth stencil view.")),
			(Packet.bHasDepth != FALSE));
		if (Packet.bHasDepth != FALSE)
		{
			BoundDepthStencilFormat = InDesc.DepthStencil.Target->GetViewFormat(ERHIViewFormatType::RHI_VIEW_FORMAT_DSV);
		}

		ERHIResourceState TargetState = InDesc.DepthStencil.bIsReadOnly
			? ERHIResourceState::RHI_RESOURCE_STATE_DEPTH_READ
			: ERHIResourceState::RHI_RESOURCE_STATE_DEPTH_WRITE;
		ERHIResourceState CurrentState = InDesc.DepthStencil.Target->GetCurrentState();
		if ((bExternalState == FALSE) && (CurrentState != TargetState))
		{
			D3D12_RESOURCE_STATES Before, After;
			RDeviceD3D12::TranslateResourceStates(Before, CurrentState);
			RDeviceD3D12::TranslateResourceStates(After, TargetState);
			Packet.Barriers[BarrierCount].Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
			Packet.Barriers[BarrierCount].Transition.pResource   = Tex->GetD3D12Resource();
			Packet.Barriers[BarrierCount].Transition.StateBefore = Before;
			Packet.Barriers[BarrierCount].Transition.StateAfter  = After;
			Packet.Barriers[BarrierCount].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
			BarrierCount++;
			InDesc.DepthStencil.Target->SetCurrentState(TargetState);
		}
	}
	Packet.BarrierCount = BarrierCount;
	Packet.DepthLoadOp   = static_cast<UINT8>(InDesc.DepthStencil.DepthLoadOp);
	Packet.StencilLoadOp = static_cast<UINT8>(InDesc.DepthStencil.StencilLoadOp);
	Packet.ClearDepth    = InDesc.DepthStencil.ClearDepth;
	Packet.ClearStencil  = InDesc.DepthStencil.ClearStencil;
}

void RCommandListD3D12::EndRenderPass()
{
	// No-op on D3D12 (render passes are not natively scoped in basic D3D12).

	// Pass event: closes the profiler record or the debug marker this recording opened. A
	// worker stream records with a null PassName and must not close the render thread's record.
	if (bPassEventOpen != FALSE)
	{
		EGPUProfiler::ClosePassEvent(this, bPassEventOpen);
		bPassEventOpen = FALSE;
	}
}

// =========================================================================
// IRCommandList barriers
// =========================================================================

void RCommandListD3D12::SetResourceState(IRRHIResource* InResource, const ERHIResourceState InState)
{
	if (!CommandStream || !InResource)
	{
		return;
	}
	const ERHIResourceState CurrentState = InResource->GetCurrentState();
	if (CurrentState == InState)
	{
		return;
	}
	if (RecordMode == ERHIRecordModeType::RHI_RECORD_MODE_EXTERNAL)
	{
		// The stage sync stream owns every transition. A worker recording one is a planning
		// bug: the transition would be recorded after the resources were already used, or
		// with a Before state the sync stream has since changed.
		PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: an EXTERNAL state list requested a resource transition.")));
		return;
	}

	D3D12_RESOURCE_STATES StateBefore, StateAfter;
	RDeviceD3D12::TranslateResourceStates(StateBefore, CurrentState);
	RDeviceD3D12::TranslateResourceStates(StateAfter, InState);

	ID3D12Resource* NativeResource = nullptr;
	ERHIResourceTypeTag TypeTag = InResource->GetResourceType();
	if (TypeTag == ERHIResourceTypeTag::RHI_RESOURCE_TYPE_TEXTURE)
	{
		NativeResource = static_cast<IRD3D12Texture*>(InResource)->GetD3D12Resource();
	}
	else if (TypeTag == ERHIResourceTypeTag::RHI_RESOURCE_TYPE_BUFFER)
	{
		NativeResource = static_cast<IRD3D12Buffer*>(InResource)->GetD3D12Resource();
	}
	else
	{
		return;
	}

	if (!NativeResource)
	{
		return;
	}

	FRHID3D12ResourceBarrierCommand& Command = CommandStream->Push<FRHID3D12ResourceBarrierCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_RESOURCE_BARRIER));
	D3D12_RESOURCE_BARRIER& Barrier = Command.Barrier;
	Barrier.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
	Barrier.Transition.pResource   = NativeResource;
	Barrier.Transition.StateBefore = StateBefore;
	Barrier.Transition.StateAfter  = StateAfter;
	Barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
	Barrier.Flags                  = D3D12_RESOURCE_BARRIER_FLAG_NONE;

	InResource->SetCurrentState(InState);
}

// =========================================================================
// IRCommandList pipeline / fixed-function
// =========================================================================

void RCommandListD3D12::SetPipelineState(IRRHIPipelineState* InPipelineState)
{
	if (!CommandStream || !InPipelineState)
	{
		return;
	}

	IRD3D12PipelineState* PSO = static_cast<IRD3D12PipelineState*>(InPipelineState);
	ID3D12PipelineState* NativePSO       = PSO->GetD3D12PipelineState();
	ID3D12RootSignature* NativeRootSig   = PSO->GetD3D12RootSignature();
	D3D12_PRIMITIVE_TOPOLOGY NativeTopo  = PSO->GetD3D12PrimitiveTopology();
	const BOOL8 bIsCompute               = PSO->IsCompute();

	// Before the state is bound: whether the targets the pass bound are the ones it declares.
	// A mismatch that reaches the API removes the device at the draw, so it is worth catching
	// where both halves are visible and can be named.
	if (bIsCompute == FALSE)
	{
		ValidateBoundTargetFormats(InPipelineState);
	}

	if (NativePSO)
	{
		HasBoundPipeline = TRUE;
		BoundPipelineState = InPipelineState;
	}
	else
	{
		// A stub PSO without a native state: no native PSO was created, so draws are skipped
		// silently rather than producing D3D12 errors.
		HasBoundPipeline = FALSE;
		BoundPipelineState = nullptr;
	}

	// The layout always follows the PSO, even when the signature is already bound: it is
	// what bounds this stage's root indices from here on.
	RBoundSignature& Bound = (bIsCompute ? ComputeSignature : GraphicsSignature);
	Bound.LayoutInfo = PSO->GetLayoutInfo();

	// Only rebind root signature + descriptor tables when the signature actually changes.
	// Switching root signatures clears that stage's root bindings, so the tables have to be
	// re-pointed from the new layout (never from a fixed root index). Binding one stage's
	// signature leaves the other stage's bindings alone, so graphics and compute are
	// tracked apart.
	const BOOL8 bBindRootSignature = ((NativeRootSig && NativeRootSig != Bound.NativeSignature) ? TRUE : FALSE);
	if (bBindRootSignature != FALSE)
	{
		Bound.NativeSignature = NativeRootSig;
	}

	FRHID3D12SetPipelineStateCommand& Command = CommandStream->Push<FRHID3D12SetPipelineStateCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_PIPELINE_STATE));
	Command.PipelineState      = NativePSO;
	Command.RootSignature      = NativeRootSig;
	Command.PrimitiveTopology  = NativeTopo;
	Command.bIsCompute         = bIsCompute;
	Command.bBindRootSignature = bBindRootSignature;

	if (bBindRootSignature != FALSE)
	{
		if (OwnerDevice)
		{
			BindLayoutTables(Bound.LayoutInfo, bIsCompute);
		}
	}

	// Then, and only then, make sure the live set is wide enough for this program's tables: a
	// set that has to be opened re-points the bound signatures' tables, and those roots are
	// the ones this PSO's signature declares. Opening it before the switch above would bind
	// the new layout's roots against the previous root signature, which declares fewer
	// parameters than the new program uses.
	ReserveResourceSetWidth(Bound.LayoutInfo);

	CurrentPrimitiveTopology = NativeTopo;
}

void RCommandListD3D12::ValidateBoundTargetFormats(IRRHIPipelineState* InPipelineState) const
{
#if ENGINE_EDITOR_ONLY
	if (!InPipelineState)
	{
		return;
	}
	const UINT32 DeclaredCount = InPipelineState->GetRenderTargetFormatNum();
	for (UINT32 i = 0u; i < DeclaredCount && i < D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT; i++)
	{
		const RFormatType DeclaredFormat = InPipelineState->GetRenderTargetFormat(i);
		const RFormatType BoundFormat = (i < BoundRenderTargetCount) ? BoundRenderTargetFormats[i] : RFormatType::FORMAT_UNKNOWN;
		// A side that does not know its format (a back-end that does not track view formats, an
		// unwritten slot) cannot be compared, and is skipped rather than guessed at.
		if ((DeclaredFormat == RFormatType::FORMAT_UNKNOWN) || (BoundFormat == RFormatType::FORMAT_UNKNOWN)
			|| (DeclaredFormat == BoundFormat))
		{
			continue;
		}
		EString MismatchInfo(PE_TEXT("D3D12: render target "));
		MismatchInfo = MismatchInfo + EString::FromInt(i) + PE_TEXT(" was bound as ")
			+ EString(RFormatTraits::GetFormatName(BoundFormat)) + PE_TEXT(" while the pipeline state declares ")
			+ EString(RFormatTraits::GetFormatName(DeclaredFormat))
			+ PE_TEXT(". D3D12 removes the device on such a draw; the two have to agree.");
		PE_LOG_ERROR(MismatchInfo);
		PE_CHECK((ENGINE_RENDER_CORE_ERROR),
			(PE_TEXT("D3D12: a bound render target's format does not match the format the pipeline state declares.")),
			(FALSE));
	}

	const RFormatType DeclaredDepthFormat = InPipelineState->GetDepthStencilFormat();
	if ((DeclaredDepthFormat != RFormatType::FORMAT_UNKNOWN) && (BoundDepthStencilFormat != RFormatType::FORMAT_UNKNOWN)
		&& (DeclaredDepthFormat != BoundDepthStencilFormat))
	{
		EString MismatchInfo(PE_TEXT("D3D12: the depth target was bound as "));
		MismatchInfo = MismatchInfo + EString(RFormatTraits::GetFormatName(BoundDepthStencilFormat))
			+ PE_TEXT(" while the pipeline state declares ") + EString(RFormatTraits::GetFormatName(DeclaredDepthFormat))
			+ PE_TEXT(".");
		PE_LOG_ERROR(MismatchInfo);
		PE_CHECK((ENGINE_RENDER_CORE_ERROR),
			(PE_TEXT("D3D12: the bound depth target's format does not match the format the pipeline state declares.")),
			(FALSE));
	}
#else
	(void)(InPipelineState);
#endif
}

void RCommandListD3D12::SetPrimitiveTopology(RPrimitiveTopologyType InTopology)
{
	if (!CommandStream)
	{
		return;
	}
	RDeviceD3D12::TranslatePrimitiveTopology(CurrentPrimitiveTopology, InTopology);
	FRHID3D12SetPrimitiveTopologyCommand& Command = CommandStream->Push<FRHID3D12SetPrimitiveTopologyCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_PRIMITIVE_TOPOLOGY));
	Command.PrimitiveTopology = CurrentPrimitiveTopology;
	// The bound state no longer carries the complete input assembly setup, so a caller may not
	// treat it as "already applied" until it sets the state again.
	BoundPipelineState = nullptr;
}

void RCommandListD3D12::SetViewports(const EViewport* InViewports, UINT32 InCount)
{
	if (!CommandStream || !InViewports || InCount == 0u)
	{
		return;
	}
	// RSSetViewports accepts at most D3D12_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE
	// entries; the caller's count is clamped so the native call cannot read past Viewports.
	const UINT32 ViewportCount = (InCount > D3D12_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE)
		? D3D12_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE : InCount;
	FRHID3D12SetViewportsCommand& Command = CommandStream->Push<FRHID3D12SetViewportsCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_VIEWPORTS));
	Command.Count = ViewportCount;
	for (UINT32 i = 0u; i < ViewportCount; i++)
	{
		Command.Viewports[i].TopLeftX = InViewports[i].TopLeftX;
		Command.Viewports[i].TopLeftY = InViewports[i].TopLeftY;
		Command.Viewports[i].Width    = InViewports[i].Width;
		Command.Viewports[i].Height   = InViewports[i].Height;
		Command.Viewports[i].MinDepth = InViewports[i].MinDepth;
		Command.Viewports[i].MaxDepth = InViewports[i].MaxDepth;
	}
}

void RCommandListD3D12::SetScissorRects(const ERect* InRects, UINT32 InCount)
{
	if (!CommandStream || !InRects || InCount == 0u)
	{
		return;
	}
	// Same clamp as SetViewports: the scissor array holds
	// D3D12_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE rects.
	const UINT32 ScissorCount = (InCount > D3D12_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE)
		? D3D12_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE : InCount;
	FRHID3D12SetScissorRectsCommand& Command = CommandStream->Push<FRHID3D12SetScissorRectsCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_SCISSOR_RECTS));
	Command.Count = ScissorCount;
	for (UINT32 i = 0u; i < ScissorCount; i++)
	{
		Command.Rects[i].left   = static_cast<LONG>(InRects[i].Left);
		Command.Rects[i].top    = static_cast<LONG>(InRects[i].Top);
		Command.Rects[i].right  = static_cast<LONG>(InRects[i].Right);
		Command.Rects[i].bottom = static_cast<LONG>(InRects[i].Bottom);
	}
}

void RCommandListD3D12::SetBlendFactor(const Color4& InBlendFactor)
{
	if (!CommandStream)
	{
		return;
	}
	FRHID3D12SetBlendFactorCommand& Command = CommandStream->Push<FRHID3D12SetBlendFactorCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_BLEND_FACTOR));
	Command.Factors[0] = InBlendFactor.r;
	Command.Factors[1] = InBlendFactor.g;
	Command.Factors[2] = InBlendFactor.b;
	Command.Factors[3] = InBlendFactor.a;
}

void RCommandListD3D12::SetStencilRef(UINT32 InStencilRef)
{
	if (!CommandStream)
	{
		return;
	}
	FRHID3D12SetStencilRefCommand& Command = CommandStream->Push<FRHID3D12SetStencilRefCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_STENCIL_REF));
	Command.StencilRef = InStencilRef;
}

// =========================================================================
// IRCommandList input assembly
// =========================================================================

void RCommandListD3D12::SetVertexBuffers(UINT32 InStartSlot, UINT32 InCount, IRRHIBuffer* const* InBuffers, const UINT32* InStrides, const UINT32* InOffsets)
{
	if (!CommandStream || !InBuffers || InCount == 0u)
	{
		return;
	}

	// IASetVertexBuffers requires StartSlot + NumBuffers <=
	// D3D12_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT, while the caller's count is unbounded.
	// Clamp both ends so the native call cannot read past Views.
	if (InStartSlot >= D3D12_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT)
	{
		return;
	}
	const UINT32 MaxViewCount = D3D12_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT - InStartSlot;
	const UINT32 ViewCount = (InCount > MaxViewCount) ? MaxViewCount : InCount;
	FRHID3D12SetVertexBuffersCommand& Command = CommandStream->Push<FRHID3D12SetVertexBuffersCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_VERTEX_BUFFERS));
	Command.StartSlot = InStartSlot;
	Command.Count     = ViewCount;
	for (UINT32 i = 0u; i < ViewCount; i++)
	{
		IRD3D12Buffer* Buf = static_cast<IRD3D12Buffer*>(InBuffers[i]);
		if (!Buf)
		{
			continue;
		}
		Command.Views[i].BufferLocation = Buf->GetD3D12GPUVirtualAddress();
		Command.Views[i].SizeInBytes    = static_cast<UINT>(Buf->GetByteSize());
		Command.Views[i].StrideInBytes  = InStrides ? InStrides[i] : 0u;
		if (InOffsets)
		{
			Command.Views[i].BufferLocation += InOffsets[i];
		}
	}
}

void RCommandListD3D12::SetIndexBuffer(IRRHIBuffer* InBuffer, ERHIIndexFormat InFormat, UINT32 InOffset)
{
	if (!CommandStream || !InBuffer)
	{
		return;
	}

	IRD3D12Buffer* Buf = static_cast<IRD3D12Buffer*>(InBuffer);
	FRHID3D12SetIndexBufferCommand& Command = CommandStream->Push<FRHID3D12SetIndexBufferCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_INDEX_BUFFER));
	Command.View.BufferLocation = Buf->GetD3D12GPUVirtualAddress() + InOffset;
	Command.View.SizeInBytes    = static_cast<UINT>(Buf->GetByteSize() - InOffset);
	Command.View.Format         = (InFormat == ERHIIndexFormat::RHI_INDEX_FORMAT_UINT32)
		? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT;
}

// =========================================================================
// IRCommandList graphics root params
// =========================================================================

void RCommandListD3D12::SetGraphicsRootConstantBuffer(UINT32 InRootIndex, IRRHIBuffer* InBuffer, SIZE_T InOffset)
{
	// A root write needs a bound signature, and the only thing that binds one is a pipeline
	// state: every state carries the signature its own program's reflection generated, and
	// switching it voids the roots the previous one had. A caller therefore binds its blocks
	// after its own SetPipelineState, which is also the order the root indices come in - they
	// are read from that program's binding plan, not written down by the caller.
	if (!CommandStream || !InBuffer || !GraphicsSignature.NativeSignature)
	{
		return;
	}

	// API-level bound only: the index must name an existing root parameter of the bound
	// signature. Which roots carry CBVs is the shader system's contract, not the API's.
	const UINT32 RootParameterCount = GetRootParameterBound(GraphicsSignature);
	PE_CHECK((ENGINE_RENDER_CORE_ERROR),
		(PE_TEXT("D3D12: root index exceeds the bound root signature's parameter count.")),
		(InRootIndex < RootParameterCount));
	if (InRootIndex >= RootParameterCount)
	{
		return;
	}

	IRD3D12Buffer* Buf = static_cast<IRD3D12Buffer*>(InBuffer);
	FRHID3D12SetRootConstantBufferCommand& Command = CommandStream->Push<FRHID3D12SetRootConstantBufferCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_GRAPHICS_ROOT_CONSTANT_BUFFER));
	Command.RootIndex = InRootIndex;
	Command.Address   = Buf->GetD3D12GPUVirtualAddress() + InOffset;
}

void RCommandListD3D12::SetGraphicsRoot32BitConstants(UINT32 InRootIndex, const void* InData, UINT32 InNum32BitValues, UINT32 InOffsetIn32BitValues)
{
	if (!CommandStream || !InData || InNum32BitValues == 0u || !HasBoundPipeline)
	{
		return;
	}
	// API-level bounds: the index must name an existing root parameter of the bound
	// signature, the write cannot carry more DWORDs than the whole root signature budget
	// allows, and it has to fit inside the bound layout's 32 bit constant block. Which
	// root is the push-constant root is the shader system's contract, not the API's.
	// The fit test subtracts instead of adding so the offset + count sum cannot overflow.
	const BOOL8 bRootIndexValid   = ((InRootIndex < GetRootParameterBound(GraphicsSignature)) ? TRUE : FALSE);
	const BOOL8 bSizeWithinBudget = ((InNum32BitValues <= D3D12_MAX_ROOT_COST) ? TRUE : FALSE);
	const BOOL8 bWithinConstants  = ((GraphicsSignature.LayoutInfo.Constants32BitCount == 0u)
		|| ((InOffsetIn32BitValues <= GraphicsSignature.LayoutInfo.Constants32BitCount)
			&& (InNum32BitValues <= (GraphicsSignature.LayoutInfo.Constants32BitCount - InOffsetIn32BitValues)))) ? TRUE : FALSE;
	PE_CHECK((ENGINE_RENDER_CORE_ERROR),
		(PE_TEXT("D3D12: root 32-bit constants exceed the API's root parameter limits.")),
		(bRootIndexValid && bSizeWithinBudget && bWithinConstants));
	if ((!bRootIndexValid) || (!bSizeWithinBudget) || (!bWithinConstants))
	{
		return;
	}

	FRHID3D12SetRootConstantsCommand& Command = CommandStream->Push<FRHID3D12SetRootConstantsCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_GRAPHICS_ROOT_CONSTANTS));
	Command.RootIndex           = InRootIndex;
	Command.Num32BitValues      = InNum32BitValues;
	Command.OffsetIn32BitValues = InOffsetIn32BitValues;
	EMemory::Memcpy(Command.Values, InData, static_cast<SIZE_T>(InNum32BitValues) * sizeof(UINT32));
}

// =========================================================================
// IRCommandList compute root params
// =========================================================================

void RCommandListD3D12::SetComputeRootConstantBuffer(UINT32 InRootIndex, IRRHIBuffer* InBuffer, SIZE_T InOffset)
{
	// Gated on the compute signature actually being bound, unlike the graphics variant: no
	// compute root signature is pre-bound at the start of a recording, so a write before the
	// first compute SetPipelineState would have no signature to land on.
	if (!CommandStream || !InBuffer || !HasBoundPipeline || !ComputeSignature.NativeSignature)
	{
		return;
	}

	// API-level bound only: the index must name an existing root parameter of the bound
	// signature. Which roots carry CBVs is the shader system's contract, not the API's.
	const UINT32 RootParameterCount = GetRootParameterBound(ComputeSignature);
	PE_CHECK((ENGINE_RENDER_CORE_ERROR),
		(PE_TEXT("D3D12: root index exceeds the bound root signature's parameter count.")),
		(InRootIndex < RootParameterCount));
	if (InRootIndex >= RootParameterCount)
	{
		return;
	}

	IRD3D12Buffer* Buf = static_cast<IRD3D12Buffer*>(InBuffer);
	FRHID3D12SetRootConstantBufferCommand& Command = CommandStream->Push<FRHID3D12SetRootConstantBufferCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_COMPUTE_ROOT_CONSTANT_BUFFER));
	Command.RootIndex = InRootIndex;
	Command.Address   = Buf->GetD3D12GPUVirtualAddress() + InOffset;
}

void RCommandListD3D12::SetComputeRoot32BitConstants(UINT32 InRootIndex, const void* InData, UINT32 InNum32BitValues, UINT32 InOffsetIn32BitValues)
{
	if (!CommandStream || !InData || InNum32BitValues == 0u || !HasBoundPipeline || !ComputeSignature.NativeSignature)
	{
		return;
	}
	// Same API bounds as the graphics variant above.
	const BOOL8 bRootIndexValid   = ((InRootIndex < GetRootParameterBound(ComputeSignature)) ? TRUE : FALSE);
	const BOOL8 bSizeWithinBudget = ((InNum32BitValues <= D3D12_MAX_ROOT_COST) ? TRUE : FALSE);
	const BOOL8 bWithinConstants  = ((ComputeSignature.LayoutInfo.Constants32BitCount == 0u)
		|| ((InOffsetIn32BitValues <= ComputeSignature.LayoutInfo.Constants32BitCount)
			&& (InNum32BitValues <= (ComputeSignature.LayoutInfo.Constants32BitCount - InOffsetIn32BitValues)))) ? TRUE : FALSE;
	PE_CHECK((ENGINE_RENDER_CORE_ERROR),
		(PE_TEXT("D3D12: root 32-bit constants exceed the API's root parameter limits.")),
		(bRootIndexValid && bSizeWithinBudget && bWithinConstants));
	if ((!bRootIndexValid) || (!bSizeWithinBudget) || (!bWithinConstants))
	{
		return;
	}

	FRHID3D12SetRootConstantsCommand& Command = CommandStream->Push<FRHID3D12SetRootConstantsCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_COMPUTE_ROOT_CONSTANTS));
	Command.RootIndex           = InRootIndex;
	Command.Num32BitValues      = InNum32BitValues;
	Command.OffsetIn32BitValues = InOffsetIn32BitValues;
	EMemory::Memcpy(Command.Values, InData, static_cast<SIZE_T>(InNum32BitValues) * sizeof(UINT32));
}

// =========================================================================
// IRCommandList slot-based bindings
//
// Descriptor-copy-based slot bindings: the resource's pre-built CPU descriptor is
// copied into the resource set the current draw reads, and the layout of the bound
// PSO says which root table points at that set. The GPU reads
// heap[CurrentSRVTableBase + InSlot] as SRV slot InSlot, heap[CurrentUAVTableBase +
// InSlot] as UAV slot InSlot, and likewise for samplers. Both the table roots and the
// set's offsets come from the recorder's arena, never from a fixed root index.
// =========================================================================

void RCommandListD3D12::BeginResourceTable()
{
	// The current set is declared finished, so the first write below opens the next one.
	// Nothing is allocated here: which set a write needs is decided when the write names
	// its slot, and the arena is what hands it out (see EnsureResourceSet).
	SealResourceSet();
}

void RCommandListD3D12::SetShaderResourceView(ERHIShaderStage InStage, UINT32 InSlot, IRRHITexture* InTexture)
{
	if (!CommandStream || !OwnerDevice || !InTexture || !bTableRegionKnown)
	{
		return;
	}

	// API-level bound: a D3D12 shader addresses at most
	// D3D12_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT input-resource slots in the classic binding
	// model, and this entry point is the classic one: a resource that is index driven is written
	// into a constant buffer by the binding side instead of being bound at a slot here. The
	// engine's tighter per-frame table layout is the shader system's contract, enforced where the
	// slots are authored.
	PE_CHECK((ENGINE_RENDER_CORE_ERROR),
		(PE_TEXT("D3D12: SRV slot exceeds the API's input-resource slot count.")),
		(InSlot < D3D12_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT));
	if (InSlot >= D3D12_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT)
	{
		return;
	}

	IRD3D12Texture* Tex = static_cast<IRD3D12Texture*>(InTexture);
	D3D12_CPU_DESCRIPTOR_HANDLE Src = Tex->GetD3D12SRVHandle();
	if (Src.ptr == 0u)
	{
		return;
	}
	if (!EnsureResourceSet(InStage, InSlot, FALSE))
	{
		return;
	}

	D3D12_CPU_DESCRIPTOR_HANDLE Dst = OffsetCPUHandle(
		OwnerDevice->GetCBVSRVUAVHeapStart(),
		static_cast<INT32>(CurrentSRVTableBase + InSlot),
		static_cast<INT32>(OwnerDevice->GetCBVSRVUAVDescriptorSize()));

	OwnerDevice->GetD3D12Device()->CopyDescriptorsSimple(1u, Dst, Src, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
}

void RCommandListD3D12::SetShaderResourceView(ERHIShaderStage InStage, UINT32 InSlot, IRRHIBuffer* InBuffer)
{
	if (!CommandStream || !OwnerDevice || !InBuffer || !bTableRegionKnown)
	{
		return;
	}

	// Same API bound as the texture overload above.
	PE_CHECK((ENGINE_RENDER_CORE_ERROR),
		(PE_TEXT("D3D12: SRV slot exceeds the API's input-resource slot count.")),
		(InSlot < D3D12_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT));
	if (InSlot >= D3D12_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT)
	{
		return;
	}

	IRD3D12Buffer* Buf = static_cast<IRD3D12Buffer*>(InBuffer);
	D3D12_CPU_DESCRIPTOR_HANDLE Src = Buf->GetD3D12SRVHandle();
	if (Src.ptr == 0u)
	{
		return;
	}
	if (!EnsureResourceSet(InStage, InSlot, FALSE))
	{
		return;
	}

	D3D12_CPU_DESCRIPTOR_HANDLE Dst = OffsetCPUHandle(
		OwnerDevice->GetCBVSRVUAVHeapStart(),
		static_cast<INT32>(CurrentSRVTableBase + InSlot),
		static_cast<INT32>(OwnerDevice->GetCBVSRVUAVDescriptorSize()));

	OwnerDevice->GetD3D12Device()->CopyDescriptorsSimple(1u, Dst, Src, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
}

void RCommandListD3D12::ClearShaderResourceView(ERHIShaderStage InStage, UINT32 InSlot)
{
	if (!CommandStream || !OwnerDevice || !bTableRegionKnown)
	{
		return;
	}
	// Same API bound as the two SRV overloads above: clearing a slot is a classic binding too.
	PE_CHECK((ENGINE_RENDER_CORE_ERROR),
		(PE_TEXT("D3D12: SRV slot exceeds the API's input-resource slot count.")),
		(InSlot < D3D12_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT));
	if (InSlot >= D3D12_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT)
	{
		return;
	}
	if (!EnsureResourceSet(InStage, InSlot, FALSE))
	{
		return;
	}

	// A null descriptor rather than a skipped write: the slot has to hold a defined view, so
	// a shader that reads it samples zero instead of whatever a previously bound set left in
	// that descriptor. That is what lets a pass state "this program's texture has no resource
	// in this pass" instead of leaving the slot to chance.
	D3D12_SHADER_RESOURCE_VIEW_DESC NullDesc = {};
	NullDesc.Format                  = DXGI_FORMAT_R8G8B8A8_UNORM;
	NullDesc.ViewDimension           = D3D12_SRV_DIMENSION_TEXTURE2D;
	NullDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	NullDesc.Texture2D.MipLevels     = 1u;

	D3D12_CPU_DESCRIPTOR_HANDLE Dst = OffsetCPUHandle(
		OwnerDevice->GetCBVSRVUAVHeapStart(),
		static_cast<INT32>(CurrentSRVTableBase + InSlot),
		static_cast<INT32>(OwnerDevice->GetCBVSRVUAVDescriptorSize()));

	OwnerDevice->GetD3D12Device()->CreateShaderResourceView(nullptr, &NullDesc, Dst);
}

void RCommandListD3D12::SetUnorderedAccessView(ERHIShaderStage InStage, UINT32 InSlot, IRRHITexture* InTexture)
{
	if (!CommandStream || !OwnerDevice || !InTexture || !bTableRegionKnown)
	{
		return;
	}

	// API-level bound: D3D12_PS_CS_UAV_REGISTER_COUNT UAVs per shader stage.
	PE_CHECK((ENGINE_RENDER_CORE_ERROR),
		(PE_TEXT("D3D12: UAV slot exceeds the API's UAV register count.")),
		(InSlot < D3D12_PS_CS_UAV_REGISTER_COUNT));
	if (InSlot >= D3D12_PS_CS_UAV_REGISTER_COUNT)
	{
		return;
	}

	IRD3D12Texture* Tex = static_cast<IRD3D12Texture*>(InTexture);
	D3D12_CPU_DESCRIPTOR_HANDLE Src = Tex->GetD3D12UAVHandle();
	if (Src.ptr == 0u)
	{
		return;
	}
	if (!EnsureResourceSet(InStage, InSlot, TRUE))
	{
		return;
	}

	D3D12_CPU_DESCRIPTOR_HANDLE Dst = OffsetCPUHandle(
		OwnerDevice->GetCBVSRVUAVHeapStart(),
		static_cast<INT32>(CurrentUAVTableBase + InSlot),
		static_cast<INT32>(OwnerDevice->GetCBVSRVUAVDescriptorSize()));

	OwnerDevice->GetD3D12Device()->CopyDescriptorsSimple(1u, Dst, Src, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
}

void RCommandListD3D12::SetUnorderedAccessView(ERHIShaderStage InStage, UINT32 InSlot, IRRHIBuffer* InBuffer)
{
	if (!CommandStream || !OwnerDevice || !InBuffer || !bTableRegionKnown)
	{
		return;
	}

	// Same API bound as the texture overload above.
	PE_CHECK((ENGINE_RENDER_CORE_ERROR),
		(PE_TEXT("D3D12: UAV slot exceeds the API's UAV register count.")),
		(InSlot < D3D12_PS_CS_UAV_REGISTER_COUNT));
	if (InSlot >= D3D12_PS_CS_UAV_REGISTER_COUNT)
	{
		return;
	}

	IRD3D12Buffer* Buf = static_cast<IRD3D12Buffer*>(InBuffer);
	D3D12_CPU_DESCRIPTOR_HANDLE Src = Buf->GetD3D12UAVHandle();
	if (Src.ptr == 0u)
	{
		return;
	}
	if (!EnsureResourceSet(InStage, InSlot, TRUE))
	{
		return;
	}

	D3D12_CPU_DESCRIPTOR_HANDLE Dst = OffsetCPUHandle(
		OwnerDevice->GetCBVSRVUAVHeapStart(),
		static_cast<INT32>(CurrentUAVTableBase + InSlot),
		static_cast<INT32>(OwnerDevice->GetCBVSRVUAVDescriptorSize()));

	OwnerDevice->GetD3D12Device()->CopyDescriptorsSimple(1u, Dst, Src, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
}

void RCommandListD3D12::SetUnorderedAccessView(ERHIShaderStage InStage, UINT32 InSlot, IRRHITextureUAVView* InView)
{
	if (!CommandStream || !OwnerDevice || !InView || !bTableRegionKnown)
	{
		return;
	}

	// Same API bound as the texture and buffer overloads above.
	PE_CHECK((ENGINE_RENDER_CORE_ERROR),
		(PE_TEXT("D3D12: UAV slot exceeds the API's UAV register count.")),
		(InSlot < D3D12_PS_CS_UAV_REGISTER_COUNT));
	if (InSlot >= D3D12_PS_CS_UAV_REGISTER_COUNT)
	{
		return;
	}

	RD3D12TextureUAVView* View = static_cast<RD3D12TextureUAVView*>(InView);
	D3D12_CPU_DESCRIPTOR_HANDLE Src = View->Handle;
	if (Src.ptr == 0u)
	{
		return;
	}
	if (!EnsureResourceSet(InStage, InSlot, TRUE))
	{
		return;
	}

	D3D12_CPU_DESCRIPTOR_HANDLE Dst = OffsetCPUHandle(
		OwnerDevice->GetCBVSRVUAVHeapStart(),
		static_cast<INT32>(CurrentUAVTableBase + InSlot),
		static_cast<INT32>(OwnerDevice->GetCBVSRVUAVDescriptorSize()));

	OwnerDevice->GetD3D12Device()->CopyDescriptorsSimple(1u, Dst, Src, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
}

void RCommandListD3D12::ClearUnorderedAccessView(ERHIShaderStage InStage, UINT32 InSlot)
{
	if (!CommandStream || !OwnerDevice || !bTableRegionKnown)
	{
		return;
	}
	PE_CHECK((ENGINE_RENDER_CORE_ERROR),
		(PE_TEXT("D3D12: UAV slot exceeds the API's UAV register count.")),
		(InSlot < D3D12_PS_CS_UAV_REGISTER_COUNT));
	if (InSlot >= D3D12_PS_CS_UAV_REGISTER_COUNT)
	{
		return;
	}
	if (!EnsureResourceSet(InStage, InSlot, TRUE))
	{
		return;
	}

	// Same reasoning as ClearShaderResourceView: the slot gets a defined null view.
	D3D12_UNORDERED_ACCESS_VIEW_DESC NullDesc = {};
	NullDesc.Format                = DXGI_FORMAT_R8G8B8A8_UNORM;
	NullDesc.ViewDimension         = D3D12_UAV_DIMENSION_TEXTURE2D;
	NullDesc.Texture2D.MipSlice    = 0u;

	D3D12_CPU_DESCRIPTOR_HANDLE Dst = OffsetCPUHandle(
		OwnerDevice->GetCBVSRVUAVHeapStart(),
		static_cast<INT32>(CurrentUAVTableBase + InSlot),
		static_cast<INT32>(OwnerDevice->GetCBVSRVUAVDescriptorSize()));

	OwnerDevice->GetD3D12Device()->CreateUnorderedAccessView(nullptr, nullptr, &NullDesc, Dst);
}

void RCommandListD3D12::SetSampler(ERHIShaderStage InStage, UINT32 InSlot, IRRHISampler* InSampler)
{
	if (!CommandStream || !OwnerDevice || !InSampler || !bTableRegionKnown)
	{
		return;
	}

	// API-level bound: D3D12_COMMONSHADER_SAMPLER_SLOT_COUNT samplers per shader stage.
	// (The sampler heap may hold many more; this is what a shader can address by register.)
	PE_CHECK((ENGINE_RENDER_CORE_ERROR),
		(PE_TEXT("D3D12: sampler slot exceeds the API's sampler slot count.")),
		(InSlot < D3D12_COMMONSHADER_SAMPLER_SLOT_COUNT));
	if (InSlot >= D3D12_COMMONSHADER_SAMPLER_SLOT_COUNT)
	{
		return;
	}

	IRD3D12Sampler* Sampler = static_cast<IRD3D12Sampler*>(InSampler);
	D3D12_CPU_DESCRIPTOR_HANDLE Src = Sampler->GetD3D12SamplerHandle();
	if (Src.ptr == 0u)
	{
		return;
	}

	D3D12_CPU_DESCRIPTOR_HANDLE Dst = OffsetCPUHandle(
		OwnerDevice->GetSamplerHeapStart(),
		static_cast<INT32>(CurrentSamplerTableBase + InSlot),
		static_cast<INT32>(OwnerDevice->GetSamplerDescriptorSize()));

	OwnerDevice->GetD3D12Device()->CopyDescriptorsSimple(1u, Dst, Src, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
}

// =========================================================================
// IRCommandList clears
// =========================================================================

void RCommandListD3D12::ClearRenderTarget(IRRHITexture* InTarget, const Color4& InColor)
{
	if (RecordMode == ERHIRecordModeType::RHI_RECORD_MODE_EXTERNAL)
	{
		PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: an EXTERNAL state list issued a clear.")));
		return;
	}
	if (!CommandStream || !InTarget)
	{
		return;
	}

	IRD3D12Texture* Tex = static_cast<IRD3D12Texture*>(InTarget);
	D3D12_CPU_DESCRIPTOR_HANDLE Handle = Tex->GetD3D12RTVHandle();
	if (Handle.ptr == 0u)
	{
		return;
	}

	FRHID3D12ClearRenderTargetCommand& Command = CommandStream->Push<FRHID3D12ClearRenderTargetCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_CLEAR_RENDER_TARGET));
	Command.View    = Handle;
	Command.Color[0] = InColor.r;
	Command.Color[1] = InColor.g;
	Command.Color[2] = InColor.b;
	Command.Color[3] = InColor.a;
}

void RCommandListD3D12::ClearDepthStencil(IRRHITexture* InTarget, UINT8 InClearFlags, FLOAT InDepth, UINT8 InStencil)
{
	if (RecordMode == ERHIRecordModeType::RHI_RECORD_MODE_EXTERNAL)
	{
		PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: an EXTERNAL state list issued a clear.")));
		return;
	}
	if (!CommandStream || !InTarget)
	{
		return;
	}

	IRD3D12Texture* Tex = static_cast<IRD3D12Texture*>(InTarget);
	D3D12_CPU_DESCRIPTOR_HANDLE Handle = Tex->GetD3D12DSVHandle();
	if (Handle.ptr == 0u)
	{
		return;
	}

	D3D12_CLEAR_FLAGS Flags = D3D12_CLEAR_FLAG_DEPTH;
	if (InClearFlags & 0x2u)  // Stencil flag (matching RClearDepthStencilFlagType pattern)
	{
		Flags |= D3D12_CLEAR_FLAG_STENCIL;
	}

	FRHID3D12ClearDepthStencilCommand& Command = CommandStream->Push<FRHID3D12ClearDepthStencilCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_CLEAR_DEPTH_STENCIL));
	Command.View    = Handle;
	Command.Flags   = Flags;
	Command.Depth   = InDepth;
	Command.Stencil = InStencil;
}

void RCommandListD3D12::ClearUnorderedAccessFloat(IRRHITexture* InTarget, const Color4& InValue)
{
	if (RecordMode == ERHIRecordModeType::RHI_RECORD_MODE_EXTERNAL)
	{
		PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: an EXTERNAL state list issued a clear.")));
		return;
	}
	if (!CommandStream || !InTarget || !OwnerDevice)
	{
		return;
	}

	IRD3D12Texture* Tex = static_cast<IRD3D12Texture*>(InTarget);
	D3D12_CPU_DESCRIPTOR_HANDLE UAVCPU = Tex->GetD3D12UAVHandle();
	if (UAVCPU.ptr == 0u)
	{
		return;
	}

	// ClearUnorderedAccessView* needs a non-shader-visible CPU handle and a matching
	// shader-visible GPU handle. The resource's UAV descriptor is CPU-only now, so the GPU side
	// comes from a transient arena descriptor the same view is copied into.
	D3D12_CPU_DESCRIPTOR_HANDLE TransientCPU;
	D3D12_GPU_DESCRIPTOR_HANDLE TransientGPU;
	if (AcquireTransientDescriptor(TransientCPU, TransientGPU) == FALSE)
	{
		return;
	}
	OwnerDevice->GetD3D12Device()->CopyDescriptorsSimple(1u, TransientCPU, UAVCPU, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

	FRHID3D12ClearUnorderedAccessFloatCommand& Command = CommandStream->Push<FRHID3D12ClearUnorderedAccessFloatCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_CLEAR_UNORDERED_ACCESS_FLOAT));
	Command.GPUView  = TransientGPU;
	Command.CPUView  = UAVCPU;
	Command.Resource = Tex->GetD3D12Resource();
	Command.Values[0] = InValue.r;
	Command.Values[1] = InValue.g;
	Command.Values[2] = InValue.b;
	Command.Values[3] = InValue.a;
}

void RCommandListD3D12::ClearUnorderedAccessUint(IRRHITexture* InTarget, const Vector4Int& InValue)
{
	if (RecordMode == ERHIRecordModeType::RHI_RECORD_MODE_EXTERNAL)
	{
		PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: an EXTERNAL state list issued a clear.")));
		return;
	}
	if (!CommandStream || !InTarget || !OwnerDevice)
	{
		return;
	}

	IRD3D12Texture* Tex = static_cast<IRD3D12Texture*>(InTarget);
	D3D12_CPU_DESCRIPTOR_HANDLE UAVCPU = Tex->GetD3D12UAVHandle();
	if (UAVCPU.ptr == 0u)
	{
		return;
	}

	// Same transient GPU descriptor rule as the float clear above.
	D3D12_CPU_DESCRIPTOR_HANDLE TransientCPU;
	D3D12_GPU_DESCRIPTOR_HANDLE TransientGPU;
	if (AcquireTransientDescriptor(TransientCPU, TransientGPU) == FALSE)
	{
		return;
	}
	OwnerDevice->GetD3D12Device()->CopyDescriptorsSimple(1u, TransientCPU, UAVCPU, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

	FRHID3D12ClearUnorderedAccessUintCommand& Command = CommandStream->Push<FRHID3D12ClearUnorderedAccessUintCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_CLEAR_UNORDERED_ACCESS_UINT));
	Command.GPUView   = TransientGPU;
	Command.CPUView   = UAVCPU;
	Command.Resource  = Tex->GetD3D12Resource();
	Command.Values[0] = static_cast<UINT32>(InValue.v[0]);
	Command.Values[1] = static_cast<UINT32>(InValue.v[1]);
	Command.Values[2] = static_cast<UINT32>(InValue.v[2]);
	Command.Values[3] = static_cast<UINT32>(InValue.v[3]);
}

// =========================================================================
// IRCommandList copy
// =========================================================================

void RCommandListD3D12::CopyResource(IRRHIResource* InDest, IRRHIResource* InSource)
{
	if (!CommandStream || !InDest || !InSource)
	{
		return;
	}

	ID3D12Resource* Src = nullptr;
	ID3D12Resource* Dst = nullptr;

	if (InDest->GetResourceType() == ERHIResourceTypeTag::RHI_RESOURCE_TYPE_TEXTURE)
	{
		Dst = static_cast<IRD3D12Texture*>(InDest)->GetD3D12Resource();
	}
	else if (InDest->GetResourceType() == ERHIResourceTypeTag::RHI_RESOURCE_TYPE_BUFFER)
	{
		Dst = static_cast<IRD3D12Buffer*>(InDest)->GetD3D12Resource();
	}

	if (InSource->GetResourceType() == ERHIResourceTypeTag::RHI_RESOURCE_TYPE_TEXTURE)
	{
		Src = static_cast<IRD3D12Texture*>(InSource)->GetD3D12Resource();
	}
	else if (InSource->GetResourceType() == ERHIResourceTypeTag::RHI_RESOURCE_TYPE_BUFFER)
	{
		Src = static_cast<IRD3D12Buffer*>(InSource)->GetD3D12Resource();
	}

	if (Dst && Src)
	{
		FRHID3D12CopyResourceCommand& Command = CommandStream->Push<FRHID3D12CopyResourceCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_COPY_RESOURCE));
		Command.Dest   = Dst;
		Command.Source = Src;
	}
}

void RCommandListD3D12::CopyBufferRegion(IRRHIBuffer* InDest, SIZE_T InDestOffset, IRRHIBuffer* InSource, SIZE_T InSourceOffset, SIZE_T InSize)
{
	if (!CommandStream || !InDest || !InSource)
	{
		return;
	}

	ID3D12Resource* Src = static_cast<IRD3D12Buffer*>(InSource)->GetD3D12Resource();
	ID3D12Resource* Dst = static_cast<IRD3D12Buffer*>(InDest)->GetD3D12Resource();

	if (Dst && Src)
	{
		FRHID3D12CopyBufferRegionCommand& Command = CommandStream->Push<FRHID3D12CopyBufferRegionCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_COPY_BUFFER_REGION));
		Command.Dest         = Dst;
		Command.Source       = Src;
		Command.DestOffset   = static_cast<UINT64>(InDestOffset);
		Command.SourceOffset = static_cast<UINT64>(InSourceOffset);
		Command.Size         = static_cast<UINT64>(InSize);
	}
}

// =========================================================================
// IRCommandList draw / dispatch
// =========================================================================

void RCommandListD3D12::Draw(UINT32 InVertexCount, UINT32 InInstanceCount, UINT32 InStartVertex, UINT32 InStartInstance)
{
	if (!CommandStream || !HasBoundPipeline)
	{
		return;
	}
	FRHID3D12DrawCommand& Command = CommandStream->Push<FRHID3D12DrawCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_DRAW));
	Command.VertexCount   = InVertexCount;
	Command.InstanceCount = InInstanceCount;
	Command.StartVertex   = InStartVertex;
	Command.StartInstance = InStartInstance;
	// The draw reads the live set now: it may not be written again (see SealResourceSet).
	SealResourceSet();
}

void RCommandListD3D12::DrawIndexed(UINT32 InIndexCount, UINT32 InInstanceCount, UINT32 InStartIndex, INT32 InBaseVertex, UINT32 InStartInstance)
{
	if (!CommandStream || !HasBoundPipeline)
	{
		return;
	}
	FRHID3D12DrawIndexedCommand& Command = CommandStream->Push<FRHID3D12DrawIndexedCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_DRAW_INDEXED));
	Command.IndexCount    = InIndexCount;
	Command.InstanceCount = InInstanceCount;
	Command.StartIndex    = InStartIndex;
	Command.BaseVertex    = InBaseVertex;
	Command.StartInstance = InStartInstance;
	SealResourceSet();
}

void RCommandListD3D12::Dispatch(UINT32 InThreadGroupCountX, UINT32 InThreadGroupCountY, UINT32 InThreadGroupCountZ)
{
	if (!CommandStream)
	{
		return;
	}
	FRHID3D12DispatchCommand& Command = CommandStream->Push<FRHID3D12DispatchCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_DISPATCH));
	Command.ThreadGroupCountX = InThreadGroupCountX;
	Command.ThreadGroupCountY = InThreadGroupCountY;
	Command.ThreadGroupCountZ = InThreadGroupCountZ;
	SealResourceSet();
}

void RCommandListD3D12::DispatchIndirect(IRRHIBuffer* InArgBuffer, SIZE_T InArgOffset)
{
	if (!CommandStream || !InArgBuffer)
	{
		return;
	}

	IRD3D12Buffer* Buf = static_cast<IRD3D12Buffer*>(InArgBuffer);
	FRHID3D12DispatchIndirectCommand& Command = CommandStream->Push<FRHID3D12DispatchIndirectCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_DISPATCH_INDIRECT));
	Command.ArgBuffer = Buf->GetD3D12Resource();
	Command.ArgOffset = static_cast<UINT64>(InArgOffset);
	SealResourceSet();
}

// =========================================================================
// IRCommandList debug markers
// =========================================================================

void RCommandListD3D12::BeginDebugMarker(const EString& InName)
{
#if ENGINE_DEBUG_MODE
	if (CommandStream)
	{
		const CHAR* NamePtr = *InName;
		const UINT32 NameLength = InName.Length();
		FRHID3D12BeginEventCommand& Command = CommandStream->Push<FRHID3D12BeginEventCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_BEGIN_EVENT));
		Command.NameOffset = CommandStream->AppendBlob(NamePtr, NameLength);
		Command.NameLength = NameLength;
	}
#else
	(void)InName;
#endif
}

void RCommandListD3D12::EndDebugMarker()
{
#if ENGINE_DEBUG_MODE
	if (CommandStream)
	{
		CommandStream->PushEmpty(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_END_EVENT));
	}
#endif
}

void RCommandListD3D12::WriteTimestamp(RRHITimestampHeap* InHeap, UINT32 InSlot)
{
	RRHITimestampHeapD3D12* Heap = static_cast<RRHITimestampHeapD3D12*>(InHeap);
	if (!Heap || !Heap->QueryHeap || !CommandStream) { return; }
	if (InSlot >= Heap->Capacity) { return; }
	FRHID3D12WriteTimestampCommand& Command = CommandStream->Push<FRHID3D12WriteTimestampCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_WRITE_TIMESTAMP));
	Command.QueryHeap = Heap->QueryHeap.Get();
	Command.Slot      = InSlot;
}

void RCommandListD3D12::ResolveTimestampHeap(RRHITimestampHeap* InHeap, UINT32 InBeginSlot, UINT32 InCount)
{
	RRHITimestampHeapD3D12* Heap = static_cast<RRHITimestampHeapD3D12*>(InHeap);
	if (!Heap || !Heap->QueryHeap || !Heap->ReadbackBuffer || !CommandStream) { return; }
	if (InCount == 0u) { return; }
	if ((InBeginSlot + InCount) > Heap->Capacity) { return; }
	FRHID3D12ResolveTimestampsCommand& Command = CommandStream->Push<FRHID3D12ResolveTimestampsCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_RESOLVE_TIMESTAMPS));
	Command.QueryHeap      = Heap->QueryHeap.Get();
	Command.ReadbackBuffer = Heap->ReadbackBuffer.Get();
	Command.BeginSlot      = InBeginSlot;
	Command.Count          = InCount;
}

}
