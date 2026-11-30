#pragma once

#include <Renderer/ViewData/ViewDataProvider.h>

namespace PigeonEngine
{

	// A render target or shader readable image, sized from the view or from the description.
	class FTexture2DRenderDataProvider final : public IRenderDataProvider
	{
	public:
		virtual void	Declare(const FRenderDataParams& InParams, const Vector2Int& InViewSize, FRenderDataLayout& OutLayout) const override;
		virtual void	Build(const FRenderDataBuildContext& InContext) const override;
	};

	/*
	* A work list. The visible list points at the list the view already owns, because the
	* collection fills that one; a filtered list is created from the view's visible list and
	* owned by the entry.
	*/
	class FWorkListRenderDataProvider final : public IRenderDataProvider
	{
	public:
		virtual void	Declare(const FRenderDataParams& InParams, const Vector2Int& InViewSize, FRenderDataLayout& OutLayout) const override;
		virtual void	Build(const FRenderDataBuildContext& InContext) const override;
	};

	// A fixed capacity structured buffer. Its stride and capacity come from the description.
	class FStructuredBufferRenderDataProvider final : public IRenderDataProvider
	{
	public:
		virtual void	Declare(const FRenderDataParams& InParams, const Vector2Int& InViewSize, FRenderDataLayout& OutLayout) const override;
		virtual void	Build(const FRenderDataBuildContext& InContext) const override;
	};

	/*
	* A dependency marker. It owns no resource; the entry's written flag is the value. A world
	* level pass that publishes data owned by a proxy uses one to order its consumer.
	*/
	class FMarkerRenderDataProvider final : public IRenderDataProvider
	{
	public:
		virtual void	Declare(const FRenderDataParams& InParams, const Vector2Int& InViewSize, FRenderDataLayout& OutLayout) const override;
		virtual void	Build(const FRenderDataBuildContext& InContext) const override;
	};

/*
* The device output of the view that owns it. The texture belongs to the renderer - the window
* back buffer or the renderer's offscreen target - so this provider only asks it for the sink
* the view states; the view owns no resource of its own for it.
*/
class FDeviceOutputRenderDataProvider final : public IRenderDataProvider
{
public:
	virtual void	Declare(const FRenderDataParams& InParams, const Vector2Int& InViewSize, FRenderDataLayout& OutLayout) const override;
	virtual void	Build(const FRenderDataBuildContext& InContext) const override;
};

}	// namespace PigeonEngine
