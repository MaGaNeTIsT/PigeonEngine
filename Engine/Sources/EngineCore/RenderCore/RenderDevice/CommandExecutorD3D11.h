#pragma once

#include <CoreMinimal.h>
#include <d3d11.h>
#include <d3d11_1.h>

namespace PigeonEngine
{

	class RRHICommandStream;
	class IRRHIResource;

	/*
	* Replays a command stream against the device's single immediate context.
	*
	* One executor lives on the device for the whole session: the fixed-function state it
	* tracks mirrors the context, which is global, so it must survive a stream boundary.
	* Every call runs on the RHI thread.
	*/
	class RCommandExecutorD3D11 final
	{
	public:
		RCommandExecutorD3D11() noexcept = default;
		~RCommandExecutorD3D11() noexcept = default;

		RCommandExecutorD3D11(const RCommandExecutorD3D11&) = delete;
		RCommandExecutorD3D11& operator=(const RCommandExecutorD3D11&) = delete;

		void Begin(ID3D11Device* InDevice) noexcept;

		// The frame's staging bytes: upload packets index into them. Set once per frame,
		// before the upload stream is replayed.
		void SetStaging(const UINT8* InStagingData) noexcept { StagingData = InStagingData; }

		// Resets the per-recording fixed-function tracking, matching the acquire of a fresh
		// list. The UAV mirror is left alone: it mirrors the context, not the recording.
		void BeginStream() noexcept;
		void Execute(const RRHICommandStream& InStream) noexcept;
		void EndStream() noexcept;

	public:
		PE_NODISCARD ID3D11DeviceContext* GetContext() const noexcept { return Context; }

	private:
		void ExecuteCommand(UINT16 InType, const UINT8* InPayload, const RRHICommandStream& InStream) noexcept;
		void ExecutePipelineState(const UINT8* InPayload) noexcept;
		void ExecuteBeginRenderPass(const UINT8* InPayload) noexcept;
		void ExecuteBeginEvent(const UINT8* InPayload, const RRHICommandStream& InStream) noexcept;
		void ExecuteResourceState(const UINT8* InPayload) noexcept;
		void ExecuteUpdateBuffer(const UINT8* InPayload) noexcept;
		void ExecuteUpdateTexture(const UINT8* InPayload) noexcept;
		void ExecuteUpdateTextureRegion(const UINT8* InPayload) noexcept;

	private:
		ID3D11DeviceContext*								Context = nullptr;
		Microsoft::WRL::ComPtr<ID3DUserDefinedAnnotation>	Annotation;
		const UINT8*										StagingData = nullptr;

		// Per-recording fixed-function tracking. SetBlendFactor / SetStencilRef redrive these
		// without a new pipeline state.
		ID3D11BlendState*			CurrentBlendState = nullptr;
		ID3D11DepthStencilState*	CurrentDepthStencilState = nullptr;
		Color4						CurrentBlendFactor;
		UINT32						CurrentSampleMask = 0xffffffffu;
		UINT32						CurrentStencilRef = 0u;

		// The compute unordered access view each slot currently holds, as this executor bound
		// it. A resource bound for write may not be read while that binding stands, so the
		// state change that takes it out of the unordered access state releases the binding.
		// This mirrors the context, so it survives a stream boundary.
		IRRHIResource*				BoundComputeUAVs[D3D11_PS_CS_UAV_REGISTER_COUNT] = {};
	};

}	// namespace PigeonEngine
