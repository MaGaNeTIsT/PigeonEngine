#ifndef WATER_GROUND_CAPTURE_HLSL
#define WATER_GROUND_CAPTURE_HLSL

// Converts the top-down capture depth into the body's ground texture. The projection
// inverse comes from the body's Prepare; the result is stored in the simulation UV frame.

#include "Public/System/ShaderBindless.hlsl"

[numthreads(SHADER_THREAD_GROUP_X, SHADER_THREAD_GROUP_Y, 1)]
void CSMain(uint3 InDispatchThreadID : SV_DispatchThreadID)
{
	if ((InDispatchThreadID.x >= (uint)ResolutionX) || (InDispatchThreadID.y >= (uint)ResolutionZ))
	{
		return;
	}

	const float2 UV = ((float2)InDispatchThreadID.xy + 0.5f) / float2(ResolutionX, ResolutionZ);
	const float DeviceZ = PE_LOAD_TEX2D(CaptureDepth, int3((int2)InDispatchThreadID.xy, 0)).r;
	float4 Clip = float4(UV * 2.0f - 1.0f, DeviceZ, 1.0f);
	Clip.y = -Clip.y;
	float4 ViewPosition = mul(CaptureProjectionInv, Clip);
	ViewPosition /= max(abs(ViewPosition.w), 1e-6f) * sign(ViewPosition.w + 1e-9f);

	const float GroundY = CaptureCameraY - ViewPosition.z;
	// A pixel the capture never covered sits on the far plane. Reading it as the deepest ground
	// would drop the water to GroundDepthMax while the scene is still loading.
	const float Relative = (DeviceZ >= 1.0f) ? 0.0f : clamp(ReferenceY - GroundY, 0.0f, GroundDepthMax);
	// The capture view's local up is world +Z, so its top row is the domain's maximum Z.
	// The simulation and the surface use v = (worldZ - areaLocationZ) / areaSizeZ, so the
	// rows are stored reversed to keep the ground image in the simulation's UV frame.
	const int2 GroundTexel = int2((int)InDispatchThreadID.x, (int)ResolutionZ - 1 - (int)InDispatchThreadID.y);
	GroundOut[GroundTexel] = Relative;
}

#endif	//WATER_GROUND_CAPTURE_HLSL
