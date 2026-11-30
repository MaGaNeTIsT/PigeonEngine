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
		WATER_MODIFIER_INLET		= 0,
		WATER_MODIFIER_OUTLET		= 1,
		WATER_MODIFIER_WHIRLPOOL	= 2,
		WATER_MODIFIER_IMPULSE		= 3
	};

	// One program per simulation step kind. The body owns the set; the pass only drives it.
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

	PE_CONSTEXPR_STATIC const CHAR* WATER_SIMULATION_PARAM_BLOCK	= PE_TEXT("SWEParams");
	PE_CONSTEXPR_STATIC const CHAR* WATER_GROUND_CAPTURE_PARAM_BLOCK = PE_TEXT("WaterGroundCaptureParams");
	PE_CONSTEXPR_STATIC const CHAR* WATER_SURFACE_PARAM_BLOCK		= PE_TEXT("WaterSurfaceParams");
	// One structured buffer slot per source; the shader loop uses this bound.
	PE_CONSTEXPR_STATIC UINT32		WATER_MODIFIER_MAX				= 32u;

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
		FLOAT						InitialDepth		= 10.f;
		EWaterGroundType			GroundType			= EWaterGroundType::WATER_GROUND_CAPTURED;
		TSharedPtr<TArray<FLOAT>>	GroundRelativeDepths;
		UINT32						GroundRevision		= 0u;
		FLOAT						GroundCaptureHeight	= 500.f;
		FLOAT						GroundDepthMax		= 2000.f;
		BOOL32						bGroundCaptureRequested = FALSE;
		UINT32						SurfaceTessellation	= 256u;
		BOOL32						bEnable				= TRUE;
		BOOL32						bEnableWave			= FALSE;
		BOOL32						bResetSimulation	= FALSE;
		FLOAT						FixedTimeStep		= 1.f / 60.f;
		UINT32						MaxSubsteps			= 3u;
		FLOAT						TimeScale			= 1.f;
		FLOAT						WaterHeightScale	= 1.f;
		FLOAT						WaterMaxHeight		= 300.f;
		TSharedPtr<EShaderParameterSet>	SharedShaderParameters;
	};

	/*
	* One modifier source: its world centre, XZ footprint and the Y extent the manager
	* tests against a body's box.
	*/
	struct FWaterModifierDescription
	{
		EWaterModifierType		Type			= EWaterModifierType::WATER_MODIFIER_INLET;
		Vector3					WorldLocation	= Vector3(0.f, 0.f, 0.f);
		Vector2					Size			= Vector2(1.f, 1.f);
		FLOAT					BoundHeight		= 2000.f;
		Vector2					Velocity		= Vector2(0.f, 0.f);
		FLOAT					VolumeRate		= 0.f;
		FLOAT					TargetHeight	= 0.f;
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
	* The GPU record one body uploads for its effective modifier list. Every member is one 16
	* byte slot so the JSON struct, the C++ struct and the HLSL decode agree by inspection.
	*/
	struct FWaterModifier
	{
		// Type, bEnable, RemainingDuration, InitialDuration.
		Vector4	TypeAndTime;
		// CenterX, CenterZ, SizeX, SizeZ.
		Vector4	CenterAndSize;
		// VelocityX, VelocityZ, VolumeRate, TargetHeight.
		Vector4	VelocityAndRate;
		// Radius, Hardness, Intensity, ForwardAngle.
		Vector4	Shape;
		// Radial, Suction, Reserved, Reserved.
		Vector4	Swirl;
	};

	static_assert(sizeof(FWaterModifier) == 80u, PE_TEXT("FWaterModifier must match the five float4 slots in C_SWEWaterModifiers.json."));

}	// namespace PigeonEngine
