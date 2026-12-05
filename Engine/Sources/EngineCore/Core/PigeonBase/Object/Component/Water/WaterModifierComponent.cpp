#include "WaterModifierComponent.h"

#include <PigeonBase/Object/World/World.h>
#include <Reflection/Property.h>
#include <Renderer/RenderInterface.h>

namespace PigeonEngine
{

	static void RegisterClassProperties()
	{
		const size_t ClassHash = GetClassHashCode<PWaterModifierComponent>();
		const UINT32 EditFlags = static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE);
		AddClassEnumPropertyAccessors<PWaterModifierComponent, EWaterModifierType>(ClassHash, PE_TEXT("ModifierType"),
			[](const PWaterModifierComponent* Component) -> EWaterModifierType { return Component->GetDescription().Type; },
			[](PWaterModifierComponent* Component, const EWaterModifierType& Value) -> void { Component->SetModifierType(Value); },
			EditFlags);
		AddClassPropertyAccessors<PWaterModifierComponent, Vector2>(ClassHash, PE_TEXT("Size"),
			[](const PWaterModifierComponent* Component) -> Vector2 { return Component->GetDescription().Size; },
			[](PWaterModifierComponent* Component, const Vector2& Value) -> void { Component->SetSize(Value.x, Value.y); },
			EditFlags);
		AddClassPropertyAccessors<PWaterModifierComponent, FLOAT>(ClassHash, PE_TEXT("BoundHeight"),
			[](const PWaterModifierComponent* Component) -> FLOAT { return Component->GetDescription().BoundHeight; },
			[](PWaterModifierComponent* Component, const FLOAT& Value) -> void { Component->SetBoundHeight(Value); },
			EditFlags);
		AddClassPropertyAccessors<PWaterModifierComponent, Vector2>(ClassHash, PE_TEXT("Velocity"),
			[](const PWaterModifierComponent* Component) -> Vector2 { return Component->GetDescription().Velocity; },
			[](PWaterModifierComponent* Component, const Vector2& Value) -> void { Component->SetVelocity(Value.x, Value.y); },
			EditFlags);
		AddClassPropertyAccessors<PWaterModifierComponent, FLOAT>(ClassHash, PE_TEXT("VolumeRate"),
			[](const PWaterModifierComponent* Component) -> FLOAT { return Component->GetDescription().VolumeRate; },
			[](PWaterModifierComponent* Component, const FLOAT& Value) -> void { Component->SetVolumeRate(Value); },
			EditFlags);
		AddClassPropertyAccessors<PWaterModifierComponent, FLOAT>(ClassHash, PE_TEXT("TargetHeight"),
			[](const PWaterModifierComponent* Component) -> FLOAT { return Component->GetDescription().TargetHeight; },
			[](PWaterModifierComponent* Component, const FLOAT& Value) -> void { Component->SetTargetHeight(Value); },
			EditFlags);
		AddClassPropertyAccessors<PWaterModifierComponent, FLOAT>(ClassHash, PE_TEXT("Radius"),
			[](const PWaterModifierComponent* Component) -> FLOAT { return Component->GetDescription().Radius; },
			[](PWaterModifierComponent* Component, const FLOAT& Value) -> void { Component->SetRadius(Value); },
			EditFlags);
		AddClassPropertyAccessors<PWaterModifierComponent, FLOAT>(ClassHash, PE_TEXT("Hardness"),
			[](const PWaterModifierComponent* Component) -> FLOAT { return Component->GetDescription().Hardness; },
			[](PWaterModifierComponent* Component, const FLOAT& Value) -> void { Component->SetHardness(Value); },
			EditFlags);
		AddClassPropertyAccessors<PWaterModifierComponent, FLOAT>(ClassHash, PE_TEXT("Intensity"),
			[](const PWaterModifierComponent* Component) -> FLOAT { return Component->GetDescription().Intensity; },
			[](PWaterModifierComponent* Component, const FLOAT& Value) -> void { Component->SetIntensity(Value); },
			EditFlags);
		AddClassPropertyAccessors<PWaterModifierComponent, FLOAT>(ClassHash, PE_TEXT("ForwardAngle"),
			[](const PWaterModifierComponent* Component) -> FLOAT { return Component->GetDescription().ForwardAngle; },
			[](PWaterModifierComponent* Component, const FLOAT& Value) -> void { Component->SetForwardAngle(Value); },
			EditFlags);
		AddClassPropertyAccessors<PWaterModifierComponent, FLOAT>(ClassHash, PE_TEXT("Radial"),
			[](const PWaterModifierComponent* Component) -> FLOAT { return Component->GetDescription().Radial; },
			[](PWaterModifierComponent* Component, const FLOAT& Value) -> void { Component->SetRadial(Value); },
			EditFlags);
		AddClassPropertyAccessors<PWaterModifierComponent, FLOAT>(ClassHash, PE_TEXT("Suction"),
			[](const PWaterModifierComponent* Component) -> FLOAT { return Component->GetDescription().Suction; },
			[](PWaterModifierComponent* Component, const FLOAT& Value) -> void { Component->SetSuction(Value); },
			EditFlags);
		AddClassPropertyAccessors<PWaterModifierComponent, FLOAT>(ClassHash, PE_TEXT("Duration"),
			[](const PWaterModifierComponent* Component) -> FLOAT { return Component->GetDescription().Duration; },
			[](PWaterModifierComponent* Component, const FLOAT& Value) -> void { Component->SetDuration(Value); },
			EditFlags);
		AddClassBoolPropertyAccessors<PWaterModifierComponent>(ClassHash, PE_TEXT("Enabled"),
			[](const PWaterModifierComponent* Component) -> BOOL32 { return Component->GetDescription().bEnable; },
			[](PWaterModifierComponent* Component, const BOOL32& Value) -> void { Component->SetEnabled(Value); },
			EditFlags);
	}

	static void RegisterClassTypes()
	{
		RegisterClassType<PWaterModifierComponent, PPrimitiveComponent>();
		RegisterClassProperties();
	}

	PE_REGISTER_CLASS_TYPE(&RegisterClassTypes);

	PWaterModifierComponent::PWaterModifierComponent()
	{
		POBJ_DEBUGNAME_SET(this, PE_TEXT("WaterModifierComponent"));
		SetCastShadow(FALSE);
		SetIsTickable(TRUE);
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

	void PWaterModifierComponent::SetDescription(const FWaterModifierDescription& InDescription)
	{
		Description = InDescription;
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
