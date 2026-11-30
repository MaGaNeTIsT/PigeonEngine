#ifndef M_WATER_HLSL
#define M_WATER_HLSL

// Shallow-water surface material. The vertex stage displaces the grid from the height
// field; the pixel stage builds absorption, foam and refraction on the DefaultLit domain.
// Artist values are exposed in C_WaterBody.json and edited on the material instance.

#include "Public/System/ShaderBindless.hlsl"

#if SHADER_STAGE_VERTEX
void CalcMaterialVertex(in MaterialVertexInput InInput, out float3 OutWorldPositionOffset, inout VFVarying InOutVarying)
{
	const float2 SimulationUV = (InInput.WorldPosition.xz - WaterAreaLoc) / max(WaterAreaSize, float2(1e-4f, 1e-4f));
	// A vertex shader has no screen space derivatives, so the sample needs an explicit level.
	const float2 HeightWet = PE_SAMPLE_TEX2D_LEVEL(WaterHeightWetTex, SamplerLinearClamp, SimulationUV, 0).rg;
	const float SurfaceOffset = (HeightWet.r - WaterReferenceY) * WaterHeightScale * saturate(HeightWet.g) * saturate(WaterEnable);
	OutWorldPositionOffset = float3(0.0f, SurfaceOffset, 0.0f);
}
#endif	//SHADER_STAGE_VERTEX

#if SHADER_STAGE_PIXEL
float WaterFresnelSchlick(in float InF0, in float InNdotV)
{
	return InF0 + (1.0f - InF0) * pow(saturate(1.0f - InNdotV), 5.0f);
}

float WaterLinearSceneDepth(in float2 InUV)
{
	// The engine's DepthLinear producer already wrote the distance along the view axis.
	return PE_SAMPLE_TEX2D(DepthLinearTex, SamplerPointClamp, InUV).r;
}

void CalcMaterialSurface(in MaterialPixelInput InInput, out MaterialSurface OutSurface)
{
	InitMaterialSurface(OutSurface);

	const float2 SimulationUV = (InInput.WorldPosition.xz - WaterAreaLoc) / max(WaterAreaSize, float2(1e-4f, 1e-4f));
	const float4 State = PE_SAMPLE_TEX2D(WaterStateTex, SamplerLinearClamp, SimulationUV);
	const float2 HeightWet = PE_SAMPLE_TEX2D(WaterHeightWetTex, SamplerLinearClamp, SimulationUV).rg;
	const float Ground = PE_SAMPLE_TEX2D(WaterGroundTex, SamplerLinearClamp, SimulationUV).r;

	const float SurfaceY = HeightWet.r;
	const float WaterDepth = max(SurfaceY - (WaterReferenceY - Ground), 0.0f);
	clip(HeightWet.g - WaterMinWetness);
	clip(WaterDepth - WaterMinDepth);

	// Height field gradient. The taps are one simulation texel apart and the area
	// converts that step back into world units.
	const float2 Texel = max(WaterTexelSize, float2(1e-6f, 1e-6f));
	const float HeightLeft = PE_SAMPLE_TEX2D(WaterHeightWetTex, SamplerLinearClamp, SimulationUV - float2(Texel.x, 0.0f)).r;
	const float HeightRight = PE_SAMPLE_TEX2D(WaterHeightWetTex, SamplerLinearClamp, SimulationUV + float2(Texel.x, 0.0f)).r;
	const float HeightDown = PE_SAMPLE_TEX2D(WaterHeightWetTex, SamplerLinearClamp, SimulationUV - float2(0.0f, Texel.y)).r;
	const float HeightUp = PE_SAMPLE_TEX2D(WaterHeightWetTex, SamplerLinearClamp, SimulationUV + float2(0.0f, Texel.y)).r;
	const float HeightGradientX = (HeightRight - HeightLeft) / max(2.0f * WaterAreaSize.x * Texel.x, 1e-4f);
	const float HeightGradientZ = (HeightUp - HeightDown) / max(2.0f * WaterAreaSize.y * Texel.y, 1e-4f);

	// Detail waves: three phases of the same normal map, advected by the flow and
	// faded with distance. The weights sum to one.
	const float2 WaveUV = InInput.WorldPosition.xz * WaterDetailWaveScale + State.xy * WaterTime * WaterDetailWaveScale;
	float2 DetailNormal = float2(0.0f, 0.0f);
	const float Phase = frac(WaterTime * WaterDetailWaveSpeed);
	for (uint PhaseIndex = 0u; PhaseIndex < 3u; PhaseIndex++)
	{
		const float Weight = (1.0f - cos(6.2831853f * (Phase + (float)PhaseIndex / 3.0f))) / 3.0f;
		// Offset each phase so the same tile does not line up with the previous one.
		const float2 Offset = float2(0.37f, 0.61f) * (float)PhaseIndex;
		const float3 Sample = PE_SAMPLE_TEX2D(WaterDetailNormalTex, SamplerLinearWrap, WaveUV + Offset).rgb;
		DetailNormal += (Sample.rg - 0.5f) * 2.0f * Weight;
	}
	const float ViewDistance = length(InInput.WorldPosition - ViewPosition.xyz);
	const float DetailFade = saturate(1.0f - ViewDistance / max(WaterDetailWaveRange, 1.0f));
	DetailNormal *= WaterDetailWaveStrength * DetailFade * WaterNormalStrength;

	const float3 TangentNormal = normalize(float3(-HeightGradientX + DetailNormal.x, -HeightGradientZ + DetailNormal.y, 1.0f));
	const float3 WorldNormal = normalize(TangentNormal.x * InInput.WorldTangent
		+ TangentNormal.y * InInput.WorldBitangent + TangentNormal.z * InInput.WorldNormal);
	const float NdotV = saturate(dot(WorldNormal, InInput.ViewDirection));

	// Optical composition. Water's normal-incidence F0 is about 0.02; WaterReflectance
	// scales that base instead of naming it.
	const float Fresnel = WaterFresnelSchlick(0.16f * WaterReflectance * WaterReflectance, NdotV);
	const float3 Transmit = exp(-WaterDepth * AbsorptionColor.rgb * AbsorptionScale);
	const float Luminance = dot(Transmit, float3(0.2126f, 0.7152f, 0.0722f));
	const float Alpha = max(1.0f - (1.0f - Fresnel) * Luminance, WaterOpacityMin);

	const float3 Scatter = lerp(ScatterShallow.rgb, ScatterDeep.rgb, saturate(WaterDepth / max(ScatterDepth, 1e-4f)));
	float Foam = saturate(State.w * WaterFoamStrength + saturate(1.0f - WaterDepth / max(WaterFoamDepth, 1e-4f)));
	const float2 FoamUV = WaveUV * 2.0f;
	Foam *= PE_SAMPLE_TEX2D(WaterFoamTex, SamplerLinearWrap, FoamUV).r;
	// The noise only breaks up the mask; the range stays near one so it cannot erase foam.
	Foam *= lerp(0.75f, 1.25f, PE_SAMPLE_TEX2D(WaterNoiseTex, SamplerPointClamp, FoamUV * 0.25f).r);
	Foam = saturate(Foam);
	const float3 BaseColor = lerp(Scatter, WaterFoamColor.rgb, Foam);
	const float Roughness = lerp(WaterRoughness, WaterFoamRoughness, Foam);

	// Refraction. The alpha blend supplies the unrefracted background, so the
	// emissive term replaces its share with the refracted sample. The offset is
	// clamped against the opaque scene depth.
	float3 Refraction = float3(0.0f, 0.0f, 0.0f);
	if (WaterRefractionValid > 0.5f)
	{
		// The depth term keeps the offset sub-texel in shallow water; the clamp bounds the
		// emissive correction the alpha blend can compensate for.
		const float2 RefractionOffset = WorldNormal.xz * WaterRefractionStrength * (WaterDepth * 0.01f);
		const float3 Background = PE_SAMPLE_TEX2D(SceneColorCopy, SamplerLinearClamp, InInput.ScreenUV).rgb;
		float3 Refracted = PE_SAMPLE_TEX2D(SceneColorCopy, SamplerLinearClamp, InInput.ScreenUV + RefractionOffset).rgb;
		const float SceneDepth = WaterLinearSceneDepth(InInput.ScreenUV + RefractionOffset);
		const float SurfaceDepth = dot(InInput.WorldPosition - ViewPosition.xyz, ViewDirection.xyz);
		if (SceneDepth < SurfaceDepth - WaterRefractionDepthBias)
		{
			Refracted = Background;
		}
		const float CorrectionWeight = min((1.0f - Alpha) / max(Alpha, 0.001f), 4.0f);
		Refraction = (Refracted - Background) * CorrectionWeight;
	}

	OutSurface.BaseColor = float4(BaseColor, 1.0f);
	OutSurface.Normal = TangentNormal;
	OutSurface.Roughness = Roughness;
	OutSurface.Metallic = 0.0f;
	OutSurface.Reflectance = WaterReflectance;
	OutSurface.AmbientOcclusion = 1.0f;
	OutSurface.Opacity = Alpha;
	OutSurface.EmissiveColor = Refraction;
}

void CalcMaterialOpacity(in MaterialPixelInput InInput, out float OutOpacity, out float OutAlphaCutoff)
{
	MaterialSurface Surface;
	InitMaterialSurface(Surface);
	CalcMaterialSurface(InInput, Surface);
	OutOpacity = Surface.Opacity;
	OutAlphaCutoff = Surface.AlphaCutoff;
}
#endif	//SHADER_STAGE_PIXEL

#endif	//M_WATER_HLSL
