#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>
#include <PigeonBase/Object/Component/ViewDescription.h>
#if ENGINE_EDITOR_ONLY
#include <imgui.h>
#endif

namespace PigeonEngine
{

	class RViewProxy;

	/*
	* The images a capture view is usually asked for.
	*
	* A preset states the pass set and the output roles together, because the two have to
	* agree: a view that hands out the display colour needs the copy that produces it.
	*/
	enum ECapturePresetType : UINT8
	{
		CAPTURE_PRESET_DEPTH = 0,
		CAPTURE_PRESET_DEPTH_LINEAR,
		CAPTURE_PRESET_SCENE_COLOR,
		CAPTURE_PRESET_SCENE_COLOR_DISPLAY,
		CAPTURE_PRESET_COUNT
	};

	/*
	* A view that renders because something asked for its image, not because it presents.
	*
	* It publishes the same FRenderViewDescription a camera does, so the renderer treats the
	* two alike; what differs is that its targets are view assets and that it renders on
	* request instead of every frame.
	*/
	class PCaptureComponent : public PSceneComponent
	{
		CLASS_VIRTUAL_NOCOPY_BODY(PCaptureComponent)
	protected:
		virtual void TickRenderImpl() override;
	public:
		PCaptureComponent(FLOAT InViewportWidth, FLOAT InViewportHeight);

		PE_NODISCARD const FRenderViewDescription&	GetViewDescription() const { return ViewDescription; }
		// Asks for one image. The request is consumed by the next recorded frame.
		void	RequestRender();
		// The request pending on this component, cleared as the update is handed to the scene.
		PE_NODISCARD BOOL32	ConsumeRenderRequest();
	public:
		void	SetViewportSize(UINT32 InWidth, UINT32 InHeight);
		// Perspective lens. The viewport's aspect ratio decides the horizontal field.
		void	SetPerspectiveLens(FLOAT InFovAngleYDegrees, FLOAT InNearDist, FLOAT InFarDist);
		// Orthographic lens, stated as the world extent the view covers along its local X and Y.
		void	SetOrthographicLens(FLOAT InExtentX, FLOAT InExtentY, FLOAT InNearDist, FLOAT InFarDist);
		void	SetEnabledPassMask(UINT64 InPassMask);
		void	SetCaptureOutputMask(UINT32 InOutputMask);
		void	SetUpdateMode(EViewUpdateModeType InUpdateMode);
		void	SetCullMode(EViewCullModeType InCullMode);
		void	SetPrimitiveCategoryMask(UINT64 InMask);
		void	SetFilterFlags(UINT64 InFlags);
		void	SetUseShadows(BOOL32 InIsUseShadows);
		void	ApplyPreset(ECapturePresetType InPreset);
	public:
		RViewProxy*			CreateSceneProxy();
		virtual void		CreateRenderState() override;
		virtual void		DestroyRenderState() override;
		virtual void		SendUpdateRenderState() override;
	protected:
		// Rebuilds the derived matrix and world space frustum from the component transform and
		// the lens the setters wrote.
		void				RefreshViewDescription();
	protected:
		FRenderViewDescription	ViewDescription;
		BOOL32					bRenderRequested = FALSE;
#if ENGINE_EDITOR_ONLY
	public:
		// The image the renderer produced, as the editor's texture handle. Written on the
		// render thread and read by the panel; invalid until a frame produced it.
		PE_NODISCARD ImTextureID	GetOutputTextureId() const { return OutputTextureId; }
		void						SetOutputTextureId(ImTextureID InTextureId) { OutputTextureId = InTextureId; }
		virtual void				GenerateComponentDetail() override;
	protected:
		ImTextureID					OutputTextureId = ImTextureID_Invalid;
#endif
	public:
		RViewProxy*			ViewProxy;	// ONLY render thread could use this proxy pointer.
	};

};
