#ifndef DEPTH_LINEAR_PS_TMPL_HLSL
#define DEPTH_LINEAR_PS_TMPL_HLSL

// ---------------------------------------------------------------------------
// Linear view depth, pixel stage.
//
// One full screen pass turns the view's device depth into the distance along the view axis.
// A consumer of a captured depth image needs that number rather than device z: a thickness
// or a ground height is a view space Z, and comparing two device depths only works inside
// one projection.
//
// The reconstruction uses the inverse projection instead of the NearFarParams pair: the
// orthographic projection does not fill that pair, and an orthographic top down capture is
// exactly the case this pass exists for.
//
// The value is view space z, positive along the view direction. A perspective view measures
// it from the eye; an orthographic view measures it from its near plane.
// ---------------------------------------------------------------------------

#include "Public/System/ShaderBindless.hlsl"

{SYSTEM_MACROS}
{VF_VARYING_STRUCT}

void PSMain(in VFVarying InVarying, out float OutDepth : SV_Target0)
{
	// The target is the view's size, so the pixel this pass covers is the depth texel it reads.
	const uint2 ViewTexel = uint2(InVarying.UV0 * ScreenSize);
	const float DeviceZ = PE_LOAD_TEX2D(DepthTexture, uint3(ViewTexel, 0u)).r;

	float4 ClipPosition = float4(InVarying.UV0 * 2.0 - 1.0, DeviceZ, 1.0);
	ClipPosition.y = -ClipPosition.y;
	float4 ViewPosition = mul(ProjectionInvMatrix, ClipPosition);
	ViewPosition /= max(abs(ViewPosition.w), 1e-6) * sign(ViewPosition.w + 1e-9);

	OutDepth = ViewPosition.z;
}

#endif	//DEPTH_LINEAR_PS_TMPL_HLSL
