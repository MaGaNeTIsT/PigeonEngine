#include "WaterModifierComponent.h"

#include <PigeonBase/Object/World/World.h>
#include <Reflection/Property.h>
#include <Renderer/RenderInterface.h>
#if ENGINE_EDITOR_ONLY
#include <imgui.h>
#endif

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
		AddClassEnumPropertyAccessors<PWaterModifierComponent, EWaterModifierModeType>(ClassHash, PE_TEXT("Mode"),
			[](const PWaterModifierComponent* Component) -> EWaterModifierModeType { return Component->GetDescription().Mode; },
			[](PWaterModifierComponent* Component, const EWaterModifierModeType& Value) -> void { Component->SetMode(Value); },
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
		AddClassPropertyAccessors<PWaterModifierComponent, FLOAT>(ClassHash, PE_TEXT("Volume"),
			[](const PWaterModifierComponent* Component) -> FLOAT { return Component->GetDescription().Volume; },
			[](PWaterModifierComponent* Component, const FLOAT& Value) -> void { Component->SetVolume(Value); },
			EditFlags);
		AddClassPropertyAccessors<PWaterModifierComponent, FLOAT>(ClassHash, PE_TEXT("TargetSurfaceY"),
			[](const PWaterModifierComponent* Component) -> FLOAT { return Component->GetDescription().TargetSurfaceY; },
			[](PWaterModifierComponent* Component, const FLOAT& Value) -> void { Component->SetTargetSurfaceY(Value); },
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
		const BOOL32 bWasWhirlpool = (Description.Type == EWaterModifierType::WATER_MODIFIER_WHIRLPOOL) ? TRUE : FALSE;
		Description.Type = InType;
		// A fresh whirlpool starts from the preset; one that already carries authored Radial or
		// Suction values keeps them.
		if ((InType == EWaterModifierType::WATER_MODIFIER_WHIRLPOOL) && (bWasWhirlpool == FALSE)
			&& (Description.Radial == 0.f) && (Description.Suction == 0.f))
		{
			ApplyWhirlpoolPreset();
		}
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterModifierComponent::ApplyWhirlpoolPreset()
	{
		// 400 cm footprint: the pump reaches the inner 50 cm, the swirl peaks at 100 cm and
		// fades at 200 cm. Intensity 2 makes the ring's weight reach one instead of half, so
		// the vortex reads across the full band instead of a thin circle.
		Description.Size			= Vector2(400.f, 400.f);
		Description.BoundHeight		= 600.f;
		Description.Radius			= 1.f;
		Description.Hardness		= 1.f;
		Description.Intensity		= 2.f;
		Description.Radial			= 250.f;
		Description.Suction			= -150.f;
		Description.ForwardAngle	= 0.f;
		Description.Velocity		= Vector2(0.f, 0.f);
		Description.Volume			= 0.f;
		Description.VolumeRate		= 0.f;
		Description.TargetSurfaceY	= 0.f;
		Description.Mode			= EWaterModifierModeType::WATER_MODIFIER_MODE_ADD;
		Description.Duration		= -1.f;
		Description.bEnable			= TRUE;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterModifierComponent::SetMode(const EWaterModifierModeType InMode)
	{
		Description.Mode = InMode;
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

	void PWaterModifierComponent::SetVolume(const FLOAT InVolume)
	{
		Description.Volume = InVolume;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterModifierComponent::SetVolumeRate(const FLOAT InRate)
	{
		Description.VolumeRate = InRate;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterModifierComponent::SetTargetSurfaceY(const FLOAT InSurfaceY)
	{
		Description.TargetSurfaceY = InSurfaceY;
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

#if ENGINE_EDITOR_ONLY
	void PWaterModifierComponent::GenerateComponentDetail()
	{
		PPrimitiveComponent::GenerateComponentDetail();

		if (!ImGui::TreeNodeEx("Water Modifier"))
		{
			return;
		}

		const BOOL32 bIsWhirlpool = (Description.Type == EWaterModifierType::WATER_MODIFIER_WHIRLPOOL) ? TRUE : FALSE;
		INT32 TypeIndex = ((bIsWhirlpool != FALSE) ? 1 : 0);
		if (ImGui::Combo("Type", &TypeIndex, "Standard\0Whirlpool\0"))
		{
			SetModifierType((TypeIndex == 0) ? EWaterModifierType::WATER_MODIFIER_STANDARD : EWaterModifierType::WATER_MODIFIER_WHIRLPOOL);
		}

		bool bEnabled = (Description.bEnable != FALSE);
		if (ImGui::Checkbox("Enabled", &bEnabled))
		{
			SetEnabled((bEnabled ? TRUE : FALSE));
		}

		if (bIsWhirlpool == FALSE)
		{
			INT32 ModeIndex = static_cast<INT32>(Description.Mode);
			if (ImGui::Combo("Mode", &ModeIndex, "Add\0Set\0Adjust\0Min\0Max\0"))
			{
				SetMode(static_cast<EWaterModifierModeType>(ModeIndex));
			}

			FLOAT TempVolume = Description.Volume;
			if (ImGui::DragFloat("Volume", &TempVolume, 0.5f, 0.f, 10000.f, "%.1f cm"))
			{
				SetVolume(TempVolume);
			}
			FLOAT TempVolumeRate = Description.VolumeRate;
			if (ImGui::DragFloat("Volume rate", &TempVolumeRate, 1.f, 0.f, 10000.f, "%.1f cm/s"))
			{
				SetVolumeRate(TempVolumeRate);
			}
			FLOAT TempTargetSurfaceY = Description.TargetSurfaceY;
			if (ImGui::DragFloat("Target surface Y", &TempTargetSurfaceY, 0.5f, -10000.f, 10000.f, "%.1f cm"))
			{
				SetTargetSurfaceY(TempTargetSurfaceY);
			}
		}

		FLOAT TempSize[2] = { Description.Size.x, Description.Size.y };
		if (ImGui::DragFloat2("Size XZ", TempSize, 1.f, 0.0001f, 100000.f, "%.1f cm"))
		{
			SetSize(TempSize[0], TempSize[1]);
		}
		FLOAT TempBoundHeight = Description.BoundHeight;
		if (ImGui::DragFloat("Bound height", &TempBoundHeight, 1.f, 0.0001f, 100000.f, "%.1f cm"))
		{
			SetBoundHeight(TempBoundHeight);
		}
		FLOAT TempVelocity[2] = { Description.Velocity.x, Description.Velocity.y };
		if (ImGui::DragFloat2("Velocity XZ", TempVelocity, 1.f, -10000.f, 10000.f, "%.1f cm/s"))
		{
			SetVelocity(TempVelocity[0], TempVelocity[1]);
		}
		FLOAT TempRadius = Description.Radius;
		if (ImGui::SliderFloat("Radius", &TempRadius, 0.f, 1.f))
		{
			SetRadius(TempRadius);
		}
		FLOAT TempHardness = Description.Hardness;
		if (ImGui::DragFloat("Hardness", &TempHardness, 0.01f, 0.0001f, 100.f, "%.3f"))
		{
			SetHardness(TempHardness);
		}
		FLOAT TempIntensity = Description.Intensity;
		if (ImGui::DragFloat("Intensity", &TempIntensity, 0.01f, 0.f, 10.f, "%.3f"))
		{
			SetIntensity(TempIntensity);
		}
		FLOAT TempForwardAngle = Description.ForwardAngle;
		if (ImGui::DragFloat("Forward angle", &TempForwardAngle, 0.5f, -180.f, 180.f, "%.1f deg"))
		{
			SetForwardAngle(TempForwardAngle);
		}
		// Radial and Suction are world speeds in cm/s, the same unit as Velocity; the old -10..10
		// range left an authored whirlpool about two orders of magnitude too slow to see.
		FLOAT TempRadial = Description.Radial;
		if (ImGui::DragFloat("Radial", &TempRadial, 1.f, -500.f, 500.f, "%.1f cm/s"))
		{
			SetRadial(TempRadial);
		}
		FLOAT TempSuction = Description.Suction;
		if (ImGui::DragFloat("Suction", &TempSuction, 1.f, -500.f, 500.f, "%.1f cm/s"))
		{
			SetSuction(TempSuction);
		}
		ImGui::TextDisabled("Radial is the swirl speed; Suction is the radial pump (positive pulls in).");
		if (bIsWhirlpool != FALSE)
		{
			if (ImGui::Button("Whirlpool preset"))
			{
				ApplyWhirlpoolPreset();
			}
		}
		FLOAT TempDuration = Description.Duration;
		if (ImGui::DragFloat("Duration", &TempDuration, 0.1f, -1.f, 1000.f, "%.2f s"))
		{
			SetDuration(TempDuration);
		}
		ImGui::TextDisabled("A negative duration is a permanent source.");
		ImGui::TreePop();
	}
#endif

}	// namespace PigeonEngine
