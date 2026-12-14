#include "CommandExecutorD3D12.h"
#include "CommandPacketsD3D12.h"
#include <RHI/RHICommandStream.h>
#include <Config/EngineConfig.h>
#include <MultiThread/Atomic.h>
#include <chrono>

namespace PigeonEngine
{

#if !(ENGINE_SHIPPING_MODE)
	static TAtomic<UINT64> GExecutorExecuteTicks{ 0ull };
	static TAtomic<UINT64> GExecutorWalkTicks{ 0ull };
	static TAtomic<UINT64> GExecutorCommandNum{ 0ull };
	static TAtomic<UINT64> GExecutorDrawNum{ 0ull };
#endif

	void GetRHIExecutorStats(FRHIExecutorStats& OutStats) noexcept
	{
#if !(ENGINE_SHIPPING_MODE)
		OutStats.ExecuteTicks	= GExecutorExecuteTicks.Load();
		OutStats.WalkTicks		= GExecutorWalkTicks.Load();
		OutStats.CommandNum		= GExecutorCommandNum.Load();
		OutStats.DrawNum		= GExecutorDrawNum.Load();
#else
		OutStats = FRHIExecutorStats();
#endif
	}

	void ResetRHIExecutorStats() noexcept
	{
#if !(ENGINE_SHIPPING_MODE)
		GExecutorExecuteTicks.Store(0ull);
		GExecutorWalkTicks.Store(0ull);
		GExecutorCommandNum.Store(0ull);
		GExecutorDrawNum.Store(0ull);
#endif
	}

	void RCommandExecutorD3D12::Begin(ID3D12GraphicsCommandList* InCommandList, ID3D12DescriptorHeap* InCBVSRVUAVHeap, ID3D12DescriptorHeap* InSamplerHeap) noexcept
	{
		CommandList = InCommandList;
		if (!CommandList)
		{
			return;
		}

		ID3D12DescriptorHeap* Heaps[2] = {};
		UINT32 HeapCount = 0u;
		if (InCBVSRVUAVHeap)
		{
			Heaps[HeapCount++] = InCBVSRVUAVHeap;
		}
		if (InSamplerHeap)
		{
			Heaps[HeapCount++] = InSamplerHeap;
		}
		if (HeapCount > 0u)
		{
			CommandList->SetDescriptorHeaps(HeapCount, Heaps);
		}
	}

	void RCommandExecutorD3D12::Execute(const RRHICommandStream& InStream) noexcept
	{
		if (!CommandList)
		{
			return;
		}

		const UINT8* Data = InStream.GetData();
		const UINT32 Size = InStream.GetSize();
		UINT32 Offset = 0u;

#if !(ENGINE_SHIPPING_MODE)
		if constexpr (EEngineSettings::ENGINE_RHI_EXECUTOR_STATS)
		{
			// Parse-only pass over the same bytes: the time it takes is the floor a typed
			// packet path could reach, because it does the walk and no dispatch.
			const std::chrono::steady_clock::time_point WalkStart = std::chrono::steady_clock::now();
			UINT32 WalkOffset = 0u;
			UINT64 WalkCommandNum = 0ull;
			while (WalkOffset < Size)
			{
				const FRHICommandHeader* WalkHeader = reinterpret_cast<const FRHICommandHeader*>(Data + WalkOffset);
				if ((WalkHeader->Size < RHI_COMMAND_HEADER_SIZE) || ((WalkOffset + WalkHeader->Size) > Size))
				{
					break;
				}
				WalkCommandNum += 1ull;
				WalkOffset += WalkHeader->Size;
			}
			const std::chrono::steady_clock::time_point WalkEnd = std::chrono::steady_clock::now();
			GExecutorWalkTicks.FetchAdd(static_cast<UINT64>(std::chrono::duration_cast<std::chrono::nanoseconds>(WalkEnd - WalkStart).count()));
			GExecutorCommandNum.FetchAdd(WalkCommandNum);
		}
		std::chrono::steady_clock::time_point ExecuteStart{};
		if constexpr (EEngineSettings::ENGINE_RHI_EXECUTOR_STATS)
		{
			ExecuteStart = std::chrono::steady_clock::now();
		}
		else
		{
			(void)ExecuteStart;
		}
#endif

		while (Offset < Size)
		{
			const FRHICommandHeader* Header = reinterpret_cast<const FRHICommandHeader*>(Data + Offset);
			PE_CHECK((ENGINE_RENDER_CORE_ERROR),
				(PE_TEXT("D3D12: a command stream packet walks past its own end.")),
				((Header->Size >= RHI_COMMAND_HEADER_SIZE) && ((Offset + Header->Size) <= Size)));
			if ((Header->Size < RHI_COMMAND_HEADER_SIZE) || ((Offset + Header->Size) > Size))
			{
				break;
			}
#if !(ENGINE_SHIPPING_MODE)
			if constexpr (EEngineSettings::ENGINE_RHI_EXECUTOR_STATS)
			{
				const ERHID3D12CommandType Type = static_cast<ERHID3D12CommandType>(Header->Type);
				if ((Type == ERHID3D12CommandType::RHI_D3D12_COMMAND_DRAW)
					|| (Type == ERHID3D12CommandType::RHI_D3D12_COMMAND_DRAW_INDEXED))
				{
					GExecutorDrawNum.FetchAdd(1ull);
				}
			}
#endif
			ExecuteCommand(Header->Type, Data + Offset + RHI_COMMAND_HEADER_SIZE, InStream);
			Offset += Header->Size;
		}

#if !(ENGINE_SHIPPING_MODE)
		if constexpr (EEngineSettings::ENGINE_RHI_EXECUTOR_STATS)
		{
			const std::chrono::steady_clock::time_point ExecuteEnd = std::chrono::steady_clock::now();
			GExecutorExecuteTicks.FetchAdd(static_cast<UINT64>(std::chrono::duration_cast<std::chrono::nanoseconds>(ExecuteEnd - ExecuteStart).count()));
		}
#endif
	}

	void RCommandExecutorD3D12::End() noexcept
	{
		if (CommandList)
		{
			CommandList->Close();
		}
		CommandList = nullptr;
	}

	void RCommandExecutorD3D12::ExecuteCommand(const UINT16 InType, const UINT8* InPayload, const RRHICommandStream& InStream) noexcept
	{
		switch (static_cast<ERHID3D12CommandType>(InType))
		{
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_PIPELINE_STATE:
		{
			const FRHID3D12SetPipelineStateCommand& Command = *reinterpret_cast<const FRHID3D12SetPipelineStateCommand*>(InPayload);
			if (Command.bBindRootSignature != FALSE && Command.RootSignature)
			{
				if (Command.bIsCompute != FALSE)
				{
					CommandList->SetComputeRootSignature(Command.RootSignature);
				}
				else
				{
					CommandList->SetGraphicsRootSignature(Command.RootSignature);
				}
			}
			if (Command.PipelineState)
			{
				CommandList->SetPipelineState(Command.PipelineState);
			}
			CommandList->IASetPrimitiveTopology(Command.PrimitiveTopology);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_PRIMITIVE_TOPOLOGY:
		{
			const FRHID3D12SetPrimitiveTopologyCommand& Command = *reinterpret_cast<const FRHID3D12SetPrimitiveTopologyCommand*>(InPayload);
			CommandList->IASetPrimitiveTopology(Command.PrimitiveTopology);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_VIEWPORTS:
		{
			const FRHID3D12SetViewportsCommand& Command = *reinterpret_cast<const FRHID3D12SetViewportsCommand*>(InPayload);
			CommandList->RSSetViewports(Command.Count, Command.Viewports);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_SCISSOR_RECTS:
		{
			const FRHID3D12SetScissorRectsCommand& Command = *reinterpret_cast<const FRHID3D12SetScissorRectsCommand*>(InPayload);
			CommandList->RSSetScissorRects(Command.Count, Command.Rects);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_BLEND_FACTOR:
		{
			const FRHID3D12SetBlendFactorCommand& Command = *reinterpret_cast<const FRHID3D12SetBlendFactorCommand*>(InPayload);
			CommandList->OMSetBlendFactor(Command.Factors);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_STENCIL_REF:
		{
			const FRHID3D12SetStencilRefCommand& Command = *reinterpret_cast<const FRHID3D12SetStencilRefCommand*>(InPayload);
			CommandList->OMSetStencilRef(Command.StencilRef);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_VERTEX_BUFFERS:
		{
			const FRHID3D12SetVertexBuffersCommand& Command = *reinterpret_cast<const FRHID3D12SetVertexBuffersCommand*>(InPayload);
			CommandList->IASetVertexBuffers(Command.StartSlot, Command.Count, Command.Views);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_INDEX_BUFFER:
		{
			const FRHID3D12SetIndexBufferCommand& Command = *reinterpret_cast<const FRHID3D12SetIndexBufferCommand*>(InPayload);
			CommandList->IASetIndexBuffer(&Command.View);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_GRAPHICS_ROOT_CONSTANT_BUFFER:
		{
			const FRHID3D12SetRootConstantBufferCommand& Command = *reinterpret_cast<const FRHID3D12SetRootConstantBufferCommand*>(InPayload);
			CommandList->SetGraphicsRootConstantBufferView(Command.RootIndex, Command.Address);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_GRAPHICS_ROOT_CONSTANTS:
		{
			const FRHID3D12SetRootConstantsCommand& Command = *reinterpret_cast<const FRHID3D12SetRootConstantsCommand*>(InPayload);
			CommandList->SetGraphicsRoot32BitConstants(Command.RootIndex, Command.Num32BitValues, Command.Values, Command.OffsetIn32BitValues);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_COMPUTE_ROOT_CONSTANT_BUFFER:
		{
			const FRHID3D12SetRootConstantBufferCommand& Command = *reinterpret_cast<const FRHID3D12SetRootConstantBufferCommand*>(InPayload);
			CommandList->SetComputeRootConstantBufferView(Command.RootIndex, Command.Address);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_SET_COMPUTE_ROOT_CONSTANTS:
		{
			const FRHID3D12SetRootConstantsCommand& Command = *reinterpret_cast<const FRHID3D12SetRootConstantsCommand*>(InPayload);
			CommandList->SetComputeRoot32BitConstants(Command.RootIndex, Command.Num32BitValues, Command.Values, Command.OffsetIn32BitValues);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_BIND_ROOT_TABLE:
		{
			const FRHID3D12BindRootTableCommand& Command = *reinterpret_cast<const FRHID3D12BindRootTableCommand*>(InPayload);
			if (Command.bIsCompute != FALSE)
			{
				CommandList->SetComputeRootDescriptorTable(Command.RootIndex, Command.Table);
			}
			else
			{
				CommandList->SetGraphicsRootDescriptorTable(Command.RootIndex, Command.Table);
			}
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_BEGIN_RENDER_PASS:
		{
			ExecuteBeginRenderPass(InPayload);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_RESOURCE_BARRIER:
		{
			const FRHID3D12ResourceBarrierCommand& Command = *reinterpret_cast<const FRHID3D12ResourceBarrierCommand*>(InPayload);
			CommandList->ResourceBarrier(1u, &Command.Barrier);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_CLEAR_RENDER_TARGET:
		{
			const FRHID3D12ClearRenderTargetCommand& Command = *reinterpret_cast<const FRHID3D12ClearRenderTargetCommand*>(InPayload);
			CommandList->ClearRenderTargetView(Command.View, Command.Color, 0u, nullptr);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_CLEAR_DEPTH_STENCIL:
		{
			const FRHID3D12ClearDepthStencilCommand& Command = *reinterpret_cast<const FRHID3D12ClearDepthStencilCommand*>(InPayload);
			CommandList->ClearDepthStencilView(Command.View, Command.Flags, Command.Depth, Command.Stencil, 0u, nullptr);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_CLEAR_UNORDERED_ACCESS_FLOAT:
		{
			const FRHID3D12ClearUnorderedAccessFloatCommand& Command = *reinterpret_cast<const FRHID3D12ClearUnorderedAccessFloatCommand*>(InPayload);
			CommandList->ClearUnorderedAccessViewFloat(Command.GPUView, Command.CPUView, Command.Resource, Command.Values, 0u, nullptr);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_CLEAR_UNORDERED_ACCESS_UINT:
		{
			const FRHID3D12ClearUnorderedAccessUintCommand& Command = *reinterpret_cast<const FRHID3D12ClearUnorderedAccessUintCommand*>(InPayload);
			CommandList->ClearUnorderedAccessViewUint(Command.GPUView, Command.CPUView, Command.Resource, Command.Values, 0u, nullptr);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_COPY_RESOURCE:
		{
			const FRHID3D12CopyResourceCommand& Command = *reinterpret_cast<const FRHID3D12CopyResourceCommand*>(InPayload);
			CommandList->CopyResource(Command.Dest, Command.Source);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_COPY_BUFFER_REGION:
		{
			const FRHID3D12CopyBufferRegionCommand& Command = *reinterpret_cast<const FRHID3D12CopyBufferRegionCommand*>(InPayload);
			CommandList->CopyBufferRegion(Command.Dest, Command.DestOffset, Command.Source, Command.SourceOffset, Command.Size);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_COPY_TEXTURE_REGION:
		{
			const FRHID3D12CopyTextureRegionCommand& Command = *reinterpret_cast<const FRHID3D12CopyTextureRegionCommand*>(InPayload);
			CommandList->CopyTextureRegion(&Command.Dest, Command.DestX, Command.DestY, Command.DestZ, &Command.Source,
				(Command.bHasBox != FALSE) ? &Command.Box : nullptr);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_DRAW:
		{
			const FRHID3D12DrawCommand& Command = *reinterpret_cast<const FRHID3D12DrawCommand*>(InPayload);
			CommandList->DrawInstanced(Command.VertexCount, Command.InstanceCount, Command.StartVertex, Command.StartInstance);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_DRAW_INDEXED:
		{
			const FRHID3D12DrawIndexedCommand& Command = *reinterpret_cast<const FRHID3D12DrawIndexedCommand*>(InPayload);
			CommandList->DrawIndexedInstanced(Command.IndexCount, Command.InstanceCount, Command.StartIndex, Command.BaseVertex, Command.StartInstance);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_DISPATCH:
		{
			const FRHID3D12DispatchCommand& Command = *reinterpret_cast<const FRHID3D12DispatchCommand*>(InPayload);
			CommandList->Dispatch(Command.ThreadGroupCountX, Command.ThreadGroupCountY, Command.ThreadGroupCountZ);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_DISPATCH_INDIRECT:
		{
			const FRHID3D12DispatchIndirectCommand& Command = *reinterpret_cast<const FRHID3D12DispatchIndirectCommand*>(InPayload);
			CommandList->ExecuteIndirect(nullptr, 1u, Command.ArgBuffer, Command.ArgOffset, nullptr, 0u);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_BEGIN_EVENT:
		{
			ExecuteBeginEvent(InPayload, InStream);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_END_EVENT:
		{
#if ENGINE_DEBUG_MODE
			CommandList->EndEvent();
#endif
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_WRITE_TIMESTAMP:
		{
			ExecuteWriteTimestamp(InPayload);
			break;
		}
		case ERHID3D12CommandType::RHI_D3D12_COMMAND_RESOLVE_TIMESTAMPS:
		{
			ExecuteResolveTimestamps(InPayload);
			break;
		}
		default:
		{
			PE_CHECK((ENGINE_RENDER_CORE_ERROR),
				(PE_TEXT("D3D12: a command stream carries an unknown packet type.")),
				(FALSE));
			break;
		}
		}
	}

	void RCommandExecutorD3D12::ExecuteBeginRenderPass(const UINT8* InPayload) noexcept
	{
		const FRHID3D12BeginRenderPassCommand& Command = *reinterpret_cast<const FRHID3D12BeginRenderPassCommand*>(InPayload);

		if (Command.BarrierCount > 0u)
		{
			CommandList->ResourceBarrier(Command.BarrierCount, Command.Barriers);
		}

		D3D12_CPU_DESCRIPTOR_HANDLE RTVHandles[D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
		for (UINT32 i = 0u; i < Command.RenderTargetCount && i < D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT; i++)
		{
			RTVHandles[i] = Command.RenderTargets[i].View;
		}
		CommandList->OMSetRenderTargets(Command.RenderTargetCount, RTVHandles, FALSE, (Command.bHasDepth != FALSE) ? &Command.DepthView : nullptr);

		for (UINT32 i = 0u; i < Command.RenderTargetCount && i < D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT; i++)
		{
			if (Command.RenderTargets[i].LoadOp == static_cast<UINT8>(ERHILoadOp::RHI_LOAD_OP_CLEAR))
			{
				FLOAT ClearColor[4] = {
					Command.RenderTargets[i].ClearColor.r,
					Command.RenderTargets[i].ClearColor.g,
					Command.RenderTargets[i].ClearColor.b,
					Command.RenderTargets[i].ClearColor.a };
				CommandList->ClearRenderTargetView(Command.RenderTargets[i].View, ClearColor, 0u, nullptr);
			}
		}

		if ((Command.bHasDepth != FALSE) && (Command.DepthLoadOp == static_cast<UINT8>(ERHILoadOp::RHI_LOAD_OP_CLEAR)))
		{
			D3D12_CLEAR_FLAGS ClearFlags = D3D12_CLEAR_FLAG_DEPTH;
			if (Command.StencilLoadOp == static_cast<UINT8>(ERHILoadOp::RHI_LOAD_OP_CLEAR))
			{
				ClearFlags |= D3D12_CLEAR_FLAG_STENCIL;
			}
			CommandList->ClearDepthStencilView(Command.DepthView, ClearFlags, Command.ClearDepth, Command.ClearStencil, 0u, nullptr);
		}
	}

	void RCommandExecutorD3D12::ExecuteBeginEvent(const UINT8* InPayload, const RRHICommandStream& InStream) noexcept
	{
#if ENGINE_DEBUG_MODE
		const FRHID3D12BeginEventCommand& Command = *reinterpret_cast<const FRHID3D12BeginEventCommand*>(InPayload);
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
		// BeginEvent's Size is the byte length of the wide string, including its terminator.
		const UINT WideBytes = static_cast<UINT>((static_cast<UINT>(Written) + 1u) * sizeof(WCHAR));
		CommandList->BeginEvent(0u, WideName, WideBytes);
#else
		(void)InPayload;
		(void)InStream;
#endif
	}

	void RCommandExecutorD3D12::ExecuteWriteTimestamp(const UINT8* InPayload) noexcept
	{
		const FRHID3D12WriteTimestampCommand& Command = *reinterpret_cast<const FRHID3D12WriteTimestampCommand*>(InPayload);
		if (!Command.QueryHeap)
		{
			return;
		}
		CommandList->EndQuery(Command.QueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, Command.Slot);
	}

	void RCommandExecutorD3D12::ExecuteResolveTimestamps(const UINT8* InPayload) noexcept
	{
		const FRHID3D12ResolveTimestampsCommand& Command = *reinterpret_cast<const FRHID3D12ResolveTimestampsCommand*>(InPayload);
		if ((!Command.QueryHeap) || (!Command.ReadbackBuffer) || (Command.Count == 0u))
		{
			return;
		}
		const UINT64 DstOffsetBytes = static_cast<UINT64>(Command.BeginSlot) * sizeof(UINT64);
		CommandList->ResolveQueryData(
			Command.QueryHeap,
			D3D12_QUERY_TYPE_TIMESTAMP,
			Command.BeginSlot,
			Command.Count,
			Command.ReadbackBuffer,
			DstOffsetBytes);
	}

}	// namespace PigeonEngine
