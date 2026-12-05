#include "CameraComponent.h"
#include <RenderProxy/ViewProxy.h>
#include <PigeonBase/Object/World/World.h>
#include <Renderer/RenderInterface.h>
#include <Reflection/Property.h>
#if ENGINE_EDITOR_ONLY
#include <Development/EditorLogManager.h>
#include <imgui.h>
#endif


namespace PigeonEngine
{

	static void RegisterClassProperties()
	{
		const size_t ClassHash = GetClassHashCode<PCameraComponent>();
		AddClassBoolPropertyAccessors<PCameraComponent>(ClassHash, PE_TEXT("MainCamera"),
			[](const PCameraComponent* Component) -> BOOL32 { return Component->IsMainCamera(); },
			[](PCameraComponent* Component, const BOOL32& Value) -> void { Component->SetIsMainCamera(Value); },
			static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
		AddClassPropertyAccessors<PCameraComponent, FLOAT>(ClassHash, PE_TEXT("FOV"),
			[](const PCameraComponent* Component) -> FLOAT { return Component->GetCameraViewInfo().FovAngleY; },
			[](PCameraComponent* Component, const FLOAT& Value) -> void { Component->SetFov(Value); },
			static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
		AddClassPropertyAccessors<PCameraComponent, FLOAT>(ClassHash, PE_TEXT("NearDistance"),
			[](const PCameraComponent* Component) -> FLOAT { return Component->GetCameraViewInfo().NearDist; },
			[](PCameraComponent* Component, const FLOAT& Value) -> void { Component->SetNearDistance(Value); },
			static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
		AddClassPropertyAccessors<PCameraComponent, FLOAT>(ClassHash, PE_TEXT("FarDistance"),
			[](const PCameraComponent* Component) -> FLOAT { return Component->GetCameraViewInfo().FarDist; },
			[](PCameraComponent* Component, const FLOAT& Value) -> void { Component->SetFarDistance(Value); },
			static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
		AddClassPropertyAccessors<PCameraComponent, FLOAT>(ClassHash, PE_TEXT("ExposureValue100"),
			[](const PCameraComponent* Component) -> FLOAT { return Component->GetExposureValue100(); },
			[](PCameraComponent* Component, const FLOAT& Value) -> void { Component->SetExposureValue100(Value); },
			static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
		AddClassPropertyAccessors<PCameraComponent, FLOAT>(ClassHash, PE_TEXT("ISO"),
			[](const PCameraComponent* Component) -> FLOAT { return Component->GetISO(); },
			[](PCameraComponent* Component, const FLOAT& Value) -> void { Component->SetISO(Value); },
			static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
		AddClassPropertyAccessors<PCameraComponent, FLOAT>(ClassHash, PE_TEXT("ExposureCompensation"),
			[](const PCameraComponent* Component) -> FLOAT { return Component->GetExposureCompensation(); },
			[](PCameraComponent* Component, const FLOAT& Value) -> void { Component->SetExposureCompensation(Value); },
			static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
	}

	static void RegisterClassTypes()
	{
		RegisterClassType<PCameraComponent, PSceneComponent>();
		RegisterClassProperties();
	}

	PE_REGISTER_CLASS_TYPE(&RegisterClassTypes);


	void PCameraComponent::TickRenderImpl()
	{
		if(IsRenderStateDirty())
		{
			RefreshViewDescription();
			SendUpdateRenderState();
		}
	}

	PCameraComponent::PCameraComponent(FLOAT InViewportLeftTopX, FLOAT InViewportLeftTopY, FLOAT InViewportWidth, FLOAT InViewportHeight, FLOAT InFovAngleY, FLOAT InFarDist, FLOAT InNearDist)
		: ViewProxy(nullptr)
	{
		ViewDescription.ViewInfo = ECameraViewInfo(InViewportLeftTopX, InViewportLeftTopY, InViewportWidth, InViewportHeight, InFovAngleY, InFarDist, InNearDist);
		RefreshViewDescription();
		POBJ_DEBUGNAME_SET(this, PE_TEXT("CameraComponent"));
	}
	PCameraComponent::PCameraComponent()
		: ViewProxy(nullptr)
	{
		RefreshViewDescription();
	}
	PCameraComponent::~PCameraComponent()
	{
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), ("SceneProxy is not null in camera component distruction."), (!ViewProxy));
	}
	void PCameraComponent::SetCameraViewInfo(FLOAT InTopLeftX, FLOAT InTopLeftY, FLOAT InWidth, FLOAT InHeight, FLOAT InFovAngleY, FLOAT InFarDist, FLOAT InNearDist)
	{
		ViewDescription.ViewInfo.Viewport.TopLeftX	= InTopLeftX;
		ViewDescription.ViewInfo.Viewport.TopLeftY	= InTopLeftY;
		ViewDescription.ViewInfo.Viewport.Width		= InWidth;
		ViewDescription.ViewInfo.Viewport.Height	= InHeight;
		ViewDescription.ViewInfo.Viewport.MinDepth	= RCommonSettings::RENDER_DEPTH_NEAR;
		ViewDescription.ViewInfo.Viewport.MaxDepth	= RCommonSettings::RENDER_DEPTH_FAR;
		ViewDescription.ViewInfo.FovAngleY	= InFovAngleY;
		ViewDescription.ViewInfo.FarDist	= InFarDist;
		ViewDescription.ViewInfo.NearDist	= InNearDist;

		RefreshViewDescription();
		MarkRenderStateAsDirty();
	}
	void PCameraComponent::SetViewport(FLOAT InTopLeftX, FLOAT InTopLeftY, FLOAT InWidth, FLOAT InHeight)
	{
		ViewDescription.ViewInfo.Viewport.TopLeftX	= InTopLeftX;
		ViewDescription.ViewInfo.Viewport.TopLeftY	= InTopLeftY;
		ViewDescription.ViewInfo.Viewport.Width		= InWidth;
		ViewDescription.ViewInfo.Viewport.Height	= InHeight;
		ViewDescription.ViewInfo.Viewport.MinDepth	= RCommonSettings::RENDER_DEPTH_NEAR;
		ViewDescription.ViewInfo.Viewport.MaxDepth	= RCommonSettings::RENDER_DEPTH_FAR;

		RefreshViewDescription();
		MarkRenderStateAsDirty();
	}
	void PCameraComponent::SetFov(FLOAT InFovAngleY)
	{
		ViewDescription.ViewInfo.FovAngleY = InFovAngleY;

		RefreshViewDescription();
		MarkRenderStateAsDirty();
	}
	void PCameraComponent::SetNearDistance(FLOAT InNearDist)
	{
		ViewDescription.ViewInfo.NearDist = InNearDist;

		RefreshViewDescription();
		MarkRenderStateAsDirty();
	}
	void PCameraComponent::SetFarDistance(FLOAT InFarDist)
	{
		ViewDescription.ViewInfo.FarDist = InFarDist;

		RefreshViewDescription();
		MarkRenderStateAsDirty();
	}
	void PCameraComponent::SetExposureValue100(FLOAT InExposureValue100)
	{
		ViewDescription.ViewInfo.ExposureValue100 = InExposureValue100;

		RefreshViewDescription();
		MarkRenderStateAsDirty();
	}
	void PCameraComponent::SetISO(FLOAT InISO)
	{
		ViewDescription.ViewInfo.ISO = InISO;

		RefreshViewDescription();
		MarkRenderStateAsDirty();
	}
	void PCameraComponent::SetExposureCompensation(FLOAT InStops)
	{
		ViewDescription.ViewInfo.ExposureCompensation = InStops;

		RefreshViewDescription();
		MarkRenderStateAsDirty();
	}
	Vector3 PCameraComponent::TransformScreenToWorld(const Vector3& InScreenCoordWithZ) const
	{
		Vector3 Result;
		ViewDescription.ViewMatrix.TransformScreenPointToWorld(ViewDescription.ViewInfo.Viewport, InScreenCoordWithZ, Result);
		return Result;
	}
	BOOL32 PCameraComponent::TransformWorldToScreen(const Vector3& InWorldLocation, Vector3& OutScreenCoordWithZ) const
	{
		return (ViewDescription.ViewMatrix.TransformWorldPointToScreen(ViewDescription.ViewInfo.Viewport, InWorldLocation, OutScreenCoordWithZ));
	}
	Vector3 PCameraComponent::TransformWorldToView(const Vector3& InWorldLocation) const
	{
		Vector3 Result;
		ViewDescription.ViewMatrix.TransformWorldPointToView(InWorldLocation, Result);
		return Result;
	}
	Vector3 PCameraComponent::TransformViewToWorld(const Vector3& InViewLocation) const
	{
		Vector3 Result;
		ViewDescription.ViewMatrix.TransformViewPointToWorld(InViewLocation, Result);
		return Result;
	}
	BOOL32 PCameraComponent::IsMainCamera() const
	{
		return ViewDescription.bIsMainView;
	}
	void PCameraComponent::RefreshViewDescription()
	{
		// The description is the whole view value: the transform comes from the component, the
		// lens and exposure from ViewInfo, and the projection and the world space frustum are
		// derived from the two together.
		ViewDescription.Transform = ERenderTransformInfo(GetComponentWorldLocation(), GetComponentWorldRotation(), GetComponentWorldScale());
		BuildViewProjection(ViewDescription);
	}

	void PCameraComponent::SetIsMainCamera(BOOL32 IsMain)
	{
		ViewDescription.bIsMainView = IsMain;
		MarkRenderStateAsDirty();
	}

	// Render proxy functions START
	RViewProxy* PCameraComponent::CreateSceneProxy()
	{
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), ("Try creating mesh scene proxy, but already exist scene proxy."), (!ViewProxy));
		ViewProxy = new RViewProxy(this);
		return ViewProxy;
	}
	void PCameraComponent::CreateRenderState()
	{
		PSceneComponent::CreateRenderState();
		if (ShouldRender())
		{
			if (PWorld* World = this->GetWorld())
			{
				if (RSceneInterface* RenderScene = World->GetRenderScene())
				{
					// Refresh from the component's current world transform before AddCamera
					// snapshots the description. Without this, the proxy's first publish would
					// carry the identity ViewPart the ctor saw, and the first frame's view
					// block would stay at identity until the next update command drained.
					RefreshViewDescription();
					RenderScene->AddCamera(this);
				}
			}
		}
	}
	void PCameraComponent::DestroyRenderState()
	{
		if (PWorld* World = this->GetWorld())
		{
			if (RSceneInterface* RenderScene = World->GetRenderScene())
			{
				RenderScene->RemoveCamera(this);
			}
		}
		PSceneComponent::DestroyRenderState();
	}
	void PCameraComponent::SendUpdateRenderState()
	{
		if (ShouldRender() && IsRenderStateDirty())
		{
			if (PWorld* World = this->GetWorld())
			{
				if (RSceneInterface* RenderScene = World->GetRenderScene())
				{
					RenderScene->UpdateCamera(this);
				}
			}
		}
		PSceneComponent::SendUpdateRenderState();
	}

	// Render proxy functions END

#if ENGINE_EDITOR_ONLY
	void PCameraComponent::GenerateComponentDetail()
	{
		PSceneComponent::GenerateComponentDetail();

		if (ImGui::TreeNodeEx("Exposure"))
		{
			// Exposure belongs to the display boundary: these three numbers decide which scene
			// luminance maps to display white, and none of them changes the luminance the scene
			// itself stores.
			FLOAT TempExposureValue100 = GetExposureValue100();
			if (ImGui::DragFloat("EV100", &TempExposureValue100, 0.01f, 0.f, 24.f, "%.2f"))
			{
				SetExposureValue100(TempExposureValue100);
			}

			FLOAT TempISO = GetISO();
			if (ImGui::DragFloat("ISO", &TempISO, 1.f, 25.f, 6400.f, "%.0f"))
			{
				SetISO(TempISO);
			}

			// In stops. Positive values brighten, which is the direction a photographer expects.
			FLOAT TempCompensation = GetExposureCompensation();
			if (ImGui::DragFloat("Compensation", &TempCompensation, 0.1f, -5.f, 5.f, "%.2f EV"))
			{
				SetExposureCompensation(TempCompensation);
			}

			ImGui::Text("Display white at %.1f cd/m2", GetSaturationLuminance());
			ImGui::Text("Gain %.6e", GetExposureGain());

			if (ImGui::Button("Reset"))
			{
				SetExposureValue100(EEngineSettings::ENGINE_CAMERA_EV100);
				SetISO(EEngineSettings::ENGINE_CAMERA_ISO);
				SetExposureCompensation(EEngineSettings::ENGINE_CAMERA_EXPOSURE_COMPENSATION);
			}
			ImGui::TreePop();
		}
	}
#endif

};
