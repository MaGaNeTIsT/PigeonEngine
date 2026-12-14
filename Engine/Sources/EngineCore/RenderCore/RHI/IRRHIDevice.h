#pragma once

#include <CoreMinimal.h>
#include <RHI/RHITypes.h>
#include <RHI/IRRHIResource.h>
#include <RHI/IRRHISwapChain.h>
#include <RHI/IRRHIDeviceOutput.h>
#include <RHI/IRCommandList.h>
#include <RHI/RHIResources.h>
#include <RHI/IRRHIRootSignature.h>

namespace PigeonEngine
{

	// Opaque base for GPU timestamp scratch storage. Backends derive (D3D11
	// = ID3D11Query pool + per-slice disjoint, D3D12 = ID3D12QueryHeap +
	// readback) and engine code only ever holds the base pointer. Capacity is
	// fixed at creation time so writes are O(1) and bookkeeping is just a
	// slot ring maintained at a higher layer (Phase P.e wires the renderer).
	struct RRHITimestampHeap
	{
		RRHITimestampHeap()					= default;
		virtual ~RRHITimestampHeap()		= default;

		UINT32		Capacity		= 0u;
		// Number of independent frame slices the heap is split into. D3D12
		// ignores it (its query heap is one allocation sliced by slot range);
		// D3D11 keeps one disjoint query per slice, because two frames can be
		// in flight while an older one is being read back.
		UINT32		FrameInFlight	= 1u;
	};

	// The shapes the engine keeps one black default resource of. A binding the reflection marks
	// as exposed can legally have no value yet (a shader written before the artist assigned its
	// texture), and the binding side binds one of these instead of leaving an undefined
	// descriptor behind.
	enum RDefaultBindingTextureType : UINT8
	{
		DEFAULT_BINDING_TEXTURE_2D			= 0,
		DEFAULT_BINDING_TEXTURE_CUBE		= 1,
		DEFAULT_BINDING_TEXTURE_3D			= 2,
		DEFAULT_BINDING_TEXTURE_2D_ARRAY	= 3,
		DEFAULT_BINDING_TEXTURE_COUNT,
	};

	/*
	* Pure-virtual rendering device. Implemented by RDeviceD3D11 and
	* RDeviceD3D12; selected at startup via EEngineSettings::GraphicsAPI.
	*
	* Threading model:
	*   - Initialize / Shutdown / ResizeSwapChain run on the RenderThread; the
	*     back-end's native submission path (replay, submit, fence, present) is
	*     owned by the RHI thread and is never called from here.
	*   - BeginFramePacket / EndFramePacket frame the render-side packet
	*     lifecycle; they are called once per frame from the RenderThread.
	*   - AcquireCommandList / AppendFrameCommandList are recording operations
	*     and may be called from the recording threads the device hands lists to.
	*   - Resource creation (CreateBuffer / CreateTexture / ...) is thread-safe;
	*     back-ends serialize internally if needed.
	*
	* Bindless model:
	*   - SRV / UAV access is via UINT32 indices into a global descriptor
	*     heap. RegisterBindless* returns an index; the index lives until
	*     ReleaseBindlessIndex is called.
	*   - For the D3D11 back-end the index is a virtual handle the
	*     command list resolves back to ID3D11ShaderResourceView* before
	*     Draw, so the same shader source path can target both back-ends
	*     once each is rebuilt for its API.
	*/
	class IRRHIDevice
	{
	public:
		IRRHIDevice()				= default;
		virtual ~IRRHIDevice()		= default;

		// ---------- Lifecycle ----------
		virtual BOOL8		Initialize(const RRHIDeviceInitDesc& InDesc) noexcept			= 0;
		virtual void		Shutdown() noexcept												= 0;
		// TRUE once the back-end observed an unrecoverable device loss (DXGI device
		// removed/hung/reset). Nothing may be submitted after it; the engine tears down
		// instead of trying to rebuild the session.
		PE_NODISCARD virtual BOOL8	IsDeviceLost() const noexcept						= 0;
		// Test hook: asks the back-end to drop its device through the same path a removed
		// adapter takes, so the loss handling can be exercised without waiting for a TDR.
		// A back-end without a device-loss contract treats it as a no-op. Editor-only: a
		// shipping build has no caller, and a runtime interface should not carry a test entry.
#if ENGINE_EDITOR_ONLY
		virtual void		SimulateDeviceLost() noexcept									= 0;
#endif

		// Descriptor budget snapshot. A back-end without descriptor pools leaves every entry
		// zero. This is introspection for the editor's diagnostics panel; no frame path reads it.
		virtual void		GetDescriptorStats(RRHIDescriptorStats& OutStats) const noexcept	= 0;

		// Which back-end this device is. Engine paths that are still back-end specific gate
		// on this rather than on which concrete device class was constructed.
		virtual ERHIBackendType	GetBackendType() const noexcept								= 0;

		// Whether a shader block can be fed through the root signature's 32 bit constant
		// space. A back-end without that space binds the same block as a plain constant
		// buffer instead, so the binding side branches on this rather than on which
		// back-end is active.
		virtual BOOL8			SupportsRootConstants() const noexcept						= 0;

		// ---------- Frame fencing ----------
		// Leases this frame's slot from the RHI thread. The call returns once the packet that
		// last used the slot retired, which is what makes the slot's allocators, descriptor
		// arena and upload region safe to reset. The render thread calls this after its
		// CPU-only resolve so the GPU backpressure wait overlaps the next frame's preparation.
		virtual void		AcquireFrameSlot() noexcept										= 0;

		// Starts a frame packet: forgets the previous packet and marks the slot unleased. The
		// lease itself is taken lazily by the first upload or command list of the frame.
		virtual void		BeginFramePacket() noexcept										= 0;

		// Hands the packet to the RHI thread, advances the slot and the back-buffer
		// prediction. Submission, the fence wait and present happen on the RHI thread; this
		// call does not block on the GPU.
		virtual void		EndFramePacket() noexcept										= 0;

		virtual void		Present(UINT32 InSyncInterval) noexcept							= 0;
		virtual BOOL8		ResizeSwapChain(UINT32 InWidth, UINT32 InHeight) noexcept		= 0;

		// Creates a swap chain for a window other than the main one. ImGui's multi-viewport
		// support is the caller: a panel dragged out of the main window becomes an OS window
		// and records its own frame there. The returned chain is owned by the caller and
		// released with delete; the device's main swap chain is not affected.
		virtual IRRHISwapChain*	CreateSwapChainForWindow(HWND InWindowHandle, UINT32 InWidth, UINT32 InHeight, RFormatType InFormat) noexcept = 0;

		// Block on GPU until everything submitted so far has retired.
		// Use sparingly (shutdown, resize, hot-reload).
		virtual void		WaitForGPUIdle() noexcept										= 0;

		// The last fence value the GPU completed, or 0 for a back-end without a frame fence.
		// The RHI thread owns the signal; a reader on another thread polls this to decide
		// whether a readback that frame wrote is safe to map.
		virtual UINT64		GetCompletedFenceValue() const noexcept							= 0;

		// ---------- Resource creation ----------
		virtual BOOL8		CreateBuffer(const RBufferDesc& InDesc, const RRHISubresourceData& InInitialData, IRRHIBuffer** OutBuffer) noexcept																			= 0;
		virtual BOOL8		CreateTexture(const RTextureDesc& InDesc, const Color4& InClearColor, const RRHISubresourceData& InInitialSubresources, IRRHITexture** OutTexture) noexcept		= 0;
		virtual BOOL8		CreateShader(const RRHIShaderDesc& InDesc, IRRHIShader** OutShader) noexcept																										= 0;

		// Root signature. The back-end owns the object and returns the same handle
		// for an equal desc (identity is RRHIRootSignatureDesc::LayoutHash), so
		// repeated calls for one program variant do not create duplicates.
		// OutSignature is left untouched when the call fails.
		virtual BOOL8		CreateRootSignature(const RRHIRootSignatureDesc& InDesc, IRRHIRootSignature** OutSignature) noexcept																= 0;
		// Releases a signature created by CreateRootSignature. Callers must not hold
		// live PSOs created against it.
		virtual void		DestroyRootSignature(IRRHIRootSignature* InSignature) noexcept																									= 0;

		virtual BOOL8		CreateGraphicsPipelineState(const RRHIGraphicsPipelineDesc& InDesc, IRRHIPipelineState** OutPipelineState) noexcept																			= 0;
		virtual BOOL8		CreateComputePipelineState(const RRHIComputePipelineDesc& InDesc, IRRHIPipelineState** OutPipelineState) noexcept																			= 0;
		virtual BOOL8		CreateSampler(const RSamplerState& InDesc, IRRHISampler** OutSampler) noexcept																												= 0;

		// Destruction is queued through the device so back-ends can defer
		// release until the GPU is no longer using the resource.
		virtual void		DestroyResource(IRRHIResource* InResource) noexcept		= 0;

		// ---------- High-level resource factories ----------
		// These produce engine-side RRHIxxx wrappers that the asset / proxy
		// layer holds. They are non-virtual: each forwards to the virtual
		// low-level CreateBuffer / CreateTexture / CreateShader / CreateSampler
		// and populates the wrapper with the resulting IRRHIxxx* plus the
		// engine-level metadata. Engine code never touches back-end-specific
		// types - D3D11 vs D3D12 dispatch lives entirely behind the virtuals.
		//
		// Shaders have no factory here on purpose: a compiled stage is an
		// RShaderStageResource owned by its EShaderStageAsset, which already wraps
		// IRRHIShader and its reflection derived input layout.
		BOOL8				CreateVertexBufferResource(const TArray<UINT8, UINT64>& InVertexData, UINT32 InVertexCount, UINT32 InStride, RRHIVertexBuffer& OutResource) noexcept;
		BOOL8				CreateIndexBufferResource(const TArray<UINT8, UINT64>& InIndexData, UINT32 InIndexCount, ERHIIndexFormat InFormat, RRHIIndexBuffer& OutResource) noexcept;
		BOOL8				CreateConstantBufferResource(const TArray<UINT8, UINT64>& InInitialData, RRHIConstantBuffer& OutResource) noexcept;
		BOOL8				CreateStructuredBufferResource(const TArray<UINT8, UINT64>& InInitialData, UINT32 InElementCount, UINT32 InStride, UINT8 InBindFlags, RRHIStructuredBuffer& OutResource) noexcept;
		BOOL8				CreateTexture2DResource(const RTextureDesc& InDesc, const Color4& InClearColor, const RRHISubresourceData& InInitialSubresources, RRHITexture2D& OutResource) noexcept;
		BOOL8				CreateTextureCubeResource(const RTextureDesc& InDesc, const Color4& InClearColor, const RRHISubresourceData& InInitialSubresources, RRHITextureCube& OutResource) noexcept;
		BOOL8				CreateRenderTexture2DResource(const RTextureDesc& InDesc, const Color4& InClearColor, RRHIRenderTexture2D& OutResource) noexcept;
		BOOL8				CreateSamplerResource(const RSamplerState& InDesc, RRHISamplerHandle& OutResource) noexcept;

		// ---------- Engine default resources ----------
		// One black resource per shape, created on first use and shared for the lifetime of the
		// device. A binding whose reflection marks it as exposed can be published without a value
		// (the artist has not assigned anything yet), and these are what the binding side fills
		// that hole with so the draw reads a defined zero instead of a leftover descriptor.
		PE_NODISCARD IRRHITexture*	GetDefaultTexture(const RDefaultBindingTextureType InTextureType) noexcept;
		// A zero filled buffer for an exposed binding that declares a structured or byte address
		// buffer. The structured variant carries a 16 byte stride so a float4 read stays in one
		// element rather than walking a stride the shader does not expect. The read and write
		// variants are separate objects because a buffer can only be in one resource state at a
		// time: an SRV default is uploaded into the shader-resource state, a UAV default into the
		// unordered-access state, and a single object could not serve both correctly.
		PE_NODISCARD IRRHIBuffer*	GetDefaultBuffer(const BOOL8 InIsStructured, const BOOL8 InIsUnorderedAccess) noexcept;
		// Releases the objects above. Back-ends call this from Shutdown after waiting for the GPU,
		// so nothing is destroyed while a recorded frame can still reference it.
		void						ReleaseDefaultResources() noexcept;

		// ---------- Texture subresource views ----------
		// A UAV view of one mip (and one array/cube slice range). Passes that write one mip of a
		// mip chain at a time need it: the environment prefilter and the BRDF LUT are the first
		// users. The view is owned by the caller and released through DestroyTextureUAVView.
		virtual BOOL8	CreateTextureUAVView(IRRHITexture* InTexture, const RRHITextureUAVDesc& InDesc, IRRHITextureUAVView** OutView) noexcept = 0;
		virtual void	DestroyTextureUAVView(IRRHITextureUAVView* InView) noexcept = 0;

		// ---------- Bindless descriptor management ----------
		virtual UINT32		RegisterBindlessSRV(IRRHITexture* InTexture) noexcept		= 0;
		virtual UINT32		RegisterBindlessSRV(IRRHIBuffer* InBuffer) noexcept			= 0;
		virtual UINT32		RegisterBindlessUAV(IRRHITexture* InTexture) noexcept		= 0;
		virtual UINT32		RegisterBindlessUAV(IRRHIBuffer* InBuffer) noexcept			= 0;
		virtual void		ReleaseBindlessIndex(UINT32 InIndex) noexcept				= 0;

		// Reverse lookup - returns the IRRHIResource previously registered
		// under InIndex, or nullptr if the slot is free / out of range.
		// Engine code (e.g. EImGuiRenderer) needs this on the D3D11 path
		// because the legacy register-bound shaders take an IRRHITexture*
		// directly via SetShaderResourceView. On D3D12 the renderer feeds
		// the index into a CB instead, so this lookup is rarely called.
		virtual IRRHIResource*		GetBindlessResource(UINT32 InIndex) const noexcept		= 0;

		// ---------- Data upload (CPU -> GPU) ----------
		// Starts buffering uploads instead of writing them into the frame's slot region. The
		// render thread turns this on before its CPU-only resolve and calls
		// FlushDeferredUploads after AcquireFrameSlot; uploads outside a frame stay immediate.
		virtual void				BeginDeferredUploads() noexcept																											= 0;
		// Writes every buffered upload into the leased slot's upload region and returns to
		// the immediate path. Call after AcquireFrameSlot.
		virtual void				FlushDeferredUploads() noexcept																											= 0;
		// Routes through a back-end-managed upload heap / staging buffer.
		virtual void				UploadBuffer(IRRHIBuffer* InDest, const UINT8* InData, UINT64 InSize, UINT64 InDestOffset = 0) noexcept													= 0;
		virtual void				UploadTexture(IRRHITexture* InDest, const RRHISubresourceData* InSubresources, UINT32 InSubresourceCount, UINT32 InFirstSubresource = 0u) noexcept		= 0;

		// Writes one rectangular region of an existing texture subresource and leaves the rest
		// of it untouched. The region's rows are RowPitch bytes apart and each holds Width
		// texels; the back-end stages them and copies them into place. Unlike UploadTexture
		// this keeps the resource usable by frames already recorded against it, which is what
		// makes it safe mid-frame: the ImGui font atlas publishes newly baked glyphs through
		// it while the UI for the frame is being built.
		//
		// Answers FALSE when the region does not fit the mip or the back-end refused the
		// write. A caller that still holds the payload treats that as "not published" and
		// retries, which is why this reports rather than dropping the patch.
		virtual BOOL8				UpdateTextureRegion(IRRHITexture* InDest, const RRHITextureRegionUpdate& InRegion) noexcept													= 0;

		// ---------- Command lists ----------
		// Acquired lists are recorders; appending one closes it and places it in the frame
		// packet in submit order. The scope states why the list is being acquired; the
		// back-end picks the physical list and the record mode from it. InScopeIndex
		// distinguishes parallel workers, and the stage whose sync list is wanted. A
		// back-end with a single list folds every scope onto it.
		virtual UINT32				GetMaxRecordThreadNum() const noexcept = 0;
		virtual IRCommandList*		AcquireCommandList(ERHIRecordScopeType InScope, UINT32 InScopeIndex = 0u) = 0;
		virtual void				AppendFrameCommandList(IRCommandList* InCommandList) noexcept								= 0;
		virtual void				AppendFrameCommandLists(IRCommandList* const* InCommandLists, UINT32 InCount) noexcept		= 0;

		// ---------- Frame output ----------
		// The surface this device presents to. The renderer and the present path read the
		// colour texture and present through it, so neither names a back buffer.
		virtual IRRHIDeviceOutput*	GetFrameOutput() noexcept = 0;
		virtual UINT32				GetCurrentFrameIndex() const noexcept		= 0;
		virtual UINT32				GetFrameInFlightCount() const noexcept		= 0;

		// ---------- Editor interoperation ----------
		// A handle an editor panel can draw this texture with. Zero is invalid. The encoding
		// belongs to the device; a caller only compares it against zero and hands it to the
		// editor layer.
		virtual UINT64				GetEditorTextureId(IRRHITexture* InTexture) noexcept = 0;

		// ---------- GPU timestamp queries (Phase P) ----------
		// The heap is a fixed-capacity buffer of timestamp slots plus the
		// backend-specific framing primitive (D3D11 disjoint query / D3D12
		// query heap + readback). Engine code allocates one heap up front,
		// calls BeginTimestampFrame / EndTimestampFrame per frame, writes
		// into slots via IRCommandList::WriteTimestamp, then once the GPU
		// has retired the work calls ResolveTimestamps to read raw ticks.
		//
		// InFrameSlot names the heap slice the frame owns. D3D12 ignores it -
		// its query heap is addressed by the absolute slot range and its
		// frame fencing already protects the readback. D3D11 uses it to pick
		// the disjoint query that framed that slice, so a frame being written
		// and an older frame being resolved never share one disjoint.
		//
		// InFrameInFlight is the number of slices the heap is split into.
		// D3D11 creates one disjoint query per slice; D3D12 ignores it.
		//
		// GetGPUTicksPerSecond reports the frequency of the most recent
		// ResolveTimestamps. D3D11 can clock-throttle, so the frequency is
		// per frame rather than a device constant; D3D12 is constant.
		virtual BOOL8		CreateTimestampHeap(UINT32 InCapacity, UINT32 InFrameInFlight, RRHITimestampHeap** OutHeap) noexcept			= 0;
		virtual void		DestroyTimestampHeap(RRHITimestampHeap* InHeap) noexcept															= 0;
		virtual void		BeginTimestampFrame(RRHITimestampHeap* InHeap, UINT32 InFrameSlot) noexcept										= 0;
		virtual void		EndTimestampFrame(RRHITimestampHeap* InHeap, UINT32 InFrameSlot) noexcept										= 0;
		virtual BOOL8		ResolveTimestamps(RRHITimestampHeap* InHeap, UINT32 InFrameSlot, UINT32 InBeginSlot, UINT32 InCount, UINT64* OutTicks) noexcept	= 0;
		virtual UINT64		GetGPUTicksPerSecond(const RRHITimestampHeap* InHeap) const noexcept											= 0;

	private:
		// Created lazily by the accessors above. Raw pointers on purpose: the device owns them
		// until ReleaseDefaultResources, they are never shared with an engine side wrapper, and
		// the back-end's DestroyResource path may be unavailable while its own members are being
		// torn down.
		IRRHITexture*	DefaultTextures[RDefaultBindingTextureType::DEFAULT_BINDING_TEXTURE_COUNT] = {};
		IRRHIBuffer*	DefaultStructuredBuffer					= nullptr;
		IRRHIBuffer*	DefaultByteAddressBuffer				= nullptr;
		IRRHIBuffer*	DefaultStructuredUnorderedAccessBuffer	= nullptr;
		IRRHIBuffer*	DefaultByteAddressUnorderedAccessBuffer	= nullptr;

	public:
		IRRHIDevice(const IRRHIDevice&) = delete;
		IRRHIDevice(IRRHIDevice&&) = delete;
		IRRHIDevice& operator=(const IRRHIDevice&) = delete;
		IRRHIDevice& operator=(IRRHIDevice&&) = delete;
	};

};
