#include "WaterBody.h"

#include <Development/EditorLogManager.h>
#include <Main/MainManager.h>
#include <RenderProxy/WaterModifierSceneProxy.h>
#include <RenderResourceLifetime.h>
#include <Renderer/SceneRenderer.h>
#include <RHI/IRCommandList.h>
#include <RHI/IRRHIDevice.h>
#include <Pipeline/RPipelineStateCache.h>
#include <Shader/EngineShaderInstanceCache.h>
#include <Shader/ShaderAssetBinding.h>
#include <Shader/ShaderEngineParameters.h>
#include <ShaderAsset/ShaderInstance.h>
#include <ShaderAsset/ShaderParameterSet.h>
#include <ShaderAsset/ShaderProgram.h>

namespace PigeonEngine
{

	// Every name this file publishes for the water compute passes: the ground capture conversion
	// (the capture view's depth becomes the body's ground texture), the SWE ping-pong state, and
	// the modifier list. The claims stay registered while no body exists: a program assembled
	// later starts from the correct ownership instead of tripping the plan audit.
	static const FShaderBindingClaim GWaterSimulationBindingClaims[] =
	{
		// Ground capture conversion.
		{ EName(PE_TEXT("CaptureDepth")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("GroundOut")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		// The state every SWE pass reads, plus the ground and mask it reads against.
		{ EName(PE_TEXT("GroundTex")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("VelocityHeightFoamTex")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("WaterMask")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("PreviousHeightWetTex")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		// The height/wetline image the SDF seed reads, and the SDF chain itself.
		{ EName(PE_TEXT("SDFWaterHeightWetTex")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("OutSDFSeed")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("SDFStepTex")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("OutSDFStep")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("OutSDFTexture")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("Modifiers")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("ModifierTiles")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		// The write targets, one per pass.
		{ EName(PE_TEXT("OutState")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("OutHeightWet")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("OutIntegrateHeight")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("OutIntegrateVelocity")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("OutVelocityHeightFoamTex")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("OutHeightWetTex")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
	};
	PE_REGISTER_SHADER_BINDING_CLAIMS(GWaterSimulationBindingClaims, EName(SHADER_BINDING_SCOPE_WATER_SIMULATION));

	static const FWaterSimulationProgramName GWaterGroundCaptureProgram =
	{
		PE_TEXT("CS_WaterGroundCapture"), PE_TEXT("WaterGroundCapture")
	};

	static const FWaterSimulationProgramName GWaterSDFProgramNames[EWaterSDFProgramType::WATER_SDF_PROGRAM_COUNT] =
	{
		{ PE_TEXT("CS_WaterSDFSeed"), PE_TEXT("WaterSDFSeed") },
		{ PE_TEXT("CS_WaterSDFStep"), PE_TEXT("WaterSDFStep") },
		{ PE_TEXT("CS_WaterSDFResolve"), PE_TEXT("WaterSDFResolve") }
	};

	// Matches SHADER_THREAD_GROUP_X/Y in the SWE program descriptors.
	PE_CONSTEXPR_STATIC UINT32 GWaterThreadGroupSize = 8u;

	// The margin the explicit scheme keeps below its stability limit, dt <= dx / sqrt(g * h).
	PE_CONSTEXPR_STATIC FLOAT GWaterCflSafety = 0.8f;

	static BOOL32 CreateFlatGroundTexture(IRRHIDevice* InRenderDevice, RRHIRenderTexture2D& OutTexture)
	{
		FLOAT Zero = 0.f;
		RRHISubresourceData InitialData(reinterpret_cast<const UINT8*>(&Zero), static_cast<UINT64>(sizeof(FLOAT))
			, static_cast<UINT32>(sizeof(FLOAT)), static_cast<UINT32>(sizeof(FLOAT)));
		const RTextureDesc Description(1u, 1u, static_cast<UINT8>(RBindFlagType::BIND_SHADER_RESOURCE)
			, RFormatType::FORMAT_R32_FLOAT);
		return ((OutTexture.Create(InRenderDevice, Description, Color4(0.f, 0.f, 0.f, 0.f), &InitialData, 1u) != FALSE) ? TRUE : FALSE);
	}

	static BOOL32 CreateCapturedGroundTexture(IRRHIDevice* InRenderDevice, const UINT32 InResolutionX, const UINT32 InResolutionZ
		, RRHIRenderTexture2D& OutTexture)
	{
		const UINT8 BindFlags = static_cast<UINT8>(RBindFlagType::BIND_SHADER_RESOURCE)
			| static_cast<UINT8>(RBindFlagType::BIND_UNORDERED_ACCESS);
		const RTextureDesc Description(EMath::Max(1u, InResolutionX), EMath::Max(1u, InResolutionZ), BindFlags
			, RFormatType::FORMAT_R32_FLOAT);
		return ((OutTexture.Create(InRenderDevice, Description) != FALSE) ? TRUE : FALSE);
	}

	static BOOL32 CreateGroundHeightMapTexture(IRRHIDevice* InRenderDevice, const UINT32 InResolutionX
		, const UINT32 InResolutionZ, const TArray<FLOAT>& InRelativeDepths, RRHIRenderTexture2D& OutTexture)
	{
		if (InRelativeDepths.Num<UINT32>() != (InResolutionX * InResolutionZ))
		{
			return FALSE;
		}
		RRHISubresourceData InitialData(reinterpret_cast<const UINT8*>(InRelativeDepths.GetData())
			, static_cast<UINT64>(InRelativeDepths.Num<UINT32>()) * sizeof(FLOAT)
			, InResolutionX * static_cast<UINT32>(sizeof(FLOAT))
			, InResolutionX * InResolutionZ * static_cast<UINT32>(sizeof(FLOAT)));
		const RTextureDesc Description(InResolutionX, InResolutionZ, static_cast<UINT8>(RBindFlagType::BIND_SHADER_RESOURCE)
			, RFormatType::FORMAT_R32_FLOAT);
		return ((OutTexture.Create(InRenderDevice, Description, Color4(0.f, 0.f, 0.f, 0.f), &InitialData, 1u) != FALSE) ? TRUE : FALSE);
	}

	static BOOL32 CreateWaterMaskTexture(IRRHIDevice* InRenderDevice, RRHITexture2D& OutTexture)
	{
		FLOAT One = 1.f;
		RRHISubresourceData InitialData(reinterpret_cast<const UINT8*>(&One), static_cast<UINT64>(sizeof(FLOAT))
			, static_cast<UINT32>(sizeof(FLOAT)), static_cast<UINT32>(sizeof(FLOAT)));
		const RTextureDesc Description(1u, 1u, static_cast<UINT8>(RBindFlagType::BIND_SHADER_RESOURCE)
			, RFormatType::FORMAT_R32_FLOAT);
		return ((OutTexture.Create(InRenderDevice, Description, Color4(0.f, 0.f, 0.f, 0.f), &InitialData, 1u) != FALSE) ? TRUE : FALSE);
	}

	RWaterBody::RWaterBody() noexcept
	{
	}

	RWaterBody::~RWaterBody() noexcept
	{
		EMainManager* Manager = EMainManager::GetManagerSingleton();
		IRRHIDevice* RenderDevice = ((Manager != nullptr) ? Manager->GetRenderDevice() : nullptr);
		if (RenderDevice)
		{
			ReleaseResources(RenderDevice);
			ReleasePrograms(RenderDevice);
		}
	}

	void RWaterBody::ApplyDescription(const FWaterBodyDescription& InDescription)
	{
		// A modifier tile is a square of pixels, so the two cell sizes have to agree. The
		// resolution Z is the value that gives in to the X cell, once, here; nothing per frame
		// depends on the authored pair staying inconsistent.
		FWaterBodyDescription Adjusted = InDescription;
		const FLOAT CellSizeX = EMath::Max(Adjusted.AreaSizeX, 0.0001f) / static_cast<FLOAT>(EMath::Max(1u, Adjusted.ResolutionX));
		const FLOAT CellSizeZ = EMath::Max(Adjusted.AreaSizeZ, 0.0001f) / static_cast<FLOAT>(EMath::Max(1u, Adjusted.ResolutionZ));
		if (EMath::Abs(CellSizeX - CellSizeZ) > 1e-3f)
		{
			Adjusted.ResolutionZ = static_cast<UINT32>(EMath::Max(1, EMath::RoundToInt32(EMath::Max(Adjusted.AreaSizeZ, 0.0001f) / CellSizeX)));
#if !(ENGINE_SHIPPING_MODE)
			if (bCellSizeWarned == FALSE)
			{
				bCellSizeWarned = TRUE;
				PE_LOG_WARN(EString(PE_TEXT("[WaterBody] The authored cells are not square; resolution Z is adjusted to match the X cell.")));
			}
#endif	// !(ENGINE_SHIPPING_MODE)
		}

		// The SDF grid needs square cells for the same reason the simulation does; its cell size
		// is independent of the simulation cell, so it gets its own adjustment.
		const FLOAT SDFCellSizeX = EMath::Max(Adjusted.AreaSizeX, 0.0001f)
			/ static_cast<FLOAT>(EMath::Max(1u, Adjusted.SDFResolutionX));
		const FLOAT SDFCellSizeZ = EMath::Max(Adjusted.AreaSizeZ, 0.0001f)
			/ static_cast<FLOAT>(EMath::Max(1u, Adjusted.SDFResolutionZ));
		if (EMath::Abs(SDFCellSizeX - SDFCellSizeZ) > 1e-3f)
		{
			Adjusted.SDFResolutionZ = static_cast<UINT32>(EMath::Max(1
				, EMath::RoundToInt32(EMath::Max(Adjusted.AreaSizeZ, 0.0001f) / SDFCellSizeX)));
#if !(ENGINE_SHIPPING_MODE)
			if (bSDFCellSizeWarned == FALSE)
			{
				bSDFCellSizeWarned = TRUE;
				PE_LOG_WARN(EString(PE_TEXT("[WaterBody] The SDF cells are not square; SDF resolution Z is adjusted to match the X cell.")));
			}
#endif	// !(ENGINE_SHIPPING_MODE)
		}

		const BOOL32 bResolutionChanged = ((Description.ResolutionX != Adjusted.ResolutionX)
			|| (Description.ResolutionZ != Adjusted.ResolutionZ)) ? TRUE : FALSE;
		const BOOL32 bGroundTypeChanged = (Description.GroundType != Adjusted.GroundType) ? TRUE : FALSE;
		// A height map's revision means new texels. A captured ground's revision means the same
		// texture has to be re-captured, not recreated.
		const BOOL32 bGroundDataChanged = ((bGroundTypeChanged != FALSE)
			|| ((Adjusted.GroundType == EWaterGroundType::WATER_GROUND_HEIGHT_MAP)
				&& (Description.GroundRevision != Adjusted.GroundRevision))) ? TRUE : FALSE;
		const BOOL32 bGroundRevisionChanged = (Description.GroundRevision != Adjusted.GroundRevision) ? TRUE : FALSE;
		const BOOL32 bAreaChanged = ((Description.AreaLocationX != Adjusted.AreaLocationX)
			|| (Description.AreaLocationZ != Adjusted.AreaLocationZ)
			|| (Description.AreaSizeX != Adjusted.AreaSizeX)
			|| (Description.AreaSizeZ != Adjusted.AreaSizeZ)
			|| (Description.ReferenceY != Adjusted.ReferenceY)) ? TRUE : FALSE;
		// The wetline is stored relative to the domain's bottom, so every one of these moves
		// the value the height texture holds.
		const BOOL32 bWetlineOriginChanged = ((Description.InitialSurfaceOffset != Adjusted.InitialSurfaceOffset)
			|| (Description.GroundDepthMax != Adjusted.GroundDepthMax)
			|| (Description.ReferenceY != Adjusted.ReferenceY)) ? TRUE : FALSE;
		const BOOL32 bPrecisionChanged = (Description.bHeightWetHighPrecision != Adjusted.bHeightWetHighPrecision) ? TRUE : FALSE;

		const BOOL32 bSDFConfigChanged = ((Description.bSDFEnabled != Adjusted.bSDFEnabled)
			|| (Description.bSDFBeachWaveEnabled != Adjusted.bSDFBeachWaveEnabled)
			|| (Description.SDFResolutionX != Adjusted.SDFResolutionX)
			|| (Description.SDFResolutionZ != Adjusted.SDFResolutionZ)
			|| (Description.SDFThreshold != Adjusted.SDFThreshold)
			|| (Description.SDFMaxDistance != Adjusted.SDFMaxDistance)) ? TRUE : FALSE;
		const BOOL32 bSDFSourceChanged = ((bGroundRevisionChanged != FALSE) || (bGroundDataChanged != FALSE)
			|| (bAreaChanged != FALSE) || (bResolutionChanged != FALSE)
			|| (bWetlineOriginChanged != FALSE) || (bPrecisionChanged != FALSE)) ? TRUE : FALSE;

		Description = Adjusted;
		Description.bResetSimulation = FALSE;
		Description.bGroundCaptureRequested = FALSE;

		if ((InDescription.bResetSimulation != FALSE) || (InDescription.bSDFRefreshRequested != FALSE)
			|| (bSDFConfigChanged != FALSE) || (bSDFSourceChanged != FALSE))
		{
			SDFState.bDirty = TRUE;
			SDFState.bPending = FALSE;
			SDFState.bValid = FALSE;
		}
		if (Adjusted.bSDFEnabled == FALSE)
		{
			SDFState.bDirty = FALSE;
			SDFState.bPending = FALSE;
			SDFState.bValid = FALSE;
		}
		Description.bSDFRefreshRequested = FALSE;

		if ((InDescription.bResetSimulation != FALSE) || (bWetlineOriginChanged != FALSE))
		{
			bResetRequested = TRUE;
		}
		if (bWetlineOriginChanged != FALSE)
		{
			GroundState.bValid = FALSE;
			GroundState.bCapturePending = TRUE;
		}
		if (bAreaChanged != FALSE)
		{
			// The state textures store heights for the old domain. Moving or resizing the body
			// makes those heights refer to different world positions, so the state starts over
			// once the new ground image exists.
			bResetRequested = TRUE;
		}
		if ((bAreaChanged != FALSE) || (bResolutionChanged != FALSE))
		{
			// The modifier pixel rects and tiles describe the old domain.
			bModifierTilesDirty = TRUE;
		}
		if ((bResolutionChanged != FALSE) || (bGroundDataChanged != FALSE) || (bPrecisionChanged != FALSE))
		{
			bResourcesDirty = TRUE;
			GroundState.bValid = FALSE;
			GroundState.bCapturePending = TRUE;
		}
		else if ((bAreaChanged != FALSE) || (bGroundRevisionChanged != FALSE)
			|| (InDescription.bGroundCaptureRequested != FALSE))
		{
			// The domain moved or the capture settings changed: the existing ground image no
			// longer describes this body, but the resources are still the right shape.
			GroundState.bValid = FALSE;
			GroundState.bCapturePending = TRUE;
		}
	}

	void RWaterBody::ApplyEffectiveModifiers(const TArray<RWaterModifierSceneProxy*>& InModifiers, const UINT32 InRevision)
	{
		const UINT32 InputCount = InModifiers.Num<UINT32>();
		if ((InRevision == UploadedModifierRevision) && (InputCount == UploadedModifierInputCount)
			&& (bModifierTilesDirty == FALSE))
		{
			return;
		}

		const UINT32 ResolutionX = EMath::Max(1u, Description.ResolutionX);
		const UINT32 ResolutionZ = EMath::Max(1u, Description.ResolutionZ);
		const FLOAT CellSizeX = EMath::Max(Description.AreaSizeX, 0.0001f) / static_cast<FLOAT>(ResolutionX);
		const FLOAT CellSizeZ = EMath::Max(Description.AreaSizeZ, 0.0001f) / static_cast<FLOAT>(ResolutionZ);

		ModifierStaging.SetNum(0);
		for (UINT32 Index = 0u, Num = InModifiers.Num<UINT32>(); (Index < Num) && (ModifierStaging.Num<UINT32>() < GWaterModifierMax); Index++)
		{
			const RWaterModifierSceneProxy* Modifier = InModifiers[Index];
			if (Modifier == nullptr)
			{
				continue;
			}
			const FWaterModifierDescription& ModifierDescription = Modifier->GetDescription();

			// The legacy types only appear while an old actor is deserialized. Mapping them here
			// is the one place the render side reads them; the GPU only sees Standard/Whirlpool.
			EWaterModifierType Type = ModifierDescription.Type;
			EWaterModifierModeType Mode = ModifierDescription.Mode;
			if (Type == EWaterModifierType::WATER_MODIFIER_INLET)
			{
				Type = EWaterModifierType::WATER_MODIFIER_STANDARD;
				Mode = EWaterModifierModeType::WATER_MODIFIER_MODE_MAX;
			}
			else if (Type == EWaterModifierType::WATER_MODIFIER_OUTLET)
			{
				Type = EWaterModifierType::WATER_MODIFIER_STANDARD;
				Mode = EWaterModifierModeType::WATER_MODIFIER_MODE_MIN;
			}
			else if (Type == EWaterModifierType::WATER_MODIFIER_IMPULSE)
			{
				Type = EWaterModifierType::WATER_MODIFIER_STANDARD;
				Mode = EWaterModifierModeType::WATER_MODIFIER_MODE_ADD;
			}

			// The pixel rect is the modifier's world footprint in the simulation grid. The tile
			// builder tests it against each 8x8 tile, so an unreached tile never dispatches.
			const FLOAT HalfSizeX = EMath::Max(ModifierDescription.Size.x, 0.f) * 0.5f;
			const FLOAT HalfSizeZ = EMath::Max(ModifierDescription.Size.y, 0.f) * 0.5f;
			const FLOAT WorldMinX = ModifierDescription.WorldLocation.x - HalfSizeX;
			const FLOAT WorldMaxX = ModifierDescription.WorldLocation.x + HalfSizeX;
			const FLOAT WorldMinZ = ModifierDescription.WorldLocation.z - HalfSizeZ;
			const FLOAT WorldMaxZ = ModifierDescription.WorldLocation.z + HalfSizeZ;
			const FLOAT PixelMinX = EMath::FloorToFloat((WorldMinX - Description.AreaLocationX) / CellSizeX);
			const FLOAT PixelMinZ = EMath::FloorToFloat((WorldMinZ - Description.AreaLocationZ) / CellSizeZ);
			const FLOAT PixelMaxX = EMath::CeilToFloat((WorldMaxX - Description.AreaLocationX) / CellSizeX);
			const FLOAT PixelMaxZ = EMath::CeilToFloat((WorldMaxZ - Description.AreaLocationZ) / CellSizeZ);
			const FLOAT ClampedMinX = EMath::Clamp(PixelMinX, 0.f, static_cast<FLOAT>(ResolutionX));
			const FLOAT ClampedMinZ = EMath::Clamp(PixelMinZ, 0.f, static_cast<FLOAT>(ResolutionZ));
			const FLOAT ClampedMaxX = EMath::Clamp(PixelMaxX, 0.f, static_cast<FLOAT>(ResolutionX));
			const FLOAT ClampedMaxZ = EMath::Clamp(PixelMaxZ, 0.f, static_cast<FLOAT>(ResolutionZ));
			const FLOAT PixelSizeX = EMath::Max(ClampedMaxX - ClampedMinX, 0.f);
			const FLOAT PixelSizeZ = EMath::Max(ClampedMaxZ - ClampedMinZ, 0.f);
			if ((PixelSizeX <= 0.f) || (PixelSizeZ <= 0.f))
			{
				continue;
			}

			FWaterModifier Record;
			Record.TypeAndTime		= Vector4(static_cast<FLOAT>(Type)
				, ((ModifierDescription.bEnable != FALSE) ? 1.f : 0.f), Modifier->GetRemainingDuration(), ModifierDescription.Duration);
			Record.CenterAndSize	= Vector4(ModifierDescription.WorldLocation.x, ModifierDescription.WorldLocation.z
				, ModifierDescription.Size.x, ModifierDescription.Size.y);
			const FLOAT VolumeValue = ((Mode == EWaterModifierModeType::WATER_MODIFIER_MODE_ADJUST)
				? ModifierDescription.VolumeRate : ModifierDescription.Volume);
			Record.VelocityAndRate	= Vector4(ModifierDescription.Velocity.x, ModifierDescription.Velocity.y
				, VolumeValue, ModifierDescription.TargetSurfaceY);
			Record.Shape			= Vector4(ModifierDescription.Radius, ModifierDescription.Hardness
				, ModifierDescription.Intensity, ModifierDescription.ForwardAngle);
			Record.Swirl			= Vector4(ModifierDescription.Radial, ModifierDescription.Suction
				, static_cast<FLOAT>(Mode), 0.f);
			Record.Rect				= Vector4(ClampedMinX, ClampedMinZ, PixelSizeX, PixelSizeZ);
			ModifierStaging.Add(Record);
		}

#if !(ENGINE_SHIPPING_MODE)
		if ((InModifiers.Num<UINT32>() > GWaterModifierMax) && (bModifierTruncationWarned == FALSE))
		{
			bModifierTruncationWarned = TRUE;
			PE_LOG_WARN(EString(PE_TEXT("[WaterBody] Modifier list truncated to the configured maximum of "))
				+ ToString(GWaterModifierMax) + EString(PE_TEXT("; extras are ignored.")));
		}
#endif	// !(ENGINE_SHIPPING_MODE)

		UploadedModifierRevision = InRevision;
		UploadedModifierInputCount = InputCount;
		bModifierBufferDirty = TRUE;
		bModifierTilesDirty = TRUE;
	}

	void RWaterBody::BeginFrame()
	{
		// This frame has not produced a simulation image yet; the simulation pass's Prepare
		// says otherwise when it completes.
		SimulationState.bValid = FALSE;
	}

	BOOL32 RWaterBody::Prepare(IRRHIDevice* InRenderDevice, RSceneRenderer& InRenderer, const FLOAT InFrameDeltaTime)
	{
		// Nothing from the previous frame may be recorded if this Prepare fails part way.
		PreparedStepCount = 0u;
		bPreparedThisFrame = FALSE;
		if (!InRenderDevice)
		{
			SimulationState.bValid = FALSE;
			return FALSE;
		}
		if (!EnsurePrograms(InRenderDevice, InRenderer))
		{
			SimulationState.bValid = FALSE;
			return FALSE;
		}
		ApplySharedShaderParameters();

		if ((bResourcesReady == FALSE) || (bResourcesDirty != FALSE))
		{
			if (!EnsureResources(InRenderDevice))
			{
				SimulationState.bValid = FALSE;
				return FALSE;
			}
		}

		if (UploadModifierBuffer(InRenderDevice) == FALSE)
		{
			SimulationState.bValid = FALSE;
			return FALSE;
		}


		if (IsEnabled() == FALSE)
		{
			// A paused body keeps its last valid image. The surface pass still sees bValid and
			// draws the frozen state.
			WriteRuntimeParameters(FSimulationRuntime());
			UploadRuntimeParameters(InRenderDevice);
			bPreparedThisFrame = TRUE;
			return TRUE;
		}

		if (IsGroundValid() == FALSE)
		{
			SimulationState.bValid = FALSE;
			WriteRuntimeParameters(FSimulationRuntime());
			UploadRuntimeParameters(InRenderDevice);
			bPreparedThisFrame = TRUE;
			return TRUE;
		}

		if (bResetRequested != FALSE)
		{
			bResetRequested = FALSE;
			bInitializePending = TRUE;
		}

		FLOAT DeltaTime = InFrameDeltaTime * Description.TimeScale;
		if (DeltaTime < 0.f)
		{
			DeltaTime = 0.f;
		}
		// Guard a zero step and a zero substep count; both come from authored data.
		const FLOAT AuthoredTimeStep = EMath::Max(Description.FixedTimeStep, 0.001f);
		const UINT32 MaxSubsteps = EMath::Max(Description.MaxSubsteps, 1u);
		// The authored step is capped by the stability limit, so neither a slow frame nor a deep
		// column can hand the integrator a step it cannot solve.
		const FLOAT Gravity = EMath::Max(Description.Gravity, 0.f);
		const FLOAT MaxDepth = EMath::Max(Description.WaterMaxHeight, 1.f);
		const FLOAT GridSpacingX = EMath::Max(Description.AreaSizeX, 0.0001f)
			/ static_cast<FLOAT>(EMath::Max(Description.ResolutionX, 1u));
		const FLOAT GridSpacingZ = EMath::Max(Description.AreaSizeZ, 0.0001f)
			/ static_cast<FLOAT>(EMath::Max(Description.ResolutionZ, 1u));
		const FLOAT CflTimeStep = (GWaterCflSafety * EMath::Min(GridSpacingX, GridSpacingZ))
			/ EMath::Sqrt(EMath::Max(Gravity, 0.0001f) * MaxDepth);
		const FLOAT FixedTimeStep = EMath::Max(EMath::Min(AuthoredTimeStep, CflTimeStep), 0.001f);
		TimeStep = FixedTimeStep;
		SimulationGravity = Gravity;
		Accumulator += DeltaTime;
		const FLOAT MaxAccumulator = FixedTimeStep * static_cast<FLOAT>(MaxSubsteps);
		if (Accumulator > MaxAccumulator)
		{
			Accumulator = MaxAccumulator;
		}
		UINT32 StepCount = static_cast<UINT32>(Accumulator / FixedTimeStep);
		StepCount = EMath::Min(StepCount, MaxSubsteps);
		Accumulator -= static_cast<FLOAT>(StepCount) * FixedTimeStep;
		if (Accumulator < 0.f)
		{
			Accumulator = 0.f;
		}
		PreparedStepCount = StepCount;
		SimulationTime += static_cast<FLOAT>(StepCount) * FixedTimeStep;

		FSimulationRuntime Runtime;
		Runtime.ResolutionX			= static_cast<FLOAT>(EMath::Max(1u, Description.ResolutionX));
		Runtime.ResolutionZ			= static_cast<FLOAT>(EMath::Max(1u, Description.ResolutionZ));
		Runtime.InverseResolutionX	= 1.f / Runtime.ResolutionX;
		Runtime.InverseResolutionZ	= 1.f / Runtime.ResolutionZ;
		Runtime.AreaLocationX		= Description.AreaLocationX;
		Runtime.AreaLocationZ		= Description.AreaLocationZ;
		Runtime.AreaSizeX			= EMath::Max(Description.AreaSizeX, 0.0001f);
		Runtime.AreaSizeZ			= EMath::Max(Description.AreaSizeZ, 0.0001f);
		Runtime.SimulationDeltaTime	= FixedTimeStep;
		Runtime.ReferenceY			= Description.ReferenceY;
		Runtime.InitialSurfaceOffset = Description.InitialSurfaceOffset;
		// The momentum step divides the surface gradient by the cell size, so one cell is the
		// scale the acceleration is expressed in. The overshoot limit is the same cell measured
		// in the authored number of cells.
		Runtime.ScaleY				= EMath::Max(EMath::Min(GridSpacingX, GridSpacingZ), 0.0001f);
		Runtime.OvershootLimit		= EMath::Max(Description.OvershootingEdge, 0.f) * Runtime.ScaleY;
		Runtime.OutlineDryingSpeed	= EMath::Max(Description.WetDryingSpeed, 0.f) / EMath::Max(Description.WetDryingDelay, 0.001f);
		Runtime.OutlineStateWetHeightOffset = Description.ReferenceY - Description.GroundDepthMax;
		Runtime.WaveActiveTime		= SimulationTime;
		// The tile list is what the modifier dispatch is sized from, so it has to exist before
		// the runtime block that tells the shader how many entries it holds.
		BuildModifierTiles();
		Runtime.ModifierTileCount	= ActiveModifierTileCount;
		WriteRuntimeParameters(Runtime);
		UploadRuntimeParameters(InRenderDevice);
		if (UploadModifierTiles(InRenderDevice) == FALSE)
		{
			SimulationState.bValid = FALSE;
			return FALSE;
		}

		// The dispatch is predicted to succeed; the surface pass collects its item in the same
		// Prepare, before the record path runs. A failure in Record clears the flag again.
		SimulationState.bValid = TRUE;
		bPreparedThisFrame = TRUE;
		return TRUE;
	}

	BOOL32 RWaterBody::PrepareGroundCapture(IRRHIDevice* InRenderDevice, const Matrix4x4& InCaptureProjectionInv
		, const FLOAT InCaptureCameraY, const FLOAT InReferenceY, const FLOAT InGroundDepthMax)
	{
		if ((!InRenderDevice) || (!GroundCapturePass.Parameters) || (GroundCapturePass.Parameters->IsInitialized() == FALSE))
		{
			return FALSE;
		}
		EShaderParameterSet& Parameters = GroundCapturePass.Parameters->GetParameters();
		const EName BlockName(GroundCapturePass.Parameters->GetBlockName());
		WriteShaderMatrix(Parameters, BlockName, EName(PE_TEXT("CaptureProjectionInv")), InCaptureProjectionInv);
		WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("CaptureCameraY")), InCaptureCameraY);
		WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("ReferenceY")), InReferenceY);
		WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("GroundDepthMax")), InGroundDepthMax);
		WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("ResolutionX")), static_cast<FLOAT>(EMath::Max(1u, Description.ResolutionX)));
		WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("ResolutionZ")), static_cast<FLOAT>(EMath::Max(1u, Description.ResolutionZ)));
		return GroundCapturePass.Parameters->Upload(InRenderDevice);
	}

	BOOL32 RWaterBody::RecordPreparedSteps(IRCommandList* InCommandList)
	{
		if (!InCommandList)
		{
			return FALSE;
		}
		EMainManager* Manager = EMainManager::GetManagerSingleton();
		IRRHIDevice* RenderDevice = ((Manager != nullptr) ? Manager->GetRenderDevice() : nullptr);
		if (!RenderDevice)
		{
			return FALSE;
		}
		if (bPreparedThisFrame == FALSE)
		{
			// Prepare did not complete this frame, so nothing it staged may be recorded. The
			// body has no image this frame rather than the previous frame's.
			SimulationState.bValid = FALSE;
			return FALSE;
		}
		if (IsEnabled() == FALSE)
		{
			// A paused body records nothing. Its last valid image stays readable, and a body
			// that never produced one keeps bValid false.
			return TRUE;
		}
		if (IsGroundValid() == FALSE)
		{
			// The ground pass may have failed after this body was prepared. The step count was
			// predicted from a valid ground; without one the state is not advanced.
			SimulationState.bValid = FALSE;
			PreparedStepCount = 0u;
			return FALSE;
		}
		if (bInitializePending != FALSE)
		{
			if (RecordInitialize(InCommandList, RenderDevice) == FALSE)
			{
				SimulationState.bValid = FALSE;
				return FALSE;
			}
			bInitializePending = FALSE;
			// The reset rewrote the surface this frame. The SDF pass already ran with the old
			// one, so ask for a rebuild next frame instead of treating its field as current.
			if (Description.bSDFEnabled != FALSE)
			{
				SDFState.bDirty = TRUE;
				SDFState.bValid = FALSE;
			}
		}

		for (UINT32 StepIndex = 0u; StepIndex < PreparedStepCount; StepIndex++)
		{
			if (RecordIntegrateHeight(InCommandList, RenderDevice) == FALSE)
			{
				SimulationState.bValid = FALSE;
				return FALSE;
			}
			// The sources write the state the momentum step then reads: the height flux ran on
			// the previous velocity, so an injected surface is integrated in the same substep
			// instead of waiting for the next one.
			if (RecordModifiers(InCommandList, RenderDevice) == FALSE)
			{
				SimulationState.bValid = FALSE;
				return FALSE;
			}
			if ((Description.bEnableWave != FALSE) && (RecordWaveBoundary(InCommandList, RenderDevice) == FALSE))
			{
				SimulationState.bValid = FALSE;
				return FALSE;
			}
			if (RecordIntegrateVelocity(InCommandList, RenderDevice) == FALSE)
			{
				SimulationState.bValid = FALSE;
				return FALSE;
			}
			if (RecordUpdateHeightWet(InCommandList, RenderDevice) == FALSE)
			{
				SimulationState.bValid = FALSE;
				return FALSE;
			}
		}

		TransitionTexture(InCommandList, StateTextures[CurrentStateIndex].Texture, ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);
		TransitionTexture(InCommandList, HeightWetTextures[CurrentHeightWetIndex].Texture, ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);
		SimulationState.bValid = TRUE;
		return TRUE;
	}

	BOOL32 RWaterBody::RecordGroundCapture(IRCommandList* InCommandList, IRRHITexture* InCaptureDepth)
	{
		if ((!InCommandList) || (!InCaptureDepth) || (!GroundUAVView))
		{
			return FALSE;
		}
		EMainManager* Manager = EMainManager::GetManagerSingleton();
		IRRHIDevice* RenderDevice = ((Manager != nullptr) ? Manager->GetRenderDevice() : nullptr);
		if ((!RenderDevice) || (!GroundCapturePass.Program) || (!GroundCapturePass.PipelineState))
		{
			return FALSE;
		}

		// Sampling a depth buffer needs the depth read permission as well as the shader read
		// one; a plain shader resource state leaves the depth view unreadable.
		const ERHIResourceState CaptureDepthReadState = static_cast<ERHIResourceState>(
			static_cast<UINT16>(ERHIResourceState::RHI_RESOURCE_STATE_DEPTH_READ)
			| static_cast<UINT16>(ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE));
		TransitionTexture(InCommandList, InCaptureDepth, CaptureDepthReadState);
		TransitionTexture(InCommandList, GroundTexture.Texture, ERHIResourceState::RHI_RESOURCE_STATE_UNORDERED_ACCESS);

		EShaderParameterSet Resources;
		Resources.SetTexture(EName(), EName(PE_TEXT("CaptureDepth")), InCaptureDepth);
		Resources.SetTextureUAV(EName(), EName(PE_TEXT("GroundOut")), GroundUAVView);

		InCommandList->SetPipelineState(GroundCapturePass.PipelineState);
		GroundCapturePass.Parameters->Bind(InCommandList, *GroundCapturePass.Program);
		if (BindShaderResources(InCommandList, Resources, *GroundCapturePass.Program, ENGINE_SHADER_STAGE_MASK_COMPUTE
			, EName(SHADER_BINDING_SCOPE_WATER_SIMULATION)) == FALSE)
		{
			return FALSE;
		}
		const UINT32 ResolutionX = EMath::Max(1u, Description.ResolutionX);
		const UINT32 ResolutionZ = EMath::Max(1u, Description.ResolutionZ);
		InCommandList->Dispatch((ResolutionX + GWaterThreadGroupSize - 1u) / GWaterThreadGroupSize
			, (ResolutionZ + GWaterThreadGroupSize - 1u) / GWaterThreadGroupSize, 1u);

		TransitionTexture(InCommandList, GroundTexture.Texture, ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);
		GroundState.bValid = TRUE;
		GroundState.bCapturePending = FALSE;
		GroundState.Revision = Description.GroundRevision;
		return TRUE;
	}

	BOOL32 RWaterBody::IsEnabled() const
	{
		return Description.bEnable;
	}

	BOOL32 RWaterBody::NeedsGroundCapture() const
	{
		if ((IsEnabled() == FALSE) || (Description.GroundType != EWaterGroundType::WATER_GROUND_CAPTURED))
		{
			return FALSE;
		}
		return (((GroundState.bValid == FALSE) || (GroundState.bCapturePending != FALSE)
			|| (GroundState.Revision != Description.GroundRevision)) ? TRUE : FALSE);
	}

	BOOL32 RWaterBody::IsGroundValid() const
	{
		if (bResourcesReady == FALSE)
		{
			// The texture the ground image lands in does not exist. A state left over from the
			// previous resources would point at a handle that is gone, so readiness is part of
			// the answer for both ground kinds.
			return FALSE;
		}
		if (Description.GroundType != EWaterGroundType::WATER_GROUND_CAPTURED)
		{
			return TRUE;
		}
		return (((GroundState.bValid != FALSE) && (GroundState.Revision == Description.GroundRevision)) ? TRUE : FALSE);
	}

	BOOL32 RWaterBody::IsSimulationValid() const
	{
		return SimulationState.bValid;
	}

	BOOL32 RWaterBody::NeedsSDFGeneration() const
	{
		return (((SDFState.bDirty != FALSE) && (Description.bSDFEnabled != FALSE)
			&& (SimulationState.bValid != FALSE) && (IsGroundValid() != FALSE)) ? TRUE : FALSE);
	}

	IRRHITexture* RWaterBody::GetSDFTexture() const
	{
		return ((SDFTexture.IsRenderResourceValid() != FALSE) ? SDFTexture.Texture : nullptr);
	}

	IRRHITexture* RWaterBody::GetStateTexture() const
	{
		return StateTextures[CurrentStateIndex].Texture;
	}

	IRRHITexture* RWaterBody::GetHeightWetTexture() const
	{
		return HeightWetTextures[CurrentHeightWetIndex].Texture;
	}

	IRRHITexture* RWaterBody::GetGroundTexture() const
	{
		return GroundTexture.Texture;
	}

	BOOL32 RWaterBody::EnsurePrograms(IRRHIDevice* InRenderDevice, RSceneRenderer& InRenderer)
	{
		if (!InRenderDevice)
		{
			return FALSE;
		}
		REngineShaderInstanceCache* InstanceCache = REngineShaderInstanceCache::GetManagerSingleton();
		if (!InstanceCache)
		{
			return FALSE;
		}

		for (UINT32 Index = 0u; Index < static_cast<UINT32>(EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_COUNT); Index++)
		{
			FPassEntry& Pass = Passes[Index];
			EShaderAssemblyRequest Request;
			Request.ShaderName	= EName(GWaterSimulationProgramNames[Index].ShaderName);
			Request.ProgramName	= EName(GWaterSimulationProgramNames[Index].ProgramName);
			Request.StageMask	= ENGINE_SHADER_STAGE_MASK_COMPUTE;

			const EShaderInstance* Instance = InstanceCache->RequireInstance(Request);
			if (!Instance)
			{
				if (Index == static_cast<UINT32>(EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_WAVE_BOUNDARY))
				{
					Pass.Instance		= nullptr;
					Pass.Program		= nullptr;
					Pass.PipelineState	= nullptr;
					continue;
				}
				return FALSE;
			}
			const EShaderProgram* Program = Instance->GetProgram();
			if (!Program)
			{
				return FALSE;
			}
			if ((Pass.Instance != Instance) || (Pass.Program != Program))
			{
				Pass.Instance		= Instance;
				Pass.Program		= Program;
				Pass.PipelineState	= nullptr;
				if (Pass.Parameters)
				{
					Pass.Parameters->ReleaseRenderResources(RRenderResourceManager::GetReleaseDevice());
				}
			}
			if (!Pass.PipelineState)
			{
				Pass.PipelineState = InRenderer.GetPipelineStateCache().GetOrCreateCompute(*Program);
				if (!Pass.PipelineState)
				{
					return FALSE;
				}
			}
			if (!Pass.Parameters)
			{
				Pass.Parameters = EMemory::MakeUnique<RShaderParameterBlock>(EName(GWaterSimulationParamBlock));
			}
			if (!Pass.Parameters->EnsureInitialized(InRenderDevice, *Program))
			{
				return FALSE;
			}
		}

		{
			FPassEntry& Pass = GroundCapturePass;
			EShaderAssemblyRequest Request;
			Request.ShaderName	= EName(GWaterGroundCaptureProgram.ShaderName);
			Request.ProgramName	= EName(GWaterGroundCaptureProgram.ProgramName);
			Request.StageMask	= ENGINE_SHADER_STAGE_MASK_COMPUTE;

			const EShaderInstance* Instance = InstanceCache->RequireInstance(Request);
			if (!Instance)
			{
				return (Description.GroundType != EWaterGroundType::WATER_GROUND_CAPTURED) ? TRUE : FALSE;
			}
			const EShaderProgram* Program = Instance->GetProgram();
			if (!Program)
			{
				return FALSE;
			}
			if ((Pass.Instance != Instance) || (Pass.Program != Program))
			{
				Pass.Instance		= Instance;
				Pass.Program		= Program;
				Pass.PipelineState	= nullptr;
				if (Pass.Parameters)
				{
					Pass.Parameters->ReleaseRenderResources(RRenderResourceManager::GetReleaseDevice());
				}
			}
			if (!Pass.PipelineState)
			{
				Pass.PipelineState = InRenderer.GetPipelineStateCache().GetOrCreateCompute(*Program);
				if (!Pass.PipelineState)
				{
					return FALSE;
				}
			}
			if (!Pass.Parameters)
			{
				Pass.Parameters = EMemory::MakeUnique<RShaderParameterBlock>(EName(GWaterGroundCaptureParamBlock));
			}
			if (!Pass.Parameters->EnsureInitialized(InRenderDevice, *Program))
			{
				return FALSE;
			}
		}
		return TRUE;
	}

	void RWaterBody::ApplySharedShaderParameters()
	{
		const EShaderParameterSet* SharedParameters = Description.SharedShaderParameters.get();
		for (UINT32 Index = 0u; Index < static_cast<UINT32>(EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_COUNT); Index++)
		{
			FPassEntry& Pass = Passes[Index];
			if ((!Pass.Parameters) || (Pass.Parameters->IsInitialized() == FALSE))
			{
				continue;
			}
			EShaderParameterSet& PassParameters = Pass.Parameters->GetParameters();
			if (PassParameters.GetParent() != SharedParameters)
			{
				PassParameters.SetParent(SharedParameters);
				PassParameters.MarkDirty();
			}
		}
	}

	void RWaterBody::WriteRuntimeParameters(const FSimulationRuntime& InRuntime)
	{
		for (UINT32 Index = 0u; Index < static_cast<UINT32>(EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_COUNT); Index++)
		{
			FPassEntry& Pass = Passes[Index];
			if ((!Pass.Parameters) || (!Pass.Program) || (Pass.Parameters->IsInitialized() == FALSE))
			{
				continue;
			}
			EShaderParameterSet& Parameters = Pass.Parameters->GetParameters();
			const EName BlockName(Pass.Parameters->GetBlockName());
			const EName ResolutionXField(PE_TEXT("ResolutionX"));
			const EName ResolutionZField(PE_TEXT("ResolutionZ"));
			const EName CaptureYField(PE_TEXT("CaptureY"));
			const EName DeltaTimeField(PE_TEXT("SimulationDeltaTime"));

			switch (static_cast<EWaterSimulationProgramType>(Index))
			{
			case EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_INITIALIZE:
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("InverseResolutionX")), InRuntime.InverseResolutionX);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("InverseResolutionZ")), InRuntime.InverseResolutionZ);
				WriteShaderScalar(Parameters, BlockName, ResolutionXField, InRuntime.ResolutionX);
				WriteShaderScalar(Parameters, BlockName, ResolutionZField, InRuntime.ResolutionZ);
				WriteShaderScalar(Parameters, BlockName, CaptureYField, InRuntime.ReferenceY);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("InitialSurfaceOffset")), InRuntime.InitialSurfaceOffset);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("OutlineStateWetHeightOffset")), InRuntime.OutlineStateWetHeightOffset);
				break;
			case EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_INTEGRATE_HEIGHT:
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("InverseResolutionX")), InRuntime.InverseResolutionX);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("InverseResolutionZ")), InRuntime.InverseResolutionZ);
				WriteShaderScalar(Parameters, BlockName, ResolutionXField, InRuntime.ResolutionX);
				WriteShaderScalar(Parameters, BlockName, ResolutionZField, InRuntime.ResolutionZ);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("AreaLocationX")), InRuntime.AreaLocationX);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("AreaLocationZ")), InRuntime.AreaLocationZ);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("AreaSizeX")), InRuntime.AreaSizeX);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("AreaSizeZ")), InRuntime.AreaSizeZ);
				WriteShaderScalar(Parameters, BlockName, DeltaTimeField, InRuntime.SimulationDeltaTime);
				WriteShaderScalar(Parameters, BlockName, CaptureYField, InRuntime.ReferenceY);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FoamFadeSpeed")), Description.FoamFadeSpeed);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FoamShallowDepth")), Description.FoamShallowDepth);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FoamShallowGenerate")), Description.FoamShallowGenerate);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FoamWaveGenerate")), Description.FoamWaveGenerate);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FluidTransportMax")), Description.FluidTransportMax);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FoamAdvection")), Description.FoamAdvection);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("EvaporationDepth")), Description.EvaporationDepth);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FluxEnergy")), Description.FluxEnergy);
				break;
			case EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_INTEGRATE_VELOCITY:
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("InverseResolutionX")), InRuntime.InverseResolutionX);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("InverseResolutionZ")), InRuntime.InverseResolutionZ);
				WriteShaderScalar(Parameters, BlockName, ResolutionXField, InRuntime.ResolutionX);
				WriteShaderScalar(Parameters, BlockName, ResolutionZField, InRuntime.ResolutionZ);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("AreaLocationX")), InRuntime.AreaLocationX);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("AreaLocationZ")), InRuntime.AreaLocationZ);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("AreaSizeX")), InRuntime.AreaSizeX);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("AreaSizeZ")), InRuntime.AreaSizeZ);
				WriteShaderScalar(Parameters, BlockName, DeltaTimeField, InRuntime.SimulationDeltaTime);
				WriteShaderScalar(Parameters, BlockName, CaptureYField, InRuntime.ReferenceY);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("Gravity")), Description.Gravity);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("VelocityClamp")), Description.VelocityClamp);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("ScaleY")), InRuntime.ScaleY);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("Friction")), Description.Friction);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("Damping")), Description.Damping);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("AccelerationClamp")), Description.AccelerationClamp);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("OvershootingBlend")), Description.OvershootingBlend);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("OvershootingLimit")), InRuntime.OvershootLimit);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("MinWater")), Description.MinWater);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FoamFadeSpeed")), Description.FoamFadeSpeed);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FoamShallowDepth")), Description.FoamShallowDepth);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FoamShallowGenerate")), Description.FoamShallowGenerate);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FoamWaveGenerate")), Description.FoamWaveGenerate);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FluidTransportMax")), Description.FluidTransportMax);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FoamAdvection")), Description.FoamAdvection);
				break;
			case EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_MODIFIERS:
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("InverseResolutionX")), InRuntime.InverseResolutionX);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("InverseResolutionZ")), InRuntime.InverseResolutionZ);
				WriteShaderScalar(Parameters, BlockName, ResolutionXField, InRuntime.ResolutionX);
				WriteShaderScalar(Parameters, BlockName, ResolutionZField, InRuntime.ResolutionZ);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("AreaLocationX")), InRuntime.AreaLocationX);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("AreaLocationZ")), InRuntime.AreaLocationZ);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("AreaSizeX")), InRuntime.AreaSizeX);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("AreaSizeZ")), InRuntime.AreaSizeZ);
				WriteShaderScalar(Parameters, BlockName, DeltaTimeField, InRuntime.SimulationDeltaTime);
				WriteShaderScalar(Parameters, BlockName, CaptureYField, InRuntime.ReferenceY);
				WriteShaderUIntArray(Parameters, BlockName, EName(PE_TEXT("ModifierTileCount")), &InRuntime.ModifierTileCount, 1u);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("VelocityClamp")), Description.VelocityClamp);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FoamFadeSpeed")), Description.FoamFadeSpeed);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FoamShallowDepth")), Description.FoamShallowDepth);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FoamShallowGenerate")), Description.FoamShallowGenerate);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FoamWaveGenerate")), Description.FoamWaveGenerate);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FluidTransportMax")), Description.FluidTransportMax);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FoamAdvection")), Description.FoamAdvection);
				break;
			case EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_WAVE_BOUNDARY:
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("InverseResolutionX")), InRuntime.InverseResolutionX);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("InverseResolutionZ")), InRuntime.InverseResolutionZ);
				WriteShaderScalar(Parameters, BlockName, ResolutionXField, InRuntime.ResolutionX);
				WriteShaderScalar(Parameters, BlockName, ResolutionZField, InRuntime.ResolutionZ);
				WriteShaderScalar(Parameters, BlockName, DeltaTimeField, InRuntime.SimulationDeltaTime);
				WriteShaderScalar(Parameters, BlockName, CaptureYField, InRuntime.ReferenceY);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("WaveActiveTime")), InRuntime.WaveActiveTime);
				break;
			case EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_UPDATE_HEIGHT_WET:
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("InverseResolutionX")), InRuntime.InverseResolutionX);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("InverseResolutionZ")), InRuntime.InverseResolutionZ);
				WriteShaderScalar(Parameters, BlockName, ResolutionXField, InRuntime.ResolutionX);
				WriteShaderScalar(Parameters, BlockName, ResolutionZField, InRuntime.ResolutionZ);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("AreaLocationX")), InRuntime.AreaLocationX);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("AreaLocationZ")), InRuntime.AreaLocationZ);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("AreaSizeX")), InRuntime.AreaSizeX);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("AreaSizeZ")), InRuntime.AreaSizeZ);
				WriteShaderScalar(Parameters, BlockName, DeltaTimeField, InRuntime.SimulationDeltaTime);
				WriteShaderScalar(Parameters, BlockName, CaptureYField, InRuntime.ReferenceY);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("OutlineStateWetHeightOffset")), InRuntime.OutlineStateWetHeightOffset);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("OutlineDryingSpeed")), InRuntime.OutlineDryingSpeed);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("OutlineSurfaceSmoothing")), Description.SurfaceSmoothing);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FoamFadeSpeed")), Description.FoamFadeSpeed);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FoamShallowDepth")), Description.FoamShallowDepth);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FoamShallowGenerate")), Description.FoamShallowGenerate);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FoamWaveGenerate")), Description.FoamWaveGenerate);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FluidTransportMax")), Description.FluidTransportMax);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("FoamAdvection")), Description.FoamAdvection);
				break;
			default:
				break;
			}
		}
	}

	void RWaterBody::UploadRuntimeParameters(IRRHIDevice* InRenderDevice)
	{
		for (UINT32 Index = 0u; Index < static_cast<UINT32>(EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_COUNT); Index++)
		{
			if ((Passes[Index].Parameters) && (Passes[Index].Parameters->IsInitialized() != FALSE))
			{
				Passes[Index].Parameters->Upload(InRenderDevice);
			}
		}
	}

	BOOL32 RWaterBody::DispatchPass(const UINT32 InPassIndex, IRCommandList* InCommandList
		, IRRHIDevice* InRenderDevice, EShaderParameterSet& InResources) const
	{
		const UINT32 ResolutionX = EMath::Max(1u, Description.ResolutionX);
		const UINT32 ResolutionZ = EMath::Max(1u, Description.ResolutionZ);
		return DispatchPassGroups(InPassIndex, InCommandList, InRenderDevice, InResources
			, (ResolutionX + GWaterThreadGroupSize - 1u) / GWaterThreadGroupSize
			, (ResolutionZ + GWaterThreadGroupSize - 1u) / GWaterThreadGroupSize);
	}

	BOOL32 RWaterBody::DispatchPassGroups(const UINT32 InPassIndex, IRCommandList* InCommandList
		, IRRHIDevice* InRenderDevice, EShaderParameterSet& InResources
		, const UINT32 InGroupCountX, const UINT32 InGroupCountY) const
	{
		if ((!InCommandList) || (!InRenderDevice)
			|| (InPassIndex >= static_cast<UINT32>(EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_COUNT)))
		{
			return FALSE;
		}
		const FPassEntry& Pass = Passes[InPassIndex];
		if ((!Pass.Program) || (!Pass.PipelineState) || (!Pass.Parameters))
		{
			return FALSE;
		}
		InCommandList->SetPipelineState(Pass.PipelineState);
		Pass.Parameters->Bind(InCommandList, *Pass.Program);
		if (BindShaderResources(InCommandList, InResources, *Pass.Program, ENGINE_SHADER_STAGE_MASK_COMPUTE
			, EName(SHADER_BINDING_SCOPE_WATER_SIMULATION)) == FALSE)
		{
			return FALSE;
		}
		if ((InGroupCountX == 0u) || (InGroupCountY == 0u))
		{
			return TRUE;
		}
		InCommandList->Dispatch(InGroupCountX, InGroupCountY, 1u);
		return TRUE;
	}

	BOOL32 RWaterBody::RecordInitialize(IRCommandList* InCommandList, IRRHIDevice* InRenderDevice)
	{
		IRRHITexture* StateTexture = StateTextures[0].Texture;
		IRRHITexture* HeightWetTexture = HeightWetTextures[0].Texture;
		if ((!StateTexture) || (!HeightWetTexture) || (!StateUAVViews[0]) || (!HeightWetUAVViews[0]))
		{
			return FALSE;
		}
		TransitionTexture(InCommandList, StateTexture, ERHIResourceState::RHI_RESOURCE_STATE_UNORDERED_ACCESS);
		TransitionTexture(InCommandList, HeightWetTexture, ERHIResourceState::RHI_RESOURCE_STATE_UNORDERED_ACCESS);

		EShaderParameterSet Resources;
		Resources.SetTexture(EName(), EName(PE_TEXT("GroundTex")), GroundTexture.Texture);
		Resources.SetTextureUAV(EName(), EName(PE_TEXT("OutState")), StateUAVViews[0]);
		Resources.SetTextureUAV(EName(), EName(PE_TEXT("OutHeightWet")), HeightWetUAVViews[0]);
		const BOOL32 bDispatched = DispatchPass(static_cast<UINT32>(EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_INITIALIZE)
			, InCommandList, InRenderDevice, Resources);

		TransitionTexture(InCommandList, StateTexture, ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);
		TransitionTexture(InCommandList, HeightWetTexture, ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);
		if (bDispatched != FALSE)
		{
			CurrentStateIndex = 0u;
			CurrentHeightWetIndex = 0u;
		}
		return bDispatched;
	}

	BOOL32 RWaterBody::RecordIntegrateHeight(IRCommandList* InCommandList, IRRHIDevice* InRenderDevice)
	{
		const UINT32 InputIndex = CurrentStateIndex;
		const UINT32 OutputIndex = 1u - InputIndex;
		IRRHITexture* InputTexture = StateTextures[InputIndex].Texture;
		IRRHITexture* OutputTexture = StateTextures[OutputIndex].Texture;
		if ((!InputTexture) || (!OutputTexture) || (!StateUAVViews[OutputIndex]))
		{
			return FALSE;
		}
		TransitionTexture(InCommandList, InputTexture, ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);
		TransitionTexture(InCommandList, OutputTexture, ERHIResourceState::RHI_RESOURCE_STATE_UNORDERED_ACCESS);

		EShaderParameterSet Resources;
		Resources.SetTexture(EName(), EName(PE_TEXT("VelocityHeightFoamTex")), InputTexture);
		Resources.SetTexture(EName(), EName(PE_TEXT("GroundTex")), GroundTexture.Texture);
		Resources.SetTextureUAV(EName(), EName(PE_TEXT("OutIntegrateHeight")), StateUAVViews[OutputIndex]);
		if (!DispatchPass(static_cast<UINT32>(EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_INTEGRATE_HEIGHT)
			, InCommandList, InRenderDevice, Resources))
		{
			return FALSE;
		}
		CurrentStateIndex = OutputIndex;
		return TRUE;
	}

	BOOL32 RWaterBody::RecordIntegrateVelocity(IRCommandList* InCommandList, IRRHIDevice* InRenderDevice)
	{
		const UINT32 InputIndex = CurrentStateIndex;
		const UINT32 OutputIndex = 1u - InputIndex;
		IRRHITexture* InputTexture = StateTextures[InputIndex].Texture;
		IRRHITexture* OutputTexture = StateTextures[OutputIndex].Texture;
		if ((!InputTexture) || (!OutputTexture) || (!StateUAVViews[OutputIndex]))
		{
			return FALSE;
		}
		TransitionTexture(InCommandList, InputTexture, ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);
		TransitionTexture(InCommandList, OutputTexture, ERHIResourceState::RHI_RESOURCE_STATE_UNORDERED_ACCESS);

		EShaderParameterSet Resources;
		Resources.SetTexture(EName(), EName(PE_TEXT("VelocityHeightFoamTex")), InputTexture);
		Resources.SetTexture(EName(), EName(PE_TEXT("GroundTex")), GroundTexture.Texture);
		Resources.SetTexture(EName(), EName(PE_TEXT("WaterMask")), WaterMaskTexture.Texture);
		Resources.SetTextureUAV(EName(), EName(PE_TEXT("OutIntegrateVelocity")), StateUAVViews[OutputIndex]);
		if (!DispatchPass(static_cast<UINT32>(EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_INTEGRATE_VELOCITY)
			, InCommandList, InRenderDevice, Resources))
		{
			return FALSE;
		}
		CurrentStateIndex = OutputIndex;
		return TRUE;
	}

	BOOL32 RWaterBody::RecordModifiers(IRCommandList* InCommandList, IRRHIDevice* InRenderDevice)
	{
		if (ActiveModifierTileCount == 0u)
		{
			// No tile intersects a modifier, so the state passes through unchanged.
			return TRUE;
		}
		const UINT32 InputIndex = CurrentStateIndex;
		const UINT32 OutputIndex = 1u - InputIndex;
		IRRHITexture* InputTexture = StateTextures[InputIndex].Texture;
		IRRHITexture* OutputTexture = StateTextures[OutputIndex].Texture;
		if ((!InputTexture) || (!OutputTexture) || (!StateUAVViews[OutputIndex]))
		{
			return FALSE;
		}
		// The dispatch only covers tiles that a modifier reaches. Every other texel has to
		// arrive at the output unchanged, which is what this copy provides; the tiles then
		// overwrite their own cells.
		TransitionTexture(InCommandList, InputTexture, ERHIResourceState::RHI_RESOURCE_STATE_COPY_SOURCE);
		TransitionTexture(InCommandList, OutputTexture, ERHIResourceState::RHI_RESOURCE_STATE_COPY_DEST);
		InCommandList->CopyResource(OutputTexture, InputTexture);
		TransitionTexture(InCommandList, InputTexture, ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);
		TransitionTexture(InCommandList, OutputTexture, ERHIResourceState::RHI_RESOURCE_STATE_UNORDERED_ACCESS);

		EShaderParameterSet Resources;
		Resources.SetTexture(EName(), EName(PE_TEXT("VelocityHeightFoamTex")), InputTexture);
		Resources.SetTexture(EName(), EName(PE_TEXT("GroundTex")), GroundTexture.Texture);
		Resources.SetStructuredBuffer(EName(), EName(PE_TEXT("Modifiers")), &ModifierBuffer);
		Resources.SetStructuredBuffer(EName(), EName(PE_TEXT("ModifierTiles")), &ModifierTileBuffer);
		Resources.SetTextureUAV(EName(), EName(PE_TEXT("OutVelocityHeightFoamTex")), StateUAVViews[OutputIndex]);
		// One thread group per tile entry; the group index selects the entry in the shader. A
		// dispatch dimension tops out at 65535 groups, so the flat tile index is split over Y.
		const UINT32 TilesPerDispatchRow = EMath::Min(ActiveModifierTileCount, 65535u);
		const UINT32 DispatchRowCount = (ActiveModifierTileCount + TilesPerDispatchRow - 1u) / TilesPerDispatchRow;
		if (!DispatchPassGroups(static_cast<UINT32>(EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_MODIFIERS)
			, InCommandList, InRenderDevice, Resources, TilesPerDispatchRow, DispatchRowCount))
		{
			return FALSE;
		}
		CurrentStateIndex = OutputIndex;
		return TRUE;
	}

	BOOL32 RWaterBody::RecordWaveBoundary(IRCommandList* InCommandList, IRRHIDevice* InRenderDevice)
	{
		const FPassEntry& Pass = Passes[static_cast<UINT32>(EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_WAVE_BOUNDARY)];
		if ((!Pass.Program) || (!Pass.PipelineState))
		{
			return TRUE;
		}
		const UINT32 InputIndex = CurrentStateIndex;
		const UINT32 OutputIndex = 1u - InputIndex;
		IRRHITexture* InputTexture = StateTextures[InputIndex].Texture;
		IRRHITexture* OutputTexture = StateTextures[OutputIndex].Texture;
		if ((!InputTexture) || (!OutputTexture) || (!StateUAVViews[OutputIndex]))
		{
			return FALSE;
		}
		TransitionTexture(InCommandList, InputTexture, ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);
		TransitionTexture(InCommandList, OutputTexture, ERHIResourceState::RHI_RESOURCE_STATE_UNORDERED_ACCESS);

		EShaderParameterSet Resources;
		Resources.SetTexture(EName(), EName(PE_TEXT("VelocityHeightFoamTex")), InputTexture);
		Resources.SetTexture(EName(), EName(PE_TEXT("GroundTex")), GroundTexture.Texture);
		Resources.SetTextureUAV(EName(), EName(PE_TEXT("OutVelocityHeightFoamTex")), StateUAVViews[OutputIndex]);
		if (!DispatchPass(static_cast<UINT32>(EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_WAVE_BOUNDARY)
			, InCommandList, InRenderDevice, Resources))
		{
			return FALSE;
		}
		CurrentStateIndex = OutputIndex;
		return TRUE;
	}

	BOOL32 RWaterBody::RecordUpdateHeightWet(IRCommandList* InCommandList, IRRHIDevice* InRenderDevice)
	{
		const UINT32 StateIndex = CurrentStateIndex;
		const UINT32 PreviousHeightWetIndex = CurrentHeightWetIndex;
		const UINT32 NextHeightWetIndex = 1u - PreviousHeightWetIndex;
		IRRHITexture* StateTexture = StateTextures[StateIndex].Texture;
		IRRHITexture* PreviousHeightWetTexture = HeightWetTextures[PreviousHeightWetIndex].Texture;
		IRRHITexture* NextHeightWetTexture = HeightWetTextures[NextHeightWetIndex].Texture;
		if ((!StateTexture) || (!PreviousHeightWetTexture) || (!NextHeightWetTexture) || (!HeightWetUAVViews[NextHeightWetIndex]))
		{
			return FALSE;
		}
		TransitionTexture(InCommandList, StateTexture, ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);
		TransitionTexture(InCommandList, PreviousHeightWetTexture, ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);
		TransitionTexture(InCommandList, NextHeightWetTexture, ERHIResourceState::RHI_RESOURCE_STATE_UNORDERED_ACCESS);

		EShaderParameterSet Resources;
		Resources.SetTexture(EName(), EName(PE_TEXT("PreviousHeightWetTex")), PreviousHeightWetTexture);
		Resources.SetTexture(EName(), EName(PE_TEXT("VelocityHeightFoamTex")), StateTexture);
		Resources.SetTexture(EName(), EName(PE_TEXT("GroundTex")), GroundTexture.Texture);
		Resources.SetTextureUAV(EName(), EName(PE_TEXT("OutHeightWetTex")), HeightWetUAVViews[NextHeightWetIndex]);
		if (!DispatchPass(static_cast<UINT32>(EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_UPDATE_HEIGHT_WET)
			, InCommandList, InRenderDevice, Resources))
		{
			return FALSE;
		}
		CurrentHeightWetIndex = NextHeightWetIndex;
		return TRUE;
	}

	BOOL32 RWaterBody::EnsureResources(IRRHIDevice* InRenderDevice)
	{
		if (!InRenderDevice)
		{
			return FALSE;
		}
		ReleaseResources(InRenderDevice);

		const UINT32 ResolutionX = EMath::Max(1u, Description.ResolutionX);
		const UINT32 ResolutionZ = EMath::Max(1u, Description.ResolutionZ);
		const UINT8 StateBindFlags = static_cast<UINT8>(RBindFlagType::BIND_SHADER_RESOURCE)
			| static_cast<UINT8>(RBindFlagType::BIND_UNORDERED_ACCESS);
		const RTextureDesc StateDescription(ResolutionX, ResolutionZ, StateBindFlags, RFormatType::FORMAT_R16G16B16A16_FLOAT);
		const RFormatType HeightWetFormat = ((Description.bHeightWetHighPrecision != FALSE)
			? RFormatType::FORMAT_R32G32_FLOAT : RFormatType::FORMAT_R16G16_FLOAT);
		const RTextureDesc HeightWetDescription(ResolutionX, ResolutionZ, StateBindFlags, HeightWetFormat);

		for (UINT32 Index = 0u; Index < 2u; Index++)
		{
			if (!StateTextures[Index].Create(InRenderDevice, StateDescription))
			{
				ReleaseResources(InRenderDevice);
				return FALSE;
			}
			if (!HeightWetTextures[Index].Create(InRenderDevice, HeightWetDescription))
			{
				ReleaseResources(InRenderDevice);
				return FALSE;
			}
		}

		BOOL32 bGroundCreated = FALSE;
		if (Description.GroundType == EWaterGroundType::WATER_GROUND_HEIGHT_MAP)
		{
			if (Description.GroundRelativeDepths)
			{
				if (Description.GroundRelativeDepths->Num<UINT32>() == (ResolutionX * ResolutionZ))
				{
					bGroundCreated = CreateGroundHeightMapTexture(InRenderDevice, ResolutionX, ResolutionZ
						, *(Description.GroundRelativeDepths), GroundTexture);
				}
				else
				{
					// A wrong sized image is authored data, not a frame state: the flat fallback
					// below keeps the body alive, but the mismatch is reported rather than
					// silently turning the pond into a plane.
#if !(ENGINE_SHIPPING_MODE)
					if (bHeightMapSizeWarned == FALSE)
					{
						bHeightMapSizeWarned = TRUE;
						PE_LOG_WARN(EString(PE_TEXT("[WaterBody] Height map size does not match the simulation resolution.")));
					}
#endif	// !(ENGINE_SHIPPING_MODE)
				}
			}
			if (bGroundCreated == FALSE)
			{
				bGroundCreated = CreateFlatGroundTexture(InRenderDevice, GroundTexture);
			}
		}
		else if (Description.GroundType == EWaterGroundType::WATER_GROUND_CAPTURED)
		{
			bGroundCreated = CreateCapturedGroundTexture(InRenderDevice, ResolutionX, ResolutionZ, GroundTexture);
		}
		else
		{
			bGroundCreated = CreateFlatGroundTexture(InRenderDevice, GroundTexture);
		}
		if (bGroundCreated == FALSE)
		{
			ReleaseResources(InRenderDevice);
			return FALSE;
		}
		if (!CreateWaterMaskTexture(InRenderDevice, WaterMaskTexture))
		{
			ReleaseResources(InRenderDevice);
			return FALSE;
		}
		if (!EnsureUAVViews(InRenderDevice))
		{
			ReleaseResources(InRenderDevice);
			return FALSE;
		}

		CurrentStateIndex = 0u;
		CurrentHeightWetIndex = 0u;
		Accumulator = 0.f;
		SimulationTime = 0.f;
		bResourcesReady = TRUE;
		bResourcesDirty = FALSE;
		bResetRequested = TRUE;
		bInitializePending = FALSE;
		bModifierBufferDirty = TRUE;
		bModifierTilesDirty = TRUE;
		// The SDF textures were released with the simulation resources, so the next request
		// rebuilds them from the new domain.
		SDFState.bDirty = ((Description.bSDFEnabled != FALSE) ? TRUE : FALSE);
		SDFState.bPending = FALSE;
		SDFState.bValid = FALSE;
		SimulationState.bValid = FALSE;
		const BOOL32 bCapturedGround = ((Description.GroundType == EWaterGroundType::WATER_GROUND_CAPTURED) ? TRUE : FALSE);
		GroundState.bValid = ((bCapturedGround != FALSE) ? FALSE : TRUE);
		GroundState.bCapturePending = bCapturedGround;
		GroundState.Revision = ((bCapturedGround != FALSE) ? 0u : Description.GroundRevision);
		return TRUE;
	}

	BOOL32 RWaterBody::EnsureUAVViews(IRRHIDevice* InRenderDevice)
	{
		if (!InRenderDevice)
		{
			return FALSE;
		}
		RRHITextureUAVDesc UAVDescription;
		for (UINT32 Index = 0u; Index < 2u; Index++)
		{
			IRRHITexture* StateTexture = StateTextures[Index].Texture;
			if ((!StateTexture) || (!InRenderDevice->CreateTextureUAVView(StateTexture, UAVDescription, &StateUAVViews[Index])))
			{
				return FALSE;
			}
			IRRHITexture* HeightWetTexture = HeightWetTextures[Index].Texture;
			if ((!HeightWetTexture) || (!InRenderDevice->CreateTextureUAVView(HeightWetTexture, UAVDescription, &HeightWetUAVViews[Index])))
			{
				return FALSE;
			}
		}
		if (Description.GroundType == EWaterGroundType::WATER_GROUND_CAPTURED)
		{
			IRRHITexture* GroundRenderTexture = GroundTexture.Texture;
			if ((!GroundRenderTexture) || (!InRenderDevice->CreateTextureUAVView(GroundRenderTexture, UAVDescription, &GroundUAVView)))
			{
				return FALSE;
			}
		}
		return TRUE;
	}

	void RWaterBody::ReleaseResources(IRRHIDevice* InRenderDevice)
	{
		if (InRenderDevice)
		{
			for (UINT32 Index = 0u; Index < 2u; Index++)
			{
				if (StateUAVViews[Index])
				{
					InRenderDevice->DestroyTextureUAVView(StateUAVViews[Index]);
					StateUAVViews[Index] = nullptr;
				}
				if (HeightWetUAVViews[Index])
				{
					InRenderDevice->DestroyTextureUAVView(HeightWetUAVViews[Index]);
					HeightWetUAVViews[Index] = nullptr;
				}
			}
			if (GroundUAVView)
			{
				InRenderDevice->DestroyTextureUAVView(GroundUAVView);
				GroundUAVView = nullptr;
			}
		}
		for (UINT32 Index = 0u; Index < 2u; Index++)
		{
			StateTextures[Index].ReleaseGPU(InRenderDevice);
			HeightWetTextures[Index].ReleaseGPU(InRenderDevice);
		}
		GroundTexture.ReleaseGPU(InRenderDevice);
		WaterMaskTexture.ReleaseGPU(InRenderDevice);
		ModifierBuffer.ReleaseGPU(InRenderDevice);
		ModifierTileBuffer.ReleaseGPU(InRenderDevice);
		ActiveModifierTileCount = 0u;
		bModifierBufferDirty = TRUE;
		bModifierTilesDirty = TRUE;
		ReleaseSDFResources(InRenderDevice);
		bResourcesReady = FALSE;
	}

	void RWaterBody::ReleasePrograms(IRRHIDevice* InRenderDevice)
	{
		for (UINT32 Index = 0u; Index < static_cast<UINT32>(EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_COUNT); Index++)
		{
			if (Passes[Index].Parameters)
			{
				Passes[Index].Parameters->ReleaseRenderResources(InRenderDevice);
			}
			Passes[Index].PipelineState = nullptr;
		}
		if (GroundCapturePass.Parameters)
		{
			GroundCapturePass.Parameters->ReleaseRenderResources(InRenderDevice);
		}
		GroundCapturePass.PipelineState = nullptr;
		for (UINT32 Index = 0u; Index < static_cast<UINT32>(EWaterSDFProgramType::WATER_SDF_PROGRAM_COUNT); Index++)
		{
			if (SDFPasses[Index].Parameters)
			{
				SDFPasses[Index].Parameters->ReleaseRenderResources(InRenderDevice);
			}
			SDFPasses[Index].PipelineState = nullptr;
		}
	}

	BOOL32 RWaterBody::UploadModifierBuffer(IRRHIDevice* InRenderDevice)
	{
		if (!InRenderDevice)
		{
			return FALSE;
		}
		const UINT32 ModifierCount = ModifierStaging.Num<UINT32>();
		const UINT64 ByteWidth = static_cast<UINT64>(sizeof(FWaterModifier)) * GWaterModifierMax;
		BOOL32 bCreated = FALSE;
		if ((ModifierBuffer.IsRenderResourceValid() == FALSE)
			|| (ModifierBuffer.ByteSize != ByteWidth)
			|| (ModifierBuffer.StructureByteStride != static_cast<UINT32>(sizeof(FWaterModifier))))
		{
			ModifierBuffer.ReleaseGPU(InRenderDevice);
			const RBufferDesc BufferDescription(ByteWidth
				, static_cast<UINT8>(RBindFlagType::BIND_SHADER_RESOURCE), static_cast<UINT32>(sizeof(FWaterModifier))
				, RResourceMiscFlagType::RESOURCE_MISC_BUFFER_STRUCTURED);
			if (!ModifierBuffer.Create(InRenderDevice, BufferDescription))
			{
				return FALSE;
			}
			bCreated = TRUE;
		}
		if ((bCreated != FALSE) || (bModifierBufferDirty != FALSE))
		{
			if (ModifierCount > 0u)
			{
				ModifierBuffer.Upload(InRenderDevice, ModifierStaging.GetData()
					, static_cast<UINT64>(ModifierCount) * static_cast<UINT64>(sizeof(FWaterModifier)));
			}
			bModifierBufferDirty = FALSE;
		}
		return TRUE;
	}

	void RWaterBody::BuildModifierTiles()
	{
		if (bModifierTilesDirty == FALSE)
		{
			return;
		}
		ModifierTileStaging.SetNum(0);
		ActiveModifierTileCount = 0u;
		if (ModifierStaging.Num<UINT32>() == 0u)
		{
			return;
		}

		const UINT32 ResolutionX = EMath::Max(1u, Description.ResolutionX);
		const UINT32 ResolutionZ = EMath::Max(1u, Description.ResolutionZ);
		const UINT32 TileSize = GWaterThreadGroupSize;
		const UINT32 TileCountX = (ResolutionX + TileSize - 1u) / TileSize;
		const UINT32 TileCountZ = (ResolutionZ + TileSize - 1u) / TileSize;
		for (UINT32 TileZ = 0u, TileZNum = TileCountZ; TileZ < TileZNum; TileZ++)
		{
			const UINT32 TileMinZ = TileZ * TileSize;
			const UINT32 TileMaxZ = EMath::Min(TileMinZ + TileSize, ResolutionZ);
			for (UINT32 TileX = 0u, TileXNum = TileCountX; TileX < TileXNum; TileX++)
			{
				const UINT32 TileMinX = TileX * TileSize;
				const UINT32 TileMaxX = EMath::Min(TileMinX + TileSize, ResolutionX);
				UINT32 MaskLow = 0u;
				UINT32 MaskHigh = 0u;
				for (UINT32 ModifierIndex = 0u, ModifierCount = ModifierStaging.Num<UINT32>(); ModifierIndex < ModifierCount; ModifierIndex++)
				{
					const Vector4& Rect = ModifierStaging[ModifierIndex].Rect;
					const FLOAT RectMinX = Rect.x;
					const FLOAT RectMinZ = Rect.y;
					const FLOAT RectMaxX = Rect.x + Rect.z;
					const FLOAT RectMaxZ = Rect.y + Rect.w;
					const BOOL32 bOverlaps = ((RectMinX < static_cast<FLOAT>(TileMaxX))
						&& (RectMaxX > static_cast<FLOAT>(TileMinX))
						&& (RectMinZ < static_cast<FLOAT>(TileMaxZ))
						&& (RectMaxZ > static_cast<FLOAT>(TileMinZ))) ? TRUE : FALSE;
					if (bOverlaps == FALSE)
					{
						continue;
					}
					if (ModifierIndex < 32u)
					{
						MaskLow |= (1u << ModifierIndex);
					}
					else
					{
						MaskHigh |= (1u << (ModifierIndex - 32u));
					}
				}
				if ((MaskLow == 0u) && (MaskHigh == 0u))
				{
					continue;
				}
				FWaterModifierTile Tile;
				Tile.TileX = TileX;
				Tile.TileZ = TileZ;
				Tile.MaskLow = MaskLow;
				Tile.MaskHigh = MaskHigh;
				ModifierTileStaging.Add(Tile);
			}
		}
		ActiveModifierTileCount = ModifierTileStaging.Num<UINT32>();
	}

	BOOL32 RWaterBody::UploadModifierTiles(IRRHIDevice* InRenderDevice)
	{
		if (!InRenderDevice)
		{
			return FALSE;
		}
		if (ActiveModifierTileCount == 0u)
		{
			bModifierTilesDirty = FALSE;
			return TRUE;
		}

		const UINT64 ByteWidth = static_cast<UINT64>(sizeof(FWaterModifierTile)) * static_cast<UINT64>(ActiveModifierTileCount);
		BOOL32 bCreated = FALSE;
		if ((ModifierTileBuffer.IsRenderResourceValid() == FALSE)
			|| (ModifierTileBuffer.ByteSize < ByteWidth)
			|| (ModifierTileBuffer.StructureByteStride != static_cast<UINT32>(sizeof(FWaterModifierTile))))
		{
			ModifierTileBuffer.ReleaseGPU(InRenderDevice);
			const RBufferDesc BufferDescription(ByteWidth
				, static_cast<UINT8>(RBindFlagType::BIND_SHADER_RESOURCE), static_cast<UINT32>(sizeof(FWaterModifierTile))
				, RResourceMiscFlagType::RESOURCE_MISC_BUFFER_STRUCTURED);
			if (!ModifierTileBuffer.Create(InRenderDevice, BufferDescription))
			{
				return FALSE;
			}
			bCreated = TRUE;
		}
		if ((bCreated != FALSE) || (bModifierTilesDirty != FALSE))
		{
			ModifierTileBuffer.Upload(InRenderDevice, ModifierTileStaging.GetData(), ByteWidth);
			bModifierTilesDirty = FALSE;
		}
		return TRUE;
	}

	void RWaterBody::TransitionTexture(IRCommandList* InCommandList, IRRHITexture* InTexture, const ERHIResourceState InState) const
	{
		if ((InCommandList != nullptr) && (InTexture != nullptr))
		{
			InCommandList->SetResourceState(InTexture, InState);
		}
	}

	BOOL32 RWaterBody::EnsureSDFPrograms(IRRHIDevice* InRenderDevice, RSceneRenderer& InRenderer)
	{
		if (!InRenderDevice)
		{
			return FALSE;
		}
		REngineShaderInstanceCache* InstanceCache = REngineShaderInstanceCache::GetManagerSingleton();
		if (!InstanceCache)
		{
			return FALSE;
		}
		for (UINT32 Index = 0u; Index < static_cast<UINT32>(EWaterSDFProgramType::WATER_SDF_PROGRAM_COUNT); Index++)
		{
			FPassEntry& Pass = SDFPasses[Index];
			EShaderAssemblyRequest Request;
			Request.ShaderName	= EName(GWaterSDFProgramNames[Index].ShaderName);
			Request.ProgramName	= EName(GWaterSDFProgramNames[Index].ProgramName);
			Request.StageMask	= ENGINE_SHADER_STAGE_MASK_COMPUTE;

			const EShaderInstance* Instance = InstanceCache->RequireInstance(Request);
			if (!Instance)
			{
				return FALSE;
			}
			const EShaderProgram* Program = Instance->GetProgram();
			if (!Program)
			{
				return FALSE;
			}
			if ((Pass.Instance != Instance) || (Pass.Program != Program))
			{
				Pass.Instance		= Instance;
				Pass.Program		= Program;
				Pass.PipelineState	= nullptr;
				if (Pass.Parameters)
				{
					Pass.Parameters->ReleaseRenderResources(RRenderResourceManager::GetReleaseDevice());
				}
			}
			if (!Pass.PipelineState)
			{
				Pass.PipelineState = InRenderer.GetPipelineStateCache().GetOrCreateCompute(*Program);
				if (!Pass.PipelineState)
				{
					return FALSE;
				}
			}
			if (!Pass.Parameters)
			{
				Pass.Parameters = EMemory::MakeUnique<RShaderParameterBlock>(EName(GWaterSDFParamBlock));
			}
			if (!Pass.Parameters->EnsureInitialized(InRenderDevice, *Program))
			{
				return FALSE;
			}
			if (Index == static_cast<UINT32>(EWaterSDFProgramType::WATER_SDF_PROGRAM_STEP))
			{
				const EShaderStageEntry* Entry = Program->FindStageEntry(EShaderStageType::SHADER_STAGE_COMPUTE);
				UINT32 RootIndex = 0xffffffffu;
				if ((Entry == nullptr)
					|| (Entry->BindingPlan.FindConstantBufferRootIndex(EName(GWaterSDFStepParamBlock), RootIndex) == FALSE))
				{
					return FALSE;
				}
				SDFStepParamsRootIndex = RootIndex;
			}
		}
		return TRUE;
	}

	BOOL32 RWaterBody::EnsureSDFResources(IRRHIDevice* InRenderDevice)
	{
		if (!InRenderDevice)
		{
			return FALSE;
		}
		// Only a dirty, enabled body reaches this call; the disabled case returns in PrepareSDF
		// and the surface proxy binds the ground texture as its placeholder.
		const UINT32 ResolutionX = EMath::Clamp(Description.SDFResolutionX, 1u, 4096u);
		const UINT32 ResolutionZ = EMath::Clamp(Description.SDFResolutionZ, 1u, 4096u);
		// The cell size is a function of the domain, not of the texture lifetime: an area change
		// keeps the same textures but still changes what one pixel means in centimetres.
		SDFCellSize = EMath::Max(Description.AreaSizeX, 0.0001f) / static_cast<FLOAT>(EMath::Max(1u, ResolutionX));
		const BOOL32 bMatches = ((bSDFResourcesReady != FALSE)
			&& (SDFTexture.Width == ResolutionX) && (SDFTexture.Height == ResolutionZ)
			&& (SDFSeedTexture.Width == ResolutionX) && (SDFSeedTexture.Height == ResolutionZ)) ? TRUE : FALSE;
		if (bMatches != FALSE)
		{
			return TRUE;
		}

		ReleaseSDFResources(InRenderDevice);

		const UINT8 BindFlags = static_cast<UINT8>(RBindFlagType::BIND_SHADER_RESOURCE)
			| static_cast<UINT8>(RBindFlagType::BIND_UNORDERED_ACCESS);
		const RTextureDesc SeedDescription(ResolutionX, ResolutionZ, BindFlags, RFormatType::FORMAT_R16G16B16A16_FLOAT);
		const RTextureDesc FinalDescription(ResolutionX, ResolutionZ, BindFlags, RFormatType::FORMAT_R32_FLOAT);
		if (!SDFSeedTexture.Create(InRenderDevice, SeedDescription))
		{
			ReleaseSDFResources(InRenderDevice);
			return FALSE;
		}
		for (UINT32 Index = 0u; Index < 2u; Index++)
		{
			if (!SDFStepTextures[Index].Create(InRenderDevice, SeedDescription))
			{
				ReleaseSDFResources(InRenderDevice);
				return FALSE;
			}
		}
		if (!SDFTexture.Create(InRenderDevice, FinalDescription))
		{
			ReleaseSDFResources(InRenderDevice);
			return FALSE;
		}

		RRHITextureUAVDesc UAVDescription;
		if ((SDFSeedTexture.Texture == nullptr)
			|| (InRenderDevice->CreateTextureUAVView(SDFSeedTexture.Texture, UAVDescription, &SDFSeedUAVView) == FALSE))
		{
			ReleaseSDFResources(InRenderDevice);
			return FALSE;
		}
		for (UINT32 Index = 0u; Index < 2u; Index++)
		{
			if ((SDFStepTextures[Index].Texture == nullptr)
				|| (InRenderDevice->CreateTextureUAVView(SDFStepTextures[Index].Texture, UAVDescription, &SDFStepUAVViews[Index]) == FALSE))
			{
				ReleaseSDFResources(InRenderDevice);
				return FALSE;
			}
		}
		if ((SDFTexture.Texture == nullptr)
			|| (InRenderDevice->CreateTextureUAVView(SDFTexture.Texture, UAVDescription, &SDFTextureUAVView) == FALSE))
		{
			ReleaseSDFResources(InRenderDevice);
			return FALSE;
		}

		// The JFA halving sequence. A 1024 field needs ten steps; the cap covers that and the
		// per step block is a 16 byte constant buffer the record path binds directly.
		SDFStepCount = 0u;
		UINT32 StepSize = EMath::Max(ResolutionX, ResolutionZ) / 2u;
		while ((StepSize >= 1u) && (SDFStepCount < GWaterSDFStepMax))
		{
			SDFStepSizes[SDFStepCount++] = StepSize;
			if (StepSize == 1u)
			{
				break;
			}
			StepSize /= 2u;
		}
		for (UINT32 Index = 0u; Index < SDFStepCount; Index++)
		{
			if (!SDFStepParamBuffers[Index].Create(InRenderDevice
				, RBufferDesc(16u, static_cast<UINT8>(RBindFlagType::BIND_CONSTANT_BUFFER), 0u)))
			{
				ReleaseSDFResources(InRenderDevice);
				return FALSE;
			}
			// A constant buffer upload is a whole-buffer write, so the payload is the full 16
			// bytes even though only the first word carries the step.
			const UINT32 Payload[4] = { SDFStepSizes[Index], 0u, 0u, 0u };
			SDFStepParamBuffers[Index].Upload(InRenderDevice, Payload, static_cast<UINT64>(sizeof(Payload)));
		}

		bSDFResourcesReady = TRUE;
		return TRUE;
	}

	void RWaterBody::ReleaseSDFResources(IRRHIDevice* InRenderDevice)
	{
		if (InRenderDevice)
		{
			if (SDFSeedUAVView)
			{
				InRenderDevice->DestroyTextureUAVView(SDFSeedUAVView);
				SDFSeedUAVView = nullptr;
			}
			for (UINT32 Index = 0u; Index < 2u; Index++)
			{
				if (SDFStepUAVViews[Index])
				{
					InRenderDevice->DestroyTextureUAVView(SDFStepUAVViews[Index]);
					SDFStepUAVViews[Index] = nullptr;
				}
			}
			if (SDFTextureUAVView)
			{
				InRenderDevice->DestroyTextureUAVView(SDFTextureUAVView);
				SDFTextureUAVView = nullptr;
			}
		}
		SDFSeedTexture.ReleaseGPU(InRenderDevice);
		SDFStepTextures[0].ReleaseGPU(InRenderDevice);
		SDFStepTextures[1].ReleaseGPU(InRenderDevice);
		SDFTexture.ReleaseGPU(InRenderDevice);
		for (UINT32 Index = 0u; Index < GWaterSDFStepMax; Index++)
		{
			SDFStepParamBuffers[Index].ReleaseGPU(InRenderDevice);
		}
		SDFStepCount = 0u;
		bSDFResourcesReady = FALSE;
	}

	void RWaterBody::WriteSDFParameters()
	{
		const UINT32 ResolutionX = EMath::Max(1u, Description.SDFResolutionX);
		const UINT32 ResolutionZ = EMath::Max(1u, Description.SDFResolutionZ);
		const FLOAT InverseResolutionX = 1.f / static_cast<FLOAT>(ResolutionX);
		const FLOAT InverseResolutionZ = 1.f / static_cast<FLOAT>(ResolutionZ);
		for (UINT32 Index = 0u; Index < static_cast<UINT32>(EWaterSDFProgramType::WATER_SDF_PROGRAM_COUNT); Index++)
		{
			FPassEntry& Pass = SDFPasses[Index];
			if ((!Pass.Parameters) || (!Pass.Program) || (Pass.Parameters->IsInitialized() == FALSE))
			{
				continue;
			}
			EShaderParameterSet& Parameters = Pass.Parameters->GetParameters();
			const EName BlockName(Pass.Parameters->GetBlockName());
			WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("SDFResolutionX")), static_cast<FLOAT>(ResolutionX));
			WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("SDFResolutionZ")), static_cast<FLOAT>(ResolutionZ));
			WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("SDFInverseResolutionX")), InverseResolutionX);
			WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("SDFInverseResolutionZ")), InverseResolutionZ);
			if (Index == static_cast<UINT32>(EWaterSDFProgramType::WATER_SDF_PROGRAM_SEED))
			{
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("ReferenceY")), Description.ReferenceY);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("OutlineStateWetHeightOffset")), Description.ReferenceY - Description.GroundDepthMax);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("SDFThreshold")), Description.SDFThreshold);
			}
			else if (Index == static_cast<UINT32>(EWaterSDFProgramType::WATER_SDF_PROGRAM_RESOLVE))
			{
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("SDFCellSize")), SDFCellSize);
				WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("SDFMaxDistance")), Description.SDFMaxDistance);
			}
		}
	}

	BOOL32 RWaterBody::UploadSDFParameters(IRRHIDevice* InRenderDevice)
	{
		if (!InRenderDevice)
		{
			return FALSE;
		}
		for (UINT32 Index = 0u; Index < static_cast<UINT32>(EWaterSDFProgramType::WATER_SDF_PROGRAM_COUNT); Index++)
		{
			if ((SDFPasses[Index].Parameters) && (SDFPasses[Index].Parameters->IsInitialized() != FALSE))
			{
				if (SDFPasses[Index].Parameters->Upload(InRenderDevice) == FALSE)
				{
					return FALSE;
				}
			}
		}
		return TRUE;
	}

	BOOL32 RWaterBody::DispatchSDFPass(const UINT32 InPassIndex, IRCommandList* InCommandList
		, IRRHIDevice* InRenderDevice, EShaderParameterSet& InResources, IRRHIBuffer* InStepParamsBuffer) const
	{
		if ((!InCommandList) || (!InRenderDevice)
			|| (InPassIndex >= static_cast<UINT32>(EWaterSDFProgramType::WATER_SDF_PROGRAM_COUNT)))
		{
			return FALSE;
		}
		const FPassEntry& Pass = SDFPasses[InPassIndex];
		if ((!Pass.Program) || (!Pass.PipelineState) || (!Pass.Parameters))
		{
			return FALSE;
		}
		InCommandList->SetPipelineState(Pass.PipelineState);
		Pass.Parameters->Bind(InCommandList, *Pass.Program);
		if (BindShaderResources(InCommandList, InResources, *Pass.Program, ENGINE_SHADER_STAGE_MASK_COMPUTE
			, EName(SHADER_BINDING_SCOPE_WATER_SIMULATION)) == FALSE)
		{
			return FALSE;
		}
		if (InStepParamsBuffer != nullptr)
		{
			if (SDFStepParamsRootIndex == 0xffffffffu)
			{
				return FALSE;
			}
			InCommandList->SetComputeRootConstantBuffer(SDFStepParamsRootIndex, InStepParamsBuffer);
		}
		const UINT32 ResolutionX = EMath::Max(1u, Description.SDFResolutionX);
		const UINT32 ResolutionZ = EMath::Max(1u, Description.SDFResolutionZ);
		InCommandList->Dispatch((ResolutionX + GWaterThreadGroupSize - 1u) / GWaterThreadGroupSize
			, (ResolutionZ + GWaterThreadGroupSize - 1u) / GWaterThreadGroupSize, 1u);
		return TRUE;
	}

	BOOL32 RWaterBody::PrepareSDF(IRRHIDevice* InRenderDevice, RSceneRenderer& InRenderer)
	{
		SDFState.bPending = FALSE;
		if (Description.bSDFEnabled == FALSE)
		{
			SDFState.bDirty = FALSE;
			SDFState.bValid = FALSE;
			return TRUE;
		}
		if (SDFState.bDirty == FALSE)
		{
			return TRUE;
		}
		if (IsSimulationValid() == FALSE)
		{
			// The field is built from the surface, so a body that has not produced an image
			// stays dirty and asks again once it has.
			return TRUE;
		}
		if (IsGroundValid() == FALSE)
		{
			// The seed needs the ground image the capture produces; a body waiting for it stays
			// dirty instead of building from the previous ground.
			return TRUE;
		}
		if (!EnsureSDFPrograms(InRenderDevice, InRenderer))
		{
			// A missing program is a startup/resource state, not a build failure: the shader
			// compiler may still be producing it. Keep the dirty flag so the next frame retries.
			return FALSE;
		}
		if (!EnsureSDFResources(InRenderDevice))
		{
			return FALSE;
		}
		WriteSDFParameters();
		if (!UploadSDFParameters(InRenderDevice))
		{
			return FALSE;
		}
		SDFState.bPending = TRUE;
		return TRUE;
	}

	BOOL32 RWaterBody::RecordSDF(IRCommandList* InCommandList)
	{
		if (SDFState.bPending == FALSE)
		{
			return TRUE;
		}
		EMainManager* Manager = EMainManager::GetManagerSingleton();
		IRRHIDevice* RenderDevice = ((Manager != nullptr) ? Manager->GetRenderDevice() : nullptr);
		if ((!InCommandList) || (!RenderDevice))
		{
			return FailSDFBuild();
		}
		IRRHITexture* HeightWetTexture = HeightWetTextures[CurrentHeightWetIndex].Texture;
		if ((!HeightWetTexture) || (!GroundTexture.Texture) || (!SDFSeedTexture.Texture)
			|| (!SDFSeedUAVView) || (!SDFTexture.Texture) || (!SDFTextureUAVView))
		{
			return FailSDFBuild();
		}

		// Seed: classify inside and outside from the ground and the previous surface.
		TransitionTexture(InCommandList, GroundTexture.Texture, ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);
		TransitionTexture(InCommandList, HeightWetTexture, ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);
		TransitionTexture(InCommandList, SDFSeedTexture.Texture, ERHIResourceState::RHI_RESOURCE_STATE_UNORDERED_ACCESS);
		EShaderParameterSet SeedResources;
		SeedResources.SetTexture(EName(), EName(PE_TEXT("GroundTex")), GroundTexture.Texture);
		SeedResources.SetTexture(EName(), EName(PE_TEXT("SDFWaterHeightWetTex")), HeightWetTexture);
		SeedResources.SetTextureUAV(EName(), EName(PE_TEXT("OutSDFSeed")), SDFSeedUAVView);
		if (!DispatchSDFPass(static_cast<UINT32>(EWaterSDFProgramType::WATER_SDF_PROGRAM_SEED)
			, InCommandList, RenderDevice, SeedResources))
		{
			return FailSDFBuild();
		}

		// JFA halving steps. Each step binds its own tiny constant buffer, so the step size is
		// a recorded value instead of a shared upload that every dispatch would read.
		IRRHITexture* SourceTexture = SDFSeedTexture.Texture;
		for (UINT32 StepIndex = 0u; StepIndex < SDFStepCount; StepIndex++)
		{
			const UINT32 DestinationIndex = StepIndex % 2u;
			IRRHITexture* DestinationTexture = SDFStepTextures[DestinationIndex].Texture;
			if ((!DestinationTexture) || (!SDFStepUAVViews[DestinationIndex]))
			{
				return FailSDFBuild();
			}
			TransitionTexture(InCommandList, SourceTexture, ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);
			TransitionTexture(InCommandList, DestinationTexture, ERHIResourceState::RHI_RESOURCE_STATE_UNORDERED_ACCESS);
			EShaderParameterSet StepResources;
			StepResources.SetTexture(EName(), EName(PE_TEXT("SDFStepTex")), SourceTexture);
			StepResources.SetTextureUAV(EName(), EName(PE_TEXT("OutSDFStep")), SDFStepUAVViews[DestinationIndex]);
			if (!DispatchSDFPass(static_cast<UINT32>(EWaterSDFProgramType::WATER_SDF_PROGRAM_STEP)
				, InCommandList, RenderDevice, StepResources, SDFStepParamBuffers[StepIndex].Buffer))
			{
				return FailSDFBuild();
			}
			SourceTexture = DestinationTexture;
		}

		// Resolve: pixel distance times the SDF cell, signed positive inside the water.
		TransitionTexture(InCommandList, SourceTexture, ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);
		TransitionTexture(InCommandList, SDFTexture.Texture, ERHIResourceState::RHI_RESOURCE_STATE_UNORDERED_ACCESS);
		EShaderParameterSet ResolveResources;
		ResolveResources.SetTexture(EName(), EName(PE_TEXT("SDFStepTex")), SourceTexture);
		ResolveResources.SetTextureUAV(EName(), EName(PE_TEXT("OutSDFTexture")), SDFTextureUAVView);
		if (!DispatchSDFPass(static_cast<UINT32>(EWaterSDFProgramType::WATER_SDF_PROGRAM_RESOLVE)
			, InCommandList, RenderDevice, ResolveResources))
		{
			return FailSDFBuild();
		}
		TransitionTexture(InCommandList, SDFTexture.Texture, ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);

		SDFState.bValid = TRUE;
		SDFState.bDirty = FALSE;
		SDFState.bPending = FALSE;
		return TRUE;
	}

	BOOL32 RWaterBody::FailSDFBuild()
	{
		// A failed build is a state, not an error to retry: the field stays invalid until the
		// next dirty trigger (ground, domain, reset or a manual refresh). The per-frame retry
		// would redo program and resource setup for a cause that will not heal by itself.
		SDFState.bValid = FALSE;
		SDFState.bDirty = FALSE;
		SDFState.bPending = FALSE;
#if !(ENGINE_SHIPPING_MODE)
		if (bSDFFailureWarned == FALSE)
		{
			bSDFFailureWarned = TRUE;
			PE_LOG_WARN(EString(PE_TEXT("[WaterBody] The SDF build failed; the surface falls back to the wetline path.")));
		}
#endif	// !(ENGINE_SHIPPING_MODE)
		return FALSE;
	}

}	// namespace PigeonEngine
