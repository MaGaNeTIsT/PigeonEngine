#ifndef SWE_WATER_MODIFIERS_HLSL
#define SWE_WATER_MODIFIERS_HLSL

// Applies the modifier sources that reach each simulation tile. The CPU builds one record per
// 8x8 block that at least one modifier intersects, so a group walks only the modifiers assigned
// to its tile. One dispatch covers every entry and the group index selects it, which keeps the
// pass free of per dispatch constants.

#include "Public/Fluid/ShallowWaterEquationCommon.hlsl"
#include "Public/Fluid/ShallowWaterEquationModifier.hlsl"

// The footprint: a rounded square of the given radius, its edge softened by the
// hardness. InRadius is a fraction of the half extent, InHardness the reciprocal
// width of the falloff.
float FluxModifierShape(in float2 InTexcoord, in float InRadius, in float InHardness)
{
	float2 UV = abs(InTexcoord * 2.0f - 1.0f) - (1.0f - InRadius);
	const float Distance = InRadius - (distance(0.0f, max(0.0f, UV)) + min(0.0f, max(UV.x, UV.y)));
	return saturate(Distance * InHardness);
}

// The depth a target surface asks for on this ground. The target is a world Y, so raised
// ground takes volume away instead of lifting the water with it.
float FluxModifierTargetVolume(in float InTargetSurfaceY, in float InGroundY)
{
	return max(0.0f, InTargetSurfaceY - InGroundY);
}

[numthreads(SHADER_THREAD_GROUP_X, SHADER_THREAD_GROUP_Y, 1)]
void CSMain(uint3 InDispatchThreadID : SV_DispatchThreadID
	, uint3 InGroupID : SV_GroupID
	, uint3 InGroupThreadID : SV_GroupThreadID)
{
	const int2 Resolution = int2((int)ResolutionX, (int)ResolutionZ);
	// The groups are one flat list per dispatch; the dispatch splits it over Y because a
	// dimension tops out at 65535 groups.
	const uint TileIndex = InGroupID.y * 65535u + InGroupID.x;
	if (TileIndex >= ModifierTileCount)
	{
		return;
	}
	const uint TileX = ModifierTiles[TileIndex].TileX;
	const uint TileZ = ModifierTiles[TileIndex].TileZ;
	const int2 Coord = int2(TileX * (uint)(SHADER_THREAD_GROUP_X) + InGroupThreadID.x
		, TileZ * (uint)(SHADER_THREAD_GROUP_Y) + InGroupThreadID.y);
	if (any(Coord >= Resolution))
	{
		return;
	}

	float2 Location; float2 Scale; float2 InvScale; float ReferenceY; float2 TexelSize; float2 ResolutionF;
	FluxSimulationUV(Location, Scale, InvScale, ReferenceY, TexelSize, ResolutionF);
	const float2 Texcoord = ((float2)Coord + 0.5f) / ResolutionF;
	float4 State = PE_LOAD_TEX2D(VelocityHeightFoamTex, int3(Coord, 0));

	// The mask names exactly the modifiers whose pixel rect reaches this tile, in the same
	// order the effective list was built. Applying them in index order keeps the composition
	// identical to a full loop over the list.
	for (uint WordIndex = 0u; WordIndex < 2u; WordIndex++)
	{
		uint Mask = (WordIndex == 0u) ? ModifierTiles[TileIndex].MaskLow : ModifierTiles[TileIndex].MaskHigh;
		while (Mask != 0u)
		{
			const uint BitIndex = firstbitlow(Mask);
			Mask &= Mask - 1u;
			const uint ModifierIndex = WordIndex * 32u + BitIndex;
			const float4 TypeAndTime = Modifiers[ModifierIndex].TypeAndTime;
			if (TypeAndTime.y <= 0.5f)
			{
				continue;
			}
			const uint Type = (uint)(TypeAndTime.x);
			const float2 Center = Modifiers[ModifierIndex].CenterAndSize.xy;
			const float2 Size = max(Modifiers[ModifierIndex].CenterAndSize.zw, float2(1e-4f, 1e-4f));
			const float ForwardAngle = Modifiers[ModifierIndex].Shape.w;
			const float2 Forward = float2(cos(ForwardAngle), sin(ForwardAngle));
			const float2 LocalTexcoord = FluxModifierLocalUV(Texcoord, Center, Size, Forward, Location, Scale);
			const float ShapeWeight = FluxModifierShape(LocalTexcoord, Modifiers[ModifierIndex].Shape.x, Modifiers[ModifierIndex].Shape.y);
			const float Weight = saturate(ShapeWeight * Modifiers[ModifierIndex].Shape.z);
			if (Weight <= 0.0f)
			{
				continue;
			}

			if (Type == 2u)
			{
				// Whirlpool: a ring vortex plus a radial pump. Volume is untouched.
				// The tangential speed follows the legacy profile: zero at the core and at the
				// rim, peaking at half the radius. The pump only acts inside that peak, so its
				// footprint stays within the swirl. A constant magnitude over the whole
				// footprint drained it into a flat hole with no visible rotation.
				const float2 CenterTexcoord = (Center - Location) / Scale;
				const float2 WorldOffset = (Texcoord - CenterTexcoord) * Scale;
				const float WorldRadius = max(0.5f * min(Size.x, Size.y), 1e-3f);
				const float Distance = length(WorldOffset);
				const float NormalizedDistance = saturate(Distance / WorldRadius);
				const float SwirlFalloff = 1.0f - NormalizedDistance;
				const float2 RadialDirection = WorldOffset / max(Distance, 1e-4f);
				const float2 Tangent = float2(-RadialDirection.y, RadialDirection.x);
				// The 4 restores the authored speed at the peak, half the radius out.
				const float SwirlSpeed = NormalizedDistance * SwirlFalloff * 4.0f * Modifiers[ModifierIndex].Swirl.x;
				// The pump only reaches the inner quarter of the footprint, so the hole stays
				// small while the swirl ring outside it has room to read.
				const float SuctionFalloff = saturate(1.0f - NormalizedDistance * 4.0f);
				const float SuctionSpeed = SuctionFalloff * Modifiers[ModifierIndex].Swirl.y;
				State.xy = lerp(State.xy, Tangent * SwirlSpeed + (-RadialDirection) * SuctionSpeed, Weight);
				continue;
			}

			const float2 Velocity = Modifiers[ModifierIndex].VelocityAndRate.xy;
			const float VolumeOrRate = Modifiers[ModifierIndex].VelocityAndRate.z;
			const float TargetSurfaceY = Modifiers[ModifierIndex].VelocityAndRate.w;
			const uint ModeIndex = (uint)(Modifiers[ModifierIndex].Swirl.z + 0.5f);
			const float GroundValue = PE_SAMPLE_TEX2D_LEVEL(GroundTex, SamplerLinearClamp, Texcoord, 0).r;
			const float GroundY = (ReferenceY) - GroundValue;
			const float SurfaceY = GroundY + State.z;

			// Every standard mode drives the plane velocity toward the authored one; the
			// volume math is what the mode selects.
			State.xy = lerp(State.xy, Velocity, Weight);
			if (ModeIndex == 0u)
			{
				// Add: raw volume, no step scaling.
				State.z += VolumeOrRate * Weight;
			}
			else if (ModeIndex == 1u)
			{
				State.z = lerp(State.z, FluxModifierTargetVolume(TargetSurfaceY, GroundY), Weight);
			}
			else if (ModeIndex == 2u)
			{
				// Adjust: a volume per second.
				State.z += VolumeOrRate * Weight * (SimulationDeltaTime);
			}
			else if (ModeIndex == 3u)
			{
				const float TargetSurface = min(TargetSurfaceY, SurfaceY);
				State.z = lerp(State.z, FluxModifierTargetVolume(TargetSurface, GroundY), Weight);
			}
			else
			{
				const float TargetSurface = max(TargetSurfaceY, SurfaceY);
				State.z = lerp(State.z, FluxModifierTargetVolume(TargetSurface, GroundY), Weight);
			}
		}
	}

	State.z = max(State.z, 0.0f);
	State.xy = clamp(State.xy, -VelocityClamp, VelocityClamp);
	OutVelocityHeightFoamTex[Coord] = State;
}

#endif	//SWE_WATER_MODIFIERS_HLSL
