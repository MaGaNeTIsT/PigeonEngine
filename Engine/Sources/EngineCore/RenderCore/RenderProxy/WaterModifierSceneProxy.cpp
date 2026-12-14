#include "WaterModifierSceneProxy.h"

#include <RenderProxy/PrimitiveSceneProxyFactory.h>
#include <Renderer/RenderScene.h>

namespace PigeonEngine
{

	static void RegisterClassTypes()
	{
		RegisterClassType<RWaterModifierSceneProxy, RPrimitiveSceneProxy>();
		RPrimitiveSceneProxyFactory::Register(EName(PE_TEXT("WaterModifierPrimitive"))
			, []() -> RPrimitiveSceneProxy* { return new RWaterModifierSceneProxy(); });
	}

	PE_REGISTER_CLASS_TYPE(&RegisterClassTypes);

	static BOOL32 IsSameModifierDescription(const FWaterModifierDescription& InLeft, const FWaterModifierDescription& InRight)
	{
		const BOOL32 bSameLocation = ((InLeft.WorldLocation.x == InRight.WorldLocation.x)
			&& (InLeft.WorldLocation.y == InRight.WorldLocation.y)
			&& (InLeft.WorldLocation.z == InRight.WorldLocation.z)) ? TRUE : FALSE;
		const BOOL32 bSameSize = ((InLeft.Size.x == InRight.Size.x) && (InLeft.Size.y == InRight.Size.y)) ? TRUE : FALSE;
		const BOOL32 bSameVelocity = ((InLeft.Velocity.x == InRight.Velocity.x) && (InLeft.Velocity.y == InRight.Velocity.y)) ? TRUE : FALSE;
		return (((InLeft.Type == InRight.Type) && (InLeft.Mode == InRight.Mode)
			&& (bSameLocation != FALSE) && (bSameSize != FALSE)
			&& (InLeft.BoundHeight == InRight.BoundHeight) && (bSameVelocity != FALSE)
			&& (InLeft.Volume == InRight.Volume) && (InLeft.VolumeRate == InRight.VolumeRate)
			&& (InLeft.TargetSurfaceY == InRight.TargetSurfaceY)
			&& (InLeft.Radius == InRight.Radius) && (InLeft.Hardness == InRight.Hardness)
			&& (InLeft.Intensity == InRight.Intensity) && (InLeft.ForwardAngle == InRight.ForwardAngle)
			&& (InLeft.Radial == InRight.Radial) && (InLeft.Suction == InRight.Suction)
			&& (InLeft.Duration == InRight.Duration) && (InLeft.bEnable == InRight.bEnable)) ? TRUE : FALSE);
	}

	RWaterModifierSceneProxy::RWaterModifierSceneProxy()
	{
		FWorkItemQualification WorkQualification;
		WorkQualification.CategoryMask = 0ull;
		WorkQualification.bIsCollectable = FALSE;
		SetQualification(WorkQualification);
	}

	RWaterModifierSceneProxy::RWaterModifierSceneProxy(const RWaterModifierSceneProxy& InOther)
		: RPrimitiveSceneProxy(InOther)
		, Description(InOther.Description)
		, Bound(InOther.Bound)
		, RemainingDuration(InOther.RemainingDuration)
		, Revision(InOther.Revision)
	{
		FWorkItemQualification WorkQualification;
		WorkQualification.CategoryMask = 0ull;
		WorkQualification.bIsCollectable = FALSE;
		SetQualification(WorkQualification);
	}

	RWaterModifierSceneProxy::~RWaterModifierSceneProxy()
	{
	}

	BOOL32 RWaterModifierSceneProxy::IsRenderValid() const
	{
		return TRUE;
	}

	BOOL32 RWaterModifierSceneProxy::GetWorldBound(Vector3& OutMin, Vector3& OutMax) const
	{
		if (Bound.bValid == FALSE)
		{
			return FALSE;
		}
		OutMin = Bound.Min;
		OutMax = Bound.Max;
		return TRUE;
	}

	void RWaterModifierSceneProxy::ApplyRuntimePayload(const FPrimitiveRenderSnapshot& InSnapshot)
	{
		RPrimitiveSceneProxy::ApplyRuntimePayload(InSnapshot);
		if (InSnapshot.bHasWaterModifier == FALSE)
		{
			return;
		}

		const FWaterModifierDescription& NewDescription = InSnapshot.WaterModifier;
		const BOOL32 bChanged = (IsSameModifierDescription(Description, NewDescription) == FALSE) ? TRUE : FALSE;
		const BOOL32 bDurationChanged = (Description.Duration != NewDescription.Duration) ? TRUE : FALSE;
		Description = NewDescription;
		if ((bDurationChanged != FALSE) || ((Description.Duration >= 0.f) && (RemainingDuration < 0.f)))
		{
			RemainingDuration = Description.Duration;
		}
		if (bChanged != FALSE)
		{
			Revision++;
		}
		UpdateBound();
	}

	void RWaterModifierSceneProxy::OnAddedToRenderScene(RScene& InScene)
	{
		InScene.GetWaterSimulationSystem().RegisterModifier(this);
	}

	void RWaterModifierSceneProxy::OnRemovedFromRenderScene(RScene& InScene)
	{
		InScene.GetWaterSimulationSystem().UnregisterModifier(this);
	}

	void RWaterModifierSceneProxy::Prepare(const FLOAT InDeltaTime)
	{
		if (Description.bEnable == FALSE)
		{
			// A paused source keeps its remaining lifetime; resuming continues from the same
			// point instead of silently expiring while disabled.
			return;
		}
		if (Description.Duration < 0.f)
		{
			RemainingDuration = -1.f;
			return;
		}
		if (RemainingDuration <= 0.f)
		{
			RemainingDuration = 0.f;
			return;
		}
		RemainingDuration -= EMath::Max(InDeltaTime, 0.f);
		if (RemainingDuration < 0.f)
		{
			RemainingDuration = 0.f;
		}
		// The GPU record's remaining duration is not read by the modifier shader, and the
		// effective list is rebuilt when the source expires (its count changes). Bumping the
		// revision here would re-upload the modifier buffer and rebuild the tile list every
		// frame for a value nothing consumes.
	}

	BOOL32 RWaterModifierSceneProxy::IsExpired() const
	{
		return (((Description.Duration >= 0.f) && (RemainingDuration <= 0.f)) ? TRUE : FALSE);
	}

	BOOL32 RWaterModifierSceneProxy::IsActive() const
	{
		return (((Description.bEnable != FALSE) && (IsExpired() == FALSE)) ? TRUE : FALSE);
	}

	void RWaterModifierSceneProxy::UpdateBound()
	{
		const FLOAT HalfSizeX = EMath::Max(Description.Size.x, 0.f) * 0.5f;
		const FLOAT HalfSizeZ = EMath::Max(Description.Size.y, 0.f) * 0.5f;
		const FLOAT HalfHeight = EMath::Max(Description.BoundHeight, 0.f) * 0.5f;
		Bound.Min = Vector3(Description.WorldLocation.x - HalfSizeX, Description.WorldLocation.y - HalfHeight
			, Description.WorldLocation.z - HalfSizeZ);
		Bound.Max = Vector3(Description.WorldLocation.x + HalfSizeX, Description.WorldLocation.y + HalfHeight
			, Description.WorldLocation.z + HalfSizeZ);
		Bound.bValid = (((Description.Size.x > 0.f) && (Description.Size.y > 0.f)) ? TRUE : FALSE);
	}

}	// namespace PigeonEngine
