#ifndef WATER_SDF_STEP_HLSL
#define WATER_SDF_STEP_HLSL

// One jump flooding step: every texel keeps the nearest seed found in its 3x3 neighbourhood
// at the current step distance. The CPU halves StepSize until one, and records one dispatch
// per step with its own tiny constant buffer.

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
	float2 BestSeed = Center.xy;
	float BestDistance = ((BestSeed.x >= 0.0f) ? dot(float2(Coord) - BestSeed, float2(Coord) - BestSeed) : 1e20f);

	const int Step = (int)StepSize;
	for (int OffsetZ = -1; OffsetZ <= 1; OffsetZ++)
	{
		for (int OffsetX = -1; OffsetX <= 1; OffsetX++)
		{
			const int2 Neighbour = Coord + int2(OffsetX, OffsetZ) * Step;
			if ((Neighbour.x < 0) || (Neighbour.y < 0) || (Neighbour.x >= Resolution.x) || (Neighbour.y >= Resolution.y))
			{
				continue;
			}
			const float2 NeighbourSeed = PE_LOAD_TEX2D(SDFStepTex, int3(Neighbour, 0)).xy;
			if (NeighbourSeed.x < 0.0f)
			{
				continue;
			}
			const float Distance = dot(float2(Coord) - NeighbourSeed, float2(Coord) - NeighbourSeed);
			if (Distance < BestDistance)
			{
				BestDistance = Distance;
				BestSeed = NeighbourSeed;
			}
		}
	}

	OutSDFStep[Coord] = float4(BestSeed, Center.z, 0.0f);
}

#endif	//WATER_SDF_STEP_HLSL
