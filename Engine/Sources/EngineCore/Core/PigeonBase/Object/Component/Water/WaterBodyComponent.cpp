#include "WaterBodyComponent.h"

#include <PigeonBase/Object/World/World.h>
#include <Renderer/RenderInterface.h>
#include <Renderer/ScenePass.h>
#include <Shader/EngineShaderInstanceCache.h>
#include <Shader/ShaderAssetBinding.h>
#include <ShaderAsset/ShaderAsset.h>
#include <ShaderAsset/ShaderInstance.h>
#include <ShaderAsset/ShaderParameterSet.h>
#include <ShaderAsset/ShaderProgram.h>
#if ENGINE_EDITOR_ONLY
#include <Editor/ShaderParameterEditor.h>
#endif

namespace PigeonEngine
{

	static void RegisterClassTypes()
	{
		RegisterClassType<PWaterBodyComponent, PPrimitiveComponent>();
	}

	PE_REGISTER_CLASS_TYPE(&RegisterClassTypes);

	PWaterBodyComponent::PWaterBodyComponent()
	{
		POBJ_DEBUGNAME_SET(this, PE_TEXT("WaterBodyComponent"));
		SharedShaderParameters = EMemory::MakeShared<EShaderParameterSet>();
		SetCastShadow(FALSE);
#if ENGINE_EDITOR_ONLY
		PassInstances.SetNum(static_cast<UINT32>(EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_COUNT));
		for (UINT32 PassIndex = 0u; PassIndex < PassInstances.Num<UINT32>(); PassIndex++)
		{
			PassInstances[PassIndex] = nullptr;
		}
#endif
	}

	PWaterBodyComponent::~PWaterBodyComponent()
	{
		// Nothing to release here: the proxy belongs to the render scene and is deleted by the
		// remove command, so the component never holds a pointer to it.
	}

	EShaderParameterSet& PWaterBodyComponent::GetSharedShaderParameters()
	{
		return *(SharedShaderParameters.get());
	}

	const EShaderParameterSet& PWaterBodyComponent::GetSharedShaderParameters() const
	{
		return *(SharedShaderParameters.get());
	}

	void PWaterBodyComponent::RequestGroundRefresh()
	{
		GroundRevision++;
		bGroundCaptureRequested = TRUE;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::SetAreaSize(const FLOAT InAreaSizeX, const FLOAT InAreaSizeZ)
	{
		AreaSizeX = EMath::Max(InAreaSizeX, 0.0001f);
		AreaSizeZ = EMath::Max(InAreaSizeZ, 0.0001f);
		RequestGroundRefresh();
	}

	void PWaterBodyComponent::SetTexelWorldSize(const FLOAT InTexelWorldSizeX, const FLOAT InTexelWorldSizeZ)
	{
		const FLOAT TexelWorldSizeX = EMath::Max(InTexelWorldSizeX, 0.0001f);
		const FLOAT TexelWorldSizeZ = EMath::Max(InTexelWorldSizeZ, 0.0001f);
		AreaSizeX = TexelWorldSizeX * static_cast<FLOAT>(EMath::Max(1u, ResolutionX));
		AreaSizeZ = TexelWorldSizeZ * static_cast<FLOAT>(EMath::Max(1u, ResolutionZ));
		RequestGroundRefresh();
	}

	void PWaterBodyComponent::SetResolution(const UINT32 InResolutionX, const UINT32 InResolutionZ)
	{
		ResolutionX = EMath::Max(InResolutionX, 1u);
		ResolutionZ = EMath::Max(InResolutionZ, 1u);
		RequestGroundRefresh();
	}

	void PWaterBodyComponent::SetSurfaceTessellation(const UINT32 InTessellation)
	{
		SurfaceTessellation = EMath::Max(InTessellation, 1u);
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::SetInitialDepth(const FLOAT InInitialDepth)
	{
		InitialDepth = EMath::Max(InInitialDepth, 0.f);
		bResetRequested = TRUE;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::SetReferenceYOffset(const FLOAT InOffset)
	{
		ReferenceYOffset = InOffset;
		RequestGroundRefresh();
	}

	void PWaterBodyComponent::SetEnabled(const BOOL32 InIsEnabled)
	{
		bEnable = InIsEnabled;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::SetGroundFlat()
	{
		GroundType = EWaterGroundType::WATER_GROUND_FLAT;
		RequestGroundRefresh();
	}

	void PWaterBodyComponent::SetGroundCaptured(const FLOAT InCaptureHeight, const FLOAT InDepthMax)
	{
		GroundType = EWaterGroundType::WATER_GROUND_CAPTURED;
		GroundCaptureHeight = EMath::Max(InCaptureHeight, 1.f);
		GroundDepthMax = EMath::Max(InDepthMax, 1.f);
		RequestGroundRefresh();
	}

	void PWaterBodyComponent::SetGroundHeightMap(const TArray<FLOAT>& InRelativeDepths)
	{
		TSharedPtr<TArray<FLOAT>> NewGround = EMemory::MakeShared<TArray<FLOAT>>();
		if (NewGround)
		{
			*(NewGround.get()) = InRelativeDepths;
		}
		GroundRelativeDepths = NewGround;
		GroundType = EWaterGroundType::WATER_GROUND_HEIGHT_MAP;
		RequestGroundRefresh();
	}

	void PWaterBodyComponent::RefreshGroundCapture()
	{
		RequestGroundRefresh();
	}

	void PWaterBodyComponent::SetTimeStep(const FLOAT InFixedTimeStep, const UINT32 InMaxSubsteps, const FLOAT InTimeScale)
	{
		FixedTimeStep = EMath::Max(InFixedTimeStep, 0.001f);
		MaxSubsteps = EMath::Max(InMaxSubsteps, 1u);
		TimeScale = EMath::Max(InTimeScale, 0.f);
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::SetWaveEnabled(const BOOL32 InIsEnabled)
	{
		bEnableWave = InIsEnabled;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::ResetSimulation()
	{
		bResetRequested = TRUE;
		RequestGroundRefresh();
	}

	void PWaterBodyComponent::SetMaterialInstance(const EShaderInstance* InInstance)
	{
		WaterMaterialInstance = InInstance;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_ASSETS | PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::SetWaterHeightScale(const FLOAT InScale)
	{
		WaterHeightScale = EMath::Max(InScale, 0.f);
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::SetWaterMaxHeight(const FLOAT InMaxHeight)
	{
		WaterMaxHeight = EMath::Max(InMaxHeight, 0.f);
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	const EName& PWaterBodyComponent::GetRenderProxyTypeName() const
	{
		static const EName ProxyTypeName(PE_TEXT("WaterBodyPrimitive"));
		return ProxyTypeName;
	}

	void PWaterBodyComponent::CollectRenderAssets(FPrimitiveRenderAssetReport& InOutReport) const
	{
		PPrimitiveComponent::CollectRenderAssets(InOutReport);
		if (!WaterMaterialInstance)
		{
			return;
		}
		// The primary pass keeps the material discoverable for the view list and the pass data;
		// the water surface pass is the only one the category mask lets run.
		const FRenderPassDesc& BasePass = FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_BASE);
		if (BasePass.PassName != nullptr)
		{
			InOutReport.SetMaterialInstance(0u, EName(BasePass.PassName), WaterMaterialInstance);
		}
		const FRenderPassDesc& WaterPass = FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_WATER_SURFACE);
		if (WaterPass.PassName != nullptr)
		{
			InOutReport.SetMaterialInstance(0u, EName(WaterPass.PassName), WaterMaterialInstance);
		}
	}

	BOOL32 PWaterBodyComponent::BuildRenderSnapshot(FPrimitiveRenderSnapshot& OutSnapshot) const
	{
		if (!PPrimitiveComponent::BuildRenderSnapshot(OutSnapshot))
		{
			return FALSE;
		}

		const Vector3 WorldLocation = GetComponentWorldLocation();
		FWaterBodyDescription& Description = OutSnapshot.WaterBody;
		Description.ResolutionX			= ResolutionX;
		Description.ResolutionZ			= ResolutionZ;
		Description.AreaLocationX		= WorldLocation.x - (AreaSizeX * 0.5f);
		Description.AreaLocationZ		= WorldLocation.z - (AreaSizeZ * 0.5f);
		Description.AreaSizeX			= AreaSizeX;
		Description.AreaSizeZ			= AreaSizeZ;
		Description.ReferenceY			= WorldLocation.y + ReferenceYOffset;
		Description.InitialDepth		= InitialDepth;
		Description.GroundType			= GroundType;
		Description.GroundRelativeDepths = GroundRelativeDepths;
		Description.GroundRevision		= GroundRevision;
		Description.GroundCaptureHeight	= GroundCaptureHeight;
		Description.GroundDepthMax		= GroundDepthMax;
		Description.bGroundCaptureRequested = bGroundCaptureRequested;
		Description.SurfaceTessellation	= SurfaceTessellation;
		Description.bEnable				= bEnable;
		Description.bEnableWave			= bEnableWave;
		Description.bResetSimulation	= bResetRequested;
		Description.FixedTimeStep		= FixedTimeStep;
		Description.MaxSubsteps			= MaxSubsteps;
		Description.TimeScale			= TimeScale;
		Description.WaterHeightScale	= WaterHeightScale;
		Description.WaterMaxHeight		= WaterMaxHeight;
		Description.SharedShaderParameters = SharedShaderParameters;
		OutSnapshot.bHasWaterBody		= TRUE;

		// The one shot requests belong to this snapshot; a later update must not replay them.
		bGroundCaptureRequested = FALSE;
		bResetRequested = FALSE;
		return TRUE;
	}

	void PWaterBodyComponent::CreateRenderState()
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

	void PWaterBodyComponent::DestroyRenderState()
	{
		PWorld* World = GetWorld();
		if (World && World->GetRenderScene())
		{
			World->GetRenderScene()->RemovePrimitive(this);
		}
		PPrimitiveComponent::DestroyRenderState();
	}

	void PWaterBodyComponent::SendUpdateRenderState()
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
	void PWaterBodyComponent::TickRenderImpl()
	{
		RefreshShaderInstances();
		PPrimitiveComponent::TickRenderImpl();
	}

	void PWaterBodyComponent::RefreshShaderInstances()
	{
		REngineShaderInstanceCache* InstanceCache = REngineShaderInstanceCache::GetManagerSingleton();
		if (!InstanceCache)
		{
			return;
		}
		BOOL32 bChanged = FALSE;
		for (UINT32 PassIndex = 0u; PassIndex < PassInstances.Num<UINT32>(); PassIndex++)
		{
			if (PassInstances[PassIndex])
			{
				continue;
			}
			EShaderAssemblyRequest Request;
			Request.ShaderName	= EName(GWaterSimulationProgramNames[PassIndex].ShaderName);
			Request.ProgramName	= EName(GWaterSimulationProgramNames[PassIndex].ProgramName);
			Request.StageMask	= ENGINE_SHADER_STAGE_MASK_COMPUTE;
			const EShaderInstance* Instance = InstanceCache->RequireInstance(Request);
			if (Instance)
			{
				PassInstances[PassIndex] = Instance;
				bChanged = TRUE;
			}
		}
		if (bChanged != FALSE)
		{
			MarkRenderChannelsDirty(PRIMITIVE_UPDATE_ASSETS);
		}
	}

	void PWaterBodyComponent::CollectEditorShaderParameters(TArray<FEditorShaderParameterSource>& OutSources) const
	{
		PPrimitiveComponent::CollectEditorShaderParameters(OutSources);
		if (!SharedShaderParameters)
		{
			return;
		}
		FEditorShaderParameterSource Source;
		Source.DisplayName = EString(PE_TEXT("Water Simulation"));
		Source.Parameters = SharedShaderParameters.get();
		for (UINT32 PassIndex = 0u; PassIndex < PassInstances.Num<UINT32>(); PassIndex++)
		{
			const EShaderInstance* Instance = PassInstances[PassIndex];
			if (!Instance)
			{
				continue;
			}
			const EShaderAsset* Asset = Instance->GetAsset();
			if (!Asset)
			{
				continue;
			}
			const EShaderProgram* Program = Asset->FindProgram(Instance->GetVariantName());
			if ((Program) && (Source.Programs.Contains(Program) == FALSE))
			{
				Source.Programs.Add(Program);
			}
		}
		if (WaterMaterialInstance)
		{
			const EShaderAsset* Asset = WaterMaterialInstance->GetAsset();
			if (Asset)
			{
				const EShaderProgram* Program = Asset->FindProgram(WaterMaterialInstance->GetVariantName());
				if ((Program) && (Source.Programs.Contains(Program) == FALSE))
				{
					Source.Programs.Add(Program);
				}
			}
		}
		if (Source.Programs.Num<UINT32>() > 0u)
		{
			OutSources.Add(Source);
		}
	}
#endif

}	// namespace PigeonEngine
