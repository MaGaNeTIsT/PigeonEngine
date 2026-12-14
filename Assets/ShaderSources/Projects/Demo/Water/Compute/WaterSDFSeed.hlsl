#ifndef WATER_SDF_SEED_HLSL
#define WATER_SDF_SEED_HLSL

// Classifies every SDF texel as water (inside) or ground (outside) and marks the boundary
// texels with their own coordinate. The JFA steps then propagate the nearest seed.
// The water surface is water when its column is deeper than SDFThreshold.

#include "Public/System/ShaderBindless.hlsl"

bool SDFIsInside(in float2 InUV)
{
	const float GroundValue = PE_SAMPLE_TEX2D_LEVEL(GroundTex, SamplerLinearClamp, InUV, 0).r;
	const float SurfaceValue = PE_SAMPLE_TEX2D_LEVEL(SDFWaterHeightWetTex, SamplerLinearClamp, InUV, 0).r;
	const float GroundY = (ReferenceY) - GroundValue;
	const float SurfaceY = SurfaceValue + (OutlineStateWetHeightOffset);
	return ((SurfaceY - GroundY) > (SDFThreshold));
}

[numthreads(SHADER_THREAD_GROUP_X, SHADER_THREAD_GROUP_Y, 1)]
void CSMain(uint3 InDispatchThreadID : SV_DispatchThreadID)
{
	const int2 Resolution = int2((int)SDFResolutionX, (int)SDFResolutionZ);
	const int2 Coord = int2((int)InDispatchThreadID.x, (int)InDispatchThreadID.y);
	if (any(Coord >= Resolution))
	{
		return;
	}

	const float2 InverseResolution = float2((SDFInverseResolutionX), (SDFInverseResolutionZ));
	const float2 Texcoord = ((float2)Coord + 0.5f) * InverseResolution;
	const bool bInside = SDFIsInside(Texcoord);

	// A texel is a seed when one of its four neighbours has the opposite classification. The
	// clamped coordinates make the border compare against itself, which keeps the domain edge
	// out of the boundary set.
	const int2 MaxCoord = max(Resolution - int2(1, 1), int2(0, 0));
	bool bBoundary = false;
	int2 Neighbour = clamp(Coord + int2(1, 0), int2(0, 0), MaxCoord);
	bBoundary = (bBoundary || (SDFIsInside((float2(Neighbour) + 0.5f) * InverseResolution) != bInside));
	Neighbour = clamp(Coord + int2(-1, 0), int2(0, 0), MaxCoord);
	bBoundary = (bBoundary || (SDFIsInside((float2(Neighbour) + 0.5f) * InverseResolution) != bInside));
	Neighbour = clamp(Coord + int2(0, 1), int2(0, 0), MaxCoord);
	bBoundary = (bBoundary || (SDFIsInside((float2(Neighbour) + 0.5f) * InverseResolution) != bInside));
	Neighbour = clamp(Coord + int2(0, -1), int2(0, 0), MaxCoord);
	bBoundary = (bBoundary || (SDFIsInside((float2(Neighbour) + 0.5f) * InverseResolution) != bInside));

	const float2 Seed = (bBoundary == true) ? float2(Coord) : float2(-1.0f, -1.0f);
	OutSDFSeed[Coord] = float4(Seed, (bInside == true) ? 1.0f : 0.0f, 0.0f);
}

#endif	//WATER_SDF_SEED_HLSL
