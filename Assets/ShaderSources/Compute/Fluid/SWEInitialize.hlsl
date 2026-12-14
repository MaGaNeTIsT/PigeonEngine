#ifndef SWE_INITIALIZE_HLSL
#define SWE_INITIALIZE_HLSL

// ---------------------------------------------------------------------------
// Shallow water equation, initialize.
//
// Fills the packed state and the height/wet state from the ground and the
// initial depth. It runs once when the simulation resources are created and
// again on a reset or a resolution change.
//
// The engine world is left handed with X right, Z forward and Y up. The
// simulation plane is world XZ and the height axis is world Y:
//
//   OutState.xy  plane velocity, world X and world Z; initialized to zero
//   OutState.z   water volume/depth along world Y
//   OutState.w   foam; initialized to zero
//   OutHeightWet.r  surface height in world Y, relative to the domain bottom
//   OutHeightWet.g  wetline height in world Y, relative to the domain bottom
//
// GroundTex stores referenceY - groundWorldY, so the ground's world Y is
// CaptureY - GroundValue.
// ---------------------------------------------------------------------------

#include "Public/System/ShaderBindless.hlsl"

[numthreads(SHADER_THREAD_GROUP_X, SHADER_THREAD_GROUP_Y, 1)]
void CSMain(uint3 InDispatchThreadID : SV_DispatchThreadID)
{
	int2 Coord = int2( InDispatchThreadID.xy );
	int2 Resolution = int2( (int)(ResolutionX), (int)(ResolutionZ) );
	if (any( Coord >= Resolution ))
	{
		return;
	}

	float2 Texcoord = (float2( Coord ) + 0.5f) * float2( (InverseResolutionX), (InverseResolutionZ) );
	float GroundValue = PE_SAMPLE_TEX2D_LEVEL( GroundTex, SamplerLinearClamp, Texcoord, 0 ).r;
	float GroundY = (CaptureY) - GroundValue;

	// At rest the body has one surface height: ReferenceY plus InitialSurfaceOffset. The ground
	// takes its depth away from that plane, so a submerged bump is shallower rather than higher.
	// Filling a uniform depth instead would raise the surface over every bump, and the surface
	// step it leaves drives the momentum term.
	const float InitialSurfaceY = (CaptureY) + (InitialSurfaceOffset);
	const float Volume = max( 0.f, InitialSurfaceY - GroundY );
	const float SurfaceY = GroundY + Volume;
	// A dry cell's wetline sits on the ground, not at the surface plane.
	const float WetLineY = ((Volume > 0.f) ? SurfaceY : GroundY);
	OutState[ Coord ] = float4( 0.f, 0.f, Volume, 0.f );
	// The height texture stores both channels relative to the domain's bottom, which keeps the
	// values bounded when the body sits far from the world origin.
	OutHeightWet[ Coord ] = float2( SurfaceY - (OutlineStateWetHeightOffset)
		, WetLineY - (OutlineStateWetHeightOffset) );
}

#endif	//SWE_INITIALIZE_HLSL
