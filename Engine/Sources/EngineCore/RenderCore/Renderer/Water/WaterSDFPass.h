#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>
#include <Renderer/RenderPass.h>

namespace PigeonEngine
{

	class RWaterBodySceneProxy;

	/*
	* The water body's own signed distance field. It is requested on demand by the water
	* feature when a body's ground or domain changed; the pass prepares the dirty bodies and
	* records their JFA seed, step and resolve dispatches.
	*/
	class FWaterSDFPass final : public FRenderPass
	{
	public:
		FWaterSDFPass();
	public:
		virtual void	PrepareFrame(FFrameRenderData& InFrameData, const FFrameRenderContext& InContext) const override;
		virtual void	Dispatch(FPassViewContext& InContext) const override;

	private:
		// The bodies that prepared a new field this frame. Record runs after Prepare, so the
		// list is the only handoff between the two.
		mutable TArray<RWaterBodySceneProxy*> PendingBodies;

	};

}	// namespace PigeonEngine
