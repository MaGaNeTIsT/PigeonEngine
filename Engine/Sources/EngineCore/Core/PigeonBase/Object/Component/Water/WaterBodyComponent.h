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

		TSharedPtr<EShaderParameterSet>	SharedShaderParameters;
		mutable BOOL32			bResetRequested		= FALSE;
		mutable BOOL32			bGroundCaptureRequested = TRUE;

#if ENGINE_EDITOR_ONLY
		TArray<const EShaderInstance*>	PassInstances;
#endif

	};

}	// namespace PigeonEngine
