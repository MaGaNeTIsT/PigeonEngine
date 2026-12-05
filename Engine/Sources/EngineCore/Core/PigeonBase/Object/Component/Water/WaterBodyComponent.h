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
		void	SetInitialDepth(FLOAT InInitialDepth);
		void	SetReferenceYOffset(FLOAT InOffset);
		void	SetEnabled(BOOL32 InIsEnabled);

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
		PE_NODISCARD FLOAT		GetInitialDepth() const noexcept { return InitialDepth; }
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
		FLOAT					InitialDepth		= 10.f;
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
