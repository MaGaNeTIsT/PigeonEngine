#include "ViewDataProviders.h"

#include <RenderProxy/ViewProxy.h>
#include <RenderProxy/PrimitiveSceneProxy.h>
#include <Renderer/ScenePass.h>
#include <Renderer/SceneRenderer.h>
#include <RHI/IRRHIDevice.h>

namespace PigeonEngine
{

	static Vector2Int ResolveViewDataSize(const FRenderDataParams& InParams, const Vector2Int& InViewSize)
	{
		INT32 Width = InViewSize.x;
		INT32 Height = InViewSize.y;
		if (InParams.SizeType == ERenderDataSizeType::RENDER_DATA_SIZE_FIXED)
		{
			Width = static_cast<INT32>(InParams.FixedWidth);
			Height = static_cast<INT32>(InParams.FixedHeight);
		}
		else if (InParams.SizeType == ERenderDataSizeType::RENDER_DATA_SIZE_SCALED)
		{
			Width = static_cast<INT32>(static_cast<FLOAT>(InViewSize.x) * InParams.SizeScaleX);
			Height = static_cast<INT32>(static_cast<FLOAT>(InViewSize.y) * InParams.SizeScaleY);
		}
		// A zero sized target is not a target. The floor also keeps a view that has not been
		// laid out yet from asking the device for a 0x0 resource.
		return Vector2Int(EMath::Max(1, Width), EMath::Max(1, Height));
	}

	void FTexture2DRenderDataProvider::Declare(const FRenderDataParams& InParams, const Vector2Int& InViewSize, FRenderDataLayout& OutLayout) const
	{
		OutLayout.ResourceType	= ERenderDataResourceType::RENDER_DATA_RESOURCE_TEXTURE;
		OutLayout.Format		= InParams.Format;
		OutLayout.BindFlags		= InParams.BindFlags;
		OutLayout.DepthBits		= InParams.DepthBits;
		OutLayout.bHasStencil	= InParams.bHasStencil;
		OutLayout.TextureSize	= ResolveViewDataSize(InParams, InViewSize);
	}

	void FTexture2DRenderDataProvider::Build(const FRenderDataBuildContext& InContext) const
	{
		if ((InContext.Texture == nullptr) || (InContext.RenderDevice == nullptr) || (InContext.Layout == nullptr))
		{
			return;
		}
		const FRenderDataLayout& Layout = *InContext.Layout;
		const UINT32 Width	= static_cast<UINT32>(EMath::Max(1, Layout.TextureSize.x));
		const UINT32 Height	= static_cast<UINT32>(EMath::Max(1, Layout.TextureSize.y));

		// A depth resource states its bit count instead of a content format, which is the
		// convention RTextureDesc documents; everything else carries a real format.
		const BOOL32 bIsDepthStencil = (((Layout.BindFlags & static_cast<UINT8>(RBindFlagType::BIND_DEPTH_STENCIL)) != 0u)
			&& (Layout.Format == RFormatType::FORMAT_UNKNOWN)) ? TRUE : FALSE;

		// Keeping the existing resource is the common case: this runs once per frame on data
		// that was already built for the same view size.
		if (InContext.Texture->IsRenderResourceValid() != FALSE)
		{
			const BOOL32 bSameSize = ((InContext.Texture->Width == Width) && (InContext.Texture->Height == Height)) ? TRUE : FALSE;
			const BOOL32 bSameFormat = ((bIsDepthStencil != FALSE)
				? (InContext.Texture->Format == RFormatType::FORMAT_UNKNOWN)
				: (InContext.Texture->Format == Layout.Format)) ? TRUE : FALSE;
			if ((bSameSize != FALSE) && (bSameFormat != FALSE))
			{
				return;
			}
			InContext.Texture->ReleaseGPU(InContext.RenderDevice);
		}

		const Color4 ClearColor = ((InContext.Desc != nullptr) ? InContext.Desc->Params.ClearColor : Color4(0.f, 0.f, 0.f, 0.f));
		if (bIsDepthStencil != FALSE)
		{
			const RTextureDesc DepthDesc(Width, Height, Layout.BindFlags, RFormatType::FORMAT_UNKNOWN
				, nullptr, nullptr, nullptr, Layout.DepthBits, InContext.bNeedStencil);
			InContext.Texture->Create(InContext.RenderDevice, DepthDesc, ClearColor);
		}
		else
		{
			const RTextureDesc ColorDesc(Width, Height, Layout.BindFlags, Layout.Format);
			InContext.Texture->Create(InContext.RenderDevice, ColorDesc, ClearColor);
		}
	}

	void FWorkListRenderDataProvider::Declare(const FRenderDataParams& InParams, const Vector2Int& InViewSize, FRenderDataLayout& OutLayout) const
	{
		(void)InParams;
		(void)InViewSize;
		OutLayout.ResourceType = ERenderDataResourceType::RENDER_DATA_RESOURCE_WORK_LIST;
	}

	void FWorkListRenderDataProvider::Build(const FRenderDataBuildContext& InContext) const
	{
		if ((InContext.Desc == nullptr) || (InContext.View == nullptr) || (InContext.WorkList == nullptr))
		{
			return;
		}

		// Interned once: the comparison runs per view per frame, and building the name from its
		// literal at that rate would take the name pool's lock every time.
		static const EName FilteredWorkListProviderName(GRenderDataProviderFilteredWorkList);
		const BOOL32 bIsFiltered = ((InContext.Desc->Provider == FilteredWorkListProviderName) ? TRUE : FALSE);
		if (bIsFiltered == FALSE)
		{
			// The collection fills the view's own list, so the entry is a handle to it rather
			// than a second copy that would have to be rebuilt in step.
			*InContext.WorkList = &(InContext.View->GetVisibleWorkList());
			return;
		}

		if (InContext.WorkListOwner == nullptr)
		{
			return;
		}
		if (EMemory::GetPtr(*InContext.WorkListOwner) == nullptr)
		{
			*InContext.WorkListOwner = EMemory::MakeUnique<RViewWorkList>();
		}
		RViewWorkList* FilteredList = EMemory::GetPtr(*InContext.WorkListOwner);
		FilteredList->Reset();

		const RViewWorkList& VisibleList = InContext.View->GetVisibleWorkList();
		// The pass the list belongs to. Its draw filter is the one this list has to apply, so
		// a pass can iterate the result without repeating the decision per item.
		const UINT32 OwnerPassType = InContext.Desc->Params.OwnerPassType;
		const FRenderPassDesc* PassDescription = nullptr;
		if (OwnerPassType < static_cast<UINT32>(ERenderPassType::RENDER_PASS_TYPE_COUNT))
		{
			PassDescription = &(FRenderPassRegistry::GetDesc(static_cast<ERenderPassType>(OwnerPassType)));
		}
		const UINT64 CategoryMask = InContext.Desc->Params.PrimitiveCategoryMask;
		for (UINT32 Index = 0u, Num = VisibleList.Num(); Index < Num; Index++)
		{
			const RViewWorkItem& Item = VisibleList[Index];
			if (Item.WorkItem == nullptr)
			{
				continue;
			}
			if (PassDescription != nullptr)
			{
				FRenderFilterContext FilterContext;
				FilterContext.View        = InContext.View;
				FilterContext.PassDesc    = PassDescription;
				FilterContext.WorkItem    = Item.WorkItem;
				FilterContext.FrameIndex  = InContext.FrameIndex;
				if (FRenderFilterRegistry::ShouldDraw(FilterContext) == FALSE)
				{
					continue;
				}
			}
			else if ((CategoryMask != 0ull)
				&& ((Item.WorkItem->GetQualification().CategoryMask & CategoryMask) == 0ull))
			{
				continue;
			}
			FilteredList->Add(Item.WorkItem, Item.ShaderInstanceOverride);
		}
		*InContext.WorkList = FilteredList;
	}

	void FStructuredBufferRenderDataProvider::Declare(const FRenderDataParams& InParams, const Vector2Int& InViewSize, FRenderDataLayout& OutLayout) const
	{
		(void)InViewSize;
		OutLayout.ResourceType		= ERenderDataResourceType::RENDER_DATA_RESOURCE_BUFFER;
		OutLayout.BindFlags			= InParams.BindFlags;
		OutLayout.ElementStride		= InParams.ElementStride;
		OutLayout.ElementCapacity	= InParams.ElementCapacity;
	}

	void FStructuredBufferRenderDataProvider::Build(const FRenderDataBuildContext& InContext) const
	{
		if ((InContext.Buffer == nullptr) || (InContext.RenderDevice == nullptr) || (InContext.Layout == nullptr))
		{
			return;
		}
		const FRenderDataLayout& Layout = *InContext.Layout;
		if ((Layout.ElementStride == 0u) || (Layout.ElementCapacity == 0u))
		{
			return;
		}

		const UINT64 ByteWidth = static_cast<UINT64>(Layout.ElementStride) * static_cast<UINT64>(Layout.ElementCapacity);
		if ((InContext.Buffer->IsRenderResourceValid() != FALSE)
			&& (InContext.Buffer->ByteSize == ByteWidth)
			&& (InContext.Buffer->StructureByteStride == Layout.ElementStride))
		{
			return;
		}
		InContext.Buffer->ReleaseGPU(InContext.RenderDevice);
		InContext.Buffer->Create(InContext.RenderDevice
			, RBufferDesc(ByteWidth, Layout.BindFlags, Layout.ElementStride
				, RResourceMiscFlagType::RESOURCE_MISC_BUFFER_STRUCTURED));
	}

	void FDeviceOutputRenderDataProvider::Declare(const FRenderDataParams& InParams, const Vector2Int& InViewSize, FRenderDataLayout& OutLayout) const
	{
		OutLayout.ResourceType	= ERenderDataResourceType::RENDER_DATA_RESOURCE_TEXTURE;
		OutLayout.Format		= InParams.Format;
		OutLayout.BindFlags		= InParams.BindFlags;
		OutLayout.TextureSize	= ResolveViewDataSize(InParams, InViewSize);
	}

	void FDeviceOutputRenderDataProvider::Build(const FRenderDataBuildContext& InContext) const
	{
		if ((InContext.ResolvedTexture == nullptr) || (InContext.Renderer == nullptr) || (InContext.View == nullptr))
		{
			return;
		}
		// The renderer answers with the sink only for the view that owns the final output; any
		// other view gets null, which is what makes the ownership rule structural.
		*InContext.ResolvedTexture = InContext.Renderer->ResolveDeviceOutputTarget(*InContext.View);
	}

	void FMarkerRenderDataProvider::Declare(const FRenderDataParams& InParams, const Vector2Int& InViewSize, FRenderDataLayout& OutLayout) const
	{
		(void)InParams;
		(void)InViewSize;
		OutLayout.ResourceType = ERenderDataResourceType::RENDER_DATA_RESOURCE_MARKER;
	}

	void FMarkerRenderDataProvider::Build(const FRenderDataBuildContext& InContext) const
	{
		// A marker owns nothing. Its entry's written flag is the only state, and the pass that
		// produces the dependency sets it on its own command list.
		(void)InContext;
	}

}	// namespace PigeonEngine
