#include "WaterSDFPass.h"

#include <RenderProxy/WaterBodySceneProxy.h>
#include <Renderer/RenderScene.h>
#include <Renderer/ScenePass.h>
#include <Renderer/SceneRenderer.h>
#include <Renderer/Water/WaterSimulationSystem.h>
#include <RHI/IRCommandList.h>
#include <RHI/IRRHIDevice.h>

namespace PigeonEngine
{

	FWaterSDFPass::FWaterSDFPass()
		: FRenderPass(FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_WATER_SDF))
	{
	}

	void FWaterSDFPass::PrepareFrame(FFrameRenderData& InFrameData, const FFrameRenderContext& InContext) const
	{
		PendingBodies.SetNum(0);
		if ((InContext.Scene == nullptr) || (InContext.Renderer == nullptr))
		{
			return;
		}
		RWaterSimulationSystem& Water = InContext.Scene->GetWaterSimulationSystem();
		if (Water.IsWaterEnabled() == FALSE)
		{
			return;
		}
		IRRHIDevice* RenderDevice = InFrameData.GetRenderDevice();
		if (RenderDevice == nullptr)
		{
			return;
		}

		const TArray<RWaterBodySceneProxy*>& Bodies = Water.GetBodies();
		for (UINT32 BodyIndex = 0u, BodyNum = Bodies.Num<UINT32>(); BodyIndex < BodyNum; BodyIndex++)
		{
			RWaterBodySceneProxy* Body = Bodies[BodyIndex];
			if (Body == nullptr)
			{
				continue;
			}
			RWaterBody& WaterBody = Body->GetBody();
			if (WaterBody.PrepareSDF(RenderDevice, *InContext.Renderer) == FALSE)
			{
				continue;
			}
			if (WaterBody.IsSDFPending() != FALSE)
			{
				PendingBodies.Add(Body);
			}
		}
	}

	void FWaterSDFPass::Dispatch(FPassViewContext& InContext) const
	{
		if ((InContext.CommandList == nullptr) || (InContext.Renderer == nullptr))
		{
			return;
		}
		for (UINT32 BodyIndex = 0u, BodyNum = PendingBodies.Num<UINT32>(); BodyIndex < BodyNum; BodyIndex++)
		{
			RWaterBodySceneProxy* Body = PendingBodies[BodyIndex];
			if (Body != nullptr)
			{
				Body->GetBody().RecordSDF(InContext.CommandList);
			}
		}
		PendingBodies.SetNum(0);
	}

}	// namespace PigeonEngine
