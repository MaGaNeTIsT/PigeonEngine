#include "WaterSimulationPass.h"

#include <RenderProxy/WaterBodySceneProxy.h>
#include <RenderProxy/WaterModifierSceneProxy.h>
#include <Renderer/RenderScene.h>
#include <Renderer/ScenePass.h>
#include <Renderer/SceneRenderer.h>
#include <Renderer/Water/RWaterSimulationSystem.h>
#include <Renderer/Water/WaterRenderData.h>
#include <RHI/IRCommandList.h>
#include <RHI/IRRHIDevice.h>

namespace PigeonEngine
{

	FWaterSimulationPass::FWaterSimulationPass(RSceneRenderer* InRenderer)
		: FRenderPass(FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_WATER_SIMULATE))
		, Renderer(InRenderer)
	{
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("FWaterSimulationPass: a pass needs its renderer.")), (Renderer != nullptr));
	}

	BOOL32 FWaterSimulationPass::ShouldRunFrame(const FFrameRenderContext& InContext) const
	{
		if ((InContext.Scene == nullptr) || (Renderer == nullptr))
		{
			return FALSE;
		}
		if (InContext.Scene->GetWaterSimulationSystem().GetBodyNum() == 0u)
		{
			return FALSE;
		}
		// The world level simulation belongs to the window renderer. A secondary offscreen
		// renderer reads the same body state without stepping it a second time.
		return Renderer->IsWindowOutput();
	}

	void FWaterSimulationPass::PrepareFrame(FFrameRenderData& InFrameData, const FFrameRenderContext& InContext) const
	{
		if (InContext.Scene == nullptr)
		{
			return;
		}
		IRRHIDevice* RenderDevice = InFrameData.GetRenderDevice();
		if (RenderDevice == nullptr)
		{
			return;
		}
		RWaterSimulationSystem& Water = InContext.Scene->GetWaterSimulationSystem();

		for (UINT32 ModifierIndex = 0u, ModifierNum = Water.GetModifiers().Num<UINT32>(); ModifierIndex < ModifierNum; ModifierIndex++)
		{
			RWaterModifierSceneProxy* Modifier = Water.GetModifiers()[ModifierIndex];
			if (Modifier != nullptr)
			{
				Modifier->Prepare(InContext.DeltaTime);
			}
		}
		Water.RecomputeAssociations();

		const TArray<RWaterBodySceneProxy*>& Bodies = Water.GetBodies();
		for (UINT32 BodyIndex = 0u, BodyNum = Bodies.Num<UINT32>(); BodyIndex < BodyNum; BodyIndex++)
		{
			RWaterBodySceneProxy* Body = Bodies[BodyIndex];
			if (Body == nullptr)
			{
				continue;
			}
			RWaterBody& WaterBody = Body->GetBody();
			WaterBody.ApplyEffectiveModifiers(Water.GetEffectiveModifiers(*Body), Water.GetEffectiveModifierRevision(*Body));
			WaterBody.Prepare(RenderDevice, *Renderer, InFrameData.GetFrameDeltaTime());
		}
	}

	void FWaterSimulationPass::Dispatch(FPassViewContext& InContext) const
	{
		RScene* Scene = ((Renderer != nullptr) ? Renderer->GetRenderScene() : nullptr);
		if ((InContext.CommandList != nullptr) && (Scene != nullptr))
		{
			RWaterSimulationSystem& Water = Scene->GetWaterSimulationSystem();
			const TArray<RWaterBodySceneProxy*>& Bodies = Water.GetBodies();
			for (UINT32 BodyIndex = 0u, BodyNum = Bodies.Num<UINT32>(); BodyIndex < BodyNum; BodyIndex++)
			{
				RWaterBodySceneProxy* Body = Bodies[BodyIndex];
				if (Body != nullptr)
				{
					Body->GetBody().RecordPreparedSteps(InContext.CommandList);
				}
			}
		}
		if (InContext.FrameSceneData != nullptr)
		{
			InContext.FrameSceneData->MarkWritten(FWaterSimulationReadyId::GetKey(), TRUE);
		}
	}

}	// namespace PigeonEngine
