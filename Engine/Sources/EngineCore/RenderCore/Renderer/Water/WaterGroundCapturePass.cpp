#include "WaterGroundCapturePass.h"

#include <PigeonBase/Object/Component/ViewDescription.h>
#include <RenderProxy/ViewProxy.h>
#include <RenderProxy/WaterBodySceneProxy.h>
#include <Renderer/RenderScene.h>
#include <Renderer/ScenePass.h>
#include <Renderer/SceneRenderer.h>
#include <Renderer/ViewData/StandardViewData.h>
#include <Renderer/Water/WaterRenderData.h>
#include <PigeonBase/Object/Component/Water/WaterBodyTypes.h>
#include <RHI/IRCommandList.h>
#include <RHI/IRRHIDevice.h>

namespace PigeonEngine
{

	// The capture camera sits above the reference plane. The far plane has to reach the deepest
	// ground the body accepts, plus a margin: a depth exactly on the far plane is clipped.
	PE_CONSTEXPR_STATIC FLOAT GWaterGroundCaptureNearDistance = 1.f;
	PE_CONSTEXPR_STATIC FLOAT GWaterGroundCaptureFarMargin = 10.f;

	static FLOAT GetGroundCaptureFarDistance(const FWaterBodyDescription& InBody)
	{
		return (InBody.GroundCaptureHeight + InBody.GroundDepthMax + GWaterGroundCaptureFarMargin);
	}

	static BOOL32 IsCaptureDescriptionCurrent(const FRenderViewDescription& InView, const FWaterBodyDescription& InBody)
	{
		const FLOAT ExpectedCenterX = InBody.AreaLocationX + (InBody.AreaSizeX * 0.5f);
		const FLOAT ExpectedCenterZ = InBody.AreaLocationZ + (InBody.AreaSizeZ * 0.5f);
		return (((InView.OrthoExtents.x == InBody.AreaSizeX) && (InView.OrthoExtents.y == InBody.AreaSizeZ)
			&& (InView.ViewInfo.Viewport.Width == static_cast<FLOAT>(InBody.ResolutionX))
			&& (InView.ViewInfo.Viewport.Height == static_cast<FLOAT>(InBody.ResolutionZ))
			&& (InView.Transform.WorldLocation.x == ExpectedCenterX)
			&& (InView.Transform.WorldLocation.y == (InBody.ReferenceY + InBody.GroundCaptureHeight))
			&& (InView.Transform.WorldLocation.z == ExpectedCenterZ)
			&& (InView.ViewInfo.FarDist == GetGroundCaptureFarDistance(InBody))) ? TRUE : FALSE);
	}

	FWaterGroundCapturePass::FWaterGroundCapturePass()
		: FRenderPass(FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_WATER_GROUND_CAPTURE))
	{
	}

	void FWaterGroundCapturePass::DeclareViewRequests(const FViewRequestContext& InContext, TArray<FViewRequest>& OutRequests) const
	{
		if ((InContext.Scene == nullptr) || (InContext.Renderer == nullptr))
		{
			PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("FWaterGroundCapturePass: the request has no scene or renderer.")), ((InContext.Scene != nullptr) && (InContext.Renderer != nullptr)));
			return;
		}
		RWaterSimulationSystem& Water = InContext.Scene->GetWaterSimulationSystem();
		TArray<UINT64> OldKeys;
		for (TMap<ObjectIdentityType, UINT64>::TConstIterator It = CaptureRequestKeys.Begin(); It != CaptureRequestKeys.End(); It++)
		{
			OldKeys.Add(It->second);
		}
		CaptureRequestKeys.Empty();
		if (Water.IsWaterEnabled() == FALSE)
		{
			// The water switch is off, so no ground capture is consumed this frame. Release
			// the views the previous frames asked for.
			for (UINT32 Index = 0u, Num = OldKeys.Num<UINT32>(); Index < Num; Index++)
			{
				InContext.Renderer->ReleaseViewRequest(OldKeys[Index]);
			}
			return;
		}

		TArray<UINT64> LiveKeys;
		const TArray<RWaterBodySceneProxy*>& Bodies = Water.GetBodies();
		for (UINT32 BodyIndex = 0u, BodyNum = Bodies.Num<UINT32>(); BodyIndex < BodyNum; BodyIndex++)
		{
			RWaterBodySceneProxy* Body = Bodies[BodyIndex];
			if (Body == nullptr)
			{
				continue;
			}
			const UINT64 Key = MakeViewRequestKey(ERenderPassType::RENDER_PASS_TYPE_WATER_GROUND_CAPTURE, Body->GetUniqueID());
			CaptureRequestKeys.Add(Body->GetUniqueID(), Key);
			LiveKeys.Add(Key);
			if (Body->GetBody().NeedsGroundCapture() == FALSE)
			{
				continue;
			}

			const FWaterBodyDescription& Description = Body->GetBody().GetDescription();
			const FLOAT CenterX = Description.AreaLocationX + (Description.AreaSizeX * 0.5f);
			const FLOAT CenterZ = Description.AreaLocationZ + (Description.AreaSizeZ * 0.5f);
			const FLOAT NearDistance = GWaterGroundCaptureNearDistance;
			const FLOAT FarDistance = GetGroundCaptureFarDistance(Description);

			FViewRequest Request;
			Request.Key			= Key;
			Request.Name		= EName(PE_TEXT("WaterGroundCapture"));
			Request.bRequestRender = TRUE;
			FRenderViewDescription& View = Request.Description;
			View.Kind			= EViewKindType::VIEW_KIND_CAPTURE;
			View.bIsMainView	= FALSE;
			View.UpdateMode		= EViewUpdateModeType::VIEW_UPDATE_MODE_REQUEST;
			View.ProjectionType	= EViewProjectionType::VIEW_PROJECTION_ORTHOGRAPHIC;
			View.OrthoExtents	= Vector2(Description.AreaSizeX, Description.AreaSizeZ);
			View.ViewInfo.Viewport = EViewport(0.f, 0.f, static_cast<FLOAT>(EMath::Max(1u, Description.ResolutionX))
				, static_cast<FLOAT>(EMath::Max(1u, Description.ResolutionZ)), NearDistance, FarDistance);
			View.ViewInfo.NearDist = NearDistance;
			View.ViewInfo.FarDist  = FarDistance;
			View.Transform = ERenderTransformInfo(Vector3(CenterX, Description.ReferenceY + Description.GroundCaptureHeight, CenterZ)
				, MakeQuaternion(Euler(90.f, 0.f, 0.f)), Vector3::One());
			View.EnabledPassMask = (1ull << static_cast<UINT64>(ERenderPassType::RENDER_PASS_TYPE_DEPTH));
			View.CaptureOutputMask = GetViewOutputRoleMask(EViewOutputRoleType::VIEW_OUTPUT_ROLE_DEPTH);
			View.PrimitiveCategoryMask = static_cast<UINT64>(ERenderPrimitiveCategoryType::RENDER_PRIMITIVE_CATEGORY_STATIC)
				| static_cast<UINT64>(ERenderPrimitiveCategoryType::RENDER_PRIMITIVE_CATEGORY_SKELETAL)
				| static_cast<UINT64>(ERenderPrimitiveCategoryType::RENDER_PRIMITIVE_CATEGORY_GRASS);
			View.bUseShadows = FALSE;
			View.CullMode = EViewCullModeType::VIEW_CULL_MODE_BACK;
			View.FilterFlags = static_cast<UINT64>(EViewFilterFlagType::VIEW_FILTER_FLAG_HIDE_DEBUG);
			BuildViewProjection(View);
			OutRequests.Add(Request);
		}

		for (UINT32 Index = 0u, Num = OldKeys.Num<UINT32>(); Index < Num; Index++)
		{
			if (LiveKeys.Contains(OldKeys[Index]) == FALSE)
			{
				InContext.Renderer->ReleaseViewRequest(OldKeys[Index]);
			}
		}
	}

	void FWaterGroundCapturePass::PrepareFrame(FFrameRenderData& InFrameData, const FFrameRenderContext& InContext) const
	{
		PendingCaptures.SetNum(0);
		if (InContext.Scene == nullptr)
		{
			PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("FWaterGroundCapturePass: the frame has no scene.")), (InContext.Scene != nullptr));
			return;
		}
		IRRHIDevice* RenderDevice = InFrameData.GetRenderDevice();
		if (RenderDevice == nullptr)
		{
			return;
		}
		RWaterSimulationSystem& Water = InContext.Scene->GetWaterSimulationSystem();
		const TArray<RWaterBodySceneProxy*>& Bodies = Water.GetBodies();
		for (UINT32 BodyIndex = 0u, BodyNum = Bodies.Num<UINT32>(); BodyIndex < BodyNum; BodyIndex++)
		{
			RWaterBodySceneProxy* Body = Bodies[BodyIndex];
			if ((Body == nullptr) || (Body->GetBody().IsEnabled() == FALSE))
			{
				continue;
			}
			RWaterBody& WaterBody = Body->GetBody();
			FWaterBodyGroundState& GroundState = WaterBody.GetGroundState();
			const FWaterBodyDescription& Description = WaterBody.GetDescription();
			if (Description.GroundType != EWaterGroundType::WATER_GROUND_CAPTURED)
			{
				continue;
			}
			if (WaterBody.NeedsGroundCapture() == FALSE)
			{
				continue;
			}

			const UINT64* Key = CaptureRequestKeys.FindValueAsPtr(Body->GetUniqueID());
			RViewProxy* CaptureView = ((Key != nullptr) ? InFrameData.FindViewRequest(*Key) : nullptr);
			if ((CaptureView == nullptr) || (CaptureView->ShouldRenderThisFrame() == FALSE)
				|| (IsCaptureDescriptionCurrent(CaptureView->GetViewDescription(), Description) == FALSE))
			{
				// The component changed the domain after the request was built, or the capture
				// view did not run. The body stays invalid for this frame; the next request
				// carries the new description.
				GroundState.bValid = FALSE;
				GroundState.bCapturePending = TRUE;
				continue;
			}

			const Matrix4x4& ProjectionInv = CaptureView->GetViewMatrix().ProjectionPart.InverseProjectionMatrix;
			if (WaterBody.PrepareGroundCapture(RenderDevice, ProjectionInv, CaptureView->GetWorldLocation().y
				, Description.ReferenceY, Description.GroundDepthMax) == FALSE)
			{
				GroundState.bValid = FALSE;
				GroundState.bCapturePending = TRUE;
				continue;
			}
			// Simulation Prepare runs after this one and needs the prediction. Dispatch
			// clears it again if the conversion itself fails.
			GroundState.bValid = TRUE;
			GroundState.bCapturePending = FALSE;
			GroundState.Revision = Description.GroundRevision;
			PendingCaptures.Add(Body);
		}
	}

	void FWaterGroundCapturePass::Dispatch(FPassViewContext& InContext) const
	{
		if ((InContext.CommandList != nullptr) && (InContext.FrameData != nullptr) && (InContext.FrameSceneData != nullptr))
		{
			for (UINT32 Index = 0u, Num = PendingCaptures.Num<UINT32>(); Index < Num; Index++)
			{
				RWaterBodySceneProxy* Body = PendingCaptures[Index];
				if (Body == nullptr)
				{
					continue;
				}
				const UINT64* Key = CaptureRequestKeys.FindValueAsPtr(Body->GetUniqueID());
				RViewProxy* CaptureView = ((Key != nullptr) ? InContext.FrameData->FindViewRequest(*Key) : nullptr);
				IRRHITexture* CaptureDepth = ((CaptureView != nullptr)
					? CaptureView->GetViewDataTable().GetTexture<FSceneDepthStencilTag>() : nullptr);
				if ((CaptureDepth == nullptr) || (Body->GetBody().RecordGroundCapture(InContext.CommandList, CaptureDepth) == FALSE))
				{
					Body->GetBody().GetGroundState().bValid = FALSE;
					Body->GetBody().GetGroundState().bCapturePending = TRUE;
				}
			}
			PendingCaptures.SetNum(0);
		}
		// The world stage ran; the simulation pass is ordered after this marker. A frame with no
		// capture still publishes it, because a flat or height map ground needs no conversion.
		if (InContext.FrameSceneData != nullptr)
		{
			InContext.FrameSceneData->MarkWritten(FWaterGroundReadyId::GetKey(), TRUE);
		}
	}

}	// namespace PigeonEngine
