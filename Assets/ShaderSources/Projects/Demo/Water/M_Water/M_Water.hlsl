#ifndef M_WATER_HLSL
#define M_WATER_HLSL

// Shallow-water surface material. The vertex stage displaces the grid from the simulation
// height; the pixel stage builds absorption, opacity, refraction, foam and specular on the
// DefaultLit domain. Runtime values arrive from C_WaterSimulation.json and artist values from
// C_WaterShader.json.

#include "Public/System/ShaderBindless.hlsl"

float WaterFresnelSchlick(in float InF0, in float InNdotV)
{
	return InF0 + (1.0f - InF0) * pow(saturate(1.0f - InNdotV), 5.0f);
}

float WaterLinearSceneDepth(in float2 InUV)
{
	// The engine's DepthLinear producer already wrote the distance along the view axis.
	return PE_SAMPLE_TEX2D(DepthLinearTex, SamplerPointClamp, InUV).r;
}

// A stable per pixel value for the soft opacity dither. The screen position is enough; the
// material has no temporal history to read.
float WaterScreenHash(in float2 InScreenUV)
{
	return frac(sin(dot(InScreenUV, float2(12.9898f, 78.233f))) * 43758.5453f);
}

#if SHADER_STAGE_VERTEX
void CalcMaterialVertex(in MaterialVertexInput InInput, out float3 OutWorldPositionOffset, inout VFVarying InOutVarying)
{
	const float2 SimulationUV = (InInput.WorldPosition.xz - WaterAreaLoc) / max(WaterAreaSize, float2(1e-4f, 1e-4f));
	// A vertex shader has no screen space derivatives, so the sample needs an explicit level.
	const float2 HeightWet = PE_SAMPLE_TEX2D_LEVEL(WaterHeightWetTex, SamplerLinearClamp, SimulationUV, 0).rg;
	// The height texture stores the surface relative to the domain bottom; the offset restores
	// the world height. The wetline channel is not a mask, so it cannot scale the displacement.
	const float SurfaceY = HeightWet.r + WaterWetHeightOffset;
	// Detail-wave vertex displacement is intentionally not applied this round: DetailWaveHeight
	// and WaveDetailWPOScale are reserved until the material owns a matching height texture.
	// The grid is generated at the actor's local Y=0; the displacement is the surface height
	// measured from that base. WaterReferenceY is the body's reference plane and can be
	// offset from the actor, so it is not the mesh base.
	const float SurfaceOffset = (SurfaceY - WaterGridBaseY) * WaterHeightScale * saturate(WaterEnable);
	// The CFL debug view is read against a flat grid; the displacement would hide the colours.
	OutWorldPositionOffset = float3(0.0f, (WaterDebugMode > 0.5f) ? 0.0f : SurfaceOffset, 0.0f);
}
#endif	//SHADER_STAGE_VERTEX

#if SHADER_STAGE_PIXEL
void CalcMaterialSurface(in MaterialPixelInput InInput, out MaterialSurface OutSurface)
{
	InitMaterialSurface(OutSurface);

	const float2 SimulationUV = (InInput.WorldPosition.xz - WaterAreaLoc) / max(WaterAreaSize, float2(1e-4f, 1e-4f));
	const float4 State = PE_SAMPLE_TEX2D(WaterStateTex, SamplerLinearClamp, SimulationUV);
	const float2 HeightWet = PE_SAMPLE_TEX2D(WaterHeightWetTex, SamplerLinearClamp, SimulationUV).rg;
	const float Ground = PE_SAMPLE_TEX2D(WaterGroundTex, SamplerLinearClamp, SimulationUV).r;

	const int DebugMode = (int)(WaterDebugMode + 0.5f);
	if (DebugMode > 0)
	{
		// 1: CFL, 2: velocity, 3: depth, 4: foam. The numeric scale the colour views need is
		// exposed on the material so a deeper or faster scene can keep the view readable.
		float3 DebugColor = float3(0.0f, 0.0f, 0.0f);
		if (DebugMode == 1)
		{
			// Local CFL number of the explicit step: (|v| + sqrt(g h)) dt / dx. A cell above one
			// cannot be advanced by this step, and a burst starts where it crosses. A uniform deep
			// current is still yellow here: the number is a speed, not a gradient.
			const float GridSpacing = max(WaterAreaSize.x * WaterTexelSize.x, 1e-4f);
			const float WaveSpeed = sqrt(max(WaterGravity, 0.0f) * max(State.z, 0.0f));
			const float Cfl = (length(State.xy) + WaveSpeed) * WaterSimulationDeltaTime / GridSpacing;
			if ((any(isnan(State))) || (any(isinf(State))))
			{
				DebugColor = float3(1.0f, 0.0f, 1.0f);
			}
			else if (State.z <= 0.0f)
			{
				DebugColor = float3(0.05f, 0.05f, 0.25f);
			}
			else if (Cfl < 0.5f)
			{
				DebugColor = float3(0.0f, 0.8f, 0.2f);
			}
			else if (Cfl < 0.8f)
			{
				DebugColor = float3(0.9f, 0.9f, 0.0f);
			}
			else if (Cfl < 1.0f)
			{
				DebugColor = float3(1.0f, 0.45f, 0.0f);
			}
			else
			{
				DebugColor = float3(1.0f, 0.0f, 0.0f);
			}
		}
		else if (DebugMode == 2)
		{
			// Direction to hue, speed to brightness, so a swirl reads as a colour ring.
			const float Speed = length(State.xy);
			const float Angle = atan2(State.y, State.x);
			const float3 DirectionColor = 0.5f + 0.5f * float3(cos(Angle)
				, cos(Angle - 2.0943951f), cos(Angle + 2.0943951f));
			DebugColor = DirectionColor * saturate(Speed / max(WaterDebugVelocityScale, 1.0f));
		}
		else if (DebugMode == 3)
		{
			// Depth: black at zero, white at the debug depth scale.
			const float DepthValue = saturate(State.z / max(WaterDebugDepthScale, 1.0f));
			DebugColor = float3(DepthValue, DepthValue, DepthValue);
		}
		else
		{
			// Foam: black at zero, white at full foam.
			const float FoamValue = saturate(State.w);
			DebugColor = float3(FoamValue, FoamValue, FoamValue);
		}
		OutSurface.BaseColor = float4(0.0f, 0.0f, 0.0f, 1.0f);
		// The target holds radiance and the display multiplies it by the exposure gain, so a
		// palette written as-is comes out black. 1 / gain is the luminance that maps to display
		// white, which is the same correction the debug wireframe overlay makes.
		const float DisplayWhite = 1.0f / max(ExposureParams.w, 1e-8f);
		OutSurface.EmissiveColor = DebugColor * DisplayWhite;
		OutSurface.Opacity = 1.0f;
		OutSurface.Roughness = 1.0f;
		OutSurface.Reflectance = 0.0f;
		return;
	}

	// Both channels are stored relative to the domain bottom; the offset is their world height.
	const float SurfaceY = HeightWet.r + WaterWetHeightOffset;
	const float WetLineY = HeightWet.g + WaterWetHeightOffset;
	const float GroundY = WaterReferenceY - Ground;
	const float WaterDepth = max(SurfaceY - GroundY, 0.0f);
	// How far the still-wet band reaches above the water's edge. It drives the shoreline foam
	// and the darker band the receding water leaves, not the geometric visibility.
	const float WetBand = saturate((WetLineY - max(SurfaceY, GroundY)) / max(WaterWetBandHeight, 1e-4f));
	// The optional signed distance field gives a stable shoreline: positive inside the water.
	// Its cut mask is a geometric hole cut, while the shore band feeds the beach foam; when the
	// field is invalid both terms stay zero and the wetline path is the only shoreline.
	float SDFCut = 0.0f;
	float SDFFoam = 0.0f;
	if (WaterSDFValid > 0.5f)
	{
		const float2 SDFUV = (InInput.WorldPosition.xz - SDFPosition) / max(SDFSize, float2(1e-4f, 1e-4f));
		const float SDF = PE_SAMPLE_TEX2D(SDFTexture, SamplerLinearClamp, SDFUV).r;
		SDFCut = SDF + SDFBias;
		if (SurfaceCutMask > 0.5f)
		{
			clip(SDFCut);
		}
		const float SDFShore = saturate(1.0f - saturate(SDFCut / max(SDFRange, 1e-4f)));
		// The beach switch is the material's permission to spend the shore band on foam; the cut
		// mask above is independent and still works with it off.
		SDFFoam = SDFShore * step(0.0f, SDFCut) * saturate(WaterSDFBeachWave);
	}
	clip(WaterDepth - WaterMinDepth);

	const float ViewDistance = length(InInput.WorldPosition - ViewPosition.xyz);

	// Height field gradient. The taps are one simulation texel apart and the area converts that
	// step back into world units. The velocity term lets a fast current tilt the normal without
	// a matching height step, which is what makes a flow read as moving water.
	const float2 Texel = max(WaterTexelSize, float2(1e-6f, 1e-6f));
	const float HeightLeft = PE_SAMPLE_TEX2D(WaterHeightWetTex, SamplerLinearClamp, SimulationUV - float2(Texel.x, 0.0f)).r;
	const float HeightRight = PE_SAMPLE_TEX2D(WaterHeightWetTex, SamplerLinearClamp, SimulationUV + float2(Texel.x, 0.0f)).r;
	const float HeightDown = PE_SAMPLE_TEX2D(WaterHeightWetTex, SamplerLinearClamp, SimulationUV - float2(0.0f, Texel.y)).r;
	const float HeightUp = PE_SAMPLE_TEX2D(WaterHeightWetTex, SamplerLinearClamp, SimulationUV + float2(0.0f, Texel.y)).r;
	const float HeightGradientX = (HeightRight - HeightLeft) / max(2.0f * WaterAreaSize.x * Texel.x, 1e-4f);
	const float HeightGradientZ = (HeightUp - HeightDown) / max(2.0f * WaterAreaSize.y * Texel.y, 1e-4f);
	const float2 VelocitySteepness = State.xy * (StateSteepnessFromVelocity * StateVelocityScale)
		/ max(WaterWorldPixelSize, 1e-4f);
	const float2 SurfaceGradient = float2(HeightGradientX, HeightGradientZ) * StateSteepnessFromHeight + VelocitySteepness;

	// Detail waves: three layers of the same normal map, each with its own rotation, UV speed
	// and flow advection. The layer weights sum to one and the layers fade out with distance.
	const float DetailLength = max(DetailWaveLength, 1e-3f);
	const float2 DetailBaseUV = InInput.WorldPosition.xz / DetailLength;
	// The flow term is world centimetres converted back to the same UV units as the base
	// coordinate, so a different DetailWaveLength also changes how fast the layers travel.
	const float2 DetailFlow = State.xy * (DetailWaveUVVelocity * WaterTime) / DetailLength;
	float2 DetailNormal = float2(0.0f, 0.0f);
	const float DetailPhase = frac(WaterTime * DetailWaveUVVelocity);
	for (uint LayerIndex = 0u; LayerIndex < 3u; LayerIndex++)
	{
		const float Layer = (float)LayerIndex;
		const float Angle = Layer * 2.39996323f * DetailWaveUVSwitching;
		const float2 Direction = float2(cos(Angle), sin(Angle));
		const float2 LayerUV = DetailBaseUV * (1.0f + Layer * 0.37f)
			+ Direction * DetailWaveUVOffset
			+ DetailFlow * (1.0f + 0.2f * Layer);
		const float Weight = (1.0f - cos(6.2831853f * (DetailPhase + Layer / 3.0f))) / 3.0f;
		const float3 Sample = PE_SAMPLE_TEX2D(WaterDetailNormalTex, SamplerLinearWrap, LayerUV).rgb;
		DetailNormal += (Sample.rg - 0.5f) * 2.0f * Weight;
	}
	const float DetailFade = saturate(1.0f - ViewDistance / max(DetailWaveRange, 1.0f));
	DetailNormal *= WaterNormalStrength * DetailFade;

	float3 TangentNormal = normalize(float3(-SurfaceGradient.x + DetailNormal.x, -SurfaceGradient.y + DetailNormal.y, 1.0f));

	// Foam before the normal correction: the mask depends on depth, the wet band and the flow,
	// and it then perturbs the normal it shades with.
	const float DepthFoam = saturate(1.0f - WaterDepth / max(WaterFoamDepth, 1e-4f));
	const float2 FoamFlow = State.xy * (FoamUVVelocity * WaterTime * 0.01f);
	const float2 FoamJitter = float2(sin(WaterTime * 0.13f), cos(WaterTime * 0.17f)) * (FoamUVRandomization * 0.1f);
	const float2 FoamUV = InInput.WorldPosition.xz * (FoamUVScale * 0.01f)
		+ FoamFlow
		+ State.xy * (FoamUVAdvectionOffset * 0.01f)
		+ FoamJitter
		+ float2(WaterTime * FoamUVSpeed * 0.01f, 0.0f);
	const float FoamTex = PE_SAMPLE_TEX2D(WaterFoamTex, SamplerLinearWrap, FoamUV).r;
	const float2 NoiseUV = InInput.WorldPosition.xz * (FoamDistortionScale * 0.01f)
		+ float2(WaterTime * FoamDistortionSpeed * 0.05f, WaterTime * FoamDistortionSpeed * 0.03f);
	const float4 NoiseSample = PE_SAMPLE_TEX2D(WaterNoiseTex, SamplerPointClamp, NoiseUV);
	float FoamMask = saturate(State.w * WaterFoamStrength + DepthFoam * WaterFoamDepth * 0.01f
		+ WetBand * (FoamShallowOffset * FoamShallowScale)
		+ SDFFoam * (FoamShallowScale * 0.5f));
	FoamMask *= lerp(1.0f, FoamTex, FoamUVOffsetScale);
	FoamMask = saturate(FoamMask + (NoiseSample.r - 0.5f) * FoamDistortionIntensity);
	const float FoamHardness = smoothstep(0.5f - FoamHardnessWidth * 0.5f
		, 0.5f + FoamHardnessWidth * 0.5f, FoamMask) * FoamHardnessIntensity;
	FoamMask = saturate(lerp(FoamMask, FoamHardness, FoamSoftIntensity));
	const float FoamSoft = saturate(FoamSoftBase + length(State.xy) * FoamSoftVelocity);
	FoamMask = min(FoamMask, FoamSoftMax) * lerp(1.0f, FoamSoft, FoamSoftIntensity);
	const float FoamDistance = saturate(1.0f - ViewDistance / max(FoamDistanceRange, 1.0f));
	FoamMask *= lerp(1.0f, FoamDistance, FoamDistanceBlend);

	// The foam relief is a small tangent-space perturbation from the noise texture, so a foam
	// patch breaks the water's mirror normal without needing a second normal map.
	const float2 FoamNormalXY = (NoiseSample.rg - 0.5f) * 2.0f * FoamNormalScale;
	TangentNormal = normalize(TangentNormal + float3(FoamNormalXY * (FoamMask * FoamNormalBlend), 0.0f));

	// A grazing view reveals more of the height field than the surface normal, so the horizon
	// correction pulls the normal back towards the geometric one.
	const float3 GeometricNormal = float3(0.0f, 0.0f, 1.0f);
	float3 WorldNormal = normalize(TangentNormal.x * InInput.WorldTangent
		+ TangentNormal.y * InInput.WorldBitangent + TangentNormal.z * InInput.WorldNormal);
	const float NdotV0 = saturate(dot(WorldNormal, InInput.ViewDirection));
	const float HorizonBlend = saturate(1.0f - NdotV0) * HorizonCorrectionNormalIntensity;
	TangentNormal = normalize(lerp(TangentNormal, GeometricNormal, HorizonBlend));
	WorldNormal = normalize(TangentNormal.x * InInput.WorldTangent
		+ TangentNormal.y * InInput.WorldBitangent + TangentNormal.z * InInput.WorldNormal);
	const float NdotV = saturate(dot(WorldNormal, InInput.ViewDirection));

	// The domain turns Reflectance into F0 = 0.16 * Reflectance^2, so the artist's specular
	// colour is converted back into that parameter instead of being applied twice.
	const float HorizonFade = saturate((ViewDistance - WaterSpecularHorizonOffset)
		/ max(WaterSpecularHorizonDistance, 1.0f));
	const float WaterF0 = max(WaterSpecular.r, 0.001f);
	const float FoamF0 = max(FoamSpecular, 0.001f);
	const float F0 = lerp(WaterF0, FoamF0, FoamMask) * (1.0f + HorizonFade * 0.5f);
	const float Fresnel = WaterFresnelSchlick(F0, NdotV);

	const float3 Transmit = exp(-WaterDepth * AbsorptionColor.rgb * AbsorptionScale);
	const float Luminance = dot(Transmit, float3(0.2126f, 0.7152f, 0.0722f));
	const float AbsorptionAlpha = 1.0f - (1.0f - Fresnel) * Luminance;

	// Opacity grows with the water column. WaterDepthUpwardBlend keeps shallow water readable
	// from a low angle while WaterShallowBlend sets the distance over which it fills in.
	const float DepthScale = saturate(WaterDepth / max(WaterShallowBlend, 1e-4f));
	const float Upward = saturate(WaterDepthUpwardBlend + (1.0f - WaterDepthUpwardBlend) * DepthScale);
	float Alpha = lerp(WaterOpacityMin, 1.0f, DepthScale * Upward);
	Alpha = max(Alpha, AbsorptionAlpha);
	Alpha = max(Alpha, Fresnel);

	// A sub percent screen dither breaks up a hard opacity edge without adding noise to the
	// interior or changing the average coverage.
	const float Dither = WaterScreenHash(InInput.ScreenUV);
	Alpha = saturate(Alpha + (Dither - 0.5f) * 0.02f * WaterDitherMasking * WaterDitherSlope);

	const float3 Scatter = lerp(ScatterShallow.rgb, ScatterDeep.rgb, saturate(WaterDepth / max(ScatterDepth, 1e-4f)));
	const float3 BaseColor = lerp(Scatter, WaterFoamColor.rgb, FoamMask);
	const float Roughness = max(lerp(WaterRoughness, WaterFoamRoughness, FoamMask), WaterRoughnessMin);

	// Refraction. The alpha blend supplies the unrefracted background, so the emissive term
	// replaces its share with the refracted sample. The offset fades out between the near and
	// far distances and is clamped against the opaque scene depth.
	float3 Refraction = float3(0.0f, 0.0f, 0.0f);
	if (WaterRefractionValid > 0.5f)
	{
		const float DistanceFade = saturate(1.0f - (ViewDistance - WaterRefractionNear)
			/ max(WaterRefractionFar - WaterRefractionNear, 1e-4f));
		const float OffsetScale = lerp(WaterRefractionDistanceOffset, WaterRefractionDistanceScale, DistanceFade);
		// The depth term keeps the offset sub-texel in shallow water; the 0.01 factor maps the
		// cm column to the same order as the old unit scale.
		const float2 RefractionOffset = WorldNormal.xz * WaterRefractionStrength * OffsetScale * (WaterDepth * 0.01f);
		const float3 Background = PE_SAMPLE_TEX2D(SceneColorCopy, SamplerLinearClamp, InInput.ScreenUV).rgb;
		float3 Refracted = PE_SAMPLE_TEX2D(SceneColorCopy, SamplerLinearClamp, InInput.ScreenUV + RefractionOffset).rgb;
		const float SceneDepth = WaterLinearSceneDepth(InInput.ScreenUV + RefractionOffset);
		// ViewDirection points from the surface towards the eye, so the vector from the eye to
		// the surface projects positively along it.
		const float SurfaceDepth = dot(ViewPosition.xyz - InInput.WorldPosition, ViewDirection.xyz);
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
	OutSurface.Reflectance = saturate(sqrt(F0 / 0.16f));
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
