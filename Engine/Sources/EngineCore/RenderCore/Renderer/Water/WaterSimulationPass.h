#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>
#include <Renderer/RenderPass.h>

namespace PigeonEngine
{

	class RSceneRenderer;

	/*
	* The world level simulation: one step per frame over the manager's bodies. It only
	* drives each body's Prepare and records the prepared steps.
	*/
	class FWaterSimulationPass final : public FRenderPass
	{
	public:
		explicit FWaterSimulationPass(RSceneRenderer* InRenderer);
	public:
		virtual BOOL32	ShouldRunFrame(const FFrameRenderContext& InContext) const override;
		virtual void	PrepareFrame(FFrameRenderData& InFrameData, const FFrameRenderContext& InContext) const override;
		virtual void	Dispatch(FPassViewContext& InContext) const override;

	private:
		RSceneRenderer*	Renderer;

	};

}	// namespace PigeonEngine
