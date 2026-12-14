#include "CommandListD3D11.h"
#include "CommandPacketsD3D11.h"
#include <RHI/IRRHIDevice.h>
#include <Development/EditorLogManager.h>
#include <Development/GPUProfiler.h>

namespace PigeonEngine
{

	RCommandListD3D11::RCommandListD3D11(RDeviceD3D11* InOwnerDevice)
		: OwnerDevice(InOwnerDevice)
		, CommandStream(nullptr)
		, RecorderIndex(0u)
		, BoundPipelineState(nullptr)
		, RecordMode(ERHIRecordModeType::RHI_RECORD_MODE_IMMEDIATE)
		, bPassEventOpen(FALSE)
	{
	}

	RCommandListD3D11::~RCommandListD3D11()
	{
	}

	void RCommandListD3D11::SetCommandStream(RRHICommandStream* InStream, const UINT32 InRecorderIndex)
	{
		CommandStream		= InStream;
		RecorderIndex		= InRecorderIndex;
		BoundPipelineState	= nullptr;
		RecordMode			= ERHIRecordModeType::RHI_RECORD_MODE_IMMEDIATE;
		bPassEventOpen		= FALSE;
	}

	void RCommandListD3D11::Reset()
	{
		CommandStream		= nullptr;
		BoundPipelineState	= nullptr;
		bPassEventOpen		= FALSE;
	}

	void RCommandListD3D11::Close()
	{
		// Nothing to finalize: the stream is already complete and the executor closes the
		// frame on its own.
	}

	void RCommandListD3D11::SetRecordMode(const ERHIRecordModeType InMode)
	{
		// D3D11 has no state tracker and no barrier call, so every mode records the same
		// commands. Storing it keeps the contract visible to a debug assertion.
		RecordMode = InMode;
	}

	// --------------------------------------------------------
	// Render passes
	// --------------------------------------------------------

	void RCommandListD3D11::BeginRenderPass(const RRHIRenderPassDesc& InDesc)
	{
		if (!CommandStream)
		{
			return;
		}

		// Pass event: a profiler record when it is recording, a debug marker otherwise. The
		// flag is what makes EndRenderPass close only an event this recording opened.
		bPassEventOpen = EGPUProfiler::OpenPassEvent(this, InDesc.PassName);

		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11: RenderTargetCount exceeds the simultaneous render-target limit.")), (InDesc.RenderTargetCount <= D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT));

		// The profiler consumed the name already; a pointer to a renderer string has no place
		// in a packet that outlives the recording call.
		FRHID3D11BeginRenderPassCommand& Command = CommandStream->Push<FRHID3D11BeginRenderPassCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_BEGIN_RENDER_PASS));
		Command.Desc = InDesc;
		Command.Desc.PassName = nullptr;
	}

	void RCommandListD3D11::EndRenderPass()
	{
		// Pass event: closes the profiler record or the debug marker this recording opened. A
		// pass with a null PassName must not close the parent's record.
		if (bPassEventOpen != FALSE)
		{
			EGPUProfiler::ClosePassEvent(this, bPassEventOpen);
			bPassEventOpen = FALSE;
		}
	}

	// --------------------------------------------------------
	// Resource state (no transition; releases the write binding)
	// --------------------------------------------------------

	void RCommandListD3D11::SetResourceState(IRRHIResource* InResource, const ERHIResourceState InState)
	{
		if ((!CommandStream) || (!InResource))
		{
			return;
		}
		// The state is renderer-facing on D3D11; it is updated here, in record order.
		InResource->SetCurrentState(InState);

		FRHID3D11ResourceStateCommand& Command = CommandStream->Push<FRHID3D11ResourceStateCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_RESOURCE_STATE));
		Command.Resource = InResource;
		Command.State    = InState;
	}

	// --------------------------------------------------------
	// Pipeline / fixed-function
	// --------------------------------------------------------

	void RCommandListD3D11::SetPipelineState(IRRHIPipelineState* InPipelineState)
	{
		if ((!CommandStream) || (!InPipelineState))
		{
			return;
		}
		FRHID3D11SetPipelineStateCommand& Command = CommandStream->Push<FRHID3D11SetPipelineStateCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_PIPELINE_STATE));
		Command.PipelineState = InPipelineState;
		BoundPipelineState = InPipelineState;
	}

	void RCommandListD3D11::SetPrimitiveTopology(RPrimitiveTopologyType InTopology)
	{
		if (!CommandStream)
		{
			return;
		}
		FRHID3D11SetPrimitiveTopologyCommand& Command = CommandStream->Push<FRHID3D11SetPrimitiveTopologyCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_PRIMITIVE_TOPOLOGY));
		Command.Topology = InTopology;
		// The bound state no longer carries the complete input assembly setup, so a caller may
		// not treat it as "already applied" until it sets the state again.
		BoundPipelineState = nullptr;
	}

	void RCommandListD3D11::SetViewports(const EViewport* InViewports, UINT32 InCount)
	{
		if ((!CommandStream) || (!InViewports) || (InCount == 0u))
		{
			return;
		}
		const UINT32 ClampedCount = (InCount > D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE)
			? D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE : InCount;
		FRHID3D11SetViewportsCommand& Command = CommandStream->Push<FRHID3D11SetViewportsCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_VIEWPORTS));
		Command.Count = ClampedCount;
		for (UINT32 Index = 0u; Index < ClampedCount; Index++)
		{
			Command.Viewports[Index] = InViewports[Index];
		}
	}

	void RCommandListD3D11::SetScissorRects(const ERect* InRects, UINT32 InCount)
	{
		if ((!CommandStream) || (!InRects) || (InCount == 0u))
		{
			return;
		}
		const UINT32 ClampedCount = (InCount > D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE)
			? D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE : InCount;
		FRHID3D11SetScissorRectsCommand& Command = CommandStream->Push<FRHID3D11SetScissorRectsCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_SCISSOR_RECTS));
		Command.Count = ClampedCount;
		for (UINT32 Index = 0u; Index < ClampedCount; Index++)
		{
			Command.Rects[Index] = InRects[Index];
		}
	}

	void RCommandListD3D11::SetBlendFactor(const Color4& InBlendFactor)
	{
		if (!CommandStream)
		{
			return;
		}
		FRHID3D11SetBlendFactorCommand& Command = CommandStream->Push<FRHID3D11SetBlendFactorCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_BLEND_FACTOR));
		Command.BlendFactor = InBlendFactor;
	}

	void RCommandListD3D11::SetStencilRef(UINT32 InStencilRef)
	{
		if (!CommandStream)
		{
			return;
		}
		FRHID3D11SetStencilRefCommand& Command = CommandStream->Push<FRHID3D11SetStencilRefCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_STENCIL_REF));
		Command.StencilRef = InStencilRef;
	}

	// --------------------------------------------------------
	// Input assembly
	// --------------------------------------------------------

	void RCommandListD3D11::SetVertexBuffers(UINT32 InStartSlot, UINT32 InCount, IRRHIBuffer* const* InBuffers, const UINT32* InStrides, const UINT32* InOffsets)
	{
		if ((!CommandStream) || (!InBuffers) || (InCount == 0u) || (InStartSlot >= RHI_MAX_VERTEX_BUFFERS))
		{
			return;
		}
		const UINT32 MaxBufferCount = RHI_MAX_VERTEX_BUFFERS - InStartSlot;
		const UINT32 ClampedCount = (InCount > MaxBufferCount) ? MaxBufferCount : InCount;
		FRHID3D11SetVertexBuffersCommand& Command = CommandStream->Push<FRHID3D11SetVertexBuffersCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_VERTEX_BUFFERS));
		Command.StartSlot = InStartSlot;
		Command.Count     = ClampedCount;
		for (UINT32 Index = 0u; Index < ClampedCount; Index++)
		{
			Command.Buffers[Index] = InBuffers[Index];
			Command.Strides[Index] = InStrides ? InStrides[Index] : 0u;
			Command.Offsets[Index] = InOffsets ? InOffsets[Index] : 0u;
		}
	}

	void RCommandListD3D11::SetIndexBuffer(IRRHIBuffer* InBuffer, ERHIIndexFormat InFormat, UINT32 InOffset)
	{
		if (!CommandStream)
		{
			return;
		}
		FRHID3D11SetIndexBufferCommand& Command = CommandStream->Push<FRHID3D11SetIndexBufferCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_INDEX_BUFFER));
		Command.Buffer = InBuffer;
		Command.Format = InFormat;
		Command.Offset = InOffset;
	}

	// --------------------------------------------------------
	// Root parameters (a slot on D3D11)
	// --------------------------------------------------------

	void RCommandListD3D11::SetGraphicsRootConstantBuffer(UINT32 InRootIndex, IRRHIBuffer* InBuffer, SIZE_T InOffset)
	{
		(void)InOffset;
		if (!CommandStream)
		{
			return;
		}
		// D3D11 has no root indices: the RHI interprets InRootIndex as a constant-buffer
		// slot here, so the bound is the API's CB slot count.
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11: constant-buffer slot exceeds the API's CB slot count.")), (InRootIndex < D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT));
		if (InRootIndex >= D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT)
		{
			return;
		}
		FRHID3D11SetRootConstantBufferCommand& Command = CommandStream->Push<FRHID3D11SetRootConstantBufferCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_GRAPHICS_ROOT_CONSTANT_BUFFER));
		Command.Slot   = InRootIndex;
		Command.Buffer = InBuffer;
	}

	void RCommandListD3D11::SetGraphicsRoot32BitConstants(UINT32 /*InRootIndex*/, const void* /*InData*/, UINT32 /*InNum32BitValues*/, UINT32 /*InOffsetIn32BitValues*/)
	{
		PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11 backend does not implement SetGraphicsRoot32BitConstants; use a CPU-mapped CB instead.")));
	}

	void RCommandListD3D11::SetComputeRootConstantBuffer(UINT32 InRootIndex, IRRHIBuffer* InBuffer, SIZE_T InOffset)
	{
		(void)InOffset;
		if (!CommandStream)
		{
			return;
		}
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11: constant-buffer slot exceeds the API's CB slot count.")), (InRootIndex < D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT));
		if (InRootIndex >= D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT)
		{
			return;
		}
		FRHID3D11SetRootConstantBufferCommand& Command = CommandStream->Push<FRHID3D11SetRootConstantBufferCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_COMPUTE_ROOT_CONSTANT_BUFFER));
		Command.Slot   = InRootIndex;
		Command.Buffer = InBuffer;
	}

	void RCommandListD3D11::SetComputeRoot32BitConstants(UINT32 /*InRootIndex*/, const void* /*InData*/, UINT32 /*InNum32BitValues*/, UINT32 /*InOffsetIn32BitValues*/)
	{
		PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11 backend does not implement SetComputeRoot32BitConstants; use a CPU-mapped CB instead.")));
	}

	// --------------------------------------------------------
	// Slot-based bindings
	// --------------------------------------------------------

	void RCommandListD3D11::BeginResourceTable()
	{
		// D3D11 has no descriptor tables: a slot binding goes straight to the API's register
		// slot, so there is nothing to open.
	}

	void RCommandListD3D11::SetShaderResourceView(ERHIShaderStage InStage, UINT32 InSlot, IRRHITexture* InTexture)
	{
		if (!CommandStream)
		{
			return;
		}
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11: SRV slot exceeds the API's input-resource slot count.")), (InSlot < D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT));
		if (InSlot >= D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT)
		{
			return;
		}
		FRHID3D11SetShaderResourceCommand& Command = CommandStream->Push<FRHID3D11SetShaderResourceCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_SRV_TEXTURE));
		Command.Stage   = InStage;
		Command.Slot    = InSlot;
		Command.Texture = InTexture;
	}

	void RCommandListD3D11::SetShaderResourceView(ERHIShaderStage InStage, UINT32 InSlot, IRRHIBuffer* InBuffer)
	{
		if (!CommandStream)
		{
			return;
		}
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11: SRV slot exceeds the API's input-resource slot count.")), (InSlot < D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT));
		if (InSlot >= D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT)
		{
			return;
		}
		FRHID3D11SetShaderResourceCommand& Command = CommandStream->Push<FRHID3D11SetShaderResourceCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_SRV_BUFFER));
		Command.Stage   = InStage;
		Command.Slot    = InSlot;
		Command.Buffer  = InBuffer;
	}

	void RCommandListD3D11::ClearShaderResourceView(ERHIShaderStage InStage, UINT32 InSlot)
	{
		if (!CommandStream)
		{
			return;
		}
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11: SRV slot exceeds the API's input-resource slot count.")), (InSlot < D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT));
		if (InSlot >= D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT)
		{
			return;
		}
		FRHID3D11SetShaderResourceCommand& Command = CommandStream->Push<FRHID3D11SetShaderResourceCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_CLEAR_SRV));
		Command.Stage   = InStage;
		Command.Slot    = InSlot;
	}

	void RCommandListD3D11::SetUnorderedAccessView(ERHIShaderStage InStage, UINT32 InSlot, IRRHITexture* InTexture)
	{
		if (!CommandStream)
		{
			return;
		}
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11: UAV slot exceeds the API's UAV register count.")), (InSlot < D3D11_PS_CS_UAV_REGISTER_COUNT));
		if (InSlot >= D3D11_PS_CS_UAV_REGISTER_COUNT)
		{
			return;
		}
		FRHID3D11SetUnorderedAccessCommand& Command = CommandStream->Push<FRHID3D11SetUnorderedAccessCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_UAV_TEXTURE));
		Command.Stage   = InStage;
		Command.Slot    = InSlot;
		Command.Texture = InTexture;
	}

	void RCommandListD3D11::SetUnorderedAccessView(ERHIShaderStage InStage, UINT32 InSlot, IRRHIBuffer* InBuffer)
	{
		if (!CommandStream)
		{
			return;
		}
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11: UAV slot exceeds the API's UAV register count.")), (InSlot < D3D11_PS_CS_UAV_REGISTER_COUNT));
		if (InSlot >= D3D11_PS_CS_UAV_REGISTER_COUNT)
		{
			return;
		}
		FRHID3D11SetUnorderedAccessCommand& Command = CommandStream->Push<FRHID3D11SetUnorderedAccessCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_UAV_BUFFER));
		Command.Stage   = InStage;
		Command.Slot    = InSlot;
		Command.Buffer  = InBuffer;
	}

	void RCommandListD3D11::SetUnorderedAccessView(ERHIShaderStage InStage, UINT32 InSlot, IRRHITextureUAVView* InView)
	{
		if (!CommandStream)
		{
			return;
		}
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11: UAV slot exceeds the API's UAV register count.")), (InSlot < D3D11_PS_CS_UAV_REGISTER_COUNT));
		if (InSlot >= D3D11_PS_CS_UAV_REGISTER_COUNT)
		{
			return;
		}
		FRHID3D11SetUnorderedAccessCommand& Command = CommandStream->Push<FRHID3D11SetUnorderedAccessCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_UAV_VIEW));
		Command.Stage = InStage;
		Command.Slot  = InSlot;
		Command.View  = InView;
	}

	void RCommandListD3D11::ClearUnorderedAccessView(ERHIShaderStage InStage, UINT32 InSlot)
	{
		if (!CommandStream)
		{
			return;
		}
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11: UAV slot exceeds the API's UAV register count.")), (InSlot < D3D11_PS_CS_UAV_REGISTER_COUNT));
		if (InSlot >= D3D11_PS_CS_UAV_REGISTER_COUNT)
		{
			return;
		}
		FRHID3D11SetUnorderedAccessCommand& Command = CommandStream->Push<FRHID3D11SetUnorderedAccessCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_CLEAR_UAV));
		Command.Stage = InStage;
		Command.Slot  = InSlot;
	}

	void RCommandListD3D11::SetSampler(ERHIShaderStage InStage, UINT32 InSlot, IRRHISampler* InSampler)
	{
		if (!CommandStream)
		{
			return;
		}
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11: sampler slot exceeds the API's sampler slot count.")), (InSlot < D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT));
		if (InSlot >= D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT)
		{
			return;
		}
		FRHID3D11SetSamplerCommand& Command = CommandStream->Push<FRHID3D11SetSamplerCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_SAMPLER));
		Command.Stage   = InStage;
		Command.Slot    = InSlot;
		Command.Sampler = InSampler;
	}

	// --------------------------------------------------------
	// Clears
	// --------------------------------------------------------

	void RCommandListD3D11::ClearRenderTarget(IRRHITexture* InTarget, const Color4& InColor)
	{
		if (!CommandStream)
		{
			return;
		}
		FRHID3D11ClearRenderTargetCommand& Command = CommandStream->Push<FRHID3D11ClearRenderTargetCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_CLEAR_RENDER_TARGET));
		Command.Target = InTarget;
		Command.Color  = InColor;
	}

	void RCommandListD3D11::ClearDepthStencil(IRRHITexture* InTarget, UINT8 InClearFlags, FLOAT InDepth, UINT8 InStencil)
	{
		if (!CommandStream)
		{
			return;
		}
		FRHID3D11ClearDepthStencilCommand& Command = CommandStream->Push<FRHID3D11ClearDepthStencilCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_CLEAR_DEPTH_STENCIL));
		Command.Target     = InTarget;
		Command.ClearFlags = InClearFlags;
		Command.Depth      = InDepth;
		Command.Stencil    = InStencil;
	}

	void RCommandListD3D11::ClearUnorderedAccessFloat(IRRHITexture* InTarget, const Color4& InValue)
	{
		if (!CommandStream)
		{
			return;
		}
		FRHID3D11ClearUnorderedAccessFloatCommand& Command = CommandStream->Push<FRHID3D11ClearUnorderedAccessFloatCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_CLEAR_UAV_FLOAT));
		Command.Target = InTarget;
		Command.Value  = InValue;
	}

	void RCommandListD3D11::ClearUnorderedAccessUint(IRRHITexture* InTarget, const Vector4Int& InValue)
	{
		if (!CommandStream)
		{
			return;
		}
		FRHID3D11ClearUnorderedAccessUintCommand& Command = CommandStream->Push<FRHID3D11ClearUnorderedAccessUintCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_CLEAR_UAV_UINT));
		Command.Target = InTarget;
		Command.Value  = InValue;
	}

	// --------------------------------------------------------
	// Copy
	// --------------------------------------------------------

	void RCommandListD3D11::CopyResource(IRRHIResource* InDest, IRRHIResource* InSource)
	{
		if ((!CommandStream) || (!InDest) || (!InSource))
		{
			return;
		}
		FRHID3D11CopyResourceCommand& Command = CommandStream->Push<FRHID3D11CopyResourceCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_COPY_RESOURCE));
		Command.Dest   = InDest;
		Command.Source = InSource;
	}

	void RCommandListD3D11::CopyBufferRegion(IRRHIBuffer* InDest, SIZE_T InDestOffset, IRRHIBuffer* InSource, SIZE_T InSourceOffset, SIZE_T InSize)
	{
		if ((!CommandStream) || (!InDest) || (!InSource))
		{
			return;
		}
		FRHID3D11CopyBufferRegionCommand& Command = CommandStream->Push<FRHID3D11CopyBufferRegionCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_COPY_BUFFER_REGION));
		Command.Dest          = InDest;
		Command.Source        = InSource;
		Command.DestOffset    = static_cast<UINT64>(InDestOffset);
		Command.SourceOffset  = static_cast<UINT64>(InSourceOffset);
		Command.Size          = static_cast<UINT64>(InSize);
	}

	// --------------------------------------------------------
	// Draw / dispatch
	// --------------------------------------------------------

	void RCommandListD3D11::Draw(UINT32 InVertexCount, UINT32 InInstanceCount, UINT32 InStartVertex, UINT32 InStartInstance)
	{
		if (!CommandStream)
		{
			return;
		}
		FRHID3D11DrawCommand& Command = CommandStream->Push<FRHID3D11DrawCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_DRAW));
		Command.VertexCount   = InVertexCount;
		Command.InstanceCount = InInstanceCount;
		Command.StartVertex   = InStartVertex;
		Command.StartInstance = InStartInstance;
	}

	void RCommandListD3D11::DrawIndexed(UINT32 InIndexCount, UINT32 InInstanceCount, UINT32 InStartIndex, INT32 InBaseVertex, UINT32 InStartInstance)
	{
		if (!CommandStream)
		{
			return;
		}
		FRHID3D11DrawIndexedCommand& Command = CommandStream->Push<FRHID3D11DrawIndexedCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_DRAW_INDEXED));
		Command.IndexCount    = InIndexCount;
		Command.InstanceCount = InInstanceCount;
		Command.StartIndex    = InStartIndex;
		Command.BaseVertex    = InBaseVertex;
		Command.StartInstance = InStartInstance;
	}

	void RCommandListD3D11::Dispatch(UINT32 InThreadGroupCountX, UINT32 InThreadGroupCountY, UINT32 InThreadGroupCountZ)
	{
		if (!CommandStream)
		{
			return;
		}
		FRHID3D11DispatchCommand& Command = CommandStream->Push<FRHID3D11DispatchCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_DISPATCH));
		Command.ThreadGroupCountX = InThreadGroupCountX;
		Command.ThreadGroupCountY = InThreadGroupCountY;
		Command.ThreadGroupCountZ = InThreadGroupCountZ;
	}

	void RCommandListD3D11::DispatchIndirect(IRRHIBuffer* InArgBuffer, SIZE_T InArgOffset)
	{
		if ((!CommandStream) || (!InArgBuffer))
		{
			return;
		}
		FRHID3D11DispatchIndirectCommand& Command = CommandStream->Push<FRHID3D11DispatchIndirectCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_DISPATCH_INDIRECT));
		Command.ArgBuffer = InArgBuffer;
		Command.ArgOffset = static_cast<UINT64>(InArgOffset);
	}

	// --------------------------------------------------------
	// Debug markers
	// --------------------------------------------------------

	void RCommandListD3D11::BeginDebugMarker(const EString& InName)
	{
		if (!CommandStream)
		{
			return;
		}
		const CHAR* NamePtr = *InName;
		const UINT32 NameLength = InName.Length();
		FRHID3D11BeginEventCommand& Command = CommandStream->Push<FRHID3D11BeginEventCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_BEGIN_EVENT));
		Command.NameOffset = CommandStream->AppendBlob(NamePtr, NameLength);
		Command.NameLength = NameLength;
	}

	void RCommandListD3D11::EndDebugMarker()
	{
		if (!CommandStream)
		{
			return;
		}
		CommandStream->PushEmpty(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_END_EVENT));
	}

	// --------------------------------------------------------
	// GPU timestamp queries
	// --------------------------------------------------------

	void RCommandListD3D11::WriteTimestamp(RRHITimestampHeap* InHeap, UINT32 InSlot)
	{
		if ((!CommandStream) || (!InHeap))
		{
			return;
		}
		if (InSlot >= InHeap->Capacity)
		{
			return;
		}
		FRHID3D11WriteTimestampCommand& Command = CommandStream->Push<FRHID3D11WriteTimestampCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_WRITE_TIMESTAMP));
		Command.Heap = InHeap;
		Command.Slot = InSlot;
	}

	void RCommandListD3D11::ResolveTimestampHeap(RRHITimestampHeap* /*InHeap*/, UINT32 /*InBeginSlot*/, UINT32 /*InCount*/)
	{
		// D3D11 has no GPU-side resolve step: individual queries are polled CPU-side.
	}

};
