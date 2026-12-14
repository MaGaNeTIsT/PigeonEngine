#pragma once

#include <CoreMinimal.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_4.h>
#pragma comment (lib, "d3d12.lib")
#pragma comment (lib, "dxgi.lib")
#include <RenderConfig/RenderConfig.h>
#include <RenderCommon.h>
#include <RHI/RFormatTraits.h>
#include <EngineCommon.h>
#include <RHI/IRRHIDevice.h>
#include <RHI/RHICommandStream.h>
#include <RHI/RHIFrame.h>
#include <RHI/RHIThread.h>
#include <MultiThread/Atomic.h>
#include <MultiThread/Mutex.h>
#include <MultiThread/Event.h>
#include <MultiThread/Thread.h>
#include "D3D12Native.h"
#include "CommandListD3D12.h"

namespace PigeonEngine
{

	/*
	* Descriptor lifetime for this back-end.
	*
	* Every descriptor a resource owns is recorded on the resource and handed back through the
	* device. A physical slot is reused only after the frame that could still name it retired,
	* so a stale index never resolves to a different resource.
	*/

	struct FDescriptorSlot
	{
		UINT32	ChunkIndex	= RHI_INVALID_DESCRIPTOR_INDEX;
		UINT32	Offset		= RHI_INVALID_DESCRIPTOR_INDEX;
	};

	struct FDescriptorOwner
	{
		FDescriptorSlot	RTV;
		FDescriptorSlot	DSV;
		// CPU-only staging slots. Their descriptors are copied into the bindless pool or the
		// frame's slot-set arena when a draw binds them, so they never occupy the
		// shader-visible heap for their whole life.
		FDescriptorSlot	SRV;
		FDescriptorSlot	UAV;
		FDescriptorSlot	Sampler;

		PE_NODISCARD BOOL32	IsEmpty() const noexcept
		{
			return (((RTV.ChunkIndex == RHI_INVALID_DESCRIPTOR_INDEX)
				&& (DSV.ChunkIndex == RHI_INVALID_DESCRIPTOR_INDEX)
				&& (SRV.ChunkIndex == RHI_INVALID_DESCRIPTOR_INDEX)
				&& (UAV.ChunkIndex == RHI_INVALID_DESCRIPTOR_INDEX)
				&& (Sampler.ChunkIndex == RHI_INVALID_DESCRIPTOR_INDEX)) ? TRUE : FALSE);
		}
	};

	enum class EDescriptorRetirePoolType : UINT8
	{
		DESCRIPTOR_RETIRE_POOL_RTV					= 0,
		DESCRIPTOR_RETIRE_POOL_DSV					= 1,
		DESCRIPTOR_RETIRE_POOL_PERSISTENT_SRV_UAV	= 2,
		DESCRIPTOR_RETIRE_POOL_PERSISTENT_SAMPLER	= 3,
		DESCRIPTOR_RETIRE_POOL_BINDLESS_SRV			= 4,
		DESCRIPTOR_RETIRE_POOL_BINDLESS_UAV			= 5,
		DESCRIPTOR_RETIRE_POOL_COUNT
	};

	struct FDescriptorRetireEntry
	{
		EDescriptorRetirePoolType	Pool				= EDescriptorRetirePoolType::DESCRIPTOR_RETIRE_POOL_RTV;
		FDescriptorSlot				Slot;
		UINT32						Index				= RHI_INVALID_DESCRIPTOR_INDEX;
		// The entry may be freed once this many packets have executed. A count rather than
		// a slot: engine init uploads run before the first frame, so a slot index cannot
		// tell whether the packet that names the descriptor has been replayed yet.
		UINT64						RetirePacketCount	= 0ull;
	};

	// CPU-only descriptor heap split into fixed-size chunks. RTV, DSV and the persistent
	// staging descriptors are not shader visible, so growing the pool means adding another heap
	// instead of moving slots.
	class FDescriptorChunkPool final
	{
	public:
		BOOL32	Initialize(ID3D12Device* InDevice, D3D12_DESCRIPTOR_HEAP_TYPE InHeapType
			, UINT32 InChunkSize, UINT32 InInitialChunkNum);
		BOOL32	Allocate(FDescriptorSlot& OutSlot);
		void	Free(const FDescriptorSlot& InSlot);
		PE_NODISCARD D3D12_CPU_DESCRIPTOR_HANDLE	Resolve(const FDescriptorSlot& InSlot) const;
		void	Reset();
		PE_NODISCARD UINT32	GetAllocatedNum() const noexcept { return AllocatedNum; }
		PE_NODISCARD UINT32	GetPeakAllocatedNum() const noexcept { return PeakAllocatedNum; }
		PE_NODISCARD UINT32	GetFreeNum() const noexcept { return FreeSlots.Num<UINT32>(); }
		PE_NODISCARD UINT32	GetChunkNum() const noexcept { return Chunks.Num<UINT32>(); }
		PE_NODISCARD UINT32	GetChunkSize() const noexcept { return ChunkSize; }
	private:
		BOOL32	AddChunk();
	private:
		ID3D12Device*										Device = nullptr;
		D3D12_DESCRIPTOR_HEAP_TYPE							HeapType = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
		UINT32												ChunkSize = 0u;
		UINT32												DescriptorSize = 0u;
		TArray<Microsoft::WRL::ComPtr<ID3D12DescriptorHeap>>	Chunks;
		TArray<UINT32>										ChunkCursors;
		TArray<FDescriptorSlot>								FreeSlots;
		UINT32												AllocatedNum = 0u;
		UINT32												PeakAllocatedNum = 0u;
	};

	/*
	* Internal D3D12 resource types.
	*
	* Each implements the corresponding IRD3D12xxx mid-interface so
	* RCommandListD3D12 can retrieve native handles through virtual calls.
	*/

	class RD3D12Buffer final : public IRD3D12Buffer
	{
	public:
		Microsoft::WRL::ComPtr<ID3D12Resource>		Resource;
		D3D12_GPU_VIRTUAL_ADDRESS					GPUVirtualAddress;
		D3D12_CPU_DESCRIPTOR_HANDLE					SRVHandle;
		D3D12_CPU_DESCRIPTOR_HANDLE					UAVHandle;
		UINT64										ByteSize;
		UINT32										StructureByteStride;
		UINT8										BindFlags;
		UINT32										BindlessSRVIndex;
		UINT32										BindlessUAVIndex;
		FDescriptorOwner							DescriptorOwner;

		RD3D12Buffer() noexcept
			: GPUVirtualAddress(0)
			, SRVHandle{ 0 }
			, UAVHandle{ 0 }
			, ByteSize{ 0ull }
			, StructureByteStride{ 0u }
			, BindFlags{ 0u }
			, BindlessSRVIndex{ RHI_INVALID_BINDLESS_INDEX }
			, BindlessUAVIndex{ RHI_INVALID_BINDLESS_INDEX }
		{
		}
		virtual ~RD3D12Buffer() noexcept {}

		// IRRHIBuffer
		virtual UINT64		GetByteSize() const noexcept override { return ByteSize; }
		virtual UINT32		GetStructureByteStride() const noexcept override { return StructureByteStride; }
		virtual UINT8		GetBindFlags() const noexcept override { return BindFlags; }
		virtual UINT32		GetBindlessSRVIndex() const noexcept override { return BindlessSRVIndex; }
		virtual UINT32		GetBindlessUAVIndex() const noexcept override { return BindlessUAVIndex; }

		// IRD3D12Buffer
		virtual ID3D12Resource*					GetD3D12Resource() const noexcept override { return Resource.Get(); }
		virtual D3D12_GPU_VIRTUAL_ADDRESS		GetD3D12GPUVirtualAddress() const noexcept override { return GPUVirtualAddress; }
		virtual D3D12_CPU_DESCRIPTOR_HANDLE		GetD3D12SRVHandle() const noexcept override { return SRVHandle; }
		virtual D3D12_CPU_DESCRIPTOR_HANDLE		GetD3D12UAVHandle() const noexcept override { return UAVHandle; }
	};

	class RD3D12Texture final : public IRD3D12Texture
	{
	public:
		Microsoft::WRL::ComPtr<ID3D12Resource>		Resource;
		D3D12_CPU_DESCRIPTOR_HANDLE					SRVHandle;
		D3D12_CPU_DESCRIPTOR_HANDLE					RTVHandle;
		D3D12_CPU_DESCRIPTOR_HANDLE					DSVHandle;
		D3D12_CPU_DESCRIPTOR_HANDLE					UAVHandle;
		D3D12_RESOURCE_STATES						DefaultState;
		UINT32										Width;
		UINT32										Height;
		UINT32										Depth;
		UINT32										MipLevels;
		UINT32										ArraySize;
		RFormatType									Format;
		// The formats the resource and its views were created with. Format is the content
		// format the desc asked for; this is what the API objects actually carry, which is
		// what the render target / pipeline state comparison reads (GetViewFormat).
		RTextureFormatSet							ViewFormats;
		UINT8										BindFlags;
		UINT32										BindlessSRVIndex;
		UINT32										BindlessUAVIndex;
		FDescriptorOwner							DescriptorOwner;

		RD3D12Texture()
			: SRVHandle{ 0 }
			, RTVHandle{ 0 }
			, DSVHandle{ 0 }
			, UAVHandle{ 0 }
			, DefaultState(D3D12_RESOURCE_STATE_COMMON)
			, Width(0u), Height(0u), Depth(0u)
			, MipLevels(1u), ArraySize(1u)
			, Format(RFormatType::FORMAT_UNKNOWN)
			, BindFlags(0u)
			, BindlessSRVIndex(RHI_INVALID_BINDLESS_INDEX)
			, BindlessUAVIndex(RHI_INVALID_BINDLESS_INDEX)
		{
		}
		virtual ~RD3D12Texture() {}

		// IRRHITexture
		virtual UINT32			GetWidth() const noexcept override { return Width; }
		virtual UINT32			GetHeight() const noexcept override { return Height; }
		virtual UINT32			GetDepth() const noexcept override { return Depth; }
		virtual UINT32			GetMipLevels() const noexcept override { return MipLevels; }
		virtual UINT32			GetArraySize() const noexcept override { return ArraySize; }
		virtual RFormatType		GetFormat() const noexcept override { return Format; }
		virtual UINT8			GetBindFlags() const noexcept override { return BindFlags; }
		virtual UINT32			GetBindlessSRVIndex() const noexcept override { return BindlessSRVIndex; }
		virtual UINT32			GetBindlessUAVIndex() const noexcept override { return BindlessUAVIndex; }
		virtual RFormatType		GetViewFormat(ERHIViewFormatType InView) const noexcept override { return ViewFormats.GetViewFormat(InView); }

		// IRD3D12Texture
		virtual ID3D12Resource*					GetD3D12Resource() const noexcept override { return Resource.Get(); }
		virtual D3D12_CPU_DESCRIPTOR_HANDLE		GetD3D12SRVHandle() const noexcept override { return SRVHandle; }
		virtual D3D12_CPU_DESCRIPTOR_HANDLE		GetD3D12RTVHandle() const noexcept override { return RTVHandle; }
		virtual D3D12_CPU_DESCRIPTOR_HANDLE		GetD3D12DSVHandle() const noexcept override { return DSVHandle; }
		virtual D3D12_CPU_DESCRIPTOR_HANDLE		GetD3D12UAVHandle() const noexcept override { return UAVHandle; }
		virtual D3D12_RESOURCE_STATES			GetD3D12DefaultState() const noexcept override { return DefaultState; }
	};

	// A UAV view of one texture subresource. The descriptor lives in the device's CPU-only
	// persistent staging pool; the command list copies it into the per-set table when the view
	// is bound.
	class RD3D12TextureUAVView final : public IRRHITextureUAVView
	{
	public:
		IRRHITexture*				Texture		= nullptr;
		D3D12_CPU_DESCRIPTOR_HANDLE	Handle		= {};
		FDescriptorOwner			DescriptorOwner;

		RD3D12TextureUAVView() noexcept
			: Handle{ 0 }
		{
		}
		virtual ~RD3D12TextureUAVView() noexcept override
		{
		}

		virtual IRRHITexture* GetTexture() const noexcept override { return Texture; }
	};

	class RD3D12Shader final : public IRD3D12Shader
	{
	public:
		TArray<UINT8, UINT64>		ByteCode;
		ERHIShaderStage				Stage;

		RD3D12Shader()
			: ByteCode{}
			, Stage{ ERHIShaderStage::RHI_SHADER_STAGE_COUNT }
		{
		}
		virtual ~RD3D12Shader()
		{
			ByteCode.Empty();
		}

		// IRRHIShader
		virtual ERHIShaderStage		GetShaderStage() const noexcept override { return Stage; }

		// IRD3D12Shader
		virtual const void*			GetByteCode() const noexcept override { return (ByteCode.GetData()); }
		virtual UINT64				GetByteCodeSize() const noexcept override { return ByteCode.Num<UINT64>(); }
	};

	class RD3D12Sampler final : public IRD3D12Sampler
	{
	public:
		D3D12_CPU_DESCRIPTOR_HANDLE		SamplerHandle;
		FDescriptorOwner				DescriptorOwner;

		RD3D12Sampler() : SamplerHandle{} {}
		virtual ~RD3D12Sampler() {}

		virtual D3D12_CPU_DESCRIPTOR_HANDLE		GetD3D12SamplerHandle() const noexcept override { return SamplerHandle; }
	};

	/*
	* D3D12 root signature. The device owns these (see RDeviceD3D12's signature
	* cache / pool); a PSO created against one keeps its own reference to the native
	* object so its draws stay valid regardless of cache teardown order.
	*
	* LayoutInfo is the binding plan that was generated together with the signature:
	* which root carries which table / constant block. The command list reads it off
	* the bound PSO instead of assuming a fixed set of root indices.
	*/
	class RD3D12RootSignature final : public IRRHIRootSignature
	{
	public:
		Microsoft::WRL::ComPtr<ID3D12RootSignature>		Signature;
		UINT64											LayoutHash;
		RRHIPipelineLayoutInfo							LayoutInfo;

		RD3D12RootSignature() noexcept
			: Signature{}
			, LayoutHash{ 0ull }
			, LayoutInfo{}
		{
		}
		virtual ~RD3D12RootSignature() noexcept {}

		// IRRHIRootSignature
		virtual UINT64	GetLayoutHash() const noexcept override { return LayoutHash; }
		virtual const RRHIPipelineLayoutInfo&	GetLayoutInfo() const noexcept override { return LayoutInfo; }

		ID3D12RootSignature*	GetD3D12RootSignature() const noexcept { return Signature.Get(); }
	};

	class RD3D12PipelineState final : public IRD3D12PipelineState
	{
	public:
		Microsoft::WRL::ComPtr<ID3D12PipelineState>		PipelineState;
		// Native signature the PSO was created with. Held as a reference so a PSO
		// never outlives its signature even if the device's cache is torn down first.
		Microsoft::WRL::ComPtr<ID3D12RootSignature>		RootSignature;
		// Non-owning: points into RDeviceD3D12's signature pool, which the device
		// releases after the PSO cache, so it stays valid for the whole PSO lifetime.
		IRRHIRootSignature*								RHIRootSignature;
		// Binding plan of RootSignature, copied so binding needs no indirection.
		RRHIPipelineLayoutInfo							LayoutInfo;
		D3D12_PRIMITIVE_TOPOLOGY						PrimitiveTopology;
		// The formats the state was created with. D3D12 requires a bound render target's
		// format to equal the pipeline state's, so the command list compares these against
		// what the pass bound instead of leaving the mismatch to the debug layer.
		RFormatType										RenderTargetFormats[RHI_MAX_RENDER_TARGETS];
		UINT32											RenderTargetFormatNum;
		RFormatType										DepthStencilFormat;
		// Key used for PSO cache lookup; rebuilt from RRHIGraphicsPipelineDesc.
		// 0 means the PSO is not cache-keyed (compute PSOs are owned by their creator).
		UINT64											PipelineStateHash;
		// TRUE for PSOs handed out by CreateComputePipelineState. Mirrors
		// RPipelineStateD3D11::bIsCompute so IsCompute() reports the real kind.
		BOOL8											bIsCompute;
		// TRUE once the PSO was handed to DestroyResource. The cache entry is dropped at
		// that moment, so a second destroy of the same pointer (an owner releasing what the
		// cache also holds) is a no-op instead of a second queue entry and a second delete.
		BOOL8											bPendingDelete;

		RD3D12PipelineState()
			: PipelineState{}
			, RootSignature{}
			, RHIRootSignature(nullptr)
			, LayoutInfo{}
			, PrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY::D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST)
			, RenderTargetFormats{}
			, RenderTargetFormatNum(0u)
			, DepthStencilFormat(RFormatType::FORMAT_UNKNOWN)
			, PipelineStateHash(0ull)
			, bIsCompute(FALSE)
			, bPendingDelete(FALSE)
		{
		}
		virtual ~RD3D12PipelineState() {}

		// IRRHIPipelineState
		virtual BOOL8							IsCompute() const noexcept override { return bIsCompute; }
		virtual IRRHIRootSignature*				GetRootSignature() const noexcept override { return RHIRootSignature; }
		virtual const RRHIPipelineLayoutInfo&	GetLayoutInfo() const noexcept override { return LayoutInfo; }
		virtual UINT32							GetRenderTargetFormatNum() const noexcept override { return RenderTargetFormatNum; }
		virtual RFormatType						GetRenderTargetFormat(UINT32 InIndex) const noexcept override
		{
			return (InIndex < RenderTargetFormatNum) ? RenderTargetFormats[InIndex] : RFormatType::FORMAT_UNKNOWN;
		}
		virtual RFormatType						GetDepthStencilFormat() const noexcept override { return DepthStencilFormat; }

		// IRD3D12PipelineState
		virtual ID3D12PipelineState*			GetD3D12PipelineState() const noexcept override { return PipelineState.Get(); }
		virtual ID3D12RootSignature*			GetD3D12RootSignature() const noexcept override { return RootSignature.Get(); }
		virtual D3D12_PRIMITIVE_TOPOLOGY		GetD3D12PrimitiveTopology() const noexcept override { return PrimitiveTopology; }
	};

	// D3D12 timestamp heap (Phase P.d). Lives in the header so RDeviceD3D12
	// (creation / readback resolve / frequency cache) and RCommandListD3D12
	// (per-slot EndQuery + ResolveQueryData emit) both see the layout.
	//
	// Flow:
	//   1) device->CreateTimestampHeap                   creates QueryHeap + readback
	//   2) cmd->WriteTimestamp(heap, slot)               EndQuery into QueryHeap
	//   3) cmd->ResolveTimestampHeap(heap, beg, count)   ResolveQueryData -> Readback
	//   4) (submit + fence-wait for the frame to retire)
	//   5) device->ResolveTimestamps                     Map readback, memcpy ticks out
	struct RRHITimestampHeapD3D12 : public RRHITimestampHeap
	{
		Microsoft::WRL::ComPtr<ID3D12QueryHeap>		QueryHeap;
		Microsoft::WRL::ComPtr<ID3D12Resource>		ReadbackBuffer;
		UINT64										TicksPerSecond		= 0u;		// constant per device, latched at creation
	};

	class RDeviceD3D12;

	/*
	* The window output of this device. The back buffers and the swap chain stay behind the
	* output interface, so recording code names neither.
	*/
	class RD3D12DeviceOutput final : public IRRHIDeviceOutput
	{
	public:
		explicit RD3D12DeviceOutput(RDeviceD3D12* InDevice) noexcept : Device(InDevice) {}
	public:
		virtual IRRHITexture*	GetColorTexture() const noexcept override;
		virtual BOOL32			IsWindowOutput() const noexcept override { return TRUE; }
		virtual void			Present() override;
	private:
		RDeviceD3D12* Device;
	};

	class RDeviceD3D12 : public EManagerBase, public IRRHIDevice, public IRRHIFrameExecutor
	{
	public:
		// EManagerBase
		virtual void				Initialize() override;
		virtual void				ShutDown() override;

		// IRRHIDevice - Lifecycle
		virtual BOOL8				Initialize(const RRHIDeviceInitDesc& InDesc) noexcept override;
		virtual void				Shutdown() noexcept override;
		virtual BOOL8				IsDeviceLost() const noexcept override { return bDeviceLost.Load(); }
#if ENGINE_EDITOR_ONLY
		virtual void				SimulateDeviceLost() noexcept override;
#endif
		virtual void				GetDescriptorStats(RRHIDescriptorStats& OutStats) const noexcept override;
		virtual ERHIBackendType		GetBackendType() const noexcept override { return ERHIBackendType::RHI_BACKEND_D3D12; }
		virtual BOOL8				SupportsRootConstants() const noexcept override { return TRUE; }

		// IRRHIDevice - Frame fencing
		virtual void				AcquireFrameSlot() noexcept override;
		virtual void				BeginFramePacket() noexcept override;
		virtual void				EndFramePacket() noexcept override;
		void				Present(UINT32 InSyncInterval) noexcept;
		virtual BOOL8				ResizeSwapChain(UINT32 InWidth, UINT32 InHeight) noexcept override;
		virtual IRRHISwapChain*		CreateSwapChainForWindow(HWND InWindowHandle, UINT32 InWidth, UINT32 InHeight, RFormatType InFormat) noexcept override;
		virtual void				WaitForGPUIdle() noexcept override;
		virtual UINT64				GetCompletedFenceValue() const noexcept override;

		// IRRHIDevice - Resource creation
		virtual BOOL8				CreateTextureUAVView(IRRHITexture* InTexture, const RRHITextureUAVDesc& InDesc, IRRHITextureUAVView** OutView) noexcept override;
		virtual void				DestroyTextureUAVView(IRRHITextureUAVView* InView) noexcept override;
		virtual BOOL8				CreateBuffer(const RBufferDesc& InDesc, const RRHISubresourceData& InInitialData, IRRHIBuffer** OutBuffer) noexcept override;
		virtual BOOL8				CreateTexture(const RTextureDesc& InDesc, const Color4& InClearColor, const RRHISubresourceData& InInitialSubresources, IRRHITexture** OutTexture) noexcept override;
		virtual BOOL8				CreateShader(const RRHIShaderDesc& InDesc, IRRHIShader** OutShader) noexcept override;
		virtual BOOL8				CreateRootSignature(const RRHIRootSignatureDesc& InDesc, IRRHIRootSignature** OutSignature) noexcept override;
		virtual void				DestroyRootSignature(IRRHIRootSignature* InSignature) noexcept override;
		virtual BOOL8				CreateGraphicsPipelineState(const RRHIGraphicsPipelineDesc& InDesc, IRRHIPipelineState** OutPipelineState) noexcept override;
		virtual BOOL8				CreateComputePipelineState(const RRHIComputePipelineDesc& InDesc, IRRHIPipelineState** OutPipelineState) noexcept override;
		virtual BOOL8				CreateSampler(const RSamplerState& InDesc, IRRHISampler** OutSampler) noexcept override;
		virtual void				DestroyResource(IRRHIResource* InResource) noexcept override;

		// IRRHIDevice - Bindless
		virtual UINT32				RegisterBindlessSRV(IRRHITexture* InTexture) noexcept override;
		virtual UINT32				RegisterBindlessSRV(IRRHIBuffer* InBuffer) noexcept override;
		virtual UINT32				RegisterBindlessUAV(IRRHITexture* InTexture) noexcept override;
		virtual UINT32				RegisterBindlessUAV(IRRHIBuffer* InBuffer) noexcept override;
		virtual void				ReleaseBindlessIndex(UINT32 InIndex) noexcept override;
		virtual IRRHIResource*		GetBindlessResource(UINT32 InIndex) const noexcept override;

		// IRRHIDevice - Upload
		virtual void				BeginDeferredUploads() noexcept override;
		virtual void				FlushDeferredUploads() noexcept override;
		virtual void				UploadBuffer(IRRHIBuffer* InDest, const UINT8* InData, UINT64 InSize, UINT64 InDestOffset = 0) noexcept override;
		virtual void				UploadTexture(IRRHITexture* InDest, const RRHISubresourceData* InSubresources, UINT32 InSubresourceCount, UINT32 InFirstSubresource = 0u) noexcept override;
		virtual BOOL8				UpdateTextureRegion(IRRHITexture* InDest, const RRHITextureRegionUpdate& InRegion) noexcept override;

		// IRRHIDevice - Command lists
		virtual UINT32				GetMaxRecordThreadNum() const noexcept override { return RHI_MAX_RECORD_THREAD_NUM; }
		virtual IRCommandList*		AcquireCommandList(ERHIRecordScopeType InScope, UINT32 InScopeIndex = 0u) noexcept override;
		virtual void				AppendFrameCommandList(IRCommandList* InCommandList) noexcept override;
		virtual void				AppendFrameCommandLists(IRCommandList* const* InCommandLists, UINT32 InCount) noexcept override;

		// IRRHIFrameExecutor - calls arrive on the RHI thread
		virtual void				ExecuteFramePacket(const FRHIFramePacket& InPacket) override;
		virtual void				WaitFrameSlot(UINT32 InSlotIndex) override;
		virtual void				ReleaseFrameSlot(UINT32 InSlotIndex) override;
		virtual void				PresentFrame(UINT32 InBackBufferIndex) override;
		virtual void				WaitForIdle() override;

		// IRRHIDevice - Backbuffer access
		IRRHITexture*		GetCurrentBackBuffer() const noexcept;
		virtual IRRHIDeviceOutput* GetFrameOutput() noexcept override { return &FrameOutput; }
		virtual UINT64		GetEditorTextureId(IRRHITexture* InTexture) noexcept override;
		virtual UINT32				GetCurrentFrameIndex() const noexcept override { return CurrentFrameIndex; }
		virtual UINT32				GetFrameInFlightCount() const noexcept override { return FrameInFlightCount; }

		// GPU timestamp queries (Phase P.d - stubbed in P.c)
		virtual BOOL8				CreateTimestampHeap(UINT32 InCapacity, UINT32 InFrameInFlight, RRHITimestampHeap** OutHeap) noexcept override;
		virtual void				DestroyTimestampHeap(RRHITimestampHeap* InHeap) noexcept override;
		virtual void				BeginTimestampFrame(RRHITimestampHeap* InHeap, UINT32 InFrameSlot) noexcept override;
		virtual void				EndTimestampFrame(RRHITimestampHeap* InHeap, UINT32 InFrameSlot) noexcept override;
		virtual BOOL8				ResolveTimestamps(RRHITimestampHeap* InHeap, UINT32 InFrameSlot, UINT32 InBeginSlot, UINT32 InCount, UINT64* OutTicks) noexcept override;
		virtual UINT64				GetGPUTicksPerSecond(const RRHITimestampHeap* InHeap) const noexcept override;

		// Native access for command list
		Microsoft::WRL::ComPtr<ID3D12Device>		GetD3D12Device() const { return Device; }
		// Drains whatever the D3D12 debug layer stored since the last drain into the engine log,
		// each line prefixed with InContext. A device whose layer is off answers immediately: the
		// queue this reports belongs to the layer, and there is none without it.
		void										ReportDebugLayerMessages(const EString& InContext);
		D3D12_CPU_DESCRIPTOR_HANDLE					GetRTVHeapStart() const { return RTVHeap->GetCPUDescriptorHandleForHeapStart(); }
		D3D12_CPU_DESCRIPTOR_HANDLE					GetCBVSRVUAVHeapStart() const { return CBVSRVUAVHeap->GetCPUDescriptorHandleForHeapStart(); }
		D3D12_GPU_DESCRIPTOR_HANDLE					GetCBVSRVUAVHeapGPUStart() const { return CBVSRVUAVHeap->GetGPUDescriptorHandleForHeapStart(); }
		D3D12_CPU_DESCRIPTOR_HANDLE					GetSamplerHeapStart() const { return SamplerHeap->GetCPUDescriptorHandleForHeapStart(); }
		UINT32										GetRTVDescriptorSize() const { return RTVDescriptorSize; }
		UINT32										GetCBVSRVUAVDescriptorSize() const { return CBVSRVUAVDescriptorSize; }
		UINT32										GetSamplerDescriptorSize() const { return SamplerDescriptorSize; }
		UINT32										GetBackBufferCount() const { return BackBufferCount; }
		ID3D12DescriptorHeap*						GetCBVSRVUAVHeap() const { return CBVSRVUAVHeap.Get(); }
		ID3D12DescriptorHeap*						GetSamplerHeap() const { return SamplerHeap.Get(); }
		ID3D12CommandAllocator*						GetCurrentCommandAllocator() const { return CommandAllocators[CurrentFrameIndex][0u].Get(); }

		// Descriptor lifetime. A resource records every descriptor it takes on its owner, and
		// the owner is retired as a unit when the resource is destroyed. The physical slot is
		// reused only after every packet that could still name it has executed.
		BOOL32				AllocateRTVSlot(FDescriptorSlot& OutSlot);
		BOOL32				AllocateDSVSlot(FDescriptorSlot& OutSlot);
		BOOL32				AllocatePersistentSRVUAVSlot(FDescriptorSlot& OutSlot);
		BOOL32				AllocatePersistentSamplerSlot(FDescriptorSlot& OutSlot);
		void				RetireDescriptorOwner(FDescriptorOwner& InOutOwner);
		void				RetireDescriptor(EDescriptorRetirePoolType InPool, const FDescriptorSlot& InSlot, UINT32 InIndex);
		void				ReleaseRetiredDescriptors();
		void				ReleaseRetiredDescriptor(const FDescriptorRetireEntry& InEntry);
		void				DrainDeferredDeleteQueue() noexcept;
		UINT64				GetDeferredRetirePacketCount() const noexcept;
		UINT32				AllocateUploadMemory(UINT64 InSize, UINT64 InAlignment, void** OutCPUAddress, D3D12_GPU_VIRTUAL_ADDRESS* OutGPUAddress);

		// Per-frame descriptor regions. A resource set - the descriptors one draw binds -
		// is allocated inside the frame's set arena by the command list, because descriptor
		// contents are not versioned: two draws that share a slot and bind different
		// resources would both read the last one written. Each recorder owns its own arena
		// slice so two recording threads never hand out the same descriptor.
		UINT32				GetSlotSetArenaBase(UINT32 InRecorderIndex) const;
		UINT32				GetSlotSetArenaCapacity() const;
		// Descriptors one (frame, recorder) has handed out so far, across every list that
		// recorder recorded in the frame. A frame records several lists per recorder - one
		// per stage - and all of them are submitted in one batch, so the arena cursor has to
		// continue across the lists: a list that restarted at the slice base would hand out
		// the descriptors an earlier list already pointed its draws at.
		PE_NODISCARD UINT32	GetSlotSetArenaUsed(UINT32 InRecorderIndex) const;
		void				CommitSlotSetArenaUsed(UINT32 InRecorderIndex, UINT32 InUsedDescriptorNum);
		UINT32				GetSlotSamplerTableBase() const;
		// Render thread: records one frame's arena use. The device reports the resulting high
		// water mark once at shutdown, which is the number a budget decision should read.
		void				NoteSlotSetArenaUsage(UINT32 InUsedDescriptorNum) noexcept;

		// Writes a null view into the CBV_SRV_UAV heap at the given descriptor index. The
		// command list starts every resource set from these, so a register a program declares
		// but its frame does not bind reads zero: an earlier frame or draw's descriptor may
		// name a resource that has since been released, and a shader that reads it would be
		// reading released memory.
		void				WriteNullShaderResourceView(UINT32 InHeapIndex);
		void				WriteNullUnorderedAccessView(UINT32 InHeapIndex);

		// Prepares the slot's upload command list for the replay: creates it on first use and
		// resets it afterwards. Runs on the RHI thread, after the slot's fence retired.
		BOOL8				PrepareUploadList(UINT32 InSlotIndex);

		// Replay lanes. Lane 0 is the RHI thread itself; the lanes below replay the other
		// streams of one parallel batch. A batch is a stage's recorder streams that follow its
		// sync stream; the sync stream has already been replayed when they start.
		void				StartReplayLanes(UINT32 InLaneNum);
		void				StopReplayLanes();
		void				ReplayLaneEntry(UINT32 InLaneIndex);
		PE_NODISCARD ID3D12CommandList* ReplayOneRecorder(IRCommandList* InRecorder);
		void				ReplayParallelBatch(const TArray<IRCommandList*>& InRecorders, UINT32 InBegin
			, UINT32 InCount, TArray<ID3D12CommandList*>& OutNativeLists);
		void				AddNativeList(TArray<ID3D12CommandList*>& InOutLists, ID3D12CommandList* InList);

		// Public translation helpers used by command list
		static void			TranslateResourceStates(D3D12_RESOURCE_STATES& OutStates, UINT16 InStates) noexcept;
		static void			TranslatePrimitiveTopology(D3D12_PRIMITIVE_TOPOLOGY& OutTopology, RPrimitiveTopologyType InTopology) noexcept;

	private:
		static void			TranslateResourceFormat(DXGI_FORMAT& OutFormat, RFormatType InFormat) noexcept;
		static void			TranslateInputElementDesc(D3D12_INPUT_ELEMENT_DESC& OutDesc, const RInputLayoutDesc& InDesc) noexcept;
		static void			TranslateCullMode(D3D12_CULL_MODE& OutCull, RCullModeType InCull) noexcept;
		static void			TranslateFillMode(D3D12_FILL_MODE& OutFill, RFillModeType InFill) noexcept;
		static void			TranslateRenderTargetBlendDesc(D3D12_BLEND_DESC& OutBlend, const RBlendDesc& InBlend) noexcept;
		static void			TranslateDepthStencilDesc(D3D12_DEPTH_STENCIL_DESC& OutDS, const RDepthState& InDepth, const RStencilState& InStencil) noexcept;
		static void			TranslateSamplerDesc(D3D12_SAMPLER_DESC& OutSampler, const RSamplerState& InSampler) noexcept;
		/*
		* The two halves of D3D12_CLEAR_VALUE, kept apart on purpose.
		*
		* The struct holds the colour and the depth/stencil values in one union, so exactly one of
		* these may be applied to a given resource. A single function taking both would write the
		* depth value over the red channel and the stencil over the green one, and the resource
		* would then be registered with an optimised clear value that no clear call can match -
		* which D3D12 reports as EXECUTION WARNING #820 and answers by taking the slow clear path.
		*/
		static void			TranslateRenderTargetClearValue(D3D12_CLEAR_VALUE& OutClear, RFormatType InFormat, const Color4& InColor) noexcept;
		static void			TranslateDepthStencilClearValue(D3D12_CLEAR_VALUE& OutClear, RFormatType InFormat, FLOAT InDepth, UINT8 InStencil) noexcept;
		static void			TranslateRootParameterVisibility(D3D12_SHADER_VISIBILITY& OutVisibility, ERHIShaderVisibility InVisibility) noexcept;
		// Derives the binding layout from a signature's parameter list. The parameter
		// order is the contract (constant buffer roots first, then the 32 bit constant
		// block, then the tables), so the layout is derived rather than handed in
		// separately and cannot disagree with the signature it describes.
		static void			BuildLayoutInfo(const RRHIRootSignatureDesc& InDesc, RRHIPipelineLayoutInfo& OutLayoutInfo) noexcept;
		// InLayoutHash is the layout of the signature the PSO is built against, which is the
		// one the desc names, so two descs that share a signature share a cache entry.
		static UINT64		HashPipelineStateDesc(const RRHIGraphicsPipelineDesc& InDesc, UINT64 InLayoutHash) noexcept;

		BOOL8				CreateDeviceAndQueue();
		// The shader model the build is configured for has to be one this device can consume;
		// the definition says what that means and what a device that cannot do it reports.
		BOOL8				CheckShaderModelSupport() noexcept;
		BOOL8				CreateSwapChain(HWND InWindowHandle);
		// Resolves the shader-visible heap layout from DescriptorPoolConfig. Called once per
		// device, before the heaps and the pools are created, so every later allocation reads
		// one set of numbers rather than deriving the layout again.
		void				BuildDescriptorLayout() noexcept;
		BOOL8				CreateDescriptorHeaps();
		BOOL8				CreateFrameFence();
		BOOL8				CreateUploadHeap();
		void				CreateBackBufferViews();
		void				ReleaseBackBufferViews();
		void				WaitForFrameFence(UINT32 InFrameIndex);
		// The bodies of the public entry points. They run where the device is already idle:
		// on the RHI thread for a resize, and on whichever thread calls them once it stopped.
		BOOL8				ResizeSwapChainInternal(UINT32 InWidth, UINT32 InHeight) noexcept;
		void				WaitForGPUIdleInternal() noexcept;
		IRRHISwapChain*		CreateSwapChainForWindowInternal(HWND InWindowHandle, UINT32 InWidth, UINT32 InHeight, RFormatType InFormat) noexcept;
		// Device loss detection. MarkDeviceLost runs once and logs the reason;
		// CheckDeviceLost asks the API whether the device is already gone.
		void				MarkDeviceLost(const CHAR* InContext, HRESULT InReason) noexcept;
		void				CheckDeviceLost(const CHAR* InContext) noexcept;

	private:
		// Core D3D12
		Microsoft::WRL::ComPtr<ID3D12Device>			Device;
		// The debug layer's message queue, present only when the layer is on. Null otherwise, which
		// is what makes ReportDebugLayerMessages a no-op on a build without validation.
		Microsoft::WRL::ComPtr<ID3D12InfoQueue>		DebugInfoQueue;
		Microsoft::WRL::ComPtr<ID3D12CommandQueue>		CommandQueue;

		// Swap chain
		Microsoft::WRL::ComPtr<IDXGISwapChain3>			SwapChain;
		UINT32											BackBufferCount;
		UINT32											BackBufferWidth;
		UINT32											BackBufferHeight;
		RFormatType										BackBufferFormat;
		RFormatType										DepthStencilFormat;
		BOOL8											bIsWindowed;

		// Back buffers (RD3D12Texture wrappers)
		TArray<RD3D12Texture*>							BackBuffers;
		RD3D12DeviceOutput								FrameOutput{ this };

		// Shader-visible descriptor layout, resolved once from the device's descriptor pool
		// configuration (see BuildDescriptorLayout).
		//
		// The CBV_SRV_UAV heap holds only what a shader addresses by absolute index: the null
		// sentinel region, the two bindless pools and the per-frame set arenas. Persistent
		// resource descriptors are not part of it. They live in CPU-only chunk pools and are
		// copied into a bindless slot or a frame arena table when a draw binds them, so this
		// heap never has to be sized for the resources a session creates.
		//
		//   [0, 64)                        Null sentinel region. Primed with null SRVs at device
		//                                  creation; slot 0 is the value every generated bindless
		//                                  index field defaults to, so a binding that was never
		//                                  published reads a defined zero instead of an
		//                                  uninitialized descriptor.
		//   [64, 64 + SRV capacity)        Bindless SRV pool (HLSL ResourceDescriptorHeap[idx])
		//   [.., .. + UAV capacity)        Bindless UAV pool
		//   [.., heap size)                The frame set arenas: the root tables of every
		//                                  resource set a frame binds, one SRV/UAV table pair per
		//                                  set, allocated by the command list. They live above the
		//                                  pools rather than at the bottom of the heap because
		//                                  they are per frame scratch while the pools hold
		//                                  descriptors for a resource's lifetime: growing the
		//                                  arena must not take descriptors away from a resource
		//                                  that already holds one.
		//
		// Sampler heap (frame tables only; persistent samplers are CPU-only staging descriptors):
		//   [0,  8)          Frame 0 sampler table (the renderer wide samplers, s0..s6)
		//   [16, 24)         Frame 1 sampler table
		UINT32											CBVSRVUAVHeapSize = 0u;
		UINT32											SamplerHeapSize = 0u;
		UINT32											BindlessSRVBaseIndex = 0u;
		UINT32											BindlessSRVCapacity = 0u;
		UINT32											BindlessUAVBaseIndex = 0u;
		UINT32											BindlessUAVCapacity = 0u;
		UINT32											SlotSetArenaRegionBase = 0u;
		// One frame's share of the set arena. Every draw that publishes a parameter set takes an
		// SRV table and a UAV table here, so the budget is what a frame's draw count times that
		// width has to fit in: a scene of a few hundred objects needs a few thousand. A frame
		// that outgrows it is refused rather than wrapped, because wrapping re-hands out the
		// first sets' descriptors and changes what the draws already recorded read.
		UINT32											SlotTableStridePerFrame = 0u;

		// Frame resources (2 frames in flight)
		static constexpr UINT32		FRAME_IN_FLIGHT						= RCommonSettings::RENDER_FRAME_IN_FLIGHT;
		static_assert(FRAME_IN_FLIGHT >= 2u, "D3D12 needs at least two frames in flight.");
		// One list / allocator slot per list a frame records. Two lists can never share an
		// allocator before the batch is submitted, so task recorders, every stage sync list and
		// the engine tail each take an index of their own.
		static constexpr UINT32		MAX_RECORDERS						= RHI_MAX_RECORD_LIST_NUM;

		// The parts of the layout that are API shape rather than a budget: the sentinel region
		// every index field defaults into, the headroom a frame's arena keeps in front of its
		// first set, and the sampler registers two frame tables occupy.
		static constexpr UINT32		NULL_SENTINEL_CAPACITY				= 64u;
		static constexpr UINT32		SLOT_SET_ARENA_OFFSET				= 64u;
		static constexpr UINT32		SLOT_SAMPLER_STRIDE_PER_FRAME		= 16u;

		Microsoft::WRL::ComPtr<ID3D12DescriptorHeap>		RTVHeap;
		Microsoft::WRL::ComPtr<ID3D12DescriptorHeap>		CBVSRVUAVHeap;
		Microsoft::WRL::ComPtr<ID3D12DescriptorHeap>		SamplerHeap;

		UINT32												RTVDescriptorSize;
		UINT32												CBVSRVUAVDescriptorSize;
		UINT32												SamplerDescriptorSize;

		// Descriptor pools. Every pool is CPU-only and grows by adding chunks: RTV/DSV own their
		// own heaps, and the persistent pools are staging descriptors for resources - their
		// content is copied into a shader-visible slot when a draw binds them. Everything a
		// resource takes is retired through DescriptorRetireQueue, so a slot is reused only
		// after every packet that could still name it has executed.
		FDescriptorChunkPool								RTVPool;
		FDescriptorChunkPool								DSVPool;
		FDescriptorChunkPool								PersistentSRVUAVStagingPool;
		FDescriptorChunkPool								PersistentSamplerStagingPool;
		TArray<FDescriptorRetireEntry>						DescriptorRetireQueue;
		RRHIDescriptorPoolInitDesc							DescriptorPoolConfig;
		// The largest number of descriptors a single frame's set arena handed out. Written by the
		// render thread, read once at shutdown.
		UINT32												SlotSetArenaHighWater;
		// One shot warnings for the fixed budgets. A chunk pool grows instead of running out, so
		// only the shader-visible pools (bindless and the frame arena) have a budget an 80% mark
		// means anything for. Reset with the rest of the device state.
		BOOL32												bWarnedBindlessSRV;
		BOOL32												bWarnedBindlessUAV;
		BOOL32												bWarnedSlotSetArena;
		// Descriptors handed out per (frame, recorder) so far. Reset when the frame slot starts
		// and advanced by every list that recorder records in the frame, so the stage lists do
		// not hand out the same arena range.
		UINT32												SlotSetArenaUsed[FRAME_IN_FLIGHT][MAX_RECORDERS];

		// Root signatures. Every signature the device hands out lives in the pool for
		// the device's whole lifetime and is reachable through the cache by layout hash,
		// so a repeated request for one layout returns the object that is already live.
		// There is no device default: a pipeline state names the signature its program's
		// reflection generated, and a desc without one is refused.
		TArray<RD3D12RootSignature*>						RootSignaturePool;
		TMap<UINT64, RD3D12RootSignature*>					RootSignatureCache;

		Microsoft::WRL::ComPtr<ID3D12CommandAllocator>		CommandAllocators[FRAME_IN_FLIGHT][MAX_RECORDERS];
		Microsoft::WRL::ComPtr<ID3D12Fence>					FrameFence;
		UINT64												FrameFenceValues[FRAME_IN_FLIGHT];
		HANDLE												FrameFenceEvent;
		UINT32												CurrentFrameIndex;
		UINT32												FrameInFlightCount;
		// TRUE once this frame leased its slot. BeginFrame clears it; the first upload, list
		// acquisition or the explicit post-resolve call takes the lease.
		BOOL8												bFrameSlotAcquired;
		// TRUE between BeginFrame and EndFrame. Engine init uploads run outside a frame: they
		// must not consume a slot signal, because no packet exists yet to release it.
		BOOL8												bFrameActive;
		// The swap-chain buffer this frame's recording targets. The render thread records
		// ahead of the GPU, so it cannot ask the swap chain: it advances this once per frame
		// and the executor checks it against the real index when it presents.
		UINT32												RecordingBackBufferIndex;
		// Monotonically increasing fence counter. Each Submit / Flush bumps this
		// and signals it on CommandQueue. FrameFenceValues[i] records the last
		// signaled value while CurrentFrameIndex == i so BeginFrame can wait on
		// the prior occupancy of this slot before reusing its allocator.
		UINT64												GlobalFenceCounter;

		// The RHI thread replays, submits, waits the fence and presents. PendingFramePacket is
		// the frame being recorded: AppendFrameCommandLists appends to it and EndFramePacket
		// hands it over, which is what keeps one slot to exactly one packet per frame.
		RRHIThread											RHIThread;
		FRHIFramePacket										PendingFramePacket;
		// Guards the deferred delete queue and the descriptor retire queue. The render thread
		// pushes and drains at the slot lease; ExecutedPacketCount is what makes an entry
		// eligible, because the lease alone does not prove the packet that names it ran.
		EMutex												RetireMutex;
		// Packets whose fence wait completed on the RHI thread. Incremented after
		// WaitFrameSlot, before the slot is signaled free.
		TAtomic<UINT64>										ExecutedPacketCount{ 0ull };

		// Replay lanes: lane 0 is the RHI thread, the entries below are lanes 1..N-1. One
		// batch is in flight at a time and only the RHI thread dispatches it.
		struct FReplayLane
		{
			EThread				Thread;
			EEvent				WakeEvent{ FALSE };
			IRCommandList*		Recorder = nullptr;
			ID3D12CommandList*	NativeCommandList = nullptr;
		};
		UINT32							ReplayLaneNum = 1u;
		TArray<TUniquePtr<FReplayLane>>	ReplayLanes;
		TAtomic<UINT32>					ReplayPendingNum{ 0u };
		EEvent							ReplayDoneEvent{ FALSE };
		TAtomic<BOOL8>					bStopReplayLanes{ FALSE };

		// Recorded streams, one entry per (frame slot, recorder, stream index). A frame records
		// several streams per recorder - one per stage - and their submit order is the order
		// they were acquired, so each stream keeps its own native list while the allocator
		// stays per (slot, recorder). The render thread writes the stream; the RHI side
		// replays it later.
		struct FCommandStreamSlot
		{
			TUniquePtr<RRHICommandStream>						Stream;
			TUniquePtr<RCommandListD3D12>						Recorder;
			// One allocator per stream, not per recorder: every stream keeps its native list
			// open until the submit replays it, and D3D12 allows only one open list per
			// allocator. The slot's fence wait is what makes them safe to reset together.
			Microsoft::WRL::ComPtr<ID3D12CommandAllocator>		CommandAllocator;
			Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList>	NativeCommandList;
		};
		TArray<TUniquePtr<FCommandStreamSlot>>				CommandStreamPool[FRAME_IN_FLIGHT][MAX_RECORDERS];
		// Streams handed out for the current occupancy of each (slot, recorder), reset when the
		// slot starts. A higher index means a later stream of the same recorder in the frame.
		UINT32												CommandStreamUsed[FRAME_IN_FLIGHT][MAX_RECORDERS];

		// Upload heap. Split into one region per frame slot: the render thread writes slot N's
		// region while the GPU may still read slot N-1's, so a single offset reset would
		// overwrite data that is still in flight.
		Microsoft::WRL::ComPtr<ID3D12Resource>				UploadHeap;
		void*												UploadHeapBase;
		UINT64												UploadHeapSize;
		UINT64												UploadHeapSlotSize;
		UINT64												UploadHeapOffset[FRAME_IN_FLIGHT];
		// Highest offset reached in each slot's region; the shutdown line reports it so a
		// frame-in-flight or payload change can be sized from the session's own numbers.
		UINT64												UploadHeapHighWater[FRAME_IN_FLIGHT];

		// Upload commands are recorded into a stream like every other command. The submit
		// replays this slot's stream into its own list before the frame's lists, which is the
		// ordered equivalent of the old flush-before-submit.
		RRHICommandStream									UploadStreams[FRAME_IN_FLIGHT];
		Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList>	UploadCommandLists[FRAME_IN_FLIGHT];
		Microsoft::WRL::ComPtr<ID3D12CommandAllocator>		UploadCommandAllocators[FRAME_IN_FLIGHT];

		// Uploads recorded during the CPU-only resolve. The slot's upload region may still be
		// read by the packet that last used it, so the payload is copied here and written to
		// the region only after the slot lease.
		struct FDeferredBufferUpload
		{
			IRRHIBuffer*	Dest		= nullptr;
			UINT64			DestOffset	= 0ull;
			TArray<UINT8>	Data;
		};
		struct FDeferredTextureSubresource
		{
			UINT32			RowPitch	= 0u;
			UINT32			SlicePitch	= 0u;
			UINT32			DataOffset	= 0u;
			UINT32			DataSize	= 0u;
		};
		struct FDeferredTextureUpload
		{
			IRRHITexture*							Dest				= nullptr;
			UINT32									FirstSubresource	= 0u;
			TArray<FDeferredTextureSubresource>		Subresources;
			TArray<UINT8>							Data;
		};
		struct FDeferredTextureRegionUpload
		{
			IRRHITexture*				Dest = nullptr;
			RRHITextureRegionUpdate		Region;
			TArray<UINT8>				Data;
		};
		TArray<FDeferredBufferUpload>						DeferredBufferUploads;
		TArray<FDeferredTextureUpload>						DeferredTextureUploads;
		TArray<FDeferredTextureRegionUpload>				DeferredTextureRegionUploads;
		BOOL8												bDeferUploads = FALSE;

		// Appends one transition to the current slot's upload stream.
		void												AppendUploadBarrier(ID3D12Resource* InResource, D3D12_RESOURCE_STATES InBefore, D3D12_RESOURCE_STATES InAfter);

		// Bindless virtual handle tables (full implementation in Phase 4)
		TArray<IRRHIResource*>								BindlessSRVTable;
		TArray<IRRHIResource*>								BindlessUAVTable;
		TArray<UINT32>										BindlessSRVFreeIndices;
		TArray<UINT32>										BindlessUAVFreeIndices;

		// PSO cache
		TMap<UINT64, RD3D12PipelineState*>					PipelineStateCache;

		// Pending deletions, held until the named packet count has executed. The count keeps
		// init uploads alive through the first packet that replays them.
		struct FDeferredDeleteEntry
		{
			IRRHIResource*		Resource;
			UINT64				RetirePacketCount;
		};
		TArray<FDeferredDeleteEntry>						DeferredDeleteQueue;

		// Debug layer
		BOOL8												bEnableDebugLayer;
		BOOL8												bEnableGPUValidation;

		// Init state
		BOOL8												bInitialized;
		// Set once an unrecoverable device loss was observed. Written from the render thread,
		// read by the game thread, so a store/load pair rather than a plain bool.
		TAtomic<BOOL8>										bDeviceLost;

	public:
		RDeviceD3D12();
		~RDeviceD3D12();
		RDeviceD3D12(const RDeviceD3D12&) = delete;
		RDeviceD3D12& operator=(const RDeviceD3D12&) = delete;

		static RDeviceD3D12* GetDeviceSingleton()
		{
			static RDeviceD3D12 DeviceSingletonObject;
			return (&DeviceSingletonObject);
		}
	};

};	// PigeonEngine
