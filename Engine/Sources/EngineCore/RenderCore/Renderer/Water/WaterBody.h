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
		// runtime block. InFrameDeltaTime is the frame delta; Prepare scales it by TimeScale.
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
		// SDF: prepare the dirty body's programs, resources and parameters. A body whose
		// simulation is not valid stays dirty and asks again next frame.
		BOOL32	PrepareSDF(IRRHIDevice* InRenderDevice, RSceneRenderer& InRenderer);
		// SDF: record the seed, the JFA halving steps and the resolve. The body owns the state
		// transition, so a failed record leaves the field invalid instead of half updated.
		BOOL32	RecordSDF(IRCommandList* InCommandList);
		// Frame start of the owning renderer: this frame's simulation image is unknown until
		// the simulation pass prepares it again. A frame without that pass leaves the body
		// without an image, so the surface cannot draw the previous frame's.
		void	BeginFrame();

	public:
		PE_NODISCARD FWaterBodyGroundState&			GetGroundState() { return GroundState; }
		PE_NODISCARD const FWaterBodyDescription&	GetDescription() const { return Description; }
		PE_NODISCARD FWaterSDFState&				GetSDFState() { return SDFState; }
		PE_NODISCARD const FWaterSDFState&			GetSDFState() const { return SDFState; }

		PE_NODISCARD BOOL32		IsEnabled() const;
		PE_NODISCARD BOOL32		NeedsGroundCapture() const;
		PE_NODISCARD BOOL32		IsGroundValid() const;
		PE_NODISCARD BOOL32		IsSimulationValid() const;
		// The feature asks the body for a field once the ground, domain or surface changed and
		// the simulation already produced an image.
		PE_NODISCARD BOOL32		NeedsSDFGeneration() const;
		PE_NODISCARD BOOL32		IsSDFPending() const { return SDFState.bPending; }
		PE_NODISCARD BOOL32		IsSDFValid() const { return SDFState.bValid; }
		PE_NODISCARD FLOAT		GetSimulationTime() const { return SimulationTime; }
		// The step the last prepare ran with, and the gravity it read. The surface material
		// shows them to draw the local CFL number.
		PE_NODISCARD FLOAT		GetTimeStep() const { return TimeStep; }
		PE_NODISCARD FLOAT		GetSimulationGravity() const { return SimulationGravity; }

		PE_NODISCARD IRRHITexture*	GetStateTexture() const;
		PE_NODISCARD IRRHITexture*	GetHeightWetTexture() const;
		PE_NODISCARD IRRHITexture*	GetGroundTexture() const;
		PE_NODISCARD IRRHITexture*	GetSDFTexture() const;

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
			FLOAT	InitialSurfaceOffset = 0.f;
			// Derived every frame from the cell size; the two values are not authored.
			FLOAT	ScaleY				= 1.f;
			FLOAT	OvershootLimit		= 0.f;
			// Derived from the wet values the component owns.
			FLOAT	OutlineDryingSpeed	= 0.f;
			// The band bottom the height/wetline texture stores relative to.
			FLOAT	OutlineStateWetHeightOffset = 0.f;
			FLOAT	WaveActiveTime		= 0.f;
			UINT32	ModifierTileCount	= 0u;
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
		// Binds the pass and dispatches an explicit group count, for a pass whose threads are
		// not the whole simulation grid.
		BOOL32	DispatchPassGroups(UINT32 InPassIndex, IRCommandList* InCommandList
			, IRRHIDevice* InRenderDevice, EShaderParameterSet& InResources
			, UINT32 InGroupCountX, UINT32 InGroupCountY) const;
		BOOL32	RecordInitialize(IRCommandList* InCommandList, IRRHIDevice* InRenderDevice);
		BOOL32	RecordIntegrateHeight(IRCommandList* InCommandList, IRRHIDevice* InRenderDevice);
		BOOL32	RecordIntegrateVelocity(IRCommandList* InCommandList, IRRHIDevice* InRenderDevice);
		BOOL32	RecordModifiers(IRCommandList* InCommandList, IRRHIDevice* InRenderDevice);
		BOOL32	RecordWaveBoundary(IRCommandList* InCommandList, IRRHIDevice* InRenderDevice);
		BOOL32	RecordUpdateHeightWet(IRCommandList* InCommandList, IRRHIDevice* InRenderDevice);
		BOOL32	UploadModifierBuffer(IRRHIDevice* InRenderDevice);
		// Rebuilds the tile list: one 8x8 pixel tile per entry that at least one effective
		// modifier reaches, with a bit per modifier. Runs in Prepare; the record path only
		// binds the uploaded list.
		void	BuildModifierTiles();
		BOOL32	UploadModifierTiles(IRRHIDevice* InRenderDevice);
		BOOL32	EnsureSDFPrograms(IRRHIDevice* InRenderDevice, RSceneRenderer& InRenderer);
		BOOL32	EnsureSDFResources(IRRHIDevice* InRenderDevice);
		void	ReleaseSDFResources(IRRHIDevice* InRenderDevice);
		void	WriteSDFParameters();
		BOOL32	UploadSDFParameters(IRRHIDevice* InRenderDevice);
		BOOL32	DispatchSDFPass(UINT32 InPassIndex, IRCommandList* InCommandList
			, IRRHIDevice* InRenderDevice, EShaderParameterSet& InResources
			, IRRHIBuffer* InStepParamsBuffer = nullptr) const;
		// A failed SDF build leaves the field invalid and does not retry until the next dirty
		// trigger; the material falls back to the wetline path.
		BOOL32	FailSDFBuild();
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
		RRHIStructuredBuffer				ModifierTileBuffer;
		TArray<FWaterModifier>				ModifierStaging;
		TArray<FWaterModifierTile>			ModifierTileStaging;
		// SDF: the three programs, the JFA ping pong, the final field and the per step block.
		FPassEntry							SDFPasses[EWaterSDFProgramType::WATER_SDF_PROGRAM_COUNT];
		RRHIRenderTexture2D					SDFSeedTexture;
		RRHIRenderTexture2D					SDFStepTextures[2];
		RRHIRenderTexture2D					SDFTexture;
		IRRHITextureUAVView*				SDFSeedUAVView = nullptr;
		IRRHITextureUAVView*				SDFStepUAVViews[2] = {};
		IRRHITextureUAVView*				SDFTextureUAVView = nullptr;
		RRHIBufferResource					SDFStepParamBuffers[GWaterSDFStepMax];
		UINT32								SDFStepCount = 0u;
		UINT32								SDFStepSizes[GWaterSDFStepMax] = {};
		UINT32								SDFStepParamsRootIndex = 0xffffffffu;
		FWaterSDFState						SDFState;
		FLOAT								SDFCellSize = 1.f;
		BOOL32								bSDFResourcesReady = FALSE;
		FWaterBodyDescription				Description;
		FWaterBodyGroundState				GroundState;
		FWaterBodySimulationState			SimulationState;
		FLOAT								Accumulator = 0.f;
		FLOAT								SimulationTime = 0.f;
		FLOAT								TimeStep = 0.f;
		FLOAT								SimulationGravity = 981.f;
		UINT32								CurrentStateIndex = 0u;
		UINT32								CurrentHeightWetIndex = 0u;
		UINT32								PreparedStepCount = 0u;
		UINT32								ActiveModifierTileCount = 0u;
		BOOL32								bResourcesReady = FALSE;
		BOOL32								bResourcesDirty = FALSE;
		BOOL32								bResetRequested = FALSE;
		BOOL32								bInitializePending = FALSE;
		// Whether this frame's Prepare completed. Record refuses to touch the body without
		// it, so a half prepared body can neither transition nor publish its state.
		BOOL32								bPreparedThisFrame = FALSE;
		BOOL32								bModifierBufferDirty = TRUE;
		BOOL32								bModifierTilesDirty = TRUE;
#if !(ENGINE_SHIPPING_MODE)
		// One message per body when the authored cell is not square.
		BOOL32								bCellSizeWarned = FALSE;
		// One message per body when the effective list exceeds the configured capacity.
		BOOL32								bModifierTruncationWarned = FALSE;
		// One message per body for the SDF cell mismatch and for a failed build.
		BOOL32								bSDFCellSizeWarned = FALSE;
		BOOL32								bSDFFailureWarned = FALSE;
		// One message per body when a height map's size does not match the resolution.
		BOOL32								bHeightMapSizeWarned = FALSE;
#endif	// !(ENGINE_SHIPPING_MODE)
		// An impossible revision makes the first Prepare upload the list.
		UINT32								UploadedModifierRevision = 0xffffffffu;
		UINT32								UploadedModifierInputCount = 0xffffffffu;
	};

}	// namespace PigeonEngine
