#include "CommandExecutorD3D11.h"
#include "CommandPacketsD3D11.h"
#include "DeviceD3D11.h"
#include "PipelineStateD3D11.h"
#include "D3D11Native.h"
#include <Development/EditorLogManager.h>
#include <RHI/RHICommandStream.h>

namespace PigeonEngine
{

	// ============================================================
	// Resource extractors
	//
	// Concrete D3D11 resource classes inherit through the IRD3D11xxx mid-interfaces
	// (D3D11Native.h), which expose virtual getters for the native ID3D11* objects. The
	// IRRHIxxx -> IRD3D11xxx cast is safe via static_cast because the D3D11 back-end only
	// ever sees resources it created.
	// ============================================================

	static PE_FORCEINLINE IRD3D11Texture* AsD3D11(IRRHITexture* InTexture)
	{
		return static_cast<IRD3D11Texture*>(InTexture);
	}

	static PE_FORCEINLINE IRD3D11Buffer* AsD3D11(IRRHIBuffer* InBuffer)
	{
		return static_cast<IRD3D11Buffer*>(InBuffer);
	}

	static PE_FORCEINLINE IRD3D11Sampler* AsD3D11(IRRHISampler* InSampler)
	{
		return static_cast<IRD3D11Sampler*>(InSampler);
	}

	static PE_FORCEINLINE ID3D11ShaderResourceView* ExtractD3D11SRV(IRRHITexture* InTexture)
	{
		return InTexture ? AsD3D11(InTexture)->GetD3D11SRV() : nullptr;
	}

	static PE_FORCEINLINE ID3D11ShaderResourceView* ExtractD3D11SRV(IRRHIBuffer* InBuffer)
	{
		return InBuffer ? AsD3D11(InBuffer)->GetD3D11SRV() : nullptr;
	}

	static PE_FORCEINLINE ID3D11UnorderedAccessView* ExtractD3D11UAV(IRRHITexture* InTexture)
	{
		return InTexture ? AsD3D11(InTexture)->GetD3D11UAV() : nullptr;
	}

	static PE_FORCEINLINE ID3D11UnorderedAccessView* ExtractD3D11UAV(IRRHIBuffer* InBuffer)
	{
		return InBuffer ? AsD3D11(InBuffer)->GetD3D11UAV() : nullptr;
	}

	static PE_FORCEINLINE ID3D11RenderTargetView* ExtractD3D11RTV(IRRHITexture* InTexture)
	{
		return InTexture ? AsD3D11(InTexture)->GetD3D11RTV() : nullptr;
	}

	static PE_FORCEINLINE ID3D11DepthStencilView* ExtractD3D11DSV(IRRHITexture* InTexture)
	{
		return InTexture ? AsD3D11(InTexture)->GetD3D11DSV() : nullptr;
	}

	static PE_FORCEINLINE ID3D11Buffer* ExtractD3D11Buffer(IRRHIBuffer* InBuffer)
	{
		return InBuffer ? AsD3D11(InBuffer)->GetD3D11Buffer() : nullptr;
	}

	static PE_FORCEINLINE ID3D11SamplerState* ExtractD3D11Sampler(IRRHISampler* InSampler)
	{
		return InSampler ? AsD3D11(InSampler)->GetD3D11SamplerState() : nullptr;
	}

	static PE_FORCEINLINE ID3D11Resource* ExtractD3D11Resource(IRRHIResource* InResource)
	{
		if (!InResource)
		{
			return nullptr;
		}
		switch (InResource->GetResourceType())
		{
			case ERHIResourceTypeTag::RHI_RESOURCE_TYPE_TEXTURE:	return static_cast<IRD3D11Texture*>(static_cast<IRRHITexture*>(InResource))->GetD3D11Resource();
			case ERHIResourceTypeTag::RHI_RESOURCE_TYPE_BUFFER:		return static_cast<IRD3D11Buffer*>(static_cast<IRRHIBuffer*>(InResource))->GetD3D11Buffer();
			default:												return nullptr;
		}
	}

	// ============================================================
	// Topology / index format translation
	// ============================================================

	static D3D_PRIMITIVE_TOPOLOGY TranslateTopology(RPrimitiveTopologyType InTopology)
	{
		switch (InTopology)
		{
			case RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_POINTLIST:		return D3D_PRIMITIVE_TOPOLOGY_POINTLIST;
			case RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_LINELIST:		return D3D_PRIMITIVE_TOPOLOGY_LINELIST;
			case RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_LINESTRIP:		return D3D_PRIMITIVE_TOPOLOGY_LINESTRIP;
			case RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_TRIANGLELIST:	return D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
			case RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_TRIANGLESTRIP:	return D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
			default:														return D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
		}
	}

	static DXGI_FORMAT TranslateIndexFormat(ERHIIndexFormat InFormat)
	{
		switch (InFormat)
		{
			case ERHIIndexFormat::RHI_INDEX_FORMAT_UINT16:	return DXGI_FORMAT_R16_UINT;
			case ERHIIndexFormat::RHI_INDEX_FORMAT_UINT32:	return DXGI_FORMAT_R32_UINT;
			default:										return DXGI_FORMAT_R32_UINT;
		}
	}

	// ============================================================
	// RCommandExecutorD3D11
	// ============================================================

	void RCommandExecutorD3D11::Begin(ID3D11Device* InDevice) noexcept
	{
		Context = nullptr;
		Annotation.Reset();
		if (!InDevice)
		{
			return;
		}
		InDevice->GetImmediateContext(&Context);
		if (Context)
		{
			Context->QueryInterface(IID_PPV_ARGS(Annotation.ReleaseAndGetAddressOf()));
		}
	}

	void RCommandExecutorD3D11::BeginStream() noexcept
	{
		// A fresh recording starts with no fixed-function state applied, matching the acquire
		// of a new list in the old immediate wrapper. The UAV mirror is context state and is
		// deliberately left alone.
		CurrentBlendState = nullptr;
		CurrentDepthStencilState = nullptr;
		CurrentBlendFactor = Color4(0.f, 0.f, 0.f, 0.f);
		CurrentSampleMask = 0xffffffffu;
		CurrentStencilRef = 0u;
	}

	void RCommandExecutorD3D11::EndStream() noexcept
	{
		// D3D11 has no list to close.
	}

	void RCommandExecutorD3D11::Execute(const RRHICommandStream& InStream) noexcept
	{
		if (!Context)
		{
			return;
		}

		const UINT8* Data = InStream.GetData();
		const UINT32 Size = InStream.GetSize();
		UINT32 Offset = 0u;
		while (Offset < Size)
		{
			const FRHICommandHeader* Header = reinterpret_cast<const FRHICommandHeader*>(Data + Offset);
			PE_CHECK((ENGINE_RENDER_CORE_ERROR),
				(PE_TEXT("D3D11: a command stream packet walks past its own end.")),
				((Header->Size >= RHI_COMMAND_HEADER_SIZE) && ((Offset + Header->Size) <= Size)));
			if ((Header->Size < RHI_COMMAND_HEADER_SIZE) || ((Offset + Header->Size) > Size))
			{
				break;
			}
			ExecuteCommand(Header->Type, Data + Offset + RHI_COMMAND_HEADER_SIZE, InStream);
			Offset += Header->Size;
		}
	}

	void RCommandExecutorD3D11::ExecuteCommand(const UINT16 InType, const UINT8* InPayload, const RRHICommandStream& InStream) noexcept
	{
		switch (static_cast<ERHID3D11CommandType>(InType))
		{
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_PIPELINE_STATE:
		{
			ExecutePipelineState(InPayload);
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_PRIMITIVE_TOPOLOGY:
		{
			const FRHID3D11SetPrimitiveTopologyCommand& Command = *reinterpret_cast<const FRHID3D11SetPrimitiveTopologyCommand*>(InPayload);
			Context->IASetPrimitiveTopology(TranslateTopology(Command.Topology));
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_VIEWPORTS:
		{
			const FRHID3D11SetViewportsCommand& Command = *reinterpret_cast<const FRHID3D11SetViewportsCommand*>(InPayload);
			D3D11_VIEWPORT NativeViewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
			for (UINT32 Index = 0u; Index < Command.Count; Index++)
			{
				NativeViewports[Index].TopLeftX = Command.Viewports[Index].TopLeftX;
				NativeViewports[Index].TopLeftY = Command.Viewports[Index].TopLeftY;
				NativeViewports[Index].Width    = Command.Viewports[Index].Width;
				NativeViewports[Index].Height   = Command.Viewports[Index].Height;
				NativeViewports[Index].MinDepth = Command.Viewports[Index].MinDepth;
				NativeViewports[Index].MaxDepth = Command.Viewports[Index].MaxDepth;
			}
			Context->RSSetViewports(Command.Count, NativeViewports);
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_SCISSOR_RECTS:
		{
			const FRHID3D11SetScissorRectsCommand& Command = *reinterpret_cast<const FRHID3D11SetScissorRectsCommand*>(InPayload);
			D3D11_RECT NativeRects[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
			for (UINT32 Index = 0u; Index < Command.Count; Index++)
			{
				NativeRects[Index].left   = static_cast<LONG>(Command.Rects[Index].Left);
				NativeRects[Index].top    = static_cast<LONG>(Command.Rects[Index].Top);
				NativeRects[Index].right  = static_cast<LONG>(Command.Rects[Index].Right);
				NativeRects[Index].bottom = static_cast<LONG>(Command.Rects[Index].Bottom);
			}
			Context->RSSetScissorRects(Command.Count, NativeRects);
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_BLEND_FACTOR:
		{
			const FRHID3D11SetBlendFactorCommand& Command = *reinterpret_cast<const FRHID3D11SetBlendFactorCommand*>(InPayload);
			CurrentBlendFactor = Command.BlendFactor;
			Context->OMSetBlendState(CurrentBlendState, &(CurrentBlendFactor.x), CurrentSampleMask);
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_STENCIL_REF:
		{
			const FRHID3D11SetStencilRefCommand& Command = *reinterpret_cast<const FRHID3D11SetStencilRefCommand*>(InPayload);
			CurrentStencilRef = Command.StencilRef;
			Context->OMSetDepthStencilState(CurrentDepthStencilState, CurrentStencilRef);
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_VERTEX_BUFFERS:
		{
			const FRHID3D11SetVertexBuffersCommand& Command = *reinterpret_cast<const FRHID3D11SetVertexBuffersCommand*>(InPayload);
			ID3D11Buffer* NativeBuffers[RHI_MAX_VERTEX_BUFFERS] = { nullptr };
			for (UINT32 Index = 0u; Index < Command.Count; Index++)
			{
				NativeBuffers[Index] = ExtractD3D11Buffer(Command.Buffers[Index]);
			}
			Context->IASetVertexBuffers(Command.StartSlot, Command.Count, NativeBuffers, Command.Strides, Command.Offsets);
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_INDEX_BUFFER:
		{
			const FRHID3D11SetIndexBufferCommand& Command = *reinterpret_cast<const FRHID3D11SetIndexBufferCommand*>(InPayload);
			Context->IASetIndexBuffer(ExtractD3D11Buffer(Command.Buffer), TranslateIndexFormat(Command.Format), Command.Offset);
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_GRAPHICS_ROOT_CONSTANT_BUFFER:
		{
			const FRHID3D11SetRootConstantBufferCommand& Command = *reinterpret_cast<const FRHID3D11SetRootConstantBufferCommand*>(InPayload);
			ID3D11Buffer* NativeBuffer = ExtractD3D11Buffer(Command.Buffer);
			Context->VSSetConstantBuffers(Command.Slot, 1u, &NativeBuffer);
			Context->PSSetConstantBuffers(Command.Slot, 1u, &NativeBuffer);
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_COMPUTE_ROOT_CONSTANT_BUFFER:
		{
			const FRHID3D11SetRootConstantBufferCommand& Command = *reinterpret_cast<const FRHID3D11SetRootConstantBufferCommand*>(InPayload);
			ID3D11Buffer* NativeBuffer = ExtractD3D11Buffer(Command.Buffer);
			Context->CSSetConstantBuffers(Command.Slot, 1u, &NativeBuffer);
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_SRV_TEXTURE:
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_SRV_BUFFER:
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_CLEAR_SRV:
		{
			const FRHID3D11SetShaderResourceCommand& Command = *reinterpret_cast<const FRHID3D11SetShaderResourceCommand*>(InPayload);
			ID3D11ShaderResourceView* NativeSRV = nullptr;
			if (InType == static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_SRV_TEXTURE))
			{
				NativeSRV = ExtractD3D11SRV(Command.Texture);
			}
			else if (InType == static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_SRV_BUFFER))
			{
				NativeSRV = ExtractD3D11SRV(Command.Buffer);
			}
			switch (Command.Stage)
			{
				case ERHIShaderStage::RHI_SHADER_STAGE_VERTEX:	Context->VSSetShaderResources(Command.Slot, 1u, &NativeSRV); break;
				case ERHIShaderStage::RHI_SHADER_STAGE_PIXEL:	Context->PSSetShaderResources(Command.Slot, 1u, &NativeSRV); break;
				case ERHIShaderStage::RHI_SHADER_STAGE_COMPUTE:	Context->CSSetShaderResources(Command.Slot, 1u, &NativeSRV); break;
				default:										break;
			}
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_UAV_TEXTURE:
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_UAV_BUFFER:
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_UAV_VIEW:
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_CLEAR_UAV:
		{
			const FRHID3D11SetUnorderedAccessCommand& Command = *reinterpret_cast<const FRHID3D11SetUnorderedAccessCommand*>(InPayload);
			if (Command.Stage != ERHIShaderStage::RHI_SHADER_STAGE_COMPUTE)
			{
				break;
			}
			ID3D11UnorderedAccessView* NativeUAV = nullptr;
			IRRHIResource* BoundResource = nullptr;
			if (InType == static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_UAV_TEXTURE))
			{
				NativeUAV = ExtractD3D11UAV(Command.Texture);
				BoundResource = Command.Texture;
				if (!NativeUAV)
				{
					PE_LOG_ERROR(EString(PE_TEXT("[D3D11] A texture bound as a UAV at slot ")) + ToString(Command.Slot)
						+ EString(PE_TEXT(" has no unordered access view: the shader's writes through it go nowhere.")));
					PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11: a texture bound as a UAV has no unordered access view.")));
					break;
				}
			}
			else if (InType == static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_UAV_BUFFER))
			{
				NativeUAV = ExtractD3D11UAV(Command.Buffer);
				BoundResource = Command.Buffer;
				if (!NativeUAV)
				{
					PE_LOG_ERROR(EString(PE_TEXT("[D3D11] A buffer bound as a UAV at slot ")) + ToString(Command.Slot)
						+ EString(PE_TEXT(" has no unordered access view: the shader's writes through it go nowhere.")));
					PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11: a buffer bound as a UAV has no unordered access view.")));
					break;
				}
			}
			else if (InType == static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_UAV_VIEW))
			{
				if (!Command.View)
				{
					break;
				}
				RD3D11TextureUAVView* View = static_cast<RD3D11TextureUAVView*>(Command.View);
				NativeUAV = View->UAV.Get();
				BoundResource = View->GetTexture();
				if (!NativeUAV)
				{
					PE_LOG_ERROR(EString(PE_TEXT("[D3D11] A texture subresource bound as a UAV at slot ")) + ToString(Command.Slot)
						+ EString(PE_TEXT(" has no unordered access view: the shader's writes through it go nowhere.")));
					PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11: a texture subresource bound as a UAV has no unordered access view.")));
					break;
				}
			}
			UINT InitialCount = 0u;
			Context->CSSetUnorderedAccessViews(Command.Slot, 1u, &NativeUAV, &InitialCount);
			BoundComputeUAVs[Command.Slot] = BoundResource;
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_SET_SAMPLER:
		{
			const FRHID3D11SetSamplerCommand& Command = *reinterpret_cast<const FRHID3D11SetSamplerCommand*>(InPayload);
			ID3D11SamplerState* NativeSampler = ExtractD3D11Sampler(Command.Sampler);
			switch (Command.Stage)
			{
				case ERHIShaderStage::RHI_SHADER_STAGE_VERTEX:	Context->VSSetSamplers(Command.Slot, 1u, &NativeSampler); break;
				case ERHIShaderStage::RHI_SHADER_STAGE_PIXEL:	Context->PSSetSamplers(Command.Slot, 1u, &NativeSampler); break;
				case ERHIShaderStage::RHI_SHADER_STAGE_COMPUTE:	Context->CSSetSamplers(Command.Slot, 1u, &NativeSampler); break;
				default:										break;
			}
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_BEGIN_RENDER_PASS:
		{
			ExecuteBeginRenderPass(InPayload);
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_RESOURCE_STATE:
		{
			ExecuteResourceState(InPayload);
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_CLEAR_RENDER_TARGET:
		{
			const FRHID3D11ClearRenderTargetCommand& Command = *reinterpret_cast<const FRHID3D11ClearRenderTargetCommand*>(InPayload);
			if (ID3D11RenderTargetView* RawRTV = ExtractD3D11RTV(Command.Target))
			{
				Context->ClearRenderTargetView(RawRTV, &(Command.Color.x));
			}
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_CLEAR_DEPTH_STENCIL:
		{
			const FRHID3D11ClearDepthStencilCommand& Command = *reinterpret_cast<const FRHID3D11ClearDepthStencilCommand*>(InPayload);
			if (ID3D11DepthStencilView* RawDSV = ExtractD3D11DSV(Command.Target))
			{
				UINT32 NativeFlags = 0u;
				if ((Command.ClearFlags & RClearDepthStencilFlagType::CLEAR_DEPTH) != 0u)
				{
					NativeFlags |= D3D11_CLEAR_DEPTH;
				}
				if ((Command.ClearFlags & RClearDepthStencilFlagType::CLEAR_STENCIL) != 0u)
				{
					NativeFlags |= D3D11_CLEAR_STENCIL;
				}
				if (NativeFlags == 0u)
				{
					NativeFlags = D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL;
				}
				Context->ClearDepthStencilView(RawDSV, NativeFlags, Command.Depth, Command.Stencil);
			}
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_CLEAR_UAV_FLOAT:
		{
			const FRHID3D11ClearUnorderedAccessFloatCommand& Command = *reinterpret_cast<const FRHID3D11ClearUnorderedAccessFloatCommand*>(InPayload);
			if (ID3D11UnorderedAccessView* RawUAV = ExtractD3D11UAV(Command.Target))
			{
				Context->ClearUnorderedAccessViewFloat(RawUAV, &(Command.Value.x));
			}
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_CLEAR_UAV_UINT:
		{
			const FRHID3D11ClearUnorderedAccessUintCommand& Command = *reinterpret_cast<const FRHID3D11ClearUnorderedAccessUintCommand*>(InPayload);
			if (ID3D11UnorderedAccessView* RawUAV = ExtractD3D11UAV(Command.Target))
			{
				const UINT NativeValues[4] = { static_cast<UINT>(Command.Value.x), static_cast<UINT>(Command.Value.y)
					, static_cast<UINT>(Command.Value.z), static_cast<UINT>(Command.Value.w) };
				Context->ClearUnorderedAccessViewUint(RawUAV, NativeValues);
			}
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_COPY_RESOURCE:
		{
			const FRHID3D11CopyResourceCommand& Command = *reinterpret_cast<const FRHID3D11CopyResourceCommand*>(InPayload);
			ID3D11Resource* RawDest = ExtractD3D11Resource(Command.Dest);
			ID3D11Resource* RawSource = ExtractD3D11Resource(Command.Source);
			if (RawDest && RawSource)
			{
				Context->CopyResource(RawDest, RawSource);
			}
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_COPY_BUFFER_REGION:
		{
			const FRHID3D11CopyBufferRegionCommand& Command = *reinterpret_cast<const FRHID3D11CopyBufferRegionCommand*>(InPayload);
			ID3D11Buffer* RawDest = ExtractD3D11Buffer(Command.Dest);
			ID3D11Buffer* RawSource = ExtractD3D11Buffer(Command.Source);
			if (RawDest && RawSource)
			{
				D3D11_BOX SourceBox;
				SourceBox.left   = static_cast<UINT>(Command.SourceOffset);
				SourceBox.top    = 0u;
				SourceBox.front  = 0u;
				SourceBox.right  = static_cast<UINT>(Command.SourceOffset + Command.Size);
				SourceBox.bottom = 1u;
				SourceBox.back   = 1u;
				Context->CopySubresourceRegion(RawDest, 0u, static_cast<UINT>(Command.DestOffset), 0u, 0u, RawSource, 0u, &SourceBox);
			}
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_DRAW:
		{
			const FRHID3D11DrawCommand& Command = *reinterpret_cast<const FRHID3D11DrawCommand*>(InPayload);
			if (Command.InstanceCount <= 1u && Command.StartInstance == 0u)
			{
				Context->Draw(Command.VertexCount, Command.StartVertex);
			}
			else
			{
				Context->DrawInstanced(Command.VertexCount, Command.InstanceCount, Command.StartVertex, Command.StartInstance);
			}
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_DRAW_INDEXED:
		{
			const FRHID3D11DrawIndexedCommand& Command = *reinterpret_cast<const FRHID3D11DrawIndexedCommand*>(InPayload);
			if (Command.InstanceCount <= 1u && Command.StartInstance == 0u)
			{
				Context->DrawIndexed(Command.IndexCount, Command.StartIndex, Command.BaseVertex);
			}
			else
			{
				Context->DrawIndexedInstanced(Command.IndexCount, Command.InstanceCount, Command.StartIndex, Command.BaseVertex, Command.StartInstance);
			}
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_DISPATCH:
		{
			const FRHID3D11DispatchCommand& Command = *reinterpret_cast<const FRHID3D11DispatchCommand*>(InPayload);
			Context->Dispatch(Command.ThreadGroupCountX, Command.ThreadGroupCountY, Command.ThreadGroupCountZ);
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_DISPATCH_INDIRECT:
		{
			const FRHID3D11DispatchIndirectCommand& Command = *reinterpret_cast<const FRHID3D11DispatchIndirectCommand*>(InPayload);
			if (ID3D11Buffer* NativeBuffer = ExtractD3D11Buffer(Command.ArgBuffer))
			{
				Context->DispatchIndirect(NativeBuffer, static_cast<UINT>(Command.ArgOffset));
			}
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_BEGIN_EVENT:
		{
			ExecuteBeginEvent(InPayload, InStream);
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_END_EVENT:
		{
			if (Annotation)
			{
				Annotation->EndEvent();
			}
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_WRITE_TIMESTAMP:
		{
			const FRHID3D11WriteTimestampCommand& Command = *reinterpret_cast<const FRHID3D11WriteTimestampCommand*>(InPayload);
			RRHITimestampHeapD3D11* Heap = static_cast<RRHITimestampHeapD3D11*>(Command.Heap);
			if ((Heap) && (Command.Slot < Heap->Capacity) && (Heap->TimestampQueries))
			{
				if (ID3D11Query* Query = Heap->TimestampQueries[Command.Slot])
				{
					Context->End(Query);
				}
			}
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_UPDATE_BUFFER:
		{
			ExecuteUpdateBuffer(InPayload);
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_UPDATE_TEXTURE:
		{
			ExecuteUpdateTexture(InPayload);
			break;
		}
		case ERHID3D11CommandType::RHI_D3D11_COMMAND_UPDATE_TEXTURE_REGION:
		{
			ExecuteUpdateTextureRegion(InPayload);
			break;
		}
		default:
		{
			PE_CHECK((ENGINE_RENDER_CORE_ERROR),
				(PE_TEXT("D3D11: a command stream carries an unknown packet type.")),
				(FALSE));
			break;
		}
		}
	}

	void RCommandExecutorD3D11::ExecutePipelineState(const UINT8* InPayload) noexcept
	{
		const FRHID3D11SetPipelineStateCommand& Command = *reinterpret_cast<const FRHID3D11SetPipelineStateCommand*>(InPayload);
		if (!Command.PipelineState)
		{
			return;
		}
		RPipelineStateD3D11* PipelineState = static_cast<RPipelineStateD3D11*>(Command.PipelineState);

		if (PipelineState->bIsCompute)
		{
			Context->CSSetShader(PipelineState->ComputeShader.Get(), nullptr, 0u);
			return;
		}

		// Skip VS / PS / InputLayout when not specified so the pipeline state can act as an
		// "environment PSO" (raster + blend + depth only); the caller is then free to bind its
		// own shader/layout pair without being clobbered.
		if (PipelineState->VertexShader)
		{
			Context->VSSetShader(PipelineState->VertexShader.Get(), nullptr, 0u);
		}
		if ((PipelineState->StageMask & (1u << 1u)) == 0u)
		{
			// The state explicitly has no pixel stage (a depth only shadow pass): unbind the
			// pixel shader the previous draw left bound.
			Context->PSSetShader(nullptr, nullptr, 0u);
		}
		else if (PipelineState->PixelShader)
		{
			Context->PSSetShader(PipelineState->PixelShader.Get(), nullptr, 0u);
		}
		if (PipelineState->InputLayout)
		{
			Context->IASetInputLayout(PipelineState->InputLayout.Get());
		}
		Context->IASetPrimitiveTopology(TranslateTopology(PipelineState->PrimitiveTopology));
		Context->RSSetState(PipelineState->RasterizerState.Get());

		CurrentBlendState = PipelineState->BlendState.Get();
		CurrentDepthStencilState = PipelineState->DepthStencilState.Get();
		CurrentBlendFactor = PipelineState->DefaultBlendFactor;
		CurrentSampleMask = PipelineState->SampleMask;
		CurrentStencilRef = PipelineState->DefaultStencilRef;

		Context->OMSetBlendState(CurrentBlendState, &(CurrentBlendFactor.x), CurrentSampleMask);
		Context->OMSetDepthStencilState(CurrentDepthStencilState, CurrentStencilRef);
	}

	void RCommandExecutorD3D11::ExecuteBeginRenderPass(const UINT8* InPayload) noexcept
	{
		const FRHID3D11BeginRenderPassCommand& Command = *reinterpret_cast<const FRHID3D11BeginRenderPassCommand*>(InPayload);
		const RRHIRenderPassDesc& Desc = Command.Desc;

		ID3D11RenderTargetView* RawRTVs[RHI_MAX_RENDER_TARGETS] = { nullptr };
		const UINT32 RenderTargetCount = (Desc.RenderTargetCount < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT)
			? Desc.RenderTargetCount : static_cast<UINT32>(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT);
		for (UINT32 Index = 0u; Index < RenderTargetCount; Index++)
		{
			RawRTVs[Index] = ExtractD3D11RTV(Desc.RenderTargets[Index].Target);
		}
		ID3D11DepthStencilView* RawDSV = ExtractD3D11DSV(Desc.DepthStencil.Target);
		Context->OMSetRenderTargets(RenderTargetCount, RawRTVs, RawDSV);

		for (UINT32 Index = 0u; Index < RenderTargetCount; Index++)
		{
			if (Desc.RenderTargets[Index].LoadOp == ERHILoadOp::RHI_LOAD_OP_CLEAR && RawRTVs[Index])
			{
				Context->ClearRenderTargetView(RawRTVs[Index], &(Desc.RenderTargets[Index].ClearColor.x));
			}
		}
		if (RawDSV)
		{
			UINT32 ClearFlags = 0u;
			if (Desc.DepthStencil.DepthLoadOp == ERHILoadOp::RHI_LOAD_OP_CLEAR)
			{
				ClearFlags |= D3D11_CLEAR_DEPTH;
			}
			if (Desc.DepthStencil.StencilLoadOp == ERHILoadOp::RHI_LOAD_OP_CLEAR)
			{
				ClearFlags |= D3D11_CLEAR_STENCIL;
			}
			if (ClearFlags != 0u)
			{
				Context->ClearDepthStencilView(RawDSV, ClearFlags, Desc.DepthStencil.ClearDepth, Desc.DepthStencil.ClearStencil);
			}
		}
	}

	void RCommandExecutorD3D11::ExecuteBeginEvent(const UINT8* InPayload, const RRHICommandStream& InStream) noexcept
	{
		if (!Annotation)
		{
			return;
		}
		const FRHID3D11BeginEventCommand& Command = *reinterpret_cast<const FRHID3D11BeginEventCommand*>(InPayload);
		const CHAR* NamePtr = nullptr;
		if ((Command.NameLength > 0u) && (Command.NameOffset < InStream.GetBlobSize()) && InStream.GetBlobData())
		{
			NamePtr = reinterpret_cast<const CHAR*>(InStream.GetBlobData() + Command.NameOffset);
		}

		WCHAR WideName[256] = {};
		int Written = 0;
		if (NamePtr)
		{
			Written = MultiByteToWideChar(CP_UTF8, 0u, NamePtr, static_cast<int>(Command.NameLength), WideName, 255);
		}
		if (Written < 0)
		{
			Written = 0;
		}
		WideName[Written] = 0;
		Annotation->BeginEvent(WideName);
	}

	void RCommandExecutorD3D11::ExecuteResourceState(const UINT8* InPayload) noexcept
	{
		const FRHID3D11ResourceStateCommand& Command = *reinterpret_cast<const FRHID3D11ResourceStateCommand*>(InPayload);
		if (!Command.Resource)
		{
			return;
		}
		// D3D11 tracks hazards for the caller, but not this one: it never lets a resource be
		// bound for write and for read at the same time, and the binding that loses is the
		// read one. A state naming anything but unordered access is the transition out of
		// that write binding, so the binding is released here, before whatever reads the
		// resource is replayed.
		if (Command.State == ERHIResourceState::RHI_RESOURCE_STATE_UNORDERED_ACCESS)
		{
			return;
		}
		for (UINT32 Slot = 0u; Slot < D3D11_PS_CS_UAV_REGISTER_COUNT; Slot++)
		{
			if (BoundComputeUAVs[Slot] != Command.Resource)
			{
				continue;
			}
			BoundComputeUAVs[Slot] = nullptr;
			ID3D11UnorderedAccessView* NullUAV = nullptr;
			Context->CSSetUnorderedAccessViews(Slot, 1u, &NullUAV, nullptr);
		}
	}

	void RCommandExecutorD3D11::ExecuteUpdateBuffer(const UINT8* InPayload) noexcept
	{
		const FRHID3D11UpdateBufferCommand& Command = *reinterpret_cast<const FRHID3D11UpdateBufferCommand*>(InPayload);
		if ((!Command.Dest) || (!StagingData))
		{
			return;
		}
		ID3D11Buffer* NativeBuffer = ExtractD3D11Buffer(Command.Dest);
		if (!NativeBuffer)
		{
			return;
		}
		const void* SourceData = StagingData + Command.StagingOffset;
		if (Command.bFullBuffer != FALSE)
		{
			// D3D11 forbids a non-null pDstBox for shader-constant buffers, so a full write
			// goes through the null-box form.
			Context->UpdateSubresource(NativeBuffer, 0u, nullptr, SourceData, 0u, 0u);
			return;
		}
		D3D11_BOX Box;
		Box.left   = static_cast<UINT>(Command.DestOffset);
		Box.top    = 0u;
		Box.front  = 0u;
		Box.right  = static_cast<UINT>(Command.DestOffset + Command.Size);
		Box.bottom = 1u;
		Box.back   = 1u;
		Context->UpdateSubresource(NativeBuffer, 0u, &Box, SourceData, 0u, 0u);
	}

	void RCommandExecutorD3D11::ExecuteUpdateTexture(const UINT8* InPayload) noexcept
	{
		const FRHID3D11UpdateTextureCommand& Command = *reinterpret_cast<const FRHID3D11UpdateTextureCommand*>(InPayload);
		if ((!Command.Dest) || (!StagingData))
		{
			return;
		}
		ID3D11Resource* NativeResource = static_cast<IRD3D11Texture*>(Command.Dest)->GetD3D11Resource();
		if (!NativeResource)
		{
			return;
		}
		Context->UpdateSubresource(NativeResource, Command.Subresource, nullptr,
			StagingData + Command.StagingOffset, Command.RowPitch, Command.SlicePitch);
	}

	void RCommandExecutorD3D11::ExecuteUpdateTextureRegion(const UINT8* InPayload) noexcept
	{
		const FRHID3D11UpdateTextureRegionCommand& Command = *reinterpret_cast<const FRHID3D11UpdateTextureRegionCommand*>(InPayload);
		if ((!Command.Dest) || (!StagingData))
		{
			return;
		}
		ID3D11Resource* NativeResource = static_cast<IRD3D11Texture*>(Command.Dest)->GetD3D11Resource();
		if (!NativeResource)
		{
			return;
		}
		Context->UpdateSubresource(NativeResource, Command.Subresource, &Command.Box,
			StagingData + Command.StagingOffset, Command.RowPitch, Command.SlicePitch);
	}

}	// namespace PigeonEngine
