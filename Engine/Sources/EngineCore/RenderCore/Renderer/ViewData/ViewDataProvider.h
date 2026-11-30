#pragma once

#include <CoreMinimal.h>
#include <RHI/RHIResources.h>
#include <Renderer/ViewWorkList.h>
#include <Renderer/ViewData/ViewDataTypes.h>

namespace PigeonEngine
{

	class RViewProxy;
	class IRRHIDevice;
	class IRRHITexture;
	class RSceneRenderer;

	/*
	* What a provider builds into. The resource slots belong to the table entry the caller
	* owns; a provider fills the ones its resource type uses and leaves the rest alone.
	*
	* View is null for frame data. A marker provider reads none of the resource slots and
	* writes none of them; the entry's written flag is the whole value.
	*/
	struct FRenderDataBuildContext
	{
		const FRenderDataDesc*			Desc				= nullptr;
		const FRenderDataLayout*		Layout				= nullptr;
		IRRHIDevice*					RenderDevice		= nullptr;
		RViewProxy*						View				= nullptr;
		Vector2Int						ViewSize			= Vector2Int::Zero();
		// The renderer's frame stamp, handed to a filter rule that caches per frame.
		UINT64							FrameIndex			= 0ull;
		// The view stencil setting. A depth target's stencil flag follows the view, not the
		// description: one renderer wide switch decides it for every view of the frame.
		BOOL32							bNeedStencil		= FALSE;
		RRHIRenderTexture2D*			Texture				= nullptr;
		RRHIStructuredBuffer*			Buffer				= nullptr;
		// The work list the entry exposes. A provider either points it at a list the view
		// already owns or creates one through WorkListOwner, which the table then owns.
		RViewWorkList**			WorkList			= nullptr;
		TUniquePtr<RViewWorkList>*	WorkListOwner		= nullptr;
		// Data the view does not own: the device output, a shadow view's atlas tile. A provider
		// that supplies one leaves the wrapper slots alone and writes the resolved texture here.
		IRRHITexture**			ResolvedTexture		= nullptr;
		// The renderer recording the frame, for data whose resource is frame owned rather than
		// view owned (the device output).
		RSceneRenderer*			Renderer			= nullptr;
	};

	/*
	* Creates one kind of view data. Declare states the resource kind and its creation
	* parameters; Build creates it. Both are idempotent: the table calls them once per frame
	* on data that already exists, and the provider keeps what still matches.
	*/
	class IRenderDataProvider
	{
	public:
		virtual ~IRenderDataProvider() = default;

		virtual void	Declare(const FRenderDataParams& InParams, const Vector2Int& InViewSize, FRenderDataLayout& OutLayout) const = 0;
		virtual void	Build(const FRenderDataBuildContext& InContext) const = 0;
	};

}	// namespace PigeonEngine
