#include "ViewDataTable.h"
#include "ViewDataRegistry.h"

#include <RenderProxy/ViewProxy.h>
#include <RenderResourceLifetime.h>
#include <RHI/IRRHIDevice.h>

namespace PigeonEngine
{

	// The standard set is ten images plus a work list. The reserve is a capacity hint only:
	// the entries are pointers, so growth would never move the resources themselves.
	PE_CONSTEXPR_STATIC UINT32 GRenderDataTableReserveNum = 16u;

	static void ReleaseEntry(FRenderDataEntry* InEntry, IRRHIDevice* InDevice)
	{
		if (!InEntry)
		{
			return;
		}
		InEntry->Texture.ReleaseGPU(InDevice);
		InEntry->Buffer.ReleaseGPU(InDevice);
	}

	FRenderDataTable::FRenderDataTable()
	{
		Entries.Reserve(GRenderDataTableReserveNum);
	}
	FRenderDataTable::~FRenderDataTable()
	{
		// A view that is deleted outside the renderer's shutdown - a camera removed at runtime -
		// still owns targets, so the device is resolved here rather than dropping the handles.
		Release(RRenderResourceManager::GetReleaseDevice());
	}
	void FRenderDataTable::Ensure(const UINT32* InDataKeys, const UINT32 InDataNum, IRRHIDevice* InRenderDevice
		, RViewProxy* InView, const Vector2Int& InViewSize, const BOOL32 InIsNeedStencil
		, RSceneRenderer* InRenderer, const UINT64 InFrameIndex)
	{
		if (InRenderDevice == nullptr)
		{
			Release();
			return;
		}

		// A target that was built for another size, or for another stencil setting, is not a
		// target this view may draw into. The whole set is rebuilt so every entry is created
		// against the same size, which is what the pass states and the viewport assume.
		const Vector2Int UsedSize(EMath::Max(2, InViewSize.x), EMath::Max(2, InViewSize.y));
		if ((Size.x != UsedSize.x) || (Size.y != UsedSize.y) || (NeedStencil != InIsNeedStencil))
		{
			Release(InRenderDevice);
			Size = UsedSize;
			NeedStencil = InIsNeedStencil;
		}

		// Data no pass of this view reads any more stops being paid for.
		for (UINT32 Index = 0u; Index < Entries.Num<UINT32>(); )
		{
			FRenderDataEntry* Entry = EMemory::GetPtr(Entries[Index]);
			if ((Entry == nullptr) || (ContainsKey(InDataKeys, InDataNum, Entry->Key) == FALSE))
			{
				ReleaseEntry(Entry, InRenderDevice);
				Entries.RemoveAt(Index);
				continue;
			}
			Index++;
		}

		for (UINT32 KeyIndex = 0u; KeyIndex < InDataNum; KeyIndex++)
		{
			const UINT32 Key = InDataKeys[KeyIndex];
			FRenderDataEntry* Entry = FindEntry(Key);
			if (Entry == nullptr)
			{
				const UINT32 DescIndex = FRenderDataRegistry::FindIndexByKey(Key);
				if (DescIndex == GRenderDataInvalidIndex)
				{
					// Only data a pass named is created. An unknown key means a tag was read
					// before its description was registered.
					continue;
				}
				const FRenderDataDesc& Desc = FRenderDataRegistry::GetDesc(DescIndex);
				const IRenderDataProvider* Provider = FRenderDataRegistry::FindProvider(Desc.Provider);
				if (Provider == nullptr)
				{
					continue;
				}
				TUniquePtr<FRenderDataEntry> NewEntry = EMemory::MakeUnique<FRenderDataEntry>();
				NewEntry->Desc		= &Desc;
				NewEntry->Provider	= Provider;
				NewEntry->Key		= Key;
				Provider->Declare(Desc.Params, UsedSize, NewEntry->Layout);
				Entries.Add(EMemory::Move(NewEntry));
				Entry = FindEntry(Key);
			}
			if (Entry == nullptr)
			{
				continue;
			}

			// A work list derives from this frame's visible list, so a second Ensure in the
			// same frame would repeat the whole filter. Every provider is idempotent, and the
			// entry already holds this frame's result.
			if (Entry->LastBuildFrame == InFrameIndex)
			{
				continue;
			}
			Entry->LastBuildFrame = InFrameIndex;
			Entry->bWritten		= FALSE;
			Entry->WorkList		= nullptr;
			// Data the view does not own comes from the view itself: a shadow view's depth is
			// its parent's atlas tile. The entry keeps the declaration's layout and exposes the
			// external resource; nothing is allocated for it.
			IRRHITexture* ExternalTexture = nullptr;
			if ((InView != nullptr) && (InView->ResolveExternalViewData(Key, ExternalTexture) != FALSE))
			{
				Entry->ResolvedTexture = ExternalTexture;
				continue;
			}
			IRRHITexture* ResolvedTexture = nullptr;
			FRenderDataBuildContext Context;
			Context.Desc			= Entry->Desc;
			Context.Layout			= &(Entry->Layout);
			Context.RenderDevice	= InRenderDevice;
			Context.View			= InView;
			Context.ViewSize		= UsedSize;
			Context.FrameIndex		= InFrameIndex;
			Context.bNeedStencil	= InIsNeedStencil;
			Context.Texture			= &(Entry->Texture);
			Context.Buffer			= &(Entry->Buffer);
			Context.WorkList		= &(Entry->WorkList);
			Context.WorkListOwner	= &(Entry->OwnedWorkList);
			Context.ResolvedTexture	= &ResolvedTexture;
			Context.Renderer		= InRenderer;
			Entry->Provider->Build(Context);

			Entry->ResolvedTexture = ((ResolvedTexture != nullptr)
				? ResolvedTexture
				: (((Entry->Layout.ResourceType == ERenderDataResourceType::RENDER_DATA_RESOURCE_TEXTURE)
					&& (Entry->Texture.IsRenderResourceValid() != FALSE)) ? Entry->Texture.Texture : nullptr));
		}
	}
	void FRenderDataTable::Release(IRRHIDevice* InDevice)
	{
		// The entries are rebuilt from the layout on the next Ensure; each one hands its
		// targets back through the device first.
		for (UINT32 EntryIndex = 0u, EntryNum = Entries.Num<UINT32>(); EntryIndex < EntryNum; EntryIndex++)
		{
			ReleaseEntry(EMemory::GetPtr(Entries[EntryIndex]), InDevice);
		}
		Entries.Empty();
		Size		= Vector2Int::Zero();
		NeedStencil	= FALSE;
	}
	void FRenderDataTable::Release()
	{
		Release(nullptr);
	}
	IRRHITexture* FRenderDataTable::GetTexture(const UINT32 InKey)
	{
		const FRenderDataEntry* Entry = FindEntry(InKey);
		return ((Entry != nullptr) ? Entry->ResolvedTexture : nullptr);
	}
	RRHIStructuredBuffer* FRenderDataTable::GetBuffer(const UINT32 InKey)
	{
		FRenderDataEntry* Entry = FindEntry(InKey);
		if ((Entry == nullptr) || (Entry->Buffer.IsRenderResourceValid() == FALSE))
		{
			return nullptr;
		}
		return &(Entry->Buffer);
	}
	RViewWorkList* FRenderDataTable::GetWorkList(const UINT32 InKey)
	{
		const FRenderDataEntry* Entry = FindEntry(InKey);
		return ((Entry != nullptr) ? Entry->WorkList : nullptr);
	}
	BOOL32 FRenderDataTable::IsWritten(const UINT32 InKey) const
	{
		const FRenderDataEntry* Entry = FindEntry(InKey);
		return (((Entry != nullptr) && (Entry->bWritten != FALSE)) ? TRUE : FALSE);
	}
	void FRenderDataTable::MarkWritten(const UINT32 InKey, const BOOL32 InIsWritten)
	{
		FRenderDataEntry* Entry = FindEntry(InKey);
		if (Entry != nullptr)
		{
			Entry->bWritten = InIsWritten;
		}
	}
	const Vector2Int& FRenderDataTable::GetSize() const
	{
		return Size;
	}
	FRenderDataEntry* FRenderDataTable::FindEntry(const UINT32 InKey)
	{
		for (UINT32 Index = 0u, Num = Entries.Num<UINT32>(); Index < Num; Index++)
		{
			FRenderDataEntry* Entry = EMemory::GetPtr(Entries[Index]);
			if ((Entry != nullptr) && (Entry->Key == InKey))
			{
				return Entry;
			}
		}
		return nullptr;
	}
	const FRenderDataEntry* FRenderDataTable::FindEntry(const UINT32 InKey) const
	{
		for (UINT32 Index = 0u, Num = Entries.Num<UINT32>(); Index < Num; Index++)
		{
			const FRenderDataEntry* Entry = EMemory::GetPtr(Entries[Index]);
			if ((Entry != nullptr) && (Entry->Key == InKey))
			{
				return Entry;
			}
		}
		return nullptr;
	}
	BOOL32 FRenderDataTable::ContainsKey(const UINT32* InDataKeys, const UINT32 InDataNum, const UINT32 InKey)
	{
		for (UINT32 Index = 0u; Index < InDataNum; Index++)
		{
			if (InDataKeys[Index] == InKey)
			{
				return TRUE;
			}
		}
		return FALSE;
	}

}	// namespace PigeonEngine
