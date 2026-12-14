#pragma once

#include <CoreMinimal.h>
#include <d3d11.h>
#include <d3d11_1.h>
#include <RHI/IRCommandList.h>
#include <RHI/RHICommandStream.h>

namespace PigeonEngine
{

	class RDeviceD3D11;

	/*
	* IRCommandList implementation for the D3D11 back-end, record side.
	*
	* Holds no device context. Every call decides what the back-end has to do and appends a
	* packet to a command stream; RCommandExecutorD3D11 replays that stream on the RHI thread
	* against the device's single immediate context. D3D11 has one recorder, because the
	* immediate context cannot be recorded from two threads, so the parallel replay lanes are
	* a D3D12-only concept.
	*/
	class RCommandListD3D11 final : public IRCommandList
	{
	public:
		explicit RCommandListD3D11(RDeviceD3D11* InOwnerDevice);
		virtual ~RCommandListD3D11();

		RCommandListD3D11(const RCommandListD3D11&) = delete;
		RCommandListD3D11& operator=(const RCommandListD3D11&) = delete;

		// Called by RDeviceD3D11 when leasing the recorder.
		void								SetCommandStream(RRHICommandStream* InStream, UINT32 InRecorderIndex);

		// IRCommandList lifecycle ---------------------------------------------
		virtual void Reset() override;
		virtual void Close() override;

		// IRCommandList record mode -------------------------------------------
		// D3D11 ignores state tracking: the immediate context has no barrier call and the
		// back-end never reads IRRHIResource::CurrentState for a transition. The mode is kept
		// visible to a debug assertion.
		void								SetRecordMode(ERHIRecordModeType InMode);
		PE_NODISCARD ERHIRecordModeType		GetRecordMode() const noexcept { return RecordMode; }
		PE_NODISCARD UINT32					GetRecorderIndex() const noexcept { return RecorderIndex; }
		PE_NODISCARD RRHICommandStream*		GetCommandStream() const noexcept { return CommandStream; }

		// IRCommandList render passes -----------------------------------------
		virtual void BeginRenderPass(const RRHIRenderPassDesc& InDesc) override;
		virtual void EndRenderPass() override;

		// IRCommandList resource state (releases a UAV write binding) -----------
		virtual void SetResourceState(IRRHIResource* InResource, ERHIResourceState InState) override;

		// IRCommandList pipeline / fixed-function ------------------------------
		virtual void SetPipelineState(IRRHIPipelineState* InPipelineState) override;
		virtual IRRHIPipelineState* GetBoundPipelineState() const noexcept override { return BoundPipelineState; }
		virtual void SetPrimitiveTopology(RPrimitiveTopologyType InTopology) override;
		virtual void SetViewports(const EViewport* InViewports, UINT32 InCount) override;
		virtual void SetScissorRects(const ERect* InRects, UINT32 InCount) override;
		virtual void SetBlendFactor(const Color4& InBlendFactor) override;
		virtual void SetStencilRef(UINT32 InStencilRef) override;

		// IRCommandList input assembly ----------------------------------------
		virtual void SetVertexBuffers(UINT32 InStartSlot, UINT32 InCount, IRRHIBuffer* const* InBuffers, const UINT32* InStrides, const UINT32* InOffsets) override;
		virtual void SetIndexBuffer(IRRHIBuffer* InBuffer, ERHIIndexFormat InFormat, UINT32 InOffset) override;

		// IRCommandList graphics root params ----------------------------------
		virtual void SetGraphicsRootConstantBuffer(UINT32 InRootIndex, IRRHIBuffer* InBuffer, SIZE_T InOffset = 0) override;
		virtual void SetGraphicsRoot32BitConstants(UINT32 InRootIndex, const void* InData, UINT32 InNum32BitValues, UINT32 InOffsetIn32BitValues = 0) override;

		// IRCommandList compute root params -----------------------------------
		virtual void SetComputeRootConstantBuffer(UINT32 InRootIndex, IRRHIBuffer* InBuffer, SIZE_T InOffset = 0) override;
		virtual void SetComputeRoot32BitConstants(UINT32 InRootIndex, const void* InData, UINT32 InNum32BitValues, UINT32 InOffsetIn32BitValues = 0) override;

		// IRCommandList slot-based bindings -----------------------------------
		virtual void BeginResourceTable() override;
		virtual void SetShaderResourceView(ERHIShaderStage InStage, UINT32 InSlot, IRRHITexture* InTexture) override;
		virtual void SetShaderResourceView(ERHIShaderStage InStage, UINT32 InSlot, IRRHIBuffer* InBuffer) override;
		virtual void ClearShaderResourceView(ERHIShaderStage InStage, UINT32 InSlot) override;
		virtual void SetUnorderedAccessView(ERHIShaderStage InStage, UINT32 InSlot, IRRHITexture* InTexture) override;
		virtual void SetUnorderedAccessView(ERHIShaderStage InStage, UINT32 InSlot, IRRHIBuffer* InBuffer) override;
		virtual void SetUnorderedAccessView(ERHIShaderStage InStage, UINT32 InSlot, IRRHITextureUAVView* InView) override;
		virtual void ClearUnorderedAccessView(ERHIShaderStage InStage, UINT32 InSlot) override;
		virtual void SetSampler(ERHIShaderStage InStage, UINT32 InSlot, IRRHISampler* InSampler) override;

		// IRCommandList clears -------------------------------------------------
		virtual void ClearRenderTarget(IRRHITexture* InTarget, const Color4& InColor) override;
		virtual void ClearDepthStencil(IRRHITexture* InTarget, UINT8 InClearFlags, FLOAT InDepth, UINT8 InStencil) override;
		virtual void ClearUnorderedAccessFloat(IRRHITexture* InTarget, const Color4& InValue) override;
		virtual void ClearUnorderedAccessUint(IRRHITexture* InTarget, const Vector4Int& InValue) override;

		// IRCommandList copy ---------------------------------------------------
		virtual void CopyResource(IRRHIResource* InDest, IRRHIResource* InSource) override;
		virtual void CopyBufferRegion(IRRHIBuffer* InDest, SIZE_T InDestOffset, IRRHIBuffer* InSource, SIZE_T InSourceOffset, SIZE_T InSize) override;

		// IRCommandList draw / dispatch ---------------------------------------
		virtual void Draw(UINT32 InVertexCount, UINT32 InInstanceCount, UINT32 InStartVertex, UINT32 InStartInstance) override;
		virtual void DrawIndexed(UINT32 InIndexCount, UINT32 InInstanceCount, UINT32 InStartIndex, INT32 InBaseVertex, UINT32 InStartInstance) override;
		virtual void Dispatch(UINT32 InThreadGroupCountX, UINT32 InThreadGroupCountY, UINT32 InThreadGroupCountZ) override;
		virtual void DispatchIndirect(IRRHIBuffer* InArgBuffer, SIZE_T InArgOffset) override;

		// IRCommandList debug markers -----------------------------------------
		virtual void BeginDebugMarker(const EString& InName) override;
		virtual void EndDebugMarker() override;

		// IRCommandList GPU timestamp -----------------------------------------
		virtual void WriteTimestamp(RRHITimestampHeap* InHeap, UINT32 InSlot) override;
		virtual void ResolveTimestampHeap(RRHITimestampHeap* InHeap, UINT32 InBeginSlot, UINT32 InCount) override;

	private:
		RDeviceD3D11*			OwnerDevice;
		RRHICommandStream*		CommandStream;
		UINT32					RecorderIndex;
		// The state most recently applied through SetPipelineState, or null. A caller about to
		// set the same state again can skip it; a manual topology change clears this.
		IRRHIPipelineState*		BoundPipelineState;
		ERHIRecordModeType		RecordMode;
		// TRUE once BeginRenderPass opened a pass event on this recording (a profiler record or
		// a debug marker). EndRenderPass only closes an event this recording opened.
		BOOL8					bPassEventOpen;
	};

};
