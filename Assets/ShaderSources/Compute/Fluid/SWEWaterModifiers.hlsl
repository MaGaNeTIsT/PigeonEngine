#ifndef SWE_WATER_MODIFIERS_HLSL
#define SWE_WATER_MODIFIERS_HLSL

// Applies every modifier source the manager associated with this body in one dispatch.
// The CPU encodes the structured buffer in Prepare.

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

[numthreads(SHADER_THREAD_GROUP_X, SHADER_THREAD_GROUP_Y, 1)]
void CSMain(uint3 InDispatchThreadID : SV_DispatchThreadID)
{
	const int2 Resolution = int2((int)ResolutionX, (int)ResolutionZ);
	const int2 Coord = int2((int)InDispatchThreadID.x, (int)InDispatchThreadID.y);
	if (any(Coord >= Resolution))
	{
		return;
	}

	float2 Location; float2 Scale; float2 InvScale; float ReferenceY; float2 TexelSize; float2 ResolutionF;
	FluxSimulationUV(Location, Scale, InvScale, ReferenceY, TexelSize, ResolutionF);
	const float2 Texcoord0 = ((float2)Coord + 0.5f) / ResolutionF;

	float4 State = PE_LOAD_TEX2D(VelocityHeightFoamTex, int3(Coord, 0));
	for (uint Index = 0u; Index < ModifierCount; Index++)
	{
		const float4 TypeAndTime = Modifiers[Index].TypeAndTime;
		if (TypeAndTime.y <= 0.5f)
		{
			continue;
		}
		const uint Type = (uint)TypeAndTime.x;
		const float2 Center = Modifiers[Index].CenterAndSize.xy;
		const float2 Size = max(Modifiers[Index].CenterAndSize.zw, float2(1e-4f, 1e-4f));
		const float ForwardAngle = Modifiers[Index].Shape.w;
		const float2 Forward = float2(cos(ForwardAngle), sin(ForwardAngle));
		const float2 Texcoord1 = FluxModifierTransform(Texcoord0, Center, Size, Forward, Location, Scale);
		const float Weight = FluxModifierShape(Texcoord1, Modifiers[Index].Shape.x, Modifiers[Index].Shape.y);
		if (Weight <= 0.0f)
		{
			continue;
		}
		const float2 RadialOffset = Texcoord1 - 0.5f;
		const float2 RadialDirection = normalize(RadialOffset + float2(1e-5f, 1e-5f));
		const float2 Velocity = Modifiers[Index].VelocityAndRate.xy;
		const float VolumeRate = Modifiers[Index].VelocityAndRate.z;
		const float TargetHeight = Modifiers[Index].VelocityAndRate.w;

		if (Type == 0u)
		{
			// Inlet: refill toward the target depth at the volume rate and push outward. The
			// rate is depth per second, so a large rate still fills a tall column in one step.
			State.z = min(State.z + (VolumeRate * SimulationDeltaTime * Weight), max(State.z, TargetHeight));
			State.xy += RadialDirection * Velocity * Weight;
		}
		else if (Type == 1u)
		{
			// Outlet: drain the column and pull inward.
			State.z = max(State.z - (VolumeRate * SimulationDeltaTime * Weight), 0.0f);
			State.xy -= RadialDirection * Velocity * Weight;
		}
		else if (Type == 2u)
		{
			// Whirlpool: tangential swirl plus radial suction.
			const float2 Tangent = float2(-RadialDirection.y, RadialDirection.x);
			State.xy += (Tangent * Modifiers[Index].Shape.z + (-RadialDirection) * Modifiers[Index].Swirl.y) * Weight;
		}
		else
		{
			// Impulse: a finite source whose strength decays with its remaining lifetime. A
			// permanent source (negative duration) carries no decay window, so it stays full.
			const float Decay = (TypeAndTime.w < 0.0f) ? 1.0f : saturate(TypeAndTime.z / max(TypeAndTime.w, 1e-4f));
			State.z += VolumeRate * SimulationDeltaTime * Decay * Weight;
			State.xy += Velocity * Decay * Weight;
		}
	}

	State.z = max(State.z, 0.0f);
	State.xy = clamp(State.xy, -VelocityClamp, VelocityClamp);
	OutVelocityHeightFoamTex[Coord] = State;
}

#endif	//SWE_WATER_MODIFIERS_HLSL
