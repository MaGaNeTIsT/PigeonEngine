#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>
#include <PigeonBase/Object/Component/ViewDescription.h>

namespace PigeonEngine
{

	class RViewProxy;

	class PCameraComponent : public PSceneComponent
	{
		friend class PController;

		CLASS_VIRTUAL_NOCOPY_BODY(PCameraComponent)
	protected:
		virtual void TickRenderImpl() override;
	public:

		PCameraComponent(FLOAT InViewportLeftTopX, FLOAT InViewportLeftTopY, FLOAT InViewportWidth, FLOAT InViewportHeight, FLOAT InFovAngleY = EEngineSettings::ENGINE_CAMERA_FOV, FLOAT InFarDist = RCommonSettings::RENDER_CAMERA_FAR, FLOAT InNearDist = RCommonSettings::RENDER_CAMERA_NEAR);
		// The complete view value the render scene consumes. A camera and a capture view publish
		// the same shape, so nothing below the component layer tells them apart.
		const FRenderViewDescription&	GetViewDescription() const { return ViewDescription; }
		const ECameraViewInfo&	GetCameraViewInfo() const { return ViewDescription.ViewInfo; }
		const EViewMatrix&		GetCameraMatrix() const { return ViewDescription.ViewMatrix; }
		const EFrustum&			GetCameraFrustum() const { return ViewDescription.ViewFrustum; }
	public:
		void	SetCameraViewInfo(FLOAT InTopLeftX, FLOAT InTopLeftY, FLOAT InWidth, FLOAT InHeight, FLOAT InFovAngleY = EEngineSettings::ENGINE_CAMERA_FOV, FLOAT InFarDist = RCommonSettings::RENDER_CAMERA_FAR, FLOAT InNearDist = RCommonSettings::RENDER_CAMERA_NEAR);
		void	SetViewport(FLOAT InTopLeftX, FLOAT InTopLeftY, FLOAT InWidth, FLOAT InHeight);
		void	SetFov(FLOAT InFovAngleY);
		void	SetNearDistance(FLOAT InNearDist);
		void	SetFarDistance(FLOAT InFarDist);
	public:
		// Exposure. EV100 and ISO are the whole exposure API: aperture and shutter are folded
		// into EV100 by whoever authors them, which is what keeps the number the renderer reads
		// independent of how the shot was described.
		FLOAT	GetExposureValue100() const noexcept { return ViewDescription.ViewInfo.ExposureValue100; }
		FLOAT	GetISO() const noexcept { return ViewDescription.ViewInfo.ISO; }
		FLOAT	GetExposureCompensation() const noexcept { return ViewDescription.ViewInfo.ExposureCompensation; }
		// The scene luminance in cd/m2 that this camera maps to display white.
		FLOAT	GetSaturationLuminance() const noexcept { return ViewDescription.ViewInfo.GetSaturationLuminance(); }
		FLOAT	GetExposureGain() const noexcept { return ViewDescription.ViewInfo.GetExposureGain(); }
	public:
		void	SetExposureValue100(FLOAT InExposureValue100);
		void	SetISO(FLOAT InISO);
		// In stops. Positive values brighten, which is the direction a photographer expects.
		void	SetExposureCompensation(FLOAT InStops);
	public:
		Vector3	TransformScreenToWorld(const Vector3& InScreenCoordWithZ) const;
		BOOL32	TransformWorldToScreen(const Vector3& InWorldLocation, Vector3& OutScreenCoordWithZ) const;
		Vector3	TransformWorldToView(const Vector3& InWorldLocation) const;
		Vector3	TransformViewToWorld(const Vector3& InViewLocation) const;
	public:
		BOOL32	IsMainCamera() const;
		// Rebuilds the description from the component's current world transform and its lens.
		void	RefreshViewDescription();
		void	SetIsMainCamera(BOOL32 IsMain);
	protected:
		FRenderViewDescription	ViewDescription;

		// Render proxy functions START
	public:
		RViewProxy*			ViewProxy;	// ONLY render thread could use this proxy pointer.
	public:
		RViewProxy*			CreateSceneProxy();
		virtual void		CreateRenderState() override;
		virtual void		DestroyRenderState() override;
		virtual void		SendUpdateRenderState() override;
		// Render proxy functions END

	// ImGui
#if ENGINE_EDITOR_ONLY
	public:
		virtual void	GenerateComponentDetail() override;
#endif

	};

};
