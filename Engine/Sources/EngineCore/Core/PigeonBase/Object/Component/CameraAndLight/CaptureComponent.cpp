#include "CaptureComponent.h"
#include <RenderProxy/ViewProxy.h>
#include <PigeonBase/Object/World/World.h>
#include <Renderer/RenderInterface.h>
#include <Renderer/ScenePass.h>
#include <Renderer/ViewData/StandardViewData.h>


namespace PigeonEngine
{

	static void RegisterClassTypes()
	{
		RegisterClassType<PCaptureComponent, PSceneComponent>();
	}

	PE_REGISTER_CLASS_TYPE(&RegisterClassTypes);

	PCaptureComponent::PCaptureComponent()
		: PCaptureComponent(static_cast<FLOAT>(RCommonSettings::RENDER_TARGET_WIDTH)
			, static_cast<FLOAT>(RCommonSettings::RENDER_TARGET_HEIGHT))
	{
	}
	PCaptureComponent::PCaptureComponent(FLOAT InViewportWidth, FLOAT InViewportHeight)
		: ViewProxy(nullptr)
	{
		ViewDescription.Kind				= EViewKindType::VIEW_KIND_CAPTURE;
		ViewDescription.bIsMainView			= FALSE;
		ViewDescription.UpdateMode			= EViewUpdateModeType::VIEW_UPDATE_MODE_REQUEST;
		ViewDescription.EnabledPassMask		= 0ull;
		ViewDescription.CaptureOutputMask	= 0u;
		ViewDescription.ViewInfo.Viewport	= EViewport(0.f, 0.f, InViewportWidth, InViewportHeight
			, RCommonSettings::RENDER_DEPTH_NEAR, RCommonSettings::RENDER_DEPTH_FAR);
		RefreshViewDescription();
		POBJ_DEBUGNAME_SET(this, PE_TEXT("CaptureComponent"));
	}
	PCaptureComponent::~PCaptureComponent()
	{
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), ("SceneProxy is not null in capture component distruction."), (!ViewProxy));
	}
	void PCaptureComponent::TickRenderImpl()
	{
		// A request made before the view's proxy exists is not consumed yet, so the state is
		// kept dirty until the update can take it.
		if (IsRenderStateDirty() || (bRenderRequested != FALSE))
		{
			RefreshViewDescription();
			MarkRenderStateAsDirty();
			SendUpdateRenderState();
		}
	}
	void PCaptureComponent::SetViewportSize(UINT32 InWidth, UINT32 InHeight)
	{
		ViewDescription.ViewInfo.Viewport = EViewport(0.f, 0.f
			, static_cast<FLOAT>(EMath::Max(InWidth, 1u)), static_cast<FLOAT>(EMath::Max(InHeight, 1u))
			, RCommonSettings::RENDER_DEPTH_NEAR, RCommonSettings::RENDER_DEPTH_FAR);

		RefreshViewDescription();
		MarkRenderStateAsDirty();
	}
	void PCaptureComponent::SetPerspectiveLens(FLOAT InFovAngleYDegrees, FLOAT InNearDist, FLOAT InFarDist)
	{
		ViewDescription.ProjectionType		= EViewProjectionType::VIEW_PROJECTION_PERSPECTIVE;
		ViewDescription.ViewInfo.FovAngleY	= InFovAngleYDegrees;
		ViewDescription.ViewInfo.NearDist	= InNearDist;
		ViewDescription.ViewInfo.FarDist	= InFarDist;

		RefreshViewDescription();
		MarkRenderStateAsDirty();
	}
	void PCaptureComponent::SetOrthographicLens(FLOAT InExtentX, FLOAT InExtentY, FLOAT InNearDist, FLOAT InFarDist)
	{
		ViewDescription.ProjectionType		= EViewProjectionType::VIEW_PROJECTION_ORTHOGRAPHIC;
		ViewDescription.OrthoExtents		= Vector2(InExtentX, InExtentY);
		ViewDescription.ViewInfo.NearDist	= InNearDist;
		ViewDescription.ViewInfo.FarDist	= InFarDist;

		RefreshViewDescription();
		MarkRenderStateAsDirty();
	}
	void PCaptureComponent::SetEnabledPassMask(UINT64 InPassMask)
	{
		ViewDescription.EnabledPassMask = InPassMask;
		MarkRenderStateAsDirty();
	}
	void PCaptureComponent::SetCaptureOutputMask(UINT32 InOutputMask)
	{
		ViewDescription.CaptureOutputMask = InOutputMask;
		MarkRenderStateAsDirty();
	}
	void PCaptureComponent::SetUpdateMode(EViewUpdateModeType InUpdateMode)
	{
		ViewDescription.UpdateMode = InUpdateMode;
		MarkRenderStateAsDirty();
	}
	void PCaptureComponent::SetCullMode(EViewCullModeType InCullMode)
	{
		ViewDescription.CullMode = InCullMode;
		MarkRenderStateAsDirty();
	}
	void PCaptureComponent::SetPrimitiveCategoryMask(UINT64 InMask)
	{
		ViewDescription.PrimitiveCategoryMask = InMask;
		MarkRenderStateAsDirty();
	}
	void PCaptureComponent::SetFilterFlags(UINT64 InFlags)
	{
		ViewDescription.FilterFlags = InFlags;
		MarkRenderStateAsDirty();
	}
	void PCaptureComponent::SetUseShadows(BOOL32 InIsUseShadows)
	{
		ViewDescription.bUseShadows = InIsUseShadows;
		MarkRenderStateAsDirty();
	}
	void PCaptureComponent::ApplyPreset(ECapturePresetType InPreset)
	{
		UINT64 PassMask = 0ull;
		UINT32 OutputMask = 0u;
		switch (InPreset)
		{
		case ECapturePresetType::CAPTURE_PRESET_DEPTH:
			PassMask	= (1ull << static_cast<UINT64>(ERenderPassType::RENDER_PASS_TYPE_DEPTH));
			OutputMask	= GetViewOutputRoleMask(EViewOutputRoleType::VIEW_OUTPUT_ROLE_DEPTH);
			break;
		case ECapturePresetType::CAPTURE_PRESET_DEPTH_LINEAR:
			// The depth pass writes the depth target; the linear pass derives from it and joins
			// the set through the output role.
			PassMask	= (1ull << static_cast<UINT64>(ERenderPassType::RENDER_PASS_TYPE_DEPTH));
			OutputMask	= GetViewOutputRoleMask(EViewOutputRoleType::VIEW_OUTPUT_ROLE_DEPTH_LINEAR);
			break;
		case ECapturePresetType::CAPTURE_PRESET_SCENE_COLOR:
		case ECapturePresetType::CAPTURE_PRESET_SCENE_COLOR_DISPLAY:
			// The passes that write the scene colour, plus the water surface that blends into
			// it. The shadow mask and the colour copies join the set as dependency passes.
			PassMask	= (1ull << static_cast<UINT64>(ERenderPassType::RENDER_PASS_TYPE_BASE))
				| (1ull << static_cast<UINT64>(ERenderPassType::RENDER_PASS_TYPE_SKY))
				| (1ull << static_cast<UINT64>(ERenderPassType::RENDER_PASS_TYPE_LIGHTING))
				| (1ull << static_cast<UINT64>(ERenderPassType::RENDER_PASS_TYPE_WATER_SURFACE));
			OutputMask	= GetViewOutputRoleMask(EViewOutputRoleType::VIEW_OUTPUT_ROLE_SCENE_COLOR);
			if (InPreset == ECapturePresetType::CAPTURE_PRESET_SCENE_COLOR_DISPLAY)
			{
				OutputMask |= GetViewOutputRoleMask(EViewOutputRoleType::VIEW_OUTPUT_ROLE_SCENE_COLOR_DISPLAY);
			}
			break;
		default:
			break;
		}

		ViewDescription.EnabledPassMask		= PassMask;
		ViewDescription.CaptureOutputMask	= OutputMask;
		MarkRenderStateAsDirty();
	}
	void PCaptureComponent::RequestRender()
	{
		bRenderRequested = TRUE;
		MarkRenderStateAsDirty();
	}
	BOOL32 PCaptureComponent::ConsumeRenderRequest()
	{
		const BOOL32 bPendingRequest = bRenderRequested;
		bRenderRequested = FALSE;
		return bPendingRequest;
	}
	void PCaptureComponent::RefreshViewDescription()
	{
		ViewDescription.Transform = ERenderTransformInfo(GetComponentWorldLocation(), GetComponentWorldRotation(), GetComponentWorldScale());
		BuildViewProjection(ViewDescription);
	}

	// Render proxy functions START
	RViewProxy* PCaptureComponent::CreateSceneProxy()
	{
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), ("Try creating capture view proxy, but already exist scene proxy."), (!ViewProxy));
		ViewProxy = new RViewProxy();
		ViewProxy->SetCaptureComponent(this);
		return ViewProxy;
	}
	void PCaptureComponent::CreateRenderState()
	{
		PSceneComponent::CreateRenderState();
		if (ShouldRender())
		{
			if (PWorld* World = this->GetWorld())
			{
				if (RSceneInterface* RenderScene = World->GetRenderScene())
				{
					RefreshViewDescription();
					RenderScene->AddCaptureView(this);
				}
			}
		}
	}
	void PCaptureComponent::DestroyRenderState()
	{
		if (PWorld* World = this->GetWorld())
		{
			if (RSceneInterface* RenderScene = World->GetRenderScene())
			{
				RenderScene->RemoveCaptureView(this);
			}
		}
		PSceneComponent::DestroyRenderState();
	}
	void PCaptureComponent::SendUpdateRenderState()
	{
		if (ShouldRender() && IsRenderStateDirty())
		{
			if (PWorld* World = this->GetWorld())
			{
				if (RSceneInterface* RenderScene = World->GetRenderScene())
				{
					RenderScene->UpdateCaptureView(this);
				}
			}
		}
		PSceneComponent::SendUpdateRenderState();
	}

	// Render proxy functions END

#if ENGINE_EDITOR_ONLY
	void PCaptureComponent::GenerateComponentDetail()
	{
		PSceneComponent::GenerateComponentDetail();

		if (ImGui::TreeNodeEx("Capture Output"))
		{
			const CHAR* UpdateModeNames[] = { "On Request", "Every Frame" };
			INT32 UpdateModeIndex = ((ViewDescription.UpdateMode == EViewUpdateModeType::VIEW_UPDATE_MODE_EVERY_FRAME) ? 1 : 0);
			if (ImGui::Combo("Update Mode", &UpdateModeIndex, UpdateModeNames, static_cast<INT32>(PE_ARRAYSIZE(UpdateModeNames))))
			{
				SetUpdateMode((UpdateModeIndex == 1)
					? EViewUpdateModeType::VIEW_UPDATE_MODE_EVERY_FRAME
					: EViewUpdateModeType::VIEW_UPDATE_MODE_REQUEST);
			}
			const BOOL32 bIsEveryFrame = ((ViewDescription.UpdateMode == EViewUpdateModeType::VIEW_UPDATE_MODE_EVERY_FRAME) ? TRUE : FALSE);
			ImGui::BeginDisabled(bIsEveryFrame != FALSE);
			// Renders this view again into the same targets; the image replaces the previous one.
			if (ImGui::Button("Capture"))
			{
				RequestRender();
			}
			ImGui::EndDisabled();
			if (bIsEveryFrame != FALSE)
			{
				ImGui::SameLine();
				ImGui::TextDisabled("Rendering every frame");
			}

			const ImTextureID TextureId = GetOutputTextureId();
			if (TextureId != ImTextureID_Invalid)
			{
				const FLOAT AspectRatio = ((ViewDescription.ViewInfo.Viewport.Width > 0.f)
					? (ViewDescription.ViewInfo.Viewport.Height / ViewDescription.ViewInfo.Viewport.Width) : 1.f);
				ImGui::Image(TextureId, ImVec2(256.f, 256.f * AspectRatio));
			}
			else
			{
				ImGui::TextUnformatted("No image yet.");
			}
			ImGui::TreePop();
		}
	}
#endif

};
