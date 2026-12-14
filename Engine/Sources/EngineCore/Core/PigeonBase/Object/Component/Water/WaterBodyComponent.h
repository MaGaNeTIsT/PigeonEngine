#pragma once

#include <CoreMinimal.h>
#include <PigeonBase/Object/Component/Primitive/PrimitiveComponent.h>
#include <PigeonBase/Object/Component/Water/WaterBodyTypes.h>

namespace PigeonEngine
{

	class EShaderInstance;
	class EShaderParameterSet;

	/*
	* One water body: the simulation domain and the surface that draws it. Modifiers are
	* separate primitives associated by the water manager's bounds.
	*/
	class PWaterBodyComponent final : public PPrimitiveComponent
	{
		CLASS_VIRTUAL_NOCOPY_BODY(PWaterBodyComponent)

	public:
		// Domain
		void	SetAreaSize(FLOAT InAreaSizeX, FLOAT InAreaSizeZ);
		void	SetTexelWorldSize(FLOAT InTexelWorldSizeX, FLOAT InTexelWorldSizeZ);
		void	SetResolution(UINT32 InResolutionX, UINT32 InResolutionZ);
		void	SetSurfaceTessellation(UINT32 InTessellation);
		// The initial surface relative to the reference Y, at most zero. The default is the
		// domain's bottom, so a body starts dry until a modifier injects water.
		void	SetInitialSurfaceOffset(FLOAT InOffset);
		void	ResetInitialSurfaceToDomainBottom();
		void	SetReferenceYOffset(FLOAT InOffset);
		void	SetHeightWetHighPrecision(BOOL32 InIsHighPrecision);
		void	SetEnabled(BOOL32 InIsEnabled);

		// Physics and transport. These values reach several passes in one step, so the
		// component owns them and the body publishes them every frame.
		void	SetPhysics(FLOAT InGravity, FLOAT InVelocityClamp, FLOAT InAccelerationClamp
			, FLOAT InFriction, FLOAT InDamping, FLOAT InOvershootingBlend, FLOAT InOvershootingEdge
			, FLOAT InMinWater);
		void	SetFoamTransport(FLOAT InFoamFadeSpeed, FLOAT InFoamShallowDepth, FLOAT InFoamShallowGenerate
			, FLOAT InFoamWaveGenerate, FLOAT InFoamAdvection, FLOAT InFluidTransportMax
			, FLOAT InEvaporationDepth, FLOAT InFluxEnergy);
		void	SetWet(FLOAT InDryingDelay, FLOAT InDryingSpeed, FLOAT InSurfaceSmoothing);

		// SDF
		void	SetSDFEnabled(BOOL32 InIsEnabled);
		void	SetSDFBeachWaveEnabled(BOOL32 InIsEnabled);
		void	SetSDFSettings(UINT32 InResolutionX, UINT32 InResolutionZ, FLOAT InThreshold, FLOAT InMaxDistance);
		void	RefreshSDF();

		// Ground
		void	SetGroundFlat();
		void	SetGroundCaptured(FLOAT InCaptureHeight, FLOAT InDepthMax);
		void	SetGroundHeightMap(const TArray<FLOAT>& InRelativeDepths);
		void	RefreshGroundCapture();

		// Time
		void	SetTimeStep(FLOAT InFixedTimeStep, UINT32 InMaxSubsteps, FLOAT InTimeScale);
		void	SetWaveEnabled(BOOL32 InIsEnabled);
		void	ResetSimulation();

		// Surface
		void	SetMaterialInstance(const EShaderInstance* InInstance);
		void	SetWaterHeightScale(FLOAT InScale);
		void	SetWaterMaxHeight(FLOAT InMaxHeight);

		// Authoring. The material folder is the source identifier; the shader name is derived
		// from its last path segment and the water program is fixed by this component.
		void	SetSurfaceMaterial(const EString& InMaterialFolder);
		PE_NODISCARD const EString&	GetSurfaceMaterial() const noexcept { return SurfaceMaterial; }

		// Readback used by level serialization and the editor.
		PE_NODISCARD Vector2Int	GetResolution() const noexcept { return Vector2Int(static_cast<INT32>(ResolutionX), static_cast<INT32>(ResolutionZ)); }
		PE_NODISCARD Vector2	GetAreaSize() const noexcept { return Vector2(AreaSizeX, AreaSizeZ); }
		PE_NODISCARD UINT32		GetSurfaceTessellation() const noexcept { return SurfaceTessellation; }
		PE_NODISCARD FLOAT		GetInitialSurfaceOffset() const noexcept { return InitialSurfaceOffset; }
		PE_NODISCARD FLOAT		GetReferenceYOffset() const noexcept { return ReferenceYOffset; }
		PE_NODISCARD BOOL32		GetEnabled() const noexcept { return bEnable; }
		PE_NODISCARD EWaterGroundType	GetGroundType() const noexcept { return GroundType; }
		void					SetGroundType(EWaterGroundType InGroundType);
		PE_NODISCARD FLOAT		GetGroundCaptureHeight() const noexcept { return GroundCaptureHeight; }
		void					SetGroundCaptureHeight(FLOAT InHeight);
		PE_NODISCARD FLOAT		GetGroundDepthMax() const noexcept { return GroundDepthMax; }
		void					SetGroundDepthMax(FLOAT InDepthMax);
		PE_NODISCARD TArray<FLOAT>	GetGroundRelativeDepths() const;
		void					SetGroundRelativeDepths(const TArray<FLOAT>& InRelativeDepths);
		PE_NODISCARD BOOL32		GetWaveEnabled() const noexcept { return bEnableWave; }
		PE_NODISCARD FLOAT		GetFixedTimeStep() const noexcept { return FixedTimeStep; }
		PE_NODISCARD UINT32		GetMaxSubsteps() const noexcept { return MaxSubsteps; }
		PE_NODISCARD FLOAT		GetTimeScale() const noexcept { return TimeScale; }
		PE_NODISCARD FLOAT		GetWaterHeightScale() const noexcept { return WaterHeightScale; }
		PE_NODISCARD FLOAT		GetWaterMaxHeight() const noexcept { return WaterMaxHeight; }
		// Remaining authored fields. Physics, foam and wet are written through group setters
		// that update several passes at once, so the reflection reads each member back and
		// routes its setter through the group setter with the other members unchanged.
		PE_NODISCARD BOOL32		GetHeightWetHighPrecision() const noexcept { return bHeightWetHighPrecision; }
		PE_NODISCARD FLOAT		GetGravity() const noexcept { return Gravity; }
		PE_NODISCARD FLOAT		GetVelocityClamp() const noexcept { return VelocityClamp; }
		PE_NODISCARD FLOAT		GetAccelerationClamp() const noexcept { return AccelerationClamp; }
		PE_NODISCARD FLOAT		GetFriction() const noexcept { return Friction; }
		PE_NODISCARD FLOAT		GetDamping() const noexcept { return Damping; }
		PE_NODISCARD FLOAT		GetOvershootingBlend() const noexcept { return OvershootingBlend; }
		PE_NODISCARD FLOAT		GetOvershootingEdge() const noexcept { return OvershootingEdge; }
		PE_NODISCARD FLOAT		GetMinWater() const noexcept { return MinWater; }
		PE_NODISCARD FLOAT		GetFoamFadeSpeed() const noexcept { return FoamFadeSpeed; }
		PE_NODISCARD FLOAT		GetFoamShallowDepth() const noexcept { return FoamShallowDepth; }
		PE_NODISCARD FLOAT		GetFoamShallowGenerate() const noexcept { return FoamShallowGenerate; }
		PE_NODISCARD FLOAT		GetFoamWaveGenerate() const noexcept { return FoamWaveGenerate; }
		PE_NODISCARD FLOAT		GetFoamAdvection() const noexcept { return FoamAdvection; }
		PE_NODISCARD FLOAT		GetFluidTransportMax() const noexcept { return FluidTransportMax; }
		PE_NODISCARD FLOAT		GetEvaporationDepth() const noexcept { return EvaporationDepth; }
		PE_NODISCARD FLOAT		GetFluxEnergy() const noexcept { return FluxEnergy; }
		PE_NODISCARD FLOAT		GetWetDryingDelay() const noexcept { return WetDryingDelay; }
		PE_NODISCARD FLOAT		GetWetDryingSpeed() const noexcept { return WetDryingSpeed; }
		PE_NODISCARD FLOAT		GetSurfaceSmoothing() const noexcept { return SurfaceSmoothing; }
		PE_NODISCARD BOOL32		GetSDFEnabled() const noexcept { return bSDFEnabled; }
		PE_NODISCARD BOOL32		GetSDFBeachWaveEnabled() const noexcept { return bSDFBeachWaveEnabled; }
		PE_NODISCARD Vector2Int	GetSDFResolution() const noexcept { return Vector2Int(static_cast<INT32>(SDFResolutionX), static_cast<INT32>(SDFResolutionZ)); }
		PE_NODISCARD FLOAT		GetSDFThreshold() const noexcept { return SDFThreshold; }
		PE_NODISCARD FLOAT		GetSDFMaxDistance() const noexcept { return SDFMaxDistance; }

		// Exposed SWE parameters. Every SWE program parents its block to this set.
		PE_NODISCARD EShaderParameterSet&		GetSharedShaderParameters();
		PE_NODISCARD const EShaderParameterSet&	GetSharedShaderParameters() const;

	public:
		virtual const EName&	GetRenderProxyTypeName() const override;
		virtual BOOL32			BuildRenderSnapshot(FPrimitiveRenderSnapshot& OutSnapshot) const override;
		virtual void			CollectRenderAssets(FPrimitiveRenderAssetReport& InOutReport) const override;
		virtual void			CreateRenderState() override;
		virtual void			DestroyRenderState() override;
		virtual void			SendUpdateRenderState() override;
	protected:
		virtual void			BeginAddedToScene(PWorld* InWorld) override;

#if ENGINE_EDITOR_ONLY
	protected:
		virtual void	TickRenderImpl() override;
	public:
		virtual void	GenerateComponentDetail() override;
		virtual void	CollectEditorShaderParameters(TArray<FEditorShaderParameterSource>& OutSources) const override;
	private:
		void			RefreshShaderInstances();
#endif

	private:
		void	RequestGroundRefresh();
		void	RequestSurfaceMaterial();
		BOOL32	TryResolveSurfaceMaterial();
		void	ApplyDefaultSimulationParameters();

	private:
		FLOAT					AreaSizeX			= 1000.f;
		FLOAT					AreaSizeZ			= 1000.f;
		UINT32					ResolutionX			= 256u;
		UINT32					ResolutionZ			= 256u;
		UINT32					SurfaceTessellation	= 256u;
		FLOAT					ReferenceYOffset	= 0.f;
		FLOAT					InitialSurfaceOffset = -2000.f;
		BOOL32					bHeightWetHighPrecision = TRUE;
		BOOL32					bEnable				= TRUE;

		EWaterGroundType		GroundType			= EWaterGroundType::WATER_GROUND_CAPTURED;
		FLOAT					GroundCaptureHeight	= 500.f;
		FLOAT					GroundDepthMax		= 2000.f;
		TSharedPtr<TArray<FLOAT>>	GroundRelativeDepths;
		UINT32					GroundRevision		= 0u;

		FLOAT					FixedTimeStep		= 1.f / 60.f;
		UINT32					MaxSubsteps			= 3u;
		FLOAT					TimeScale			= 1.f;
		BOOL32					bEnableWave			= FALSE;

		FLOAT					Gravity				= 981.f;
		FLOAT					VelocityClamp		= 1000.f;
		FLOAT					AccelerationClamp	= 1000.f;
		FLOAT					Friction			= 0.0005f;
		FLOAT					Damping				= 0.02f;
		FLOAT					OvershootingBlend	= 0.3f;
		FLOAT					OvershootingEdge	= 2.f;
		FLOAT					MinWater			= 0.000001f;

		FLOAT					FoamFadeSpeed		= 0.001f;
		FLOAT					FoamShallowDepth	= 400.f;
		FLOAT					FoamShallowGenerate	= 0.1f;
		FLOAT					FoamWaveGenerate	= 0.f;
		FLOAT					FoamAdvection		= 1.f;
		FLOAT					FluidTransportMax	= 500.f;
		FLOAT					EvaporationDepth	= 0.001f;
		FLOAT					FluxEnergy			= 1.f;

		FLOAT					WetDryingDelay		= 1.f;
		FLOAT					WetDryingSpeed		= 2.f;
		FLOAT					SurfaceSmoothing	= 0.001f;

		BOOL32					bSDFEnabled			= FALSE;
		BOOL32					bSDFBeachWaveEnabled = FALSE;
		UINT32					SDFResolutionX		= 256u;
		UINT32					SDFResolutionZ		= 256u;
		FLOAT					SDFThreshold		= 0.5f;
		FLOAT					SDFMaxDistance		= 500.f;
		mutable BOOL32			bSDFRefreshRequested = FALSE;

		const EShaderInstance*	WaterMaterialInstance = nullptr;
		FLOAT					WaterHeightScale	= 1.f;
		FLOAT					WaterMaxHeight		= 300.f;
		EString					SurfaceMaterial		= EString(PE_TEXT("Projects/Demo/Water/M_Water"));
		// Cancels the deferred material step queued by an older SurfaceMaterial request.
		UINT32					SurfaceMaterialRequestGeneration = 0u;

		TSharedPtr<EShaderParameterSet>	SharedShaderParameters;
		mutable BOOL32			bResetRequested		= FALSE;
		mutable BOOL32			bGroundCaptureRequested = TRUE;

#if ENGINE_EDITOR_ONLY
		TArray<const EShaderInstance*>	PassInstances;
#endif

	};

}	// namespace PigeonEngine
