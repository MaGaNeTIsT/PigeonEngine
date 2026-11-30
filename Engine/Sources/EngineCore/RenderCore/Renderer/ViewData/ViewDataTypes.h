#pragma once

#include <CoreMinimal.h>
#include <RenderCommon.h>

namespace PigeonEngine
{

	/*
	* Render data: the images, buffers and work lists a scope owns and its passes read or write.
	*
	* An identity is a typed id rather than a shared enum, so adding one piece of data never
	* edits a list another module owns. The id is the compile time hash of its own path, and
	* the registry maps that hash to the description that says how the data is created.
	*/

	enum ERenderDataAccessType : UINT8
	{
		RENDER_DATA_ACCESS_READ = 0,
		RENDER_DATA_ACCESS_WRITE
	};

	// Which table owns the data. A view table follows its view; the frame table follows the
	// frame and is the only place a world level pass can publish data.
	enum ERenderDataScopeType : UINT8
	{
		RENDER_DATA_SCOPE_VIEW = 0,
		RENDER_DATA_SCOPE_FRAME
	};

	// Whether the data is owned by the scope or supplied from its domain (the device output, a
	// shadow view's atlas tile). A provider that supplies one writes the resolved texture.
	enum ERenderDataResourceType : UINT8
	{
		RENDER_DATA_RESOURCE_TEXTURE = 0,
		RENDER_DATA_RESOURCE_BUFFER,
		RENDER_DATA_RESOURCE_WORK_LIST,
		// No resource at all: the entry exposes only its written flag. A pass uses it to order
		// itself against another pass when the real data lives on a proxy.
		RENDER_DATA_RESOURCE_MARKER
	};

	enum ERenderDataSizeType : UINT8
	{
		// The view's own viewport.
		RENDER_DATA_SIZE_VIEW = 0,
		// The viewport multiplied by the params' scale.
		RENDER_DATA_SIZE_SCALED,
		// The params' explicit width and height.
		RENDER_DATA_SIZE_FIXED
	};

	PE_CONSTEXPR_STATIC const CHAR* GRenderDataProviderTexture2D = "Texture2D";
	PE_CONSTEXPR_STATIC const CHAR* GRenderDataProviderVisibleWorkList = "VisibleWorkList";
	PE_CONSTEXPR_STATIC const CHAR* GRenderDataProviderFilteredWorkList = "FilteredWorkList";
	PE_CONSTEXPR_STATIC const CHAR* GRenderDataProviderStructuredBuffer = "StructuredBuffer";
	// Data whose resource the renderer owns rather than the view: the device output.
	PE_CONSTEXPR_STATIC const CHAR* GRenderDataProviderDeviceOutput = "DeviceOutput";
	// No resource at all: a dependency marker whose written flag is the value.
	PE_CONSTEXPR_STATIC const CHAR* GRenderDataProviderMarker = "Marker";

	// FNV-1a over the path. A compile time hash keeps an id a type instead of a registry index,
	// so a pass states what it reads before anything has been registered.
	PE_NODISCARD constexpr UINT32 MakeRenderDataKey(const CHAR* InPath) noexcept
	{
		UINT32 Key = 2166136261u;
		for (UINT32 Index = 0u; InPath[Index] != '\0'; Index++)
		{
			Key ^= static_cast<UINT32>(static_cast<UINT8>(InPath[Index]));
			Key *= 16777619u;
		}
		return Key;
	}

	/*
	* The identity of one view data. Every data declares a tag of its own, so two tags that
	* reach for the same name meet at the registry instead of silently sharing a slot.
	*/
	template<typename _TTagType>
	struct TRenderDataId
	{
		using FTagType = _TTagType;

		PE_NODISCARD static constexpr UINT32 GetKey() noexcept
		{
			return MakeRenderDataKey(_TTagType::Name);
		}
	};

	// What a provider reads from the description. Every provider interprets the fields its
	// resource type has a use for; the rest stay at their defaults.
	struct FRenderDataParams
	{
		ERenderDataSizeType	SizeType			= ERenderDataSizeType::RENDER_DATA_SIZE_VIEW;
		FLOAT				SizeScaleX			= 1.f;
		FLOAT				SizeScaleY			= 1.f;
		UINT32				FixedWidth			= 0u;
		UINT32				FixedHeight			= 0u;
		// Texture. FORMAT_UNKNOWN with DepthBits set is the engine's depth resource form.
		RFormatType			Format				= RFormatType::FORMAT_UNKNOWN;
		UINT8				BindFlags			= 0u;
		UINT32				DepthBits			= 0u;
		BOOL32				bHasStencil			= FALSE;
		Color4				ClearColor			= Color4(0.f, 0.f, 0.f, 0.f);
		// Structured buffer.
		UINT32				ElementStride		= 0u;
		UINT32				ElementCapacity		= 0u;
		// Filtered work list.
		UINT64				PrimitiveCategoryMask = 0ull;
		UINT64				FilterFlags			= 0ull;
		// The pass a filtered list belongs to, as its ERenderPassType value. The provider runs
		// the same draw filter a pass applies, so the list and the pass cannot disagree.
		UINT32				OwnerPassType		= 0xffffffffu;
	};

	struct FRenderDataDesc
	{
		// The path this data is registered under, and the name a duplicate collides on.
		const CHAR*				Path		= nullptr;
		// Which provider creates it, by registered name.
		EName					Provider;
		FRenderDataParams		Params;
		ERenderDataScopeType	Scope		= ERenderDataScopeType::RENDER_DATA_SCOPE_VIEW;
		// TRUE for data a frame system supplies instead of a pass, such as the light lists. A
		// read of an external key needs no producer pass.
		BOOL32					bIsExternal	= FALSE;
	};

	/*
	* One read or write a pass declares. It states a direction and a scope and nothing else:
	* where a read comes from is the dependency resolver's question, not the pass's.
	*/
	struct FRenderDataAccess
	{
		constexpr FRenderDataAccess() noexcept = default;
		template<typename _TTagType>
		constexpr FRenderDataAccess(const TRenderDataId<_TTagType> InId, const ERenderDataAccessType InAccess
			, const ERenderDataScopeType InScope = ERenderDataScopeType::RENDER_DATA_SCOPE_VIEW) noexcept
			: DataKey(TRenderDataId<_TTagType>::GetKey()), Access(InAccess), Scope(InScope)
		{
		}

		UINT32					DataKey	= 0u;
		ERenderDataAccessType	Access	= ERenderDataAccessType::RENDER_DATA_ACCESS_READ;
		ERenderDataScopeType	Scope	= ERenderDataScopeType::RENDER_DATA_SCOPE_VIEW;
	};

	// What a provider states about the data before it builds it, so a caller can size or
	// reject the allocation without creating anything.
	struct FRenderDataLayout
	{
		ERenderDataResourceType	ResourceType	= ERenderDataResourceType::RENDER_DATA_RESOURCE_TEXTURE;
		RFormatType				Format			= RFormatType::FORMAT_UNKNOWN;
		UINT8					BindFlags		= 0u;
		UINT32					DepthBits		= 0u;
		BOOL32					bHasStencil		= FALSE;
		UINT32					ElementStride	= 0u;
		UINT32					ElementCapacity	= 0u;
		Vector2Int				TextureSize		= Vector2Int::Zero();
	};

}	// namespace PigeonEngine
