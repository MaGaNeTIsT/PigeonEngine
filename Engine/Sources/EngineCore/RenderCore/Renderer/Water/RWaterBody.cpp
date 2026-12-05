#include "RWaterBody.h"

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
		{ EName(PE_TEXT("Modifiers")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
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

	// Matches SHADER_THREAD_GROUP_X/Y in the SWE program descriptors.
	PE_CONSTEXPR_STATIC UINT32 GWaterThreadGroupSize = 8u;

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
		const BOOL32 bResolutionChanged = ((Description.ResolutionX != InDescription.ResolutionX)
			|| (Description.ResolutionZ != InDescription.ResolutionZ)) ? TRUE : FALSE;
		const BOOL32 bGroundTypeChanged = (Description.GroundType != InDescription.GroundType) ? TRUE : FALSE;
		// A height map's revision means new texels. A captured ground's revision means the same
		// texture has to be re-captured, not recreated.
		const BOOL32 bGroundDataChanged = ((bGroundTypeChanged != FALSE)
			|| ((InDescription.GroundType == EWaterGroundType::WATER_GROUND_HEIGHT_MAP)
				&& (Description.GroundRevision != InDescription.GroundRevision))) ? TRUE : FALSE;
		const BOOL32 bGroundRevisionChanged = (Description.GroundRevision != InDescription.GroundRevision) ? TRUE : FALSE;
		const BOOL32 bAreaChanged = ((Description.AreaLocationX != InDescription.AreaLocationX)
			|| (Description.AreaLocationZ != InDescription.AreaLocationZ)
			|| (Description.AreaSizeX != InDescription.AreaSizeX)
			|| (Description.AreaSizeZ != InDescription.AreaSizeZ)
			|| (Description.ReferenceY != InDescription.ReferenceY)) ? TRUE : FALSE;

		Description = InDescription;
		Description.bResetSimulation = FALSE;
		Description.bGroundCaptureRequested = FALSE;

		if (InDescription.bResetSimulation != FALSE)
		{
			bResetRequested = TRUE;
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
		if ((bResolutionChanged != FALSE) || (bGroundDataChanged != FALSE))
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
		if ((InRevision == UploadedModifierRevision) && (InModifiers.Num<UINT32>() == ModifierStaging.Num<UINT32>()))
		{
			return;
		}

		ModifierStaging.SetNum(0);
		for (UINT32 Index = 0u, Num = InModifiers.Num<UINT32>(); (Index < Num) && (ModifierStaging.Num<UINT32>() < WATER_MODIFIER_MAX); Index++)
		{
			const RWaterModifierSceneProxy* Modifier = InModifiers[Index];
			if (Modifier == nullptr)
			{
				continue;
			}
			const FWaterModifierDescription& ModifierDescription = Modifier->GetDescription();
			FWaterModifier Record;
			Record.TypeAndTime		= Vector4(static_cast<FLOAT>(ModifierDescription.Type)
				, ((ModifierDescription.bEnable != FALSE) ? 1.f : 0.f), Modifier->GetRemainingDuration(), ModifierDescription.Duration);
			Record.CenterAndSize	= Vector4(ModifierDescription.WorldLocation.x, ModifierDescription.WorldLocation.z
				, ModifierDescription.Size.x, ModifierDescription.Size.y);
			Record.VelocityAndRate	= Vector4(ModifierDescription.Velocity.x, ModifierDescription.Velocity.y
				, ModifierDescription.VolumeRate, ModifierDescription.TargetHeight);
			Record.Shape			= Vector4(ModifierDescription.Radius, ModifierDescription.Hardness
				, ModifierDescription.Intensity, ModifierDescription.ForwardAngle);
			Record.Swirl			= Vector4(ModifierDescription.Radial, ModifierDescription.Suction, 0.f, 0.f);
			ModifierStaging.Add(Record);
		}
		UploadedModifierRevision = InRevision;
		bModifierBufferDirty = TRUE;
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
		const FLOAT FixedTimeStep = EMath::Max(Description.FixedTimeStep, 0.001f);
		const UINT32 MaxSubsteps = EMath::Max(Description.MaxSubsteps, 1u);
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
		Runtime.InitialDepth		= Description.InitialDepth;
		Runtime.WaveActiveTime		= SimulationTime;
		Runtime.ModifierCount		= ModifierStaging.Num<UINT32>();
		WriteRuntimeParameters(Runtime);
		UploadRuntimeParameters(InRenderDevice);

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
		}

		for (UINT32 StepIndex = 0u; StepIndex < PreparedStepCount; StepIndex++)
		{
			if (RecordIntegrateHeight(InCommandList, RenderDevice) == FALSE)
			{
				SimulationState.bValid = FALSE;
				return FALSE;
			}
			if (RecordIntegrateVelocity(InCommandList, RenderDevice) == FALSE)
			{
				SimulationState.bValid = FALSE;
				return FALSE;
			}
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
				Pass.Parameters = EMemory::MakeUnique<RShaderParameterBlock>(EName(WATER_SIMULATION_PARAM_BLOCK));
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
				Pass.Parameters = EMemory::MakeUnique<RShaderParameterBlock>(EName(WATER_GROUND_CAPTURE_PARAM_BLOCK));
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

			WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("InverseResolutionX")), InRuntime.InverseResolutionX);
			WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("InverseResolutionZ")), InRuntime.InverseResolutionZ);
			WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("ResolutionX")), InRuntime.ResolutionX);
			WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("ResolutionZ")), InRuntime.ResolutionZ);
			WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("AreaLocationX")), InRuntime.AreaLocationX);
			WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("AreaLocationZ")), InRuntime.AreaLocationZ);
			WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("AreaSizeX")), InRuntime.AreaSizeX);
			WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("AreaSizeZ")), InRuntime.AreaSizeZ);
			WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("SimulationDeltaTime")), InRuntime.SimulationDeltaTime);
			WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("CaptureY")), InRuntime.ReferenceY);
			WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("InitialDepth")), InRuntime.InitialDepth);
			WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("WaveActiveTime")), InRuntime.WaveActiveTime);
			WriteShaderUIntArray(Parameters, BlockName, EName(PE_TEXT("ModifierCount")), &InRuntime.ModifierCount, 1u);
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
		const UINT32 ResolutionX = EMath::Max(1u, Description.ResolutionX);
		const UINT32 ResolutionZ = EMath::Max(1u, Description.ResolutionZ);
		InCommandList->Dispatch((ResolutionX + GWaterThreadGroupSize - 1u) / GWaterThreadGroupSize
			, (ResolutionZ + GWaterThreadGroupSize - 1u) / GWaterThreadGroupSize, 1u);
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
		Resources.SetStructuredBuffer(EName(), EName(PE_TEXT("Modifiers")), &ModifierBuffer);
		Resources.SetTextureUAV(EName(), EName(PE_TEXT("OutVelocityHeightFoamTex")), StateUAVViews[OutputIndex]);
		if (!DispatchPass(static_cast<UINT32>(EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_MODIFIERS)
			, InCommandList, InRenderDevice, Resources))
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
		const RTextureDesc HeightWetDescription(ResolutionX, ResolutionZ, StateBindFlags, RFormatType::FORMAT_R16G16_FLOAT);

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
					PE_LOG_ERROR(EString(PE_TEXT("[WaterBody] Height map size does not match the simulation resolution.")));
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
	}

	BOOL32 RWaterBody::UploadModifierBuffer(IRRHIDevice* InRenderDevice)
	{
		if (!InRenderDevice)
		{
			return FALSE;
		}
		const UINT32 ModifierCount = ModifierStaging.Num<UINT32>();
		const UINT64 ByteWidth = static_cast<UINT64>(sizeof(FWaterModifier)) * WATER_MODIFIER_MAX;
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

	void RWaterBody::TransitionTexture(IRCommandList* InCommandList, IRRHITexture* InTexture, const ERHIResourceState InState) const
	{
		if ((InCommandList != nullptr) && (InTexture != nullptr))
		{
			InCommandList->SetResourceState(InTexture, InState);
		}
	}

}	// namespace PigeonEngine
