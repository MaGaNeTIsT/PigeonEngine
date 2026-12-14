#pragma once

#include <CoreMinimal.h>
#include <d3d11.h>
#include <EngineCommon.h>
#include <RHI/RHICommandStream.h>
#include <RHI/RHITypes.h>

namespace PigeonEngine
{

	class IRRHITextureUAVView;
	struct RRHITimestampHeap;

	/*
	* Command payloads of the D3D11 back-end.
	*
	* D3D11 has no root signatures, descriptor tables or barriers, so the payloads carry the
	* render-side handles (IRRHI*) and values and the executor resolves the native views when
	* it replays. Every resource pointer stays valid until the frame slot is released, which
	* is the same lifetime rule the D3D12 packets follow.
	*/
	enum ERHID3D11CommandType : UINT16
	{
		RHI_D3D11_COMMAND_SET_PIPELINE_STATE = 0u,
		RHI_D3D11_COMMAND_SET_PRIMITIVE_TOPOLOGY,
		RHI_D3D11_COMMAND_SET_VIEWPORTS,
		RHI_D3D11_COMMAND_SET_SCISSOR_RECTS,
		RHI_D3D11_COMMAND_SET_BLEND_FACTOR,
		RHI_D3D11_COMMAND_SET_STENCIL_REF,
		RHI_D3D11_COMMAND_SET_VERTEX_BUFFERS,
		RHI_D3D11_COMMAND_SET_INDEX_BUFFER,
		RHI_D3D11_COMMAND_SET_GRAPHICS_ROOT_CONSTANT_BUFFER,
		RHI_D3D11_COMMAND_SET_COMPUTE_ROOT_CONSTANT_BUFFER,
		RHI_D3D11_COMMAND_SET_SRV_TEXTURE,
		RHI_D3D11_COMMAND_SET_SRV_BUFFER,
		RHI_D3D11_COMMAND_CLEAR_SRV,
		RHI_D3D11_COMMAND_SET_UAV_TEXTURE,
		RHI_D3D11_COMMAND_SET_UAV_BUFFER,
		RHI_D3D11_COMMAND_SET_UAV_VIEW,
		RHI_D3D11_COMMAND_CLEAR_UAV,
		RHI_D3D11_COMMAND_SET_SAMPLER,
		RHI_D3D11_COMMAND_BEGIN_RENDER_PASS,
		RHI_D3D11_COMMAND_RESOURCE_STATE,
		RHI_D3D11_COMMAND_CLEAR_RENDER_TARGET,
		RHI_D3D11_COMMAND_CLEAR_DEPTH_STENCIL,
		RHI_D3D11_COMMAND_CLEAR_UAV_FLOAT,
		RHI_D3D11_COMMAND_CLEAR_UAV_UINT,
		RHI_D3D11_COMMAND_COPY_RESOURCE,
		RHI_D3D11_COMMAND_COPY_BUFFER_REGION,
		RHI_D3D11_COMMAND_DRAW,
		RHI_D3D11_COMMAND_DRAW_INDEXED,
		RHI_D3D11_COMMAND_DISPATCH,
		RHI_D3D11_COMMAND_DISPATCH_INDIRECT,
		RHI_D3D11_COMMAND_BEGIN_EVENT,
		RHI_D3D11_COMMAND_END_EVENT,
		RHI_D3D11_COMMAND_WRITE_TIMESTAMP,
		RHI_D3D11_COMMAND_UPDATE_BUFFER,
		RHI_D3D11_COMMAND_UPDATE_TEXTURE,
		RHI_D3D11_COMMAND_UPDATE_TEXTURE_REGION,
		RHI_D3D11_COMMAND_COUNT
	};

	struct FRHID3D11SetPipelineStateCommand
	{
		IRRHIPipelineState*	PipelineState = nullptr;
	};

	struct FRHID3D11SetPrimitiveTopologyCommand
	{
		RPrimitiveTopologyType	Topology = RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_TRIANGLELIST;
	};

	struct FRHID3D11SetViewportsCommand
	{
		UINT32		Count = 0u;
		EViewport	Viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
	};

	struct FRHID3D11SetScissorRectsCommand
	{
		UINT32	Count = 0u;
		ERect	Rects[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
	};

	struct FRHID3D11SetBlendFactorCommand
	{
		Color4	BlendFactor;
	};

	struct FRHID3D11SetStencilRefCommand
	{
		UINT32	StencilRef = 0u;
	};

	struct FRHID3D11SetVertexBuffersCommand
	{
		UINT32			StartSlot = 0u;
		UINT32			Count = 0u;
		IRRHIBuffer*	Buffers[RHI_MAX_VERTEX_BUFFERS];
		UINT32			Strides[RHI_MAX_VERTEX_BUFFERS];
		UINT32			Offsets[RHI_MAX_VERTEX_BUFFERS];
	};

	struct FRHID3D11SetIndexBufferCommand
	{
		IRRHIBuffer*	Buffer = nullptr;
		ERHIIndexFormat	Format = ERHIIndexFormat::RHI_INDEX_FORMAT_UINT16;
		UINT32			Offset = 0u;
	};

	struct FRHID3D11SetRootConstantBufferCommand
	{
		UINT32			Slot = 0u;
		IRRHIBuffer*	Buffer = nullptr;
	};

	struct FRHID3D11SetShaderResourceCommand
	{
		ERHIShaderStage	Stage = ERHIShaderStage::RHI_SHADER_STAGE_PIXEL;
		UINT32			Slot = 0u;
		IRRHITexture*	Texture = nullptr;
		IRRHIBuffer*	Buffer = nullptr;
	};

	struct FRHID3D11SetUnorderedAccessCommand
	{
		ERHIShaderStage		Stage = ERHIShaderStage::RHI_SHADER_STAGE_COMPUTE;
		UINT32				Slot = 0u;
		IRRHITexture*		Texture = nullptr;
		IRRHIBuffer*		Buffer = nullptr;
		IRRHITextureUAVView* View = nullptr;
	};

	struct FRHID3D11SetSamplerCommand
	{
		ERHIShaderStage	Stage = ERHIShaderStage::RHI_SHADER_STAGE_PIXEL;
		UINT32			Slot = 0u;
		IRRHISampler*	Sampler = nullptr;
	};

	struct FRHID3D11BeginRenderPassCommand
	{
		RRHIRenderPassDesc	Desc;
	};

	struct FRHID3D11ResourceStateCommand
	{
		IRRHIResource*		Resource = nullptr;
		ERHIResourceState	State = ERHIResourceState::RHI_RESOURCE_STATE_COMMON;
	};

	struct FRHID3D11ClearRenderTargetCommand
	{
		IRRHITexture*	Target = nullptr;
		Color4			Color;
	};

	struct FRHID3D11ClearDepthStencilCommand
	{
		IRRHITexture*	Target = nullptr;
		UINT8			ClearFlags = 0u;
		FLOAT			Depth = 1.f;
		UINT8			Stencil = 0u;
	};

	struct FRHID3D11ClearUnorderedAccessFloatCommand
	{
		IRRHITexture*	Target = nullptr;
		Color4			Value;
	};

	struct FRHID3D11ClearUnorderedAccessUintCommand
	{
		IRRHITexture*	Target = nullptr;
		Vector4Int		Value;
	};

	struct FRHID3D11CopyResourceCommand
	{
		IRRHIResource*	Dest = nullptr;
		IRRHIResource*	Source = nullptr;
	};

	struct FRHID3D11CopyBufferRegionCommand
	{
		IRRHIBuffer*	Dest = nullptr;
		IRRHIBuffer*	Source = nullptr;
		UINT64			DestOffset = 0ull;
		UINT64			SourceOffset = 0ull;
		UINT64			Size = 0ull;
	};

	struct FRHID3D11DrawCommand
	{
		UINT32	VertexCount = 0u;
		UINT32	InstanceCount = 0u;
		UINT32	StartVertex = 0u;
		UINT32	StartInstance = 0u;
	};

	struct FRHID3D11DrawIndexedCommand
	{
		UINT32	IndexCount = 0u;
		UINT32	InstanceCount = 0u;
		UINT32	StartIndex = 0u;
		INT32	BaseVertex = 0;
		UINT32	StartInstance = 0u;
	};

	struct FRHID3D11DispatchCommand
	{
		UINT32	ThreadGroupCountX = 0u;
		UINT32	ThreadGroupCountY = 0u;
		UINT32	ThreadGroupCountZ = 0u;
	};

	struct FRHID3D11DispatchIndirectCommand
	{
		IRRHIBuffer*	ArgBuffer = nullptr;
		UINT64			ArgOffset = 0ull;
	};

	struct FRHID3D11BeginEventCommand
	{
		UINT32	NameOffset = 0u;
		UINT32	NameLength = 0u;
	};

	struct FRHID3D11WriteTimestampCommand
	{
		RRHITimestampHeap*	Heap = nullptr;
		UINT32				Slot = 0u;
	};

	struct FRHID3D11UpdateBufferCommand
	{
		IRRHIBuffer*	Dest = nullptr;
		UINT32			StagingOffset = 0u;
		UINT32			Size = 0u;
		UINT64			DestOffset = 0ull;
		// TRUE when the whole buffer is written, which is the one case a constant buffer
		// accepts; every other write goes through a destination box.
		BOOL8			bFullBuffer = FALSE;
	};

	struct FRHID3D11UpdateTextureCommand
	{
		IRRHITexture*	Dest = nullptr;
		UINT32			StagingOffset = 0u;
		UINT32			Subresource = 0u;
		UINT32			RowPitch = 0u;
		UINT32			SlicePitch = 0u;
	};

	struct FRHID3D11UpdateTextureRegionCommand
	{
		IRRHITexture*	Dest = nullptr;
		UINT32			StagingOffset = 0u;
		UINT32			Subresource = 0u;
		UINT32			RowPitch = 0u;
		UINT32			SlicePitch = 0u;
		D3D11_BOX		Box;
	};

}	// namespace PigeonEngine
