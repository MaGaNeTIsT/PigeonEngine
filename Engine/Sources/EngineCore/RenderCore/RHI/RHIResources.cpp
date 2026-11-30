#include "RHIResources.h"
#include "IRRHIDevice.h"

namespace PigeonEngine
{

	// =====================================================================
	// Wrapper create / upload / release
	// =====================================================================

	BOOL8 RRHIBufferResource::Create(IRRHIDevice* InDevice, const RBufferDesc& InDesc, const RRHISubresourceData* InInitialData) noexcept
	{
		if (!InDevice)
		{
			return FALSE;
		}
		RRHISubresourceData InitialData;
		if (InInitialData)
		{
			InitialData = *InInitialData;
		}
		IRRHIBuffer* OutBuffer = nullptr;
		if ((!InDevice->CreateBuffer(InDesc, InitialData, &OutBuffer)) || (!OutBuffer))
		{
			return FALSE;
		}
		Buffer				= OutBuffer;
		ByteSize			= InDesc.ByteWidth;
		StructureByteStride	= InDesc.StructureByteStride;
		BindFlags			= InDesc.BindFlags;
		return TRUE;
	}

	void RRHIBufferResource::Upload(IRRHIDevice* InDevice, const void* InData, UINT64 InSize, UINT64 InDestOffset) noexcept
	{
		if ((!InDevice) || (!Buffer) || (!InData) || (InSize == 0u))
		{
			return;
		}
		InDevice->UploadBuffer(Buffer, static_cast<const UINT8*>(InData), InSize, InDestOffset);
	}

	void RRHIBufferResource::ReleaseGPU(IRRHIDevice* InDevice) noexcept
	{
		if ((InDevice) && (Buffer))
		{
			InDevice->DestroyResource(Buffer);
		}
		Buffer = nullptr;
	}

	BOOL8 RRHITextureResource::Create(IRRHIDevice* InDevice, const RTextureDesc& InDesc, const Color4& InClearColor
		, const RRHISubresourceData* InInitialSubresources, UINT32 InSubresourceCount) noexcept
	{
		if (!InDevice)
		{
			return FALSE;
		}
		const BOOL8 bHasFirstSubresource = ((InInitialSubresources != nullptr) && (InSubresourceCount > 0u)) ? TRUE : FALSE;
		IRRHITexture* OutTexture = nullptr;
		if ((!InDevice->CreateTexture(InDesc, InClearColor
			, (bHasFirstSubresource != FALSE ? InInitialSubresources[0] : RRHISubresourceData()), &OutTexture))
			|| (!OutTexture))
		{
			return FALSE;
		}
		Texture		= OutTexture;
		Width		= InDesc.Width;
		Height		= InDesc.Height;
		MipLevels	= InDesc.MipLevels;
		Format		= InDesc.BufferFormat;
		BindFlags	= InDesc.BindFlags;
		// Creation takes one subresource; the rest of a payload reaches the resource here.
		for (UINT32 SubresourceIndex = 1u; (bHasFirstSubresource != FALSE) && (SubresourceIndex < InSubresourceCount); SubresourceIndex++)
		{
			InDevice->UploadTexture(Texture, &InInitialSubresources[SubresourceIndex], 1u, SubresourceIndex);
		}
		return TRUE;
	}

	void RRHITextureResource::ReleaseGPU(IRRHIDevice* InDevice) noexcept
	{
		if ((InDevice) && (Texture))
		{
			InDevice->DestroyResource(Texture);
		}
		Texture = nullptr;
	}

	BOOL8 RRHITextureCube::Create(IRRHIDevice* InDevice, const RTextureDesc& InDesc, const Color4& InClearColor
		, const RRHISubresourceData* InFaceSubresources, UINT32 InFaceCount) noexcept
	{
		if (!InDevice)
		{
			return FALSE;
		}
		RTextureDesc CubeDesc = InDesc;
		CubeDesc.MiscFlags = static_cast<UINT8>(static_cast<UINT8>(CubeDesc.MiscFlags)
			| static_cast<UINT8>(RResourceMiscFlagType::RESOURCE_MISC_TEXTURECUBE));
		// A cube is a six-slice 2D array. The faces arrive through UploadTexture, because
		// the create call accepts one subresource while a cube has six.
		CubeDesc.ArraySize = 6u;
		const RRHISubresourceData NoInitialData;
		IRRHITexture* OutTexture = nullptr;
		if ((!InDevice->CreateTexture(CubeDesc, InClearColor, NoInitialData, &OutTexture)) || (!OutTexture))
		{
			return FALSE;
		}
		Texture		= OutTexture;
		Width		= CubeDesc.Width;
		Height		= CubeDesc.Height;
		Size		= CubeDesc.Width;
		MipLevels	= CubeDesc.MipLevels;
		Format		= CubeDesc.BufferFormat;
		BindFlags	= CubeDesc.BindFlags;
		// Face f's first mip is subresource f * MipLevels: mips vary fastest inside a face.
		if ((InFaceSubresources != nullptr) && (InFaceCount > 0u))
		{
			for (UINT32 FaceIndex = 0u; FaceIndex < InFaceCount; FaceIndex++)
			{
				InDevice->UploadTexture(Texture, &InFaceSubresources[FaceIndex], 1u, FaceIndex * CubeDesc.MipLevels);
			}
		}
		return TRUE;
	}

	BOOL8 RRHISamplerHandle::Create(IRRHIDevice* InDevice, const RSamplerState& InDesc) noexcept
	{
		if (!InDevice)
		{
			return FALSE;
		}
		IRRHISampler* OutSampler = nullptr;
		if ((!InDevice->CreateSampler(InDesc, &OutSampler)) || (!OutSampler))
		{
			return FALSE;
		}
		Sampler = OutSampler;
		return TRUE;
	}

	void RRHISamplerHandle::ReleaseGPU(IRRHIDevice* InDevice) noexcept
	{
		if ((InDevice) && (Sampler))
		{
			InDevice->DestroyResource(Sampler);
		}
		Sampler = nullptr;
	}

	// =====================================================================
	// IRRHIDevice high-level wrapper factories
	// =====================================================================
	// These build the CPU payload a wrapper's metadata needs and forward to the single
	// device create path above.

	BOOL8 IRRHIDevice::CreateVertexBufferResource(const TArray<UINT8, UINT64>& InVertexData, UINT32 InVertexCount, UINT32 InStride, RRHIVertexBuffer& OutResource) noexcept
	{
		OutResource = RRHIVertexBuffer{};
		if ((InVertexCount == 0u) || (InStride == 0u))
		{
			return FALSE;
		}
		const UINT32 ByteWidth = InVertexCount * InStride;
		const RBufferDesc BufferDesc{ ByteWidth, RBindFlagType::BIND_VERTEX_BUFFER, InStride };
		const RRHISubresourceData SubData{ (InVertexData.IsEmpty()) ? nullptr : (InVertexData.GetData()), (InVertexData.IsEmpty()) ? 0ull : (InVertexData.Num<UINT64>()), 0u, 0u };
		if (OutResource.Create(this, BufferDesc, &SubData) == FALSE)
		{
			return FALSE;
		}
		OutResource.Stride		= InStride;
		OutResource.VertexCount	= InVertexCount;
		return TRUE;
	}

	BOOL8 IRRHIDevice::CreateIndexBufferResource(const TArray<UINT8, UINT64>& InIndexData, UINT32 InIndexCount, ERHIIndexFormat InFormat, RRHIIndexBuffer& OutResource) noexcept
	{
		OutResource = RRHIIndexBuffer{};
		if (InIndexCount == 0u)
		{
			return FALSE;
		}
		const UINT32 Stride = (InFormat == ERHIIndexFormat::RHI_INDEX_FORMAT_UINT16) ? 2u : 4u;
		const UINT32 ByteWidth = InIndexCount * Stride;
		const RBufferDesc BufferDesc{ ByteWidth, RBindFlagType::BIND_INDEX_BUFFER, Stride };
		const RRHISubresourceData SubData{ (InIndexData.IsEmpty()) ? nullptr : (InIndexData.GetData()), (InIndexData.IsEmpty()) ? 0ull : (InIndexData.Num<UINT64>()), 0u, 0u };
		if (OutResource.Create(this, BufferDesc, &SubData) == FALSE)
		{
			return FALSE;
		}
		OutResource.IndexCount	= InIndexCount;
		OutResource.Format		= InFormat;
		return TRUE;
	}

	BOOL8 IRRHIDevice::CreateConstantBufferResource(const TArray<UINT8, UINT64>& InInitialData, RRHIConstantBuffer& OutResource) noexcept
	{
		OutResource = RRHIConstantBuffer{};
		// Round size up to 16-byte alignment (D3D11/D3D12 constant buffer rule).
		const UINT64 AlignedSize = (InInitialData.Num<UINT64>() + 15ull) & (~(15ull));
		const RBufferDesc BufferDesc{ AlignedSize, RBindFlagType::BIND_CONSTANT_BUFFER, sizeof(FLOAT) };
		const RRHISubresourceData SubData{ (InInitialData.IsEmpty()) ? nullptr : (InInitialData.GetData()), (InInitialData.IsEmpty()) ? 0ull : (InInitialData.Num<UINT64>()), 0u, 0u };
		if (OutResource.Create(this, BufferDesc, &SubData) == FALSE)
		{
			return FALSE;
		}
		OutResource.SizeInBytes = AlignedSize;
		return TRUE;
	}

	BOOL8 IRRHIDevice::CreateStructuredBufferResource(const TArray<UINT8, UINT64>& InInitialData, UINT32 InElementCount, UINT32 InStride, UINT8 InBindFlags, RRHIStructuredBuffer& OutResource) noexcept
	{
		OutResource = RRHIStructuredBuffer{};
		if ((InElementCount == 0u) || (InStride == 0u) || (InBindFlags == 0u))
		{
			return FALSE;
		}
		const UINT32 ByteWidth = InElementCount * InStride;
		const RBufferDesc BufferDesc{ ByteWidth, InBindFlags, InStride, RResourceMiscFlagType::RESOURCE_MISC_BUFFER_STRUCTURED };
		const RRHISubresourceData SubData{ (InInitialData.IsEmpty()) ? nullptr : (InInitialData.GetData()), (InInitialData.IsEmpty()) ? 0ull : (InInitialData.Num<UINT64>()), 0u, 0u };
		if (OutResource.Create(this, BufferDesc, &SubData) == FALSE)
		{
			return FALSE;
		}
		OutResource.Stride			= InStride;
		OutResource.ElementCount	= InElementCount;
		return TRUE;
	}

	BOOL8 IRRHIDevice::CreateTexture2DResource(const RTextureDesc& InDesc, const Color4& InClearColor, const RRHISubresourceData& InInitialSubresources, RRHITexture2D& OutResource) noexcept
	{
		OutResource = RRHITexture2D{};
		const BOOL8 bHasSubresource = (InInitialSubresources.Data != nullptr) ? TRUE : FALSE;
		return OutResource.Create(this, InDesc, InClearColor
			, (bHasSubresource != FALSE ? &InInitialSubresources : nullptr), (bHasSubresource != FALSE ? 1u : 0u));
	}

	BOOL8 IRRHIDevice::CreateTextureCubeResource(const RTextureDesc& InDesc, const Color4& InClearColor, const RRHISubresourceData& InInitialSubresources, RRHITextureCube& OutResource) noexcept
	{
		OutResource = RRHITextureCube{};
		if ((static_cast<UINT8>(InDesc.MiscFlags) & static_cast<UINT8>(RResourceMiscFlagType::RESOURCE_MISC_TEXTURECUBE)) == 0u)
		{
			return FALSE;
		}
		const BOOL8 bHasSubresource = (InInitialSubresources.Data != nullptr) ? TRUE : FALSE;
		return OutResource.Create(this, InDesc, InClearColor
			, (bHasSubresource != FALSE ? &InInitialSubresources : nullptr), (bHasSubresource != FALSE ? 1u : 0u));
	}

	BOOL8 IRRHIDevice::CreateRenderTexture2DResource(const RTextureDesc& InDesc, const Color4& InClearColor, RRHIRenderTexture2D& OutResource) noexcept
	{
		OutResource = RRHIRenderTexture2D{};
		if ((InDesc.BindFlags & RBindFlagType::BIND_RENDER_TARGET) == 0)
		{
			return FALSE;
		}
		return OutResource.Create(this, InDesc, InClearColor);
	}

	BOOL8 IRRHIDevice::CreateSamplerResource(const RSamplerState& InDesc, RRHISamplerHandle& OutResource) noexcept
	{
		OutResource = RRHISamplerHandle{};
		return OutResource.Create(this, InDesc);
	}

	// =====================================================================
	// IRRHIDevice engine default resources
	// =====================================================================
	// These exist for one consumer: a binding whose reflection says it is exposed to the
	// editor, but that no value has been published for yet. That is a legal intermediate state
	// (the shader exists before the artist assigns its texture), so the binding side needs a
	// defined object to fall back to rather than an undefined descriptor slot.

	IRRHITexture* IRRHIDevice::GetDefaultTexture(const RDefaultBindingTextureType InTextureType) noexcept
	{
		const UINT32 TextureIndex = static_cast<UINT32>(InTextureType);
		if (TextureIndex >= static_cast<UINT32>(RDefaultBindingTextureType::DEFAULT_BINDING_TEXTURE_COUNT))
		{
			return nullptr;
		}
		if (DefaultTextures[TextureIndex])
		{
			return DefaultTextures[TextureIndex];
		}

		// One black pixel per element. Every shape uses the same payload; the cube and array
		// upload below repeats it once per face / slice.
		const UINT8 BlackPixels[8] = {};
		RTextureDesc TextureDesc(1u, 1u, static_cast<UINT8>(RBindFlagType::BIND_SHADER_RESOURCE)
			, RFormatType::FORMAT_R8G8B8A8_UNORM);
		UINT32 SubresourceNum = 1u;
		switch (InTextureType)
		{
		case RDefaultBindingTextureType::DEFAULT_BINDING_TEXTURE_CUBE:
			TextureDesc.ArraySize = 6u;
			TextureDesc.MiscFlags = static_cast<UINT8>(RResourceMiscFlagType::RESOURCE_MISC_TEXTURECUBE);
			SubresourceNum = 6u;
			break;
		case RDefaultBindingTextureType::DEFAULT_BINDING_TEXTURE_3D:
			// The back-ends decide between 2D and 3D from Depth > 1; a 1x1x1 volume cannot be
			// expressed through the shared desc convention.
			TextureDesc.Depth = 2u;
			break;
		case RDefaultBindingTextureType::DEFAULT_BINDING_TEXTURE_2D_ARRAY:
			// Two slices so the SRV is created as a texture array rather than a 2D texture.
			TextureDesc.ArraySize = 2u;
			SubresourceNum = 2u;
			break;
		default:
			break;
		}

		IRRHITexture* CreatedTexture = nullptr;
		if ((!CreateTexture(TextureDesc, Color4::Black(), RRHISubresourceData(), &CreatedTexture)) || (!CreatedTexture))
		{
			return nullptr;
		}

		RRHISubresourceData Subresources[6];
		for (UINT32 SubresourceIndex = 0u; SubresourceIndex < SubresourceNum; SubresourceIndex++)
		{
			// A 1x1 element is one row; SlicePitch covers the two depth slices of the 3D shape.
			Subresources[SubresourceIndex] = RRHISubresourceData(BlackPixels, sizeof(BlackPixels), 4u, 4u);
		}
		UploadTexture(CreatedTexture, Subresources, SubresourceNum, 0u);

		DefaultTextures[TextureIndex] = CreatedTexture;
		return CreatedTexture;
	}

	IRRHIBuffer* IRRHIDevice::GetDefaultBuffer(const BOOL8 InIsStructured, const BOOL8 InIsUnorderedAccess) noexcept
	{
		IRRHIBuffer*& DefaultBuffer = ((InIsUnorderedAccess != FALSE)
			? ((InIsStructured != FALSE) ? DefaultStructuredUnorderedAccessBuffer : DefaultByteAddressUnorderedAccessBuffer)
			: ((InIsStructured != FALSE) ? DefaultStructuredBuffer : DefaultByteAddressBuffer));
		if (DefaultBuffer)
		{
			return DefaultBuffer;
		}

		// Sixteen bytes is one float4 element, enough for the smallest structured or byte
		// address declaration to read a full element of zeros. The bind flag is the one the
		// binding needs: the upload path leaves the buffer in that state, and a single object
		// cannot be parked in both the shader-resource and unordered-access states at once.
		const UINT8 ZeroBytes[16] = {};
		const UINT32 StructureByteStride = (InIsStructured != FALSE) ? 16u : 0u;
		const UINT8 BindFlags = ((InIsUnorderedAccess != FALSE)
			? static_cast<UINT8>(RBindFlagType::BIND_UNORDERED_ACCESS)
			: static_cast<UINT8>(RBindFlagType::BIND_SHADER_RESOURCE));
		const RBufferDesc BufferDesc(static_cast<UINT64>(sizeof(ZeroBytes)), BindFlags
			, StructureByteStride
			, ((InIsStructured != FALSE) ? RResourceMiscFlagType::RESOURCE_MISC_BUFFER_STRUCTURED : RResourceMiscFlagType::RESOURCE_MISC_NONE));
		IRRHIBuffer* CreatedBuffer = nullptr;
		const RRHISubresourceData InitialData(ZeroBytes, sizeof(ZeroBytes), 0u, 0u);
		if ((!CreateBuffer(BufferDesc, InitialData, &CreatedBuffer)) || (!CreatedBuffer))
		{
			return nullptr;
		}

		DefaultBuffer = CreatedBuffer;
		return DefaultBuffer;
	}

	void IRRHIDevice::ReleaseDefaultResources() noexcept
	{
		for (UINT32 TextureIndex = 0u; TextureIndex < static_cast<UINT32>(RDefaultBindingTextureType::DEFAULT_BINDING_TEXTURE_COUNT); TextureIndex++)
		{
			if (DefaultTextures[TextureIndex])
			{
				DestroyResource(DefaultTextures[TextureIndex]);
				DefaultTextures[TextureIndex] = nullptr;
			}
		}
		if (DefaultStructuredBuffer)
		{
			DestroyResource(DefaultStructuredBuffer);
			DefaultStructuredBuffer = nullptr;
		}
		if (DefaultByteAddressBuffer)
		{
			DestroyResource(DefaultByteAddressBuffer);
			DefaultByteAddressBuffer = nullptr;
		}
		if (DefaultStructuredUnorderedAccessBuffer)
		{
			DestroyResource(DefaultStructuredUnorderedAccessBuffer);
			DefaultStructuredUnorderedAccessBuffer = nullptr;
		}
		if (DefaultByteAddressUnorderedAccessBuffer)
		{
			DestroyResource(DefaultByteAddressUnorderedAccessBuffer);
			DefaultByteAddressUnorderedAccessBuffer = nullptr;
		}
	}

};
