#pragma once

#include <CoreMinimal.h>
#include <RenderCommon.h>
#include <RHI/RHITypes.h>
#include <RHI/IRRHIResource.h>

namespace PigeonEngine
{

	class IRRHIDevice;

	/*
	* Engine-side resource wrappers: the abstract IRRHI handle plus the metadata binding and
	* pipeline code reads. Create and Upload forward to the device, ReleaseGPU gives the handle
	* back, and a copy shares the handle, so only one owner calls ReleaseGPU.
	*/

	struct RRHIBufferResource : public RRenderResourceInterface
	{
		IRRHIBuffer*	Buffer				= nullptr;
		UINT64			ByteSize			= 0ull;
		UINT32			StructureByteStride	= 0u;
		UINT8			BindFlags			= 0u;

		BOOL8	Create(IRRHIDevice* InDevice, const RBufferDesc& InDesc, const RRHISubresourceData* InInitialData = nullptr) noexcept;
		void	Upload(IRRHIDevice* InDevice, const void* InData, UINT64 InSize, UINT64 InDestOffset = 0u) noexcept;

		virtual BOOL8	IsRenderResourceValid() const noexcept override { return (!(!Buffer)); }
		virtual BOOL8	InitRenderResource() noexcept override { return TRUE; }
		virtual void	ReleaseGPU(IRRHIDevice* InDevice) noexcept override;
	};

	struct RRHIVertexBuffer : public RRHIBufferResource
	{
		UINT32	Stride		= 0u;
		UINT32	VertexCount	= 0u;
	};

	struct RRHIIndexBuffer : public RRHIBufferResource
	{
		UINT32			IndexCount	= 0u;
		ERHIIndexFormat	Format		= ERHIIndexFormat::RHI_INDEX_FORMAT_UINT32;
	};

	struct RRHIConstantBuffer : public RRHIBufferResource
	{
		UINT64	SizeInBytes	= 0ull;
	};

	struct RRHIStructuredBuffer : public RRHIBufferResource
	{
		UINT32	Stride			= 0u;
		UINT32	ElementCount	= 0u;
	};

	struct RRHITextureResource : public RRenderResourceInterface
	{
		IRRHITexture*	Texture		= nullptr;
		UINT32			Width		= 0u;
		UINT32			Height		= 0u;
		UINT32			MipLevels	= 1u;
		RFormatType		Format		= RFormatType::FORMAT_UNKNOWN;
		UINT8			BindFlags	= 0u;

		// The first subresource seeds creation; the ones after it are uploaded. The RHI
		// create call takes a single subresource.
		virtual BOOL8	Create(IRRHIDevice* InDevice, const RTextureDesc& InDesc, const Color4& InClearColor = Color4(0.f, 0.f, 0.f, 0.f)
			, const RRHISubresourceData* InInitialSubresources = nullptr, UINT32 InSubresourceCount = 0u) noexcept;

		virtual BOOL8	IsRenderResourceValid() const noexcept override { return (!(!Texture)); }
		virtual BOOL8	InitRenderResource() noexcept override { return TRUE; }
		virtual void	ReleaseGPU(IRRHIDevice* InDevice) noexcept override;
	};

	struct RRHITexture2D : public RRHITextureResource
	{
	};

	struct RRHITextureCube : public RRHITextureResource
	{
		UINT32	Size	= 0u;

		// Adds the cube flags to the desc and uploads one subresource per face.
		virtual BOOL8	Create(IRRHIDevice* InDevice, const RTextureDesc& InDesc, const Color4& InClearColor = Color4(0.f, 0.f, 0.f, 0.f)
			, const RRHISubresourceData* InFaceSubresources = nullptr, UINT32 InFaceCount = 0u) noexcept override;
	};

	struct RRHIRenderTexture2D : public RRHITextureResource
	{
	};

	struct RRHISamplerHandle : public RRenderResourceInterface
	{
		IRRHISampler*	Sampler	= nullptr;

		BOOL8	Create(IRRHIDevice* InDevice, const RSamplerState& InDesc) noexcept;

		virtual BOOL8	IsRenderResourceValid() const noexcept override { return (!(!Sampler)); }
		virtual BOOL8	InitRenderResource() noexcept override { return TRUE; }
		virtual void	ReleaseGPU(IRRHIDevice* InDevice) noexcept override;
	};

};
