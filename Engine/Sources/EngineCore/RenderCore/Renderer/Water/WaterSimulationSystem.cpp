#include "WaterSimulationSystem.h"

#include <algorithm>

#include <RenderProxy/WaterBodySceneProxy.h>
#include <RenderProxy/WaterModifierSceneProxy.h>
#include <Renderer/RenderScene.h>
#include <Renderer/ScenePass.h>
#include <Renderer/Water/WaterGroundCapturePass.h>
#include <Renderer/Water/WaterSDFPass.h>
#include <Renderer/Water/WaterSimulationPass.h>
#if !(ENGINE_SHIPPING_MODE)
#include <Development/EditorLogManager.h>
#endif	// !(ENGINE_SHIPPING_MODE)

namespace PigeonEngine
{

#if !(ENGINE_SHIPPING_MODE)
	PE_CONSTEXPR_STATIC const UINT32 GWaterPendingWarnFrameCount = 60u;
#endif	// !(ENGINE_SHIPPING_MODE)

	void RWaterSimulationSystem::Init(RWorldRenderManager& InManager)
	{
		InManager.RegisterFeature(this);
		if (bPassesRegistered == FALSE)
		{
			InManager.RegisterPass(EMemory::MakeUnique<FWaterGroundCapturePass>());
			InManager.RegisterPass(EMemory::MakeUnique<FWaterSDFPass>());
			InManager.RegisterPass(EMemory::MakeUnique<FWaterSimulationPass>());
			bPassesRegistered = TRUE;
		}
	}

	void RWaterSimulationSystem::Uninit(RWorldRenderManager& InManager)
	{
		InManager.UnregisterFeature(this);
	}

	void RWaterSimulationSystem::BeginWorldFrame(const FWorldFrameContext& InContext, TArray<FWorldRenderRequest>& OutRequests)
	{
		const BOOL32 bHasBodies = ((bWaterEnabled != FALSE) && (GetBodyNum() > 0u)) ? TRUE : FALSE;
		const FRenderPassDesc& SimulationDesc = FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_WATER_SIMULATE);
		FWorldRenderRequest Request;
		Request.Key = EName(SimulationDesc.PassName);
		Request.bRequested = bHasBodies;
		OutRequests.Add(Request);

		// The SDF pass reads the previous frame's surface, so a body only asks for it once the
		// simulation has produced a valid image. The request is aggregated here; the body keeps
		// the dirty and valid state.
		BOOL32 bAnySDFDirty = FALSE;
		if (bHasBodies != FALSE)
		{
			for (UINT32 BodyIndex = 0u, BodyNum = Bodies.Num<UINT32>(); BodyIndex < BodyNum; BodyIndex++)
			{
				RWaterBodySceneProxy* Body = Bodies[BodyIndex];
				if ((Body != nullptr) && (Body->GetBody().NeedsSDFGeneration() != FALSE))
				{
					bAnySDFDirty = TRUE;
					break;
				}
			}
		}
		const FRenderPassDesc& SDFDesc = FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_WATER_SDF);
		FWorldRenderRequest SDFRequest;
		SDFRequest.Key = EName(SDFDesc.PassName);
		SDFRequest.bRequested = bAnySDFDirty;
		OutRequests.Add(SDFRequest);

		// A frame with no simulation request has no output to publish later. The status is
		// explicit so a view pass can tell "off" from "not prepared yet".
		if ((InContext.Scene != nullptr) && ((bWaterEnabled == FALSE) || (GetBodyNum() == 0u)))
		{
			FWorldOutputStatus Status;
			Status.State = EWorldOutputStateType::WORLD_OUTPUT_STATE_DISABLED;
			Status.bHasDrawableOutput = FALSE;
			PublishOutputStatus(InContext.Scene->GetWorldRenderManager(), Status);
		}
	}

	void RWaterSimulationSystem::PublishOutputStatus(RWorldRenderManager& InManager, const FWorldOutputStatus& InStatus)
	{
		InManager.PublishOutputStatus(GetWaterSimulationOutputKey(), InStatus);

#if !(ENGINE_SHIPPING_MODE)
		if (InStatus.State == EWorldOutputStateType::WORLD_OUTPUT_STATE_PENDING)
		{
			if (PendingFrameCount < GWaterPendingWarnFrameCount)
			{
				PendingFrameCount++;
			}
			if ((bPendingWarned == FALSE) && (PendingFrameCount >= GWaterPendingWarnFrameCount))
			{
				bPendingWarned = TRUE;
				PE_LOG_WARN(EString(PE_TEXT("[Water] The simulation has stayed pending; check the ground capture and resources.")));
			}
		}
		else
		{
			PendingFrameCount = 0u;
			bPendingWarned = FALSE;
		}
#endif	// !(ENGINE_SHIPPING_MODE)
	}

	void RWaterSimulationSystem::BeginFrameBodies()
	{
		for (UINT32 BodyIndex = 0u, BodyNum = Bodies.Num<UINT32>(); BodyIndex < BodyNum; BodyIndex++)
		{
			RWaterBodySceneProxy* Body = Bodies[BodyIndex];
			if (Body == nullptr)
			{
				continue;
			}
			// A paused body keeps its frozen image across frames; an enabled body has to be
			// re-established by this frame's simulation prepare or it draws nothing.
			if (Body->GetBody().IsEnabled() != FALSE)
			{
				Body->GetBody().BeginFrame();
			}
		}
	}

	void RWaterSimulationSystem::RegisterBody(RWaterBodySceneProxy* InBody)
	{
		if ((InBody == nullptr) || (Bodies.Contains(InBody) != FALSE))
		{
			return;
		}
		Bodies.Add(InBody);
		std::sort(Bodies.GetData(), Bodies.GetData() + Bodies.Num<UINT32>()
			, [](const RWaterBodySceneProxy* InLeft, const RWaterBodySceneProxy* InRight) -> BOOL32
			{
				return ((InLeft->GetUniqueID() < InRight->GetUniqueID()) ? TRUE : FALSE);
			});
	}

	void RWaterSimulationSystem::UnregisterBody(RWaterBodySceneProxy* InBody)
	{
		if (InBody == nullptr)
		{
			return;
		}
		Bodies.Remove(InBody);
		const ObjectIdentityType& BodyId = InBody->GetUniqueID();
		if (EffectiveModifiers.ContainsKey(BodyId) != FALSE)
		{
			EffectiveModifiers.Remove(BodyId);
		}
		if (EffectiveRevisions.ContainsKey(BodyId) != FALSE)
		{
			EffectiveRevisions.Remove(BodyId);
		}
	}

	void RWaterSimulationSystem::RegisterModifier(RWaterModifierSceneProxy* InModifier)
	{
		if ((InModifier == nullptr) || (Modifiers.Contains(InModifier) != FALSE))
		{
			return;
		}
		Modifiers.Add(InModifier);
		std::sort(Modifiers.GetData(), Modifiers.GetData() + Modifiers.Num<UINT32>()
			, [](const RWaterModifierSceneProxy* InLeft, const RWaterModifierSceneProxy* InRight) -> BOOL32
			{
				return ((InLeft->GetUniqueID() < InRight->GetUniqueID()) ? TRUE : FALSE);
			});
	}

	void RWaterSimulationSystem::UnregisterModifier(RWaterModifierSceneProxy* InModifier)
	{
		if (InModifier == nullptr)
		{
			return;
		}
		Modifiers.Remove(InModifier);
	}

	void RWaterSimulationSystem::Clear()
	{
		Bodies.SetNum(0);
		Modifiers.SetNum(0);
		EffectiveModifiers.Empty();
		EffectiveRevisions.Empty();
	}

	void RWaterSimulationSystem::RecomputeAssociations()
	{
		EffectiveModifiers.Empty();
		EffectiveRevisions.Empty();

		for (UINT32 BodyIndex = 0u, BodyNum = Bodies.Num<UINT32>(); BodyIndex < BodyNum; BodyIndex++)
		{
			const RWaterBodySceneProxy* Body = Bodies[BodyIndex];
			if (Body == nullptr)
			{
				continue;
			}
			TArray<RWaterModifierSceneProxy*>& EffectiveList = EffectiveModifiers[Body->GetUniqueID()];
			if (Body->IsEnabled() != FALSE)
			{
				const FWaterBodyBound BodyBound = Body->GetBound();
				if (BodyBound.bValid != FALSE)
				{
					for (UINT32 ModifierIndex = 0u, ModifierNum = Modifiers.Num<UINT32>(); ModifierIndex < ModifierNum; ModifierIndex++)
					{
						RWaterModifierSceneProxy* Modifier = Modifiers[ModifierIndex];
						if ((Modifier == nullptr) || (Modifier->IsActive() == FALSE))
						{
							continue;
						}
						const FWaterModifierBound ModifierBound = Modifier->GetBound();
						if ((ModifierBound.bValid == FALSE)
							|| (AABBOverlap(BodyBound.Min, BodyBound.Max, ModifierBound.Min, ModifierBound.Max) == FALSE))
						{
							continue;
						}
						EffectiveList.Add(Modifier);
					}
				}
			}

			if (EffectiveList.Num<UINT32>() > 1u)
			{
				std::sort(EffectiveList.GetData(), EffectiveList.GetData() + EffectiveList.Num<UINT32>()
					, [](const RWaterModifierSceneProxy* InLeft, const RWaterModifierSceneProxy* InRight) -> BOOL32
					{
						return ((InLeft->GetUniqueID() < InRight->GetUniqueID()) ? TRUE : FALSE);
					});
			}

			UINT32 Hash = 2166136261u;
			for (UINT32 ModifierIndex = 0u, ModifierNum = EffectiveList.Num<UINT32>(); ModifierIndex < ModifierNum; ModifierIndex++)
			{
				const RWaterModifierSceneProxy* Modifier = EffectiveList[ModifierIndex];
				Hash ^= static_cast<UINT32>(Modifier->GetUniqueID());
				Hash *= 16777619u;
				Hash ^= Modifier->GetRevision();
				Hash *= 16777619u;
			}
			EffectiveRevisions.Add(Body->GetUniqueID(), Hash);
		}
	}

	UINT32 RWaterSimulationSystem::GetBodyNum() const
	{
		return Bodies.Num<UINT32>();
	}

	const TArray<RWaterBodySceneProxy*>& RWaterSimulationSystem::GetBodies() const
	{
		return Bodies;
	}

	const TArray<RWaterModifierSceneProxy*>& RWaterSimulationSystem::GetModifiers() const
	{
		return Modifiers;
	}

	const TArray<RWaterModifierSceneProxy*>& RWaterSimulationSystem::GetEffectiveModifiers(const RWaterBodySceneProxy& InBody) const
	{
		static const TArray<RWaterModifierSceneProxy*> EmptyList;
		const TArray<RWaterModifierSceneProxy*>* Found = EffectiveModifiers.FindValueAsPtr(InBody.GetUniqueID());
		return ((Found != nullptr) ? *Found : EmptyList);
	}

	UINT32 RWaterSimulationSystem::GetEffectiveModifierRevision(const RWaterBodySceneProxy& InBody) const
	{
		const UINT32* Found = EffectiveRevisions.FindValueAsPtr(InBody.GetUniqueID());
		return ((Found != nullptr) ? *Found : 0u);
	}

	BOOL32 RWaterSimulationSystem::AABBOverlap(const Vector3& InMinA, const Vector3& InMaxA, const Vector3& InMinB, const Vector3& InMaxB)
	{
		const BOOL32 bSeparated = ((InMaxA.x < InMinB.x) || (InMaxB.x < InMinA.x)
			|| (InMaxA.y < InMinB.y) || (InMaxB.y < InMinA.y)
			|| (InMaxA.z < InMinB.z) || (InMaxB.z < InMinA.z)) ? TRUE : FALSE;
		return ((bSeparated != FALSE) ? FALSE : TRUE);
	}

}	// namespace PigeonEngine
