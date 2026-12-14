#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>

namespace PigeonEngine
{

	class EShaderParameterSet;

	// How a water body obtains its ground height.
	enum EWaterGroundType : UINT8
	{
		WATER_GROUND_FLAT		= 0,
		WATER_GROUND_CAPTURED	= 1,
		WATER_GROUND_HEIGHT_MAP	= 2
	};

	enum EWaterModifierType : UINT8
	{
		// Legacy values. They only appear while an old actor is deserialized; the body maps
		// them to the standard type and mode before anything reaches the GPU.
		WATER_MODIFIER_INLET		= 0,
		WATER_MODIFIER_OUTLET		= 1,
		WATER_MODIFIER_WHIRLPOOL	= 2,
		WATER_MODIFIER_IMPULSE		= 3,
		// The only type new content creates.
		WATER_MODIFIER_STANDARD		= 4
	};

	// What a standard modifier does with the surface it covers.
	enum EWaterModifierModeType : UINT8
	{
		WATER_MODIFIER_MODE_ADD		= 0,
		WATER_MODIFIER_MODE_SET		= 1,
		WATER_MODIFIER_MODE_ADJUST	= 2,
		WATER_MODIFIER_MODE_MIN		= 3,
		WATER_MODIFIER_MODE_MAX		= 4
	};

	// One program per SDF stage: the seed classification, one JFA halving step and the resolve.
	enum EWaterSDFProgramType : UINT8
	{
		WATER_SDF_PROGRAM_SEED		= 0,
		WATER_SDF_PROGRAM_STEP		= 1,
		WATER_SDF_PROGRAM_RESOLVE	= 2,
		WATER_SDF_PROGRAM_COUNT
	};

	// One program per simulation step kind. The body owns the set; the numbers are IDs only,
	// the execution order is RWaterBody::RecordPreparedSteps.
	enum EWaterSimulationProgramType : UINT8
	{
		WATER_SIMULATION_PROGRAM_INITIALIZE			= 0,
		WATER_SIMULATION_PROGRAM_INTEGRATE_HEIGHT	= 1,
		WATER_SIMULATION_PROGRAM_INTEGRATE_VELOCITY	= 2,
		WATER_SIMULATION_PROGRAM_MODIFIERS			= 3,
		WATER_SIMULATION_PROGRAM_WAVE_BOUNDARY		= 4,
		WATER_SIMULATION_PROGRAM_UPDATE_HEIGHT_WET	= 5,
		WATER_SIMULATION_PROGRAM_COUNT
	};

	// The compiler asset name and the program descriptor name of each simulation step. The
	// component and the body both resolve from this one table so a shader rename cannot make
	// the two disagree.
	struct FWaterSimulationProgramName
	{
		const CHAR*	ShaderName;
		const CHAR*	ProgramName;
	};

	PE_CONSTEXPR_STATIC const FWaterSimulationProgramName GWaterSimulationProgramNames[EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_COUNT] =
	{
		{ PE_TEXT("CS_SWEInitialize"), PE_TEXT("SWEInitialize") },
		{ PE_TEXT("CS_SWEIntegrateHeight"), PE_TEXT("SWEIntegrateHeight") },
		{ PE_TEXT("CS_SWEIntegrateVelocity"), PE_TEXT("SWEIntegrateVelocity") },
		{ PE_TEXT("CS_SWEWaterModifiers"), PE_TEXT("SWEWaterModifiers") },
		{ PE_TEXT("CS_SWEModifierWave"), PE_TEXT("SWEModifierWave") },
		{ PE_TEXT("CS_SWEUpdateHeightWet"), PE_TEXT("SWEUpdateHeightWet") }
	};

	PE_CONSTEXPR_STATIC const CHAR* GWaterSimulationParamBlock		= PE_TEXT("SWEParams");
	PE_CONSTEXPR_STATIC const CHAR* GWaterGroundCaptureParamBlock	= PE_TEXT("WaterGroundCaptureParams");
	// The surface draw publishes two blocks: the runtime values the body owns and the optical
	// values the material instance owns. Splitting them keeps the authoring entry points apart.
	PE_CONSTEXPR_STATIC const CHAR* GWaterRuntimeParamBlock			= PE_TEXT("WaterRuntimeParams");
	PE_CONSTEXPR_STATIC const CHAR* GWaterShaderParamBlock			= PE_TEXT("WaterShaderParams");
	// The SDF pass parameters, and the tiny per step block the JFA step binds.
	PE_CONSTEXPR_STATIC const CHAR* GWaterSDFParamBlock				= PE_TEXT("WaterSDFParams");
	PE_CONSTEXPR_STATIC const CHAR* GWaterSDFStepParamBlock			= PE_TEXT("SDFStepParams");
	// One slot per JFA step. A 1024 resolution needs ten halvings; the cap leaves room.
	PE_CONSTEXPR_STATIC UINT32		GWaterSDFStepMax				= 16u;
	// One record buffer holds every effective modifier; the tile mask decides which entries a
	// thread walks. The tile mask is two 32 bit words, so the capacity cannot exceed 64.
	PE_CONSTEXPR_STATIC UINT32		GWaterModifierMax				= EEngineSettings::ENGINE_WATER_MODIFIER_MAX;

	/*
	* Per body ground state. Owned by RWaterBody; the ground pass writes it and the simulation
	* pass reads it. It never travels through the frame data table.
	*/
	struct FWaterBodyGroundState
	{
		UINT32	Revision		= 0u;
		BOOL32	bValid			= FALSE;
		BOOL32	bCapturePending	= FALSE;
	};

	/*
	* Per body simulation state. A disabled body keeps its last bValid value, so the
	* surface freezes instead of disappearing.
	*/
	struct FWaterBodySimulationState
	{
		BOOL32	bValid = FALSE;
	};

	/*
	* Per body SDF lifetime. The body owns every flag and the feature only aggregates requests:
	* a dirty field is regenerated from the current ground and surface, and the material reads
	* the valid flag one frame after the first successful build.
	*/
	struct FWaterSDFState
	{
		BOOL32	bDirty		= FALSE;
		BOOL32	bPending	= FALSE;
		BOOL32	bValid		= FALSE;
	};

	/*
	* The authored state of one water body. AreaSize is the simulation domain extent.
	*/
	struct FWaterBodyDescription
	{
		UINT32						ResolutionX			= 256u;
		UINT32						ResolutionZ			= 256u;
		FLOAT						AreaLocationX		= -500.f;
		FLOAT						AreaLocationZ		= -500.f;
		FLOAT						AreaSizeX			= 1000.f;
		FLOAT						AreaSizeZ			= 1000.f;
		FLOAT						ReferenceY			= 0.f;
		// The initial water surface relative to ReferenceY. It is at most zero: the default
		// sits at the domain's bottom, which means no water until a modifier injects some.
		FLOAT						InitialSurfaceOffset = -2000.f;
		EWaterGroundType			GroundType			= EWaterGroundType::WATER_GROUND_CAPTURED;
		TSharedPtr<TArray<FLOAT>>	GroundRelativeDepths;
		UINT32						GroundRevision		= 0u;
		FLOAT						GroundCaptureHeight	= 500.f;
		FLOAT						GroundDepthMax		= 2000.f;
		BOOL32						bGroundCaptureRequested = FALSE;
		UINT32						SurfaceTessellation	= 256u;
		// TRUE stores the height/wetline texture as two 32 bit floats, FALSE as two half
		// floats. The wetline offset pushes stored heights into the thousands, where half
		// floats quantize to about one centimetre; 32 bit is the default for that reason.
		BOOL32						bHeightWetHighPrecision = TRUE;
		BOOL32						bEnable				= TRUE;
		BOOL32						bEnableWave			= FALSE;
		BOOL32						bResetSimulation	= FALSE;
		FLOAT						FixedTimeStep		= 1.f / 60.f;
		UINT32						MaxSubsteps			= 3u;
		FLOAT						TimeScale			= 1.f;
		FLOAT						WaterHeightScale	= 1.f;
		FLOAT						WaterMaxHeight		= 300.f;

		// Physics, foam, transport and wet values that more than one dispatch reads. The
		// component owns them and the body writes them into every pass that declares one.
		FLOAT						Gravity				= 981.f;
		FLOAT						VelocityClamp		= 1000.f;
		FLOAT						AccelerationClamp	= 1000.f;
		FLOAT						Friction			= 0.0005f;
		FLOAT						Damping				= 0.02f;
		FLOAT						OvershootingBlend	= 0.3f;
		FLOAT						OvershootingEdge	= 2.f;
		FLOAT						MinWater			= 0.000001f;
		FLOAT						FoamFadeSpeed		= 0.001f;
		FLOAT						FoamShallowDepth	= 400.f;
		FLOAT						FoamShallowGenerate	= 0.1f;
		FLOAT						FoamWaveGenerate	= 0.f;
		FLOAT						FoamAdvection		= 1.f;
		FLOAT						FluidTransportMax	= 500.f;
		FLOAT						EvaporationDepth	= 0.001f;
		FLOAT						FluxEnergy			= 1.f;
		FLOAT						WetDryingDelay		= 1.f;
		FLOAT						WetDryingSpeed		= 2.f;
		FLOAT						SurfaceSmoothing	= 0.001f;

		// Optional signed distance field for the shoreline foam and the surface cut mask.
		BOOL32						bSDFEnabled			= FALSE;
		BOOL32						bSDFBeachWaveEnabled = FALSE;
		UINT32						SDFResolutionX		= 256u;
		UINT32						SDFResolutionZ		= 256u;
		FLOAT						SDFThreshold		= 0.5f;
		FLOAT						SDFMaxDistance		= 500.f;
		// A one shot request from the detail panel; the body consumes it into its dirty state.
		BOOL32						bSDFRefreshRequested = FALSE;

		TSharedPtr<EShaderParameterSet>	SharedShaderParameters;
	};

	/*
	* One modifier source: its world centre, XZ footprint and the Y extent the manager
	* tests against a body's box.
	*/
	struct FWaterModifierDescription
	{
		EWaterModifierType		Type			= EWaterModifierType::WATER_MODIFIER_STANDARD;
		// Add with a zero volume is inert until the artist picks a mode and a target, which is
		// the only default that cannot silently drain or flood a footprint.
		EWaterModifierModeType	Mode			= EWaterModifierModeType::WATER_MODIFIER_MODE_ADD;
		Vector3					WorldLocation	= Vector3(0.f, 0.f, 0.f);
		Vector2					Size			= Vector2(1.f, 1.f);
		FLOAT					BoundHeight		= 2000.f;
		Vector2					Velocity		= Vector2(0.f, 0.f);
		// Add uses Volume, Adjust uses VolumeRate, and Set/Min/Max use TargetSurfaceY.
		FLOAT					Volume			= 0.f;
		FLOAT					VolumeRate		= 0.f;
		// The target surface in world Y, never a depth: a raised ground under the modifier
		// then takes volume away instead of moving the surface with it.
		FLOAT					TargetSurfaceY	= 0.f;
		FLOAT					Radius			= 0.5f;
		FLOAT					Hardness		= 1.f;
		FLOAT					Intensity		= 1.f;
		FLOAT					ForwardAngle	= 0.f;
		FLOAT					Radial			= 0.f;
		FLOAT					Suction			= 0.f;
		FLOAT					Duration		= -1.f;
		BOOL32					bEnable			= TRUE;
	};

	struct FWaterBodyBound
	{
		Vector3	Min			= Vector3(0.f, 0.f, 0.f);
		Vector3	Max			= Vector3(0.f, 0.f, 0.f);
		BOOL32	bValid		= FALSE;
	};

	struct FWaterModifierBound
	{
		Vector3	Min			= Vector3(0.f, 0.f, 0.f);
		Vector3	Max			= Vector3(0.f, 0.f, 0.f);
		BOOL32	bValid		= FALSE;
	};

	/*
	* The GPU record one modifier source produces. Every member is one 16 byte slot so the
	* JSON struct, the C++ struct and the HLSL decode agree by inspection. One buffer holds
	* the effective list; each tile's mask decides which indices a thread walks.
	*/
	struct FWaterModifier
	{
		// Type, bEnable, RemainingDuration, InitialDuration.
		Vector4	TypeAndTime;
		// CenterX, CenterZ, SizeX, SizeZ.
		Vector4	CenterAndSize;
		// VelocityX, VelocityZ, VolumeOrVolumeRate, TargetSurfaceY.
		Vector4	VelocityAndRate;
		// Radius, Hardness, Intensity, ForwardAngle.
		Vector4	Shape;
		// Radial, Suction, Mode, Reserved.
		Vector4	Swirl;
		// PixelMinX, PixelMinZ, PixelSizeX, PixelSizeZ.
		Vector4	Rect;
	};

	static_assert(sizeof(FWaterModifier) == 96u, PE_TEXT("FWaterModifier must match the six float4 slots in SWEWaterModifiers.json."));

	/*
	* One simulation tile that at least one modifier intersects. The mask has one bit per
	* modifier slot, so the shader walks only the modifiers that can reach this tile. A
	* dispatch launches one thread group per entry and the group index selects the entry.
	*/
	struct FWaterModifierTile
	{
		UINT32	TileX		= 0u;
		UINT32	TileZ		= 0u;
		UINT32	MaskLow		= 0u;
		UINT32	MaskHigh	= 0u;
	};

	static_assert(sizeof(FWaterModifierTile) == 16u, PE_TEXT("FWaterModifierTile must match the four uint slots in SWEWaterModifiers.json."));
	// The tile mask is two 32 bit words, so the capacity cannot grow past 64 without widening it.
	static_assert(GWaterModifierMax <= 64u, PE_TEXT("GWaterModifierMax must fit the two word tile mask."));

}	// namespace PigeonEngine
