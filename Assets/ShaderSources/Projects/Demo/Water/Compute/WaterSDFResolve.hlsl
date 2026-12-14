#ifndef WATER_SDF_RESOLVE_HLSL
#define WATER_SDF_RESOLVE_HLSL

// Turns the final JFA seed into a signed distance in centimetres. Water is positive and
// outside the water is negative; a texel with no seed reports the maximum distance.

#include "Public/System/ShaderBindless.hlsl"

[numthreads(SHADER_THREAD_GROUP_X, SHADER_THREAD_GROUP_Y, 1)]
void CSMain(uint3 InDispatchThreadID : SV_DispatchThreadID)
{
	const int2 Resolution = int2((int)SDFResolutionX, (int)SDFResolutionZ);
	const int2 Coord = int2((int)InDispatchThreadID.x, (int)InDispatchThreadID.y);
	if (any(Coord >= Resolution))
	{
		return;
	}

	const float4 Center = PE_LOAD_TEX2D(SDFStepTex, int3(Coord, 0));
	const float2 Seed = Center.xy;
	// A region with no boundary has no seed; report the far end of the range instead of a
	// bogus zero that would read as a shoreline everywhere.
	const float DistancePixels = ((Seed.x >= 0.0f)
		? length(float2(Coord) - Seed)
		: ((SDFMaxDistance) / max((SDFCellSize), 1e-4f)));
	const float SignedDistance = ((Center.z > 0.5f) ? DistancePixels : -DistancePixels) * (SDFCellSize);
	OutSDFTexture[Coord] = clamp(SignedDistance, -(SDFMaxDistance), (SDFMaxDistance));
}

#endif	//WATER_SDF_RESOLVE_HLSL
