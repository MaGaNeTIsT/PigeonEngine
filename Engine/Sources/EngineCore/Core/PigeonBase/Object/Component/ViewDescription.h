#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>
#include <Config/EngineConfig.h>
#include <RenderConfig/RenderConfig.h>
#include <PigeonBase/Object/Component/SceneComponent.h>
#include <Renderer/RenderFilter.h>

namespace PigeonEngine
{

	/*
	* How a view projects its domain.
	*
	* A perspective view states its lens through ECameraViewInfo. An orthographic view states
	* the world extent it covers along its local X and Y, which is what makes a top down capture
	* a height or depth field of a known region instead of a perspective image of it.
	*/
	enum EViewProjectionType : UINT8
	{
		VIEW_PROJECTION_PERSPECTIVE = 0,
		VIEW_PROJECTION_ORTHOGRAPHIC
	};

	/*
	* How often a view renders.
	*
	* A camera is part of every frame. A capture view exists for a consumer, so it renders only
	* on the frames that consumer asks for and costs nothing otherwise.
	*/
	enum EViewUpdateModeType : UINT8
	{
		VIEW_UPDATE_MODE_REQUEST = 0,
		VIEW_UPDATE_MODE_EVERY_FRAME
	};

	/*
	* The lens, the viewport and the exposure of a view.
	*/
	struct ECameraViewInfo
	{
		ECameraViewInfo() noexcept : Viewport(EViewport(Vector2::Zero(), Vector2::One(), Vector2(RCommonSettings::RENDER_DEPTH_NEAR, RCommonSettings::RENDER_DEPTH_FAR)))
			, FovAngleY(EEngineSettings::ENGINE_CAMERA_FOV), FarDist(RCommonSettings::RENDER_CAMERA_FAR), NearDist(RCommonSettings::RENDER_CAMERA_NEAR)
			, ExposureValue100(EEngineSettings::ENGINE_CAMERA_EV100), ISO(EEngineSettings::ENGINE_CAMERA_ISO)
			, ExposureCompensation(EEngineSettings::ENGINE_CAMERA_EXPOSURE_COMPENSATION)
		{
		}
		ECameraViewInfo(const ECameraViewInfo& Other) noexcept
			: Viewport(EViewport(Vector2(Other.Viewport.TopLeftX, Other.Viewport.TopLeftY), Vector2(Other.Viewport.Width, Other.Viewport.Height), Vector2(RCommonSettings::RENDER_DEPTH_NEAR, RCommonSettings::RENDER_DEPTH_FAR)))
			, FovAngleY(Other.FovAngleY), FarDist(Other.FarDist), NearDist(Other.NearDist)
			, ExposureValue100(Other.ExposureValue100), ISO(Other.ISO)
			, ExposureCompensation(Other.ExposureCompensation)
		{
		}
		ECameraViewInfo(FLOAT InTopLeftX, FLOAT InTopLeftY, FLOAT InWidth, FLOAT InHeight, FLOAT InFovAngleY = EEngineSettings::ENGINE_CAMERA_FOV, FLOAT InFarDist = RCommonSettings::RENDER_CAMERA_FAR, FLOAT InNearDist = RCommonSettings::RENDER_CAMERA_NEAR) noexcept
			: Viewport(EViewport(Vector2(InTopLeftX, InTopLeftY), Vector2(InWidth, InHeight), Vector2(RCommonSettings::RENDER_DEPTH_NEAR, RCommonSettings::RENDER_DEPTH_FAR)))
			, FovAngleY(InFovAngleY), FarDist(InFarDist), NearDist(InNearDist)
			, ExposureValue100(EEngineSettings::ENGINE_CAMERA_EV100), ISO(EEngineSettings::ENGINE_CAMERA_ISO)
			, ExposureCompensation(EEngineSettings::ENGINE_CAMERA_EXPOSURE_COMPENSATION)
		{
		}
		ECameraViewInfo& operator=(const ECameraViewInfo& Other)
		{
			Viewport = EViewport(
				Vector2(Other.Viewport.TopLeftX, Other.Viewport.TopLeftY),
				Vector2(Other.Viewport.Width, Other.Viewport.Height),
				Vector2(RCommonSettings::RENDER_DEPTH_NEAR, RCommonSettings::RENDER_DEPTH_FAR));
			FovAngleY	= Other.FovAngleY;
			FarDist		= Other.FarDist;
			NearDist	= Other.NearDist;
			ExposureValue100		= Other.ExposureValue100;
			ISO						= Other.ISO;
			ExposureCompensation	= Other.ExposureCompensation;
			return (*this);
		}
		// The luminance in cd/m2 that maps to display white, from the exposure value at ISO 100
		// and the sensitivity. The 99.3 is the calibration constant that makes EV100 14.64 put
		// display white just above a sunlit white surface, which is the Sunny-16 rule.
		PE_NODISCARD FLOAT GetSaturationLuminance() const noexcept
		{
			const FLOAT SafeISO = ((ISO > 0.001f) ? ISO : 0.001f);
			return ((99.3f * EMath::Exp2(ExposureValue100)) / SafeISO);
		}
		// Scene luminance to display signal, the one scalar the display pipeline applies before
		// tone mapping. Exposure compensation is in stops, so it divides in linear space.
		PE_NODISCARD FLOAT GetExposureGain() const noexcept
		{
			const FLOAT SaturationLuminance = GetSaturationLuminance();
			if (SaturationLuminance <= 0.f)
			{
				return 0.f;
			}
			return (EMath::Exp2(-ExposureCompensation) / SaturationLuminance);
		}

		EViewport	Viewport;
		FLOAT		FovAngleY;
		FLOAT		FarDist;
		FLOAT		NearDist;
		// Physical exposure. EV100 is the exposure value at ISO 100, and the pair is the whole
		// exposure API; aperture and shutter reach it as EV, never as separate fields.
		FLOAT		ExposureValue100;
		FLOAT		ISO;
		FLOAT		ExposureCompensation;	// in stops (EV)
	};

	/*
	* The complete description of one view: where it is, how it projects, what it filters and
	* which passes it runs. A camera, a shadow view and a capture view produce the same value,
	* so everything below the component layer treats them as one kind of object.
	*
	* EnabledPassMask is the view's pass set, bit N being ERenderPassType value N. Zero means
	* the view runs no pass. It names only the passes the view asks for; a view asset a pass
	* requires (a linear depth, a colour copy) is produced by whichever pass owns it, and is
	* added only when something requires it.
	*
	* ViewMatrix and ViewFrustum are world space: the frustum is what the cull tests against
	* and the matrix is what the shader publishes. BuildViewProjection derives both together.
	* OrthoExtents is an input of that derivation and carries no meaning once it has run.
	*/
	struct FRenderViewDescription
	{
	public:
		ECameraViewInfo			ViewInfo;
		ERenderTransformInfo	Transform;
		EViewProjectionType		ProjectionType	= EViewProjectionType::VIEW_PROJECTION_PERSPECTIVE;
		// World extent of an orthographic view along its local X and Y. Unused when perspective.
		Vector2					OrthoExtents	= Vector2::Zero();
		EViewMatrix				ViewMatrix;
		// World space.
		EFrustum				ViewFrustum;
		EViewKindType			Kind			= EViewKindType::VIEW_KIND_CAMERA;
		BOOL32					bIsMainView		= FALSE;
		EViewUpdateModeType		UpdateMode		= EViewUpdateModeType::VIEW_UPDATE_MODE_REQUEST;
		UINT64					EnabledPassMask	= 0ull;
		UINT64					PrimitiveCategoryMask	= 0ull;
		UINT64					FilterFlags		= 0ull;
		BOOL32					bUseShadows		= TRUE;
		// Bit per EViewOutputRoleType. The view data the view hands to its consumer.
		UINT32					CaptureOutputMask	= 0u;
		EViewCullModeType		CullMode		= EViewCullModeType::VIEW_CULL_MODE_DEFAULT;
	};

	/*
	* Fills ViewMatrix and ViewFrustum from the description's transform and projection. The
	* two are built together because they share one set of projection inputs: a frustum built
	* from a lens the matrix did not use would cull against a camera that does not exist.
	*/
	void	BuildViewProjection(FRenderViewDescription& InOutDescription);

}	// namespace PigeonEngine
