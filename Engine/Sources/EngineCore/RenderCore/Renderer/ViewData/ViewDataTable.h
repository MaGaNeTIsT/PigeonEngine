#pragma once

#include <Renderer/ViewData/ViewDataProvider.h>

namespace PigeonEngine
{

	class RSceneRenderer;

	// One piece of data a view owns. The table owns the resource the provider created and the
	// resolved handle every consumer binds, so a consumer never reaches for the RHI object.
	struct FRenderDataEntry
	{
		const FRenderDataDesc*			Desc			= nullptr;
		const IRenderDataProvider*		Provider		= nullptr;
		UINT32							Key				= 0u;
		FRenderDataLayout					Layout;
		// The frame the entry was last built for. A filtered work list is derived from the
		// frame's visible list, so a second Ensure in the same frame must not rebuild it.
		UINT64							LastBuildFrame	= 0ull;
		RRHIRenderTexture2D				Texture;
		IRRHITexture*					ResolvedTexture	= nullptr;
		RRHIStructuredBuffer			Buffer;
		// Set when a pass recorded a write into this data this frame. A reader uses it to skip
		// a resource whose producer did not run instead of sampling stale contents.
		BOOL32							bWritten		= FALSE;
		RViewWorkList*				WorkList		= nullptr;
		TUniquePtr<RViewWorkList>	OwnedWorkList;
	};

	/*
	* The data table of one view.
	*
	* The table is built from the data the view's enabled passes read or write: a written
	* target is still a target, even when nothing in the view samples it (a reserved MRT slot
	* is the case that makes this matter). A target supplied from outside the view's passes -
	* a shadow view's atlas tile - is not allocated at all.
	*/
	class FRenderDataTable final
	{
	public:
		FRenderDataTable();
		~FRenderDataTable();

		FRenderDataTable(const FRenderDataTable&) = delete;
		FRenderDataTable& operator=(const FRenderDataTable&) = delete;

	public:
		// Rebuilds the table for one view. InDataKeys is the set of data the view reads; an
		// entry survives while its key stays in that set and its resource still fits the view.
		void	Ensure(const UINT32* InDataKeys, UINT32 InDataNum, IRRHIDevice* InRenderDevice
			, RViewProxy* InView, const Vector2Int& InViewSize, BOOL32 InIsNeedStencil
			, RSceneRenderer* InRenderer, UINT64 InFrameIndex);
		// Releases every resource through InDevice and forgets every entry. Called when the
		// view goes away.
		void	Release(IRRHIDevice* InDevice);
		// Same without a device: the handles are dropped. The shutdown fallback.
		void	Release();

	public:
		PE_NODISCARD IRRHITexture*			GetTexture(const UINT32 InKey);
		PE_NODISCARD RRHIStructuredBuffer*		GetBuffer(const UINT32 InKey);
		PE_NODISCARD RViewWorkList*	GetWorkList(const UINT32 InKey);
		PE_NODISCARD BOOL32					IsWritten(const UINT32 InKey) const;
		void								MarkWritten(const UINT32 InKey, BOOL32 InIsWritten);

		template<typename _TTagType>
		PE_NODISCARD IRRHITexture* GetTexture()
		{
			return GetTexture(TRenderDataId<_TTagType>::GetKey());
		}
		template<typename _TTagType>
		PE_NODISCARD RViewWorkList* GetWorkList()
		{
			return GetWorkList(TRenderDataId<_TTagType>::GetKey());
		}

		PE_NODISCARD const Vector2Int&	GetSize() const;

	private:
		PE_NODISCARD FRenderDataEntry*	FindEntry(const UINT32 InKey);
		PE_NODISCARD const FRenderDataEntry*	FindEntry(const UINT32 InKey) const;
		PE_NODISCARD static BOOL32		ContainsKey(const UINT32* InDataKeys, UINT32 InDataNum, UINT32 InKey);

	private:
		TArray<TUniquePtr<FRenderDataEntry>>	Entries;
		Vector2Int							Size		= Vector2Int::Zero();
		BOOL32								NeedStencil	= FALSE;
	};

}	// namespace PigeonEngine
