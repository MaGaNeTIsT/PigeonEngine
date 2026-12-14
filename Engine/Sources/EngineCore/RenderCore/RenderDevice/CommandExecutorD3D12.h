#pragma once

#include <CoreMinimal.h>
#include <d3d12.h>

namespace PigeonEngine
{

	class RRHICommandStream;

	// Totals behind ENGINE_RHI_EXECUTOR_STATS. ExecuteTicks covers the real replay,
	// WalkTicks the parse-only pass over the same streams; the difference is the
	// dispatch share the switch-implemented executor pays.
	struct FRHIExecutorStats
	{
		UINT64	ExecuteTicks	= 0ull;
		UINT64	WalkTicks		= 0ull;
		UINT64	CommandNum		= 0ull;
		UINT64	DrawNum			= 0ull;
	};
	void GetRHIExecutorStats(FRHIExecutorStats& OutStats) noexcept;
	void ResetRHIExecutorStats() noexcept;

	/*
	* Replays a command stream into a native D3D12 command list.
	*
	* One executor replays one stream at a time and holds no state of its own: everything a
	* command needs was decided when the stream was recorded. The native list it replays into
	* belongs to the device's (frame slot, recorder) table and is reset there, so a replay
	* neither creates nor allocates a list.
	*/
	class RCommandExecutorD3D12 final
	{
	public:
		RCommandExecutorD3D12() noexcept = default;
		~RCommandExecutorD3D12() noexcept = default;

		RCommandExecutorD3D12(const RCommandExecutorD3D12&) = delete;
		RCommandExecutorD3D12& operator=(const RCommandExecutorD3D12&) = delete;

		// Binds the native list this replay writes into and the global descriptor heaps it
		// binds its tables against. Called once per stream, before Execute.
		void Begin(ID3D12GraphicsCommandList* InCommandList, ID3D12DescriptorHeap* InCBVSRVUAVHeap, ID3D12DescriptorHeap* InSamplerHeap) noexcept;

		// Walks the stream and issues the native call each packet describes.
		void Execute(const RRHICommandStream& InStream) noexcept;

		// Closes the native list so it can be submitted.
		void End() noexcept;

	public:
		PE_NODISCARD ID3D12GraphicsCommandList* GetNativeCommandList() const noexcept { return CommandList; }

	private:
		void ExecuteCommand(const UINT16 InType, const UINT8* InPayload, const RRHICommandStream& InStream) noexcept;
		void ExecuteBeginRenderPass(const UINT8* InPayload) noexcept;
		void ExecuteBeginEvent(const UINT8* InPayload, const RRHICommandStream& InStream) noexcept;
		void ExecuteWriteTimestamp(const UINT8* InPayload) noexcept;
		void ExecuteResolveTimestamps(const UINT8* InPayload) noexcept;

	private:
		ID3D12GraphicsCommandList* CommandList = nullptr;
	};

}	// namespace PigeonEngine
