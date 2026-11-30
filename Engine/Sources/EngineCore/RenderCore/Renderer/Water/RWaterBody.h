#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>
#include <RHI/RHIResources.h>
#include <Shader/ShaderEngineParameters.h>
#include <PigeonBase/Object/Component/Water/WaterBodyTypes.h>

namespace PigeonEngine
{

	class EShaderInstance;
	class EShaderProgram;
	class EShaderParameterSet;
	class IRCommandList;
	class IRRHIDevice;
	class IRRHIPipelineState;
	class IRRHITextureUAVView;
	class RSceneRenderer;
	class RWaterModifierSceneProxy;

	/*
	* One water body's GPU half: simulation ping-pong, ground texture, modifier buffer and
	* program blocks. Prepare owns every write; Record only binds and dispatches.
	*/
	class RWaterBody final
	{
	public:
		RWaterBody() noexcept;
		~RWaterBody() noexcept;

		RWaterBody(const RWaterBody&) = delete;
		RWaterBody& operator=(const RWaterBody&) = delete;

	public:
		// Prepare: ensure programs/PSOs/resources, advance the step accumulator and write every
		// runtime block. InFrameDeltaTime is already scaled by the body's TimeScale.
		BOOL32	Prepare(IRRHIDevice* InRenderDevice, RSceneRenderer& InRenderer, FLOAT InFrameDeltaTime);
		// Installs the authored description; a changed resolution or ground image marks the
		// resources for a rebuild.
		void	ApplyDescription(const FWaterBodyDescription& InDescription);
		// Installs the manager's effective modifier list and its revision.
		void	ApplyEffectiveModifiers(const TArray<RWaterModifierSceneProxy*>& InModifiers, UINT32 InRevision);
		// Prepare: writes and uploads the ground conversion block for this frame's capture view.
		BOOL32	PrepareGroundCapture(IRRHIDevice* InRenderDevice, const Matrix4x4& InCaptureProjectionInv
			, FLOAT InCaptureCameraY, FLOAT InReferenceY, FLOAT InGroundDepthMax);
		// Record: the steps computed in Prepare. No parameter is written here.
		BOOL32	RecordPreparedSteps(IRCommandList* InCommandList);
		// Record: the ground conversion for one capture depth. The block was written in Prepare.
		BOOL32	RecordGroundCapture(IRCommandList* InCommandList, IRRHITexture* InCaptureDepth);
		// Frame start of the owning renderer: this frame's simulation image is unknown until
		// the simulation pass prepares it again. A frame without that pass leaves the body
		// without an image, so the surface cannot draw the previous frame's.
		void	BeginFrame();

	public:
		PE_NODISCARD FWaterBodyGroundState&			GetGroundState() { return GroundState; }
		PE_NODISCARD const FWaterBodyDescription&	GetDescription() const { return Description; }

		PE_NODISCARD BOOL32		IsEnabled() const;
		PE_NODISCARD BOOL32		NeedsGroundCapture() const;
		PE_NODISCARD BOOL32		IsGroundValid() const;
		PE_NODISCARD BOOL32		IsSimulationValid() const;
		PE_NODISCARD FLOAT		GetSimulationTime() const { return SimulationTime; }

		PE_NODISCARD IRRHITexture*	GetStateTexture() const;
		PE_NODISCARD IRRHITexture*	GetHeightWetTexture() const;
		PE_NODISCARD IRRHITexture*	GetGroundTexture() const;

	private:
		struct FPassEntry
		{
			const EShaderInstance*	Instance		= nullptr;
			const EShaderProgram*	Program			= nullptr;
			IRRHIPipelineState*		PipelineState	= nullptr;
			TUniquePtr<RShaderParameterBlock>	Parameters;
		};

		struct FSimulationRuntime
		{
			FLOAT	ResolutionX			= 0.f;
			FLOAT	ResolutionZ			= 0.f;
			FLOAT	InverseResolutionX	= 0.f;
			FLOAT	InverseResolutionZ	= 0.f;
			FLOAT	AreaLocationX		= 0.f;
			FLOAT	AreaLocationZ		= 0.f;
			FLOAT	AreaSizeX			= 1.f;
			FLOAT	AreaSizeZ			= 1.f;
			FLOAT	SimulationDeltaTime	= 0.f;
			FLOAT	ReferenceY			= 0.f;
			FLOAT	InitialDepth		= 0.f;
			FLOAT	WaveActiveTime		= 0.f;
			UINT32	ModifierCount		= 0u;
		};

	private:
		BOOL32	EnsurePrograms(IRRHIDevice* InRenderDevice, RSceneRenderer& InRenderer);
		BOOL32	EnsureResources(IRRHIDevice* InRenderDevice);
		BOOL32	EnsureUAVViews(IRRHIDevice* InRenderDevice);
		void	ReleaseResources(IRRHIDevice* InRenderDevice);
		void	ReleasePrograms(IRRHIDevice* InRenderDevice);
		void	ApplySharedShaderParameters();
		void	WriteRuntimeParameters(const FSimulationRuntime& InRuntime);
		void	UploadRuntimeParameters(IRRHIDevice* InRenderDevice);
		BOOL32	DispatchPass(UINT32 InPassIndex, IRCommandList* InCommandList
			, IRRHIDevice* InRenderDevice, EShaderParameterSet& InResources) const;
		BOOL32	RecordInitialize(IRCommandList* InCommandList, IRRHIDevice* InRenderDevice);
		BOOL32	RecordIntegrateHeight(IRCommandList* InCommandList, IRRHIDevice* InRenderDevice);
		BOOL32	RecordIntegrateVelocity(IRCommandList* InCommandList, IRRHIDevice* InRenderDevice);
		BOOL32	RecordModifiers(IRCommandList* InCommandList, IRRHIDevice* InRenderDevice);
		BOOL32	RecordWaveBoundary(IRCommandList* InCommandList, IRRHIDevice* InRenderDevice);
		BOOL32	RecordUpdateHeightWet(IRCommandList* InCommandList, IRRHIDevice* InRenderDevice);
		BOOL32	UploadModifierBuffer(IRRHIDevice* InRenderDevice);
		void	TransitionTexture(IRCommandList* InCommandList, IRRHITexture* InTexture, ERHIResourceState InState) const;

	private:
		FPassEntry							Passes[EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_COUNT];
		FPassEntry							GroundCapturePass;
		RRHIRenderTexture2D					StateTextures[2];
		RRHIRenderTexture2D					HeightWetTextures[2];
		RRHIRenderTexture2D					GroundTexture;
		RRHITexture2D						WaterMaskTexture;
		IRRHITextureUAVView*				StateUAVViews[2] = {};
		IRRHITextureUAVView*				HeightWetUAVViews[2] = {};
		IRRHITextureUAVView*				GroundUAVView = nullptr;
		RRHIStructuredBuffer				ModifierBuffer;
		TArray<FWaterModifier>				ModifierStaging;
		FWaterBodyDescription				Description;
		FWaterBodyGroundState				GroundState;
		FWaterBodySimulationState			SimulationState;
		FLOAT								Accumulator = 0.f;
		FLOAT								SimulationTime = 0.f;
		UINT32								CurrentStateIndex = 0u;
		UINT32								CurrentHeightWetIndex = 0u;
		UINT32								PreparedStepCount = 0u;
		BOOL32								bResourcesReady = FALSE;
		BOOL32								bResourcesDirty = FALSE;
		BOOL32								bResetRequested = FALSE;
		BOOL32								bInitializePending = FALSE;
		// Whether this frame's Prepare completed. Record refuses to touch the body without
		// it, so a half prepared body can neither transition nor publish its state.
		BOOL32								bPreparedThisFrame = FALSE;
		BOOL32								bModifierBufferDirty = TRUE;
		// An impossible revision makes the first Prepare upload the list.
		UINT32								UploadedModifierRevision = 0xffffffffu;
	};

}	// namespace PigeonEngine
