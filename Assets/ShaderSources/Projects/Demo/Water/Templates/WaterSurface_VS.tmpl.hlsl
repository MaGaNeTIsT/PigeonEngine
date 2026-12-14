#ifndef WATER_SURFACE_VS_TMPL_HLSL
#define WATER_SURFACE_VS_TMPL_HLSL

// Water surface vertex stage: the translucent shape plus the water body declarations.
// CalcMaterialVertex displaces the grid along world Y from the simulation height.

{SYSTEM_MACROS}
{WATER_RUNTIME}
{WATER_SHADER}
{VF_VARYING_STRUCT}
{DRAW_PARAMS}
{VF_VERTEX_FACTORY}
{PROGRAMMABLE}

void VSMain(in VFAttributes InAttributes,
	in uint InVertexID : SV_VertexID,
	in uint InInstanceID : SV_InstanceID,
	out VFVarying OutVarying)
{
	VFContext Context;
	Context.VertexID = InVertexID;
	Context.InstanceID = InInstanceID;
	Context.PrimitiveID = 0;

	{VF_VS_BODY}
}

#endif	//WATER_SURFACE_VS_TMPL_HLSL
