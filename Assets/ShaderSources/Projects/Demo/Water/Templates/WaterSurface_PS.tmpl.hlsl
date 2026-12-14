#ifndef WATER_SURFACE_PS_TMPL_HLSL
#define WATER_SURFACE_PS_TMPL_HLSL

// Translucent water surface: the forward DefaultLit path with the water body's
// simulation declarations. The material supplies the colour and its own opacity.

#include "Public/Lighting/ShaderDirectLighting.hlsl"
#include "Public/Lighting/ShaderIndirectLighting.hlsl"

{SYSTEM_MACROS}
{WATER_RUNTIME}
{WATER_SHADER}
{VF_VARYING_STRUCT}
{DRAW_PARAMS}
{VF_VERTEX_FACTORY}
{PROGRAMMABLE}
{LIGHTING}
// The atlas and the slot table the local light shadow term samples, next to the light lists
// that address them.
{SHADOWS}

void PSMain(in VFVarying InVarying,
	in uint InPrimitiveID : SV_PrimitiveID,
	in bool InIsFrontFace : SV_IsFrontFace,
	out float4 OutSceneColor : SV_Target0)
{
	MaterialPixelInput MatInput = BuildMaterialPixelInput(InVarying, ViewPosition.xyz, InPrimitiveID, InIsFrontFace);

	SurfaceData Surface;
	ShadingResult Result;
	EvaluateSurface(MatInput, Surface, Result);

	float3 Color = Result.Diffuse + Result.Specular + Surface.EmissiveColor;
	OutSceneColor = float4(Color, Surface.Opacity);
}

#endif	//WATER_SURFACE_PS_TMPL_HLSL
