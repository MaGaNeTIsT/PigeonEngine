#include "WaterModifierComponent.h"

#include <PigeonBase/Object/World/World.h>
#include <Renderer/RenderInterface.h>

namespace PigeonEngine
{

	static void RegisterClassTypes()
	{
		RegisterClassType<PWaterModifierComponent, PPrimitiveComponent>();
	}

	PE_REGISTER_CLASS_TYPE(&RegisterClassTypes);

	PWaterModifierComponent::PWaterModifierComponent()
	{
		POBJ_DEBUGNAME_SET(this, PE_TEXT("WaterModifierComponent"));
		SetCastShadow(FALSE);
	}

	PWaterModifierComponent::~PWaterModifierComponent()
	{
		// Nothing to release here: the proxy belongs to the render scene and is deleted by the
		// remove command, so the component never holds a pointer to it.
	}

	void PWaterModifierComponent::SetModifierType(const EWaterModifierType InType)
	{
		Description.Type = InType;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterModifierComponent::SetSize(const FLOAT InSizeX, const FLOAT InSizeZ)
	{
		Description.Size = Vector2(EMath::Max(InSizeX, 0.0001f), EMath::Max(InSizeZ, 0.0001f));
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterModifierComponent::SetBoundHeight(const FLOAT InHeight)
	{
		Description.BoundHeight = EMath::Max(InHeight, 0.0001f);
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterModifierComponent::SetVelocity(const FLOAT InVelocityX, const FLOAT InVelocityZ)
	{
		Description.Velocity = Vector2(InVelocityX, InVelocityZ);
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterModifierComponent::SetVolumeRate(const FLOAT InRate)
	{
		Description.VolumeRate = InRate;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterModifierComponent::SetTargetHeight(const FLOAT InHeight)
	{
		Description.TargetHeight = InHeight;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterModifierComponent::SetRadius(const FLOAT InRadius)
	{
		Description.Radius = EMath::Clamp(InRadius, 0.f, 1.f);
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterModifierComponent::SetHardness(const FLOAT InHardness)
	{
		Description.Hardness = EMath::Max(InHardness, 0.0001f);
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterModifierComponent::SetIntensity(const FLOAT InIntensity)
	{
		Description.Intensity = InIntensity;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterModifierComponent::SetForwardAngle(const FLOAT InAngle)
	{
		Description.ForwardAngle = InAngle;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterModifierComponent::SetRadial(const FLOAT InRadial)
	{
		Description.Radial = InRadial;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterModifierComponent::SetSuction(const FLOAT InSuction)
	{
		Description.Suction = InSuction;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterModifierComponent::SetDuration(const FLOAT InDuration)
	{
		Description.Duration = InDuration;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterModifierComponent::SetEnabled(const BOOL32 InIsEnabled)
	{
		Description.bEnable = InIsEnabled;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	const EName& PWaterModifierComponent::GetRenderProxyTypeName() const
	{
		static const EName ProxyTypeName(PE_TEXT("WaterModifierPrimitive"));
		return ProxyTypeName;
	}

	BOOL32 PWaterModifierComponent::BuildRenderSnapshot(FPrimitiveRenderSnapshot& OutSnapshot) const
	{
		if (!PPrimitiveComponent::BuildRenderSnapshot(OutSnapshot))
		{
			return FALSE;
		}
		OutSnapshot.WaterModifier = Description;
		OutSnapshot.WaterModifier.WorldLocation = GetComponentWorldLocation();
		OutSnapshot.bHasWaterModifier = TRUE;
		return TRUE;
	}

	void PWaterModifierComponent::CreateRenderState()
	{
		PPrimitiveComponent::CreateRenderState();
		if (ShouldRender())
		{
			PWorld* World = GetWorld();
			if (World && World->GetRenderScene())
			{
				World->GetRenderScene()->AddPrimitive(this);
			}
		}
	}

	void PWaterModifierComponent::DestroyRenderState()
	{
		PWorld* World = GetWorld();
		if (World && World->GetRenderScene())
		{
			World->GetRenderScene()->RemovePrimitive(this);
		}
		PPrimitiveComponent::DestroyRenderState();
	}

	void PWaterModifierComponent::SendUpdateRenderState()
	{
		if (ShouldRender() && IsRenderStateDirty())
		{
			PWorld* World = GetWorld();
			if (World && World->GetRenderScene())
			{
				World->GetRenderScene()->UpdatePrimitive(this);
			}
		}
		PPrimitiveComponent::SendUpdateRenderState();
	}

}	// namespace PigeonEngine
