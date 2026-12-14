#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>
#include <RHI/RHITypes.h>
#include <RHI/IRRHIResource.h>

namespace PigeonEngine
{

	struct RRHITimestampHeap;

	/*
	* How one command list treats resource state.
	*
	* The immediate mode is the original single list behavior: the list owns the state
	* machine and emits the barrier a pass needs. External mode is for lists that a stage
	* state plan has already framed: they bind and record, and a transition request is a bug
	* rather than a command.
	*/
	enum ERHIRecordModeType : UINT8
	{
		RHI_RECORD_MODE_IMMEDIATE = 0,
		RHI_RECORD_MODE_EXTERNAL = 1
	};

	/*
	* Pure-virtual command list. Concrete back-ends implement these methods as
	* recorders: a call writes a packet into the list's command stream instead of
	* issuing a native call. IRRHIDevice::AppendFrameCommandList closes the list and
	* places it in the frame packet the RHI thread replays.
	*
	* Threading: a single IRCommandList is bound to one recording thread between
	* AcquireCommandList and AppendFrameCommandList. Different recording threads
	* acquire different lists. The device's append call is thread-safe.
	*
	* Resource bindings:
	*   - CBVs are bound by root index (root descriptor or 32-bit constant).
	*   - SRV / UAV access is bindless: shaders index ResourceDescriptorHeap
	*     directly via UINT32 indices baked into a CBV. The command list
	*     therefore has no SetGraphicsRootShaderResourceView; instead the
	*     application updates a small material/parameter CBV and binds it
	*     through SetGraphicsRootConstantBuffer.
	*/
	class IRCommandList
	{
	public:
		IRCommandList() = default;
		virtual ~IRCommandList() = default;

		// ---------- Lifecycle ----------
		// Reset / Close are called by the device; user code does not call them.
		virtual void Reset() = 0;
		virtual void Close() = 0;

		// ---------- Resource state policy ----------
		// The policy is chosen by the scope a list was acquired for, never by recording code:
		// IMMEDIATE lists read and write IRRHIResource::CurrentState and insert the barriers
		// their render passes need; EXTERNAL lists are framed by a stage state plan and assert
		// on a transition request. The concrete list owns the flag.

		// ---------- Render passes ----------
		virtual void BeginRenderPass(const RRHIRenderPassDesc& InDesc) = 0;
		virtual void EndRenderPass() = 0;

		// ---------- Resource state transitions ----------
		// Declares the state the resource has to be in from here on. The list reads the
		// resource's current state, emits the transition only when it differs, and records the
		// new state. Recording code never states a previous state; it would only be repeating
		// what the tracker already knows.
		virtual void SetResourceState(IRRHIResource* InResource, ERHIResourceState InState) = 0;

		// ---------- Pipeline / fixed-function ----------
		virtual void SetPipelineState(IRRHIPipelineState* InPipelineState) = 0;
		// The state the list currently has applied, or null after Reset and after a manual
		// SetPrimitiveTopology (both make the pipeline state's fixed function setup no longer
		// complete). Callers use it to avoid re-setting the state a draw already runs with.
		PE_NODISCARD virtual IRRHIPipelineState* GetBoundPipelineState() const noexcept = 0;
		virtual void SetPrimitiveTopology(RPrimitiveTopologyType InTopology) = 0;
		virtual void SetViewports(const EViewport* InViewports, UINT32 InCount) = 0;
		virtual void SetScissorRects(const ERect* InRects, UINT32 InCount) = 0;
		virtual void SetBlendFactor(const Color4& InBlendFactor) = 0;
		virtual void SetStencilRef(UINT32 InStencilRef) = 0;

		// ---------- Input assembly ----------
		virtual void SetVertexBuffers(UINT32 InStartSlot, UINT32 InCount, IRRHIBuffer* const* InBuffers, const UINT32* InStrides, const UINT32* InOffsets) = 0;
		virtual void SetIndexBuffer(IRRHIBuffer* InBuffer, ERHIIndexFormat InFormat, UINT32 InOffset) = 0;

		// ---------- Root parameters (graphics) ----------
		virtual void SetGraphicsRootConstantBuffer(UINT32 InRootIndex, IRRHIBuffer* InBuffer, SIZE_T InOffset = 0) = 0;
		virtual void SetGraphicsRoot32BitConstants(UINT32 InRootIndex, const void* InData, UINT32 InNum32BitValues, UINT32 InOffsetIn32BitValues = 0) = 0;

		// ---------- Root parameters (compute) ----------
		virtual void SetComputeRootConstantBuffer(UINT32 InRootIndex, IRRHIBuffer* InBuffer, SIZE_T InOffset = 0) = 0;
		virtual void SetComputeRoot32BitConstants(UINT32 InRootIndex, const void* InData, UINT32 InNum32BitValues, UINT32 InOffsetIn32BitValues = 0) = 0;

		// ---------- Slot-based SRV / UAV / Sampler bindings ----------
		// Used during the D3D11 transition; D3D12 backend implements these by
		// routing through the bindless heap (Phase 3). Phase 4 migrates
		// shaders to declare their own indices and these calls go away.
		//
		// D3D12 notes: descriptor contents are not versioned, so a set of slot
		// bindings has to be written into a descriptor region the rest of the frame
		// will not reuse. BeginResourceTable opens such a region; the calls below
		// then write into it and the PSO's layout says which root table it is.
		// A back-end that hands out regions per set also opens one on its own when a
		// write would land on a slot the current region already holds, so a recorder
		// that binds resources per draw and never calls this is still correct.
		// D3D11 has no descriptor tables, so BeginResourceTable is a no-op and the
		// calls below go straight to the API's register slots.
		virtual void BeginResourceTable() = 0;
		virtual void SetShaderResourceView(ERHIShaderStage InStage, UINT32 InSlot, IRRHITexture* InTexture) = 0;
		virtual void SetShaderResourceView(ERHIShaderStage InStage, UINT32 InSlot, IRRHIBuffer* InBuffer) = 0;
		virtual void ClearShaderResourceView(ERHIShaderStage InStage, UINT32 InSlot) = 0;
		virtual void SetUnorderedAccessView(ERHIShaderStage InStage, UINT32 InSlot, IRRHITexture* InTexture) = 0;
		virtual void SetUnorderedAccessView(ERHIShaderStage InStage, UINT32 InSlot, IRRHIBuffer* InBuffer) = 0;
		// A view of one texture subresource (one mip, an array/cube slice range). Bound like the
		// texture overload, but the descriptor is the view's own, so a pass can write one mip
		// while another view of the same texture covers a different one.
		virtual void SetUnorderedAccessView(ERHIShaderStage InStage, UINT32 InSlot, IRRHITextureUAVView* InView) = 0;
		virtual void ClearUnorderedAccessView(ERHIShaderStage InStage, UINT32 InSlot) = 0;
		virtual void SetSampler(ERHIShaderStage InStage, UINT32 InSlot, IRRHISampler* InSampler) = 0;

		// ---------- Clears ----------
		virtual void ClearRenderTarget(IRRHITexture* InTarget, const Color4& InColor) = 0;
		virtual void ClearDepthStencil(IRRHITexture* InTarget, UINT8 InClearFlags, FLOAT InDepth, UINT8 InStencil) = 0;
		virtual void ClearUnorderedAccessFloat(IRRHITexture* InTarget, const Color4& InValue) = 0;
		virtual void ClearUnorderedAccessUint(IRRHITexture* InTarget, const Vector4Int& InValue) = 0;

		// ---------- Copy ----------
		virtual void CopyResource(IRRHIResource* InDest, IRRHIResource* InSource) = 0;
		virtual void CopyBufferRegion(IRRHIBuffer* InDest, SIZE_T InDestOffset, IRRHIBuffer* InSource, SIZE_T InSourceOffset, SIZE_T InSize) = 0;

		// ---------- Draw / dispatch ----------
		virtual void Draw(UINT32 InVertexCount, UINT32 InInstanceCount, UINT32 InStartVertex, UINT32 InStartInstance) = 0;
		virtual void DrawIndexed(UINT32 InIndexCount, UINT32 InInstanceCount, UINT32 InStartIndex, INT32 InBaseVertex, UINT32 InStartInstance) = 0;
		virtual void Dispatch(UINT32 InThreadGroupCountX, UINT32 InThreadGroupCountY, UINT32 InThreadGroupCountZ) = 0;
		virtual void DispatchIndirect(IRRHIBuffer* InArgBuffer, SIZE_T InArgOffset) = 0;

		// ---------- Debug markers (optional, may be no-op in shipping) ----------
		virtual void BeginDebugMarker(const EString& InName) = 0;
		virtual void EndDebugMarker() = 0;

		// ---------- GPU timestamp / event scopes (Phase P) ----------
		// WriteTimestamp records the current GPU pipeline position into
		// InHeap->slot[InSlot]. Slot indices come from a higher-level ring
		// managed by the renderer (Phase P.e); the heap itself is just
		// storage.
		virtual void WriteTimestamp(RRHITimestampHeap* InHeap, UINT32 InSlot) = 0;

		// ResolveTimestampHeap records the GPU-side copy from the query
		// heap into its backing readback (D3D12: ResolveQueryData; D3D11:
		// no-op, queries are resolved CPU-side via GetData polling). The
		// renderer calls this once after the last WriteTimestamp of the
		// frame, before submit, so the readback is populated by the time
		// the frame's fence retires.
		virtual void ResolveTimestampHeap(RRHITimestampHeap* InHeap, UINT32 InBeginSlot, UINT32 InCount) = 0;

		// Semantic aliases over BeginDebugMarker / EndDebugMarker so call
		// sites can use the profiler vocabulary instead of leaking the
		// debug-marker naming into render code. Default impl forwards;
		// backends may override if they want to gate events independently.
		virtual void BeginGPUEvent(const EString& InName) { BeginDebugMarker(InName); }
		virtual void EndGPUEvent()                        { EndDebugMarker(); }

	public:
		IRCommandList(const IRCommandList&) = delete;
		IRCommandList(IRCommandList&&) = delete;
		IRCommandList& operator=(const IRCommandList&) = delete;
		IRCommandList& operator=(IRCommandList&&) = delete;
	};

};
