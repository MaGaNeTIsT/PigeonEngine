#include "WaterSimulationPass.h"

#include <RenderProxy/WaterBodySceneProxy.h>
#include <RenderProxy/WaterModifierSceneProxy.h>
#include <Renderer/RenderScene.h>
#include <Renderer/ScenePass.h>
#include <Renderer/SceneRenderer.h>
#include <Renderer/Water/WaterSimulationSystem.h>
#include <RHI/IRCommandList.h>
#include <RHI/IRRHIDevice.h>

namespace PigeonEngine
{

	FWaterSimulationPass::FWaterSimulationPass()
		: FRenderPass(FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_WATER_SIMULATE))
	{
	}

	void FWaterSimulationPass::PrepareFrame(FFrameRenderData& InFrameData, const FFrameRenderContext& InContext) const
	{
		if ((InContext.Scene == nullptr) || (InContext.Renderer == nullptr))
		{
			PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("FWaterSimulationPass: the frame has no scene or renderer.")), ((InContext.Scene != nullptr) && (InContext.Renderer != nullptr)));
			return;
		}
		RWaterSimulationSystem& Water = InContext.Scene->GetWaterSimulationSystem();
		if (Water.IsWaterEnabled() == FALSE)
		{
			// The switch may have been turned off after this frame's root request was
			// collected; it still closes the stage before anything lapses or prepares.
			FWorldOutputStatus Status;
			Status.State = EWorldOutputStateType::WORLD_OUTPUT_STATE_DISABLED;
			Water.PublishOutputStatus(InContext.Scene->GetWorldRenderManager(), Status);
			return;
		}

		IRRHIDevice* RenderDevice = InFrameData.GetRenderDevice();
		if (RenderDevice == nullptr)
		{
			PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("FWaterSimulationPass: the frame has no render device.")), (RenderDevice != nullptr));
			FWorldOutputStatus Status;
			Status.State = EWorldOutputStateType::WORLD_OUTPUT_STATE_FAILED;
			Water.PublishOutputStatus(InContext.Scene->GetWorldRenderManager(), Status);
			return;
		}

		// Component updates are applied before the render Prepare, so the pause state read
		// here is this frame's. The lapse runs once per world frame before any body prepares.
		Water.BeginFrameBodies();

		for (UINT32 ModifierIndex = 0u, ModifierNum = Water.GetModifiers().Num<UINT32>(); ModifierIndex < ModifierNum; ModifierIndex++)
		{
			RWaterModifierSceneProxy* Modifier = Water.GetModifiers()[ModifierIndex];
			if (Modifier != nullptr)
			{
				Modifier->Prepare(InContext.DeltaTime);
			}
		}
		Water.RecomputeAssociations();

		BOOL32 bAnyEnabled = FALSE;
		BOOL32 bAnyValid = FALSE;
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
			const BOOL32 bIsEnabled = WaterBody.IsEnabled();
			WaterBody.Prepare(RenderDevice, *InContext.Renderer, InFrameData.GetFrameDeltaTime());
			if (bIsEnabled != FALSE)
			{
				bAnyEnabled = TRUE;
			}
			if (WaterBody.IsSimulationValid() != FALSE)
			{
				bAnyValid = TRUE;
			}
		}

		FWorldOutputStatus Status;
		if ((Water.IsWaterEnabled() == FALSE) || (Water.GetBodyNum() == 0u))
		{
			Status.State = EWorldOutputStateType::WORLD_OUTPUT_STATE_DISABLED;
		}
		else if (bAnyEnabled == FALSE)
		{
			// Every body is paused. The frozen image stays drawable while the feature keeps
			// it; flipping the switch closes the output for the stop-and-hide semantics.
			Status.State = EWorldOutputStateType::WORLD_OUTPUT_STATE_PAUSED;
			Status.bHasDrawableOutput = ((Water.IsDrawPausedOutput() != FALSE) && (bAnyValid != FALSE)) ? TRUE : FALSE;
		}
		else if (bAnyValid != FALSE)
		{
			Status.State = EWorldOutputStateType::WORLD_OUTPUT_STATE_READY;
			Status.bHasDrawableOutput = TRUE;
		}
		else
		{
			// A body that cannot prepare yet is waiting for its programs or resources; the
			// Pending timeout is what reports it if the wait never ends.
			Status.State = EWorldOutputStateType::WORLD_OUTPUT_STATE_PENDING;
		}
		Water.PublishOutputStatus(InContext.Scene->GetWorldRenderManager(), Status);
	}

	void FWaterSimulationPass::Dispatch(FPassViewContext& InContext) const
	{
		RScene* Scene = ((InContext.Renderer != nullptr) ? InContext.Renderer->GetRenderScene() : nullptr);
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
	}

}	// namespace PigeonEngine
