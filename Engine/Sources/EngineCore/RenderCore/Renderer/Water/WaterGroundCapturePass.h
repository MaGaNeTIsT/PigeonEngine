#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>
#include <Renderer/RenderPass.h>

namespace PigeonEngine
{

	class RSceneRenderer;
	class RWaterBodySceneProxy;

	/*
	* The world level ground conversion: one top-down capture request per body, its depth
	* converted into the body's ground texture. Publishes the GroundReady marker.
	*/
	class FWaterGroundCapturePass final : public FRenderPass
	{
	public:
		explicit FWaterGroundCapturePass(RSceneRenderer* InRenderer);
	public:
		virtual void	DeclareViewRequests(const FViewRequestContext& InContext, TArray<FViewRequest>& OutRequests) const override;
		virtual void	PrepareFrame(FFrameRenderData& InFrameData, const FFrameRenderContext& InContext) const override;
		virtual void	Dispatch(FPassViewContext& InContext) const override;

	private:
		RSceneRenderer*	Renderer;
		mutable TMap<ObjectIdentityType, UINT64>	CaptureRequestKeys;
		mutable TArray<RWaterBodySceneProxy*>		PendingCaptures;

	};

}	// namespace PigeonEngine
