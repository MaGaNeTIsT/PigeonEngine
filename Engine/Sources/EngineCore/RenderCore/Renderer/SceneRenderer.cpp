#include "SceneRenderer.h"
#include "ScenePass.h"
#include "ViewWorkList.h"
#include <RenderCommon.h>
#include <Renderer/ViewData/StandardViewData.h>
#include <Renderer/ViewData/ViewDataRegistry.h>
#include <algorithm>
#include <RHI/IRRHIDevice.h>
#include <Main/MainManager.h>
#include <RenderResourceLifetime.h>
#include <ShaderAsset/ShaderAsset.h>
#include <ShaderAsset/ShaderInstance.h>
#include <Shader/ShaderAssetBinding.h>
#include <Shader/EngineShaderInstanceCache.h>
#include <ShaderAsset/ShaderJobBuilder.h>
#include <RenderProxy/ViewProxy.h>
#include <RenderProxy/ShadowViewProxy.h>
#include <Renderer/ShadowAtlas.h>
#include <RenderConfig/ShadowConfig.h>
#include <Development/GPUProfiler.h>
#include <RenderProxy/SkyLightProxy.h>
#include <RenderProxy/PrimitiveSceneProxy.h>
#include <RenderProxy/MeshSceneProxy.h>
#include <RenderProxy/StaticMeshSceneProxy.h>
#include <RenderProxy/SkeletalMeshSceneProxy.h>
#include <RenderProxy/BezierGrassSceneProxy.h>
#include <RenderProxy/WaterBodySceneProxy.h>
#include <Renderer/Water/WaterRenderData.h>
#include <MultiThread/Thread.h>
// The diagnostics this file reports are written from code that runs in every configuration, and
// the header itself is a no-op under ENGINE_SHIPPING_MODE, which is what keeps this include out of the
// editor-only block below.
#include <Development/EditorLogManager.h>
#if ENGINE_EDITOR_ONLY
#include <cstdio>
#include <imGUI/Headers/imGUIManager.h>
#include <PigeonBase/Object/Component/CameraAndLight/CaptureComponent.h>
#endif	// ENGINE_EDITOR_ONLY

namespace PigeonEngine
{

	// The passes this file drives own their resource bindings by name, so the claim tables live
	// next to the drawing code. EnvironmentCube overlaps with the sky dome (each publishes its own
	// cube); everything else here has exactly one publisher.
	static const FShaderBindingClaim GEnvironmentSHBindingClaims[] =
	{
		{ EName(PE_TEXT("EnvironmentCube")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_OVERLAPPING },
		{ EName(PE_TEXT("EnvironmentSHOutput")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
	};
	PE_REGISTER_SHADER_BINDING_CLAIMS(GEnvironmentSHBindingClaims, EName(SHADER_BINDING_SCOPE_ENVIRONMENT_SH));

	static const FShaderBindingClaim GLightingBindingClaims[] =
	{
		// The depth buffer, the normal target and the light list are also published by the shadow
		// mask pass for its own draw. A name two scopes publish has to be OVERLAPPING in both - a
		// mixed pair is what the plan audit reports as a source defect.
		{ EName(PE_TEXT("DepthTexture")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_OVERLAPPING },
		{ EName(PE_TEXT("GBufferATexture")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("GBufferBTexture")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_OVERLAPPING },
		{ EName(PE_TEXT("GBufferCTexture")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("GBufferDTexture")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("GBufferETexture")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("DirectionalLights")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_OVERLAPPING },
		{ EName(PE_TEXT("LocalLights")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("EnvironmentSH")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		// The specular pair is produced by their own passes and read here; two scopes own each
		// name, so the claim overlaps and neither publisher is accused of the other's hole.
		{ EName(PE_TEXT("PrefilteredEnvironmentCube")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_OVERLAPPING },
		{ EName(PE_TEXT("EnvironmentBRDFLUT")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_OVERLAPPING },
		// Produced by the shadow mask pass this frame and read here. The resolver writes it as a
		// render target rather than publishing it as a binding, so the lighting pass is its only
		// publisher.
		{ EName(PE_TEXT("DirectionalShadowMask0")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		// Published by AddWaterLightingParameters for the water program: the scene colour copy
		// a translucent pass samples. The deferred lighting pass does not declare it.
		{ EName(PE_TEXT("SceneColorCopy")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		// The local light shadow term samples the atlas and the slot table from the same list this
		// pass binds, and the mask pass publishes the same two names for its own draw.
		{ EName(PE_TEXT("ShadowMapAtlas")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_OVERLAPPING },
		{ EName(PE_TEXT("ShadowSlots")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_OVERLAPPING },
	};
	PE_REGISTER_SHADER_BINDING_CLAIMS(GLightingBindingClaims, EName(SHADER_BINDING_SCOPE_LIGHTING));

	static const FShaderBindingClaim GShadowMaskBindingClaims[] =
	{
		// Read from the base pass's targets and the light list the lighting pass also reads; both
		// passes publish them for their own draw, so the claim overlaps.
		{ EName(PE_TEXT("DepthTexture")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_OVERLAPPING },
		{ EName(PE_TEXT("GBufferBTexture")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_OVERLAPPING },
		{ EName(PE_TEXT("DirectionalLights")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_OVERLAPPING },
		// The atlas and the slot table are published by this pass and by the lighting pass, which
		// samples them for the local light shadow term. Two scopes own each name.
		{ EName(PE_TEXT("ShadowMapAtlas")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_OVERLAPPING },
		{ EName(PE_TEXT("ShadowSlots")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_OVERLAPPING },
	};
	PE_REGISTER_SHADER_BINDING_CLAIMS(GShadowMaskBindingClaims, EName(SHADER_BINDING_SCOPE_SHADOW_MASK));

	static const FShaderBindingClaim GEnvironmentPrefilterBindingClaims[] =
	{
		// The raw cube is read by the sky dome, the SH bake and this pass; each publishes its
		// own value for its own draw.
		{ EName(PE_TEXT("EnvironmentCube")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_OVERLAPPING },
		// Written by this pass and read by the lighting pass.
		{ EName(PE_TEXT("PrefilteredEnvironmentCube")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_OVERLAPPING },
	};
	PE_REGISTER_SHADER_BINDING_CLAIMS(GEnvironmentPrefilterBindingClaims, EName(SHADER_BINDING_SCOPE_ENVIRONMENT_PREFILTER));

	static const FShaderBindingClaim GEnvironmentBRDFBindingClaims[] =
	{
		// Generated here and sampled by the lighting pass.
		{ EName(PE_TEXT("EnvironmentBRDFLUT")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_OVERLAPPING },
	};
	PE_REGISTER_SHADER_BINDING_CLAIMS(GEnvironmentBRDFBindingClaims, EName(SHADER_BINDING_SCOPE_ENVIRONMENT_BRDF));

	static const FShaderBindingClaim GCopyBindingClaims[] =
	{
		{ EName(PE_TEXT("CopySourceTexture")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
	};
	PE_REGISTER_SHADER_BINDING_CLAIMS(GCopyBindingClaims, EName(SHADER_BINDING_SCOPE_COPY));

	static const FShaderBindingClaim GDepthLinearBindingClaims[] =
	{
		// The depth buffer is published by every pass that reconstructs from it for its own
		// draw, so the name overlaps rather than belonging to one scope.
		{ EName(PE_TEXT("DepthTexture")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_OVERLAPPING },
	};
	PE_REGISTER_SHADER_BINDING_CLAIMS(GDepthLinearBindingClaims, EName(SHADER_BINDING_SCOPE_DEPTH_LINEAR));

	static void RegisterClassTypes()
	{
		RegisterClassType<RSceneRenderer, EManagerBase>();
	}

	PE_REGISTER_CLASS_TYPE(&RegisterClassTypes);

	/*
	* The engine shader programs the fixed-function passes run with. Each pass states its own
	* source - program, material (none here), vertex axis and the stages it needs - because a
	* shader is never resolved from a name; the process wide instance cache owns the resulting
	* instances, so the renderer keeps only the resolved programs.
	*/
	/*
	* The pass mask a main camera gets when it states none. It is the deferred pipeline the
	* renderer drives: everything the frame's default image needs, and not the depth pre-pass,
	* which a view asks for only when it consumes depth itself.
	*/
	static UINT64 MakeEngineDefaultPassMask()
	{
		UINT64 Mask = 0ull;
		Mask |= (1ull << static_cast<UINT64>(ERenderPassType::RENDER_PASS_TYPE_BASE));
		Mask |= (1ull << static_cast<UINT64>(ERenderPassType::RENDER_PASS_TYPE_SKY));
		Mask |= (1ull << static_cast<UINT64>(ERenderPassType::RENDER_PASS_TYPE_LIGHTING));
		Mask |= (1ull << static_cast<UINT64>(ERenderPassType::RENDER_PASS_TYPE_FORWARD));
		Mask |= (1ull << static_cast<UINT64>(ERenderPassType::RENDER_PASS_TYPE_DIRECTIONAL_SHADOW_MASK));
		Mask |= (1ull << static_cast<UINT64>(ERenderPassType::RENDER_PASS_TYPE_WATER_SURFACE));
		Mask |= (1ull << static_cast<UINT64>(ERenderPassType::RENDER_PASS_TYPE_SCENE_COLOR_COPY));
		Mask |= (1ull << static_cast<UINT64>(ERenderPassType::RENDER_PASS_TYPE_FINAL_OUTPUT));
		return Mask;
	}

	// Whether this pass selects work from the view's visible list. That read is what makes a
	// pass an item pass, so the instance builder keys off the data instead of a class check.
	static BOOL32 PassReadsVisibleWorkList(const FRenderPassDesc& InPassDesc)
	{
		const UINT32 WorkListKey = FVisibleWorkListId::GetKey();
		for (UINT32 AccessIndex = 0u; AccessIndex < InPassDesc.DataAccessNum; AccessIndex++)
		{
			const FRenderDataAccess& Access = InPassDesc.DataAccesses[AccessIndex];
			if ((Access.Scope == ERenderDataScopeType::RENDER_DATA_SCOPE_VIEW)
				&& (Access.Access == ERenderDataAccessType::RENDER_DATA_ACCESS_READ) && (Access.DataKey == WorkListKey))
			{
				return TRUE;
			}
		}
		return FALSE;
	}

	// Whether any pass in the set writes the key.
	static BOOL32 IsDataKeyProvided(const TArray<const FRenderPass*>& InPasses, const UINT32 InDataKey)
	{
		for (UINT32 PassIndex = 0u, PassNum = InPasses.Num<UINT32>(); PassIndex < PassNum; PassIndex++)
		{
			const FRenderPassDesc& PassDesc = InPasses[PassIndex]->GetPassDesc();
			for (UINT32 AccessIndex = 0u; AccessIndex < PassDesc.DataAccessNum; AccessIndex++)
			{
				const FRenderDataAccess& Access = PassDesc.DataAccesses[AccessIndex];
				if ((Access.Scope == ERenderDataScopeType::RENDER_DATA_SCOPE_VIEW)
					&& (Access.Access == ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE) && (Access.DataKey == InDataKey))
				{
					return TRUE;
				}
			}
		}
		return FALSE;
	}

	static const EShaderInstance* GetFullScreenProgramInstance()
	{
		EShaderAssemblyRequest Request;
		Request.ShaderName = EName(PE_TEXT("M_EngineFullScreenTriangle"));
		Request.ProgramName = EName(PE_TEXT("Copy"));
		Request.VertexFactory = EShaderVertexFactoryType::FULLSCREEN;
		Request.Profile.StreamProfile = SHADER_VERTEX_ATTRIBUTE_UV0;
		Request.StageMask = ENGINE_SHADER_STAGE_MASK_GRAPHICS;

		return REngineShaderInstanceCache::GetManagerSingleton()->FindOrCreate(Request);
	}
	/*
	* The linear scene colour copy. Same full-screen vertex shader as the display copy, with a
	* name and a program of its own; the pixel shader copies the linear scene colour without
	* applying the display transform, because a translucent pass samples the result in the same
	* frame it writes the colour target.
	*/
	static const EShaderInstance* GetSceneColorCopyProgramInstance()
	{
		EShaderAssemblyRequest Request;
		// A name of its own: the assembly cache keys on it, and a second program under the
		// display copy's name would resolve to that assembly and its stage sources.
		Request.ShaderName = EName(PE_TEXT("M_EngineSceneColorCopy"));
		Request.ProgramName = EName(PE_TEXT("SceneColorCopy"));
		Request.VertexFactory = EShaderVertexFactoryType::FULLSCREEN;
		Request.Profile.StreamProfile = SHADER_VERTEX_ATTRIBUTE_UV0;
		Request.StageMask = ENGINE_SHADER_STAGE_MASK_GRAPHICS;

		return REngineShaderInstanceCache::GetManagerSingleton()->FindOrCreate(Request);
	}
	// The linear view depth a capture hands out. A full screen triangle plus one pixel stage
	// that reconstructs view z from the view's depth.
	static const EShaderInstance* GetDepthLinearProgramInstance()
	{
		EShaderAssemblyRequest Request;
		Request.ShaderName = EName(PE_TEXT("M_EngineDepthLinear"));
		Request.ProgramName = EName(PE_TEXT("DepthLinear"));
		Request.VertexFactory = EShaderVertexFactoryType::FULLSCREEN;
		Request.Profile.StreamProfile = SHADER_VERTEX_ATTRIBUTE_UV0;
		Request.StageMask = ENGINE_SHADER_STAGE_MASK_GRAPHICS;

		return REngineShaderInstanceCache::GetManagerSingleton()->FindOrCreate(Request);
	}
	static const EShaderInstance* GetSceneLightingProgramInstance()
	{
		EShaderAssemblyRequest Request;
		Request.ShaderName = EName(PE_TEXT("M_EngineSceneLighting"));
		Request.ProgramName = EName(PE_TEXT("SceneLighting"));
		// The lighting pass decodes every domain at runtime, but the shading model is
		// injected at compile time, so one domain is compiled into the pass; DefaultLit
		// is that one (design Section12).
		Request.DomainName = EString(PE_TEXT("DefaultLit"));
		Request.VertexFactory = EShaderVertexFactoryType::FULLSCREEN;
		Request.Profile.StreamProfile = SHADER_VERTEX_ATTRIBUTE_UV0;
		Request.StageMask = ENGINE_SHADER_STAGE_MASK_GRAPHICS;

		return REngineShaderInstanceCache::GetManagerSingleton()->FindOrCreate(Request);
	}
	/*
	* The directional shadow resolver. It declares no domain and no material: the pass reads the
	* GBuffer for a world normal and the light list for the cascade slots, and every shading
	* decision it makes is the shadow test itself, so nothing of the material path is compiled
	* into it.
	*/
	static const EShaderInstance* GetShadowMaskProgramInstance()
	{
		EShaderAssemblyRequest Request;
		Request.ShaderName = EName(PE_TEXT("M_EngineShadowMask"));
		Request.ProgramName = EName(PE_TEXT("ShadowMask"));
		Request.VertexFactory = EShaderVertexFactoryType::FULLSCREEN;
		Request.Profile.StreamProfile = SHADER_VERTEX_ATTRIBUTE_UV0;
		Request.StageMask = ENGINE_SHADER_STAGE_MASK_GRAPHICS;

		return REngineShaderInstanceCache::GetManagerSingleton()->FindOrCreate(Request);
	}
	/*
	* The environment SH bake. A compute program, so it declares no vertex axis and no domain -
	* the request's axis still has to be some value because the cache keys a variant on it, and
	* since the program compiles none of the VF machinery the value only labels the variant.
	*
	* The request is built by its own function because two callers name it: the start up path that
	* resolves it synchronously and the per frame retry that may not load. Both must ask for the
	* same assembly, and one shared request is what keeps them from drifting apart.
	*/
	static EShaderAssemblyRequest MakeEnvironmentSHRequest()
	{
		EShaderAssemblyRequest Request;
		Request.ShaderName = EName(PE_TEXT("CS_EnvironmentSH"));
		Request.ProgramName = EName(PE_TEXT("EnvironmentSH"));
		Request.StageMask = ENGINE_SHADER_STAGE_MASK_COMPUTE;
		return Request;
	}
	static const EShaderInstance* GetEnvironmentSHProgramInstance()
	{
		return REngineShaderInstanceCache::GetManagerSingleton()->FindOrCreate(MakeEnvironmentSHRequest());
	}
	// Any thread: a cache hit or nothing, with a request recorded for the load thread. This is the
	// retry a bake runs when its program was not assembled at start up.
	static const EShaderInstance* RequireEnvironmentSHProgramInstance()
	{
		return REngineShaderInstanceCache::GetManagerSingleton()->RequireInstance(MakeEnvironmentSHRequest());
	}
	/*
	* The specular IBL pair. Both are compute programs; the prefilter takes the raw cube and a
	* per-mip output view, the BRDF pass takes no environment and writes the DFG table.
	*/
	static EShaderAssemblyRequest MakeEnvironmentPrefilterRequest()
	{
		EShaderAssemblyRequest Request;
		Request.ShaderName = EName(PE_TEXT("CS_EnvironmentPrefilter"));
		Request.ProgramName = EName(PE_TEXT("EnvironmentPrefilter"));
		Request.StageMask = ENGINE_SHADER_STAGE_MASK_COMPUTE;
		return Request;
	}
	static const EShaderInstance* GetEnvironmentPrefilterProgramInstance()
	{
		return REngineShaderInstanceCache::GetManagerSingleton()->FindOrCreate(MakeEnvironmentPrefilterRequest());
	}
	static const EShaderInstance* RequireEnvironmentPrefilterProgramInstance()
	{
		return REngineShaderInstanceCache::GetManagerSingleton()->RequireInstance(MakeEnvironmentPrefilterRequest());
	}
	static EShaderAssemblyRequest MakeEnvironmentBRDFRequest()
	{
		EShaderAssemblyRequest Request;
		Request.ShaderName = EName(PE_TEXT("CS_EnvironmentBRDF"));
		Request.ProgramName = EName(PE_TEXT("EnvironmentBRDF"));
		Request.StageMask = ENGINE_SHADER_STAGE_MASK_COMPUTE;
		return Request;
	}
	static const EShaderInstance* GetEnvironmentBRDFProgramInstance()
	{
		return REngineShaderInstanceCache::GetManagerSingleton()->FindOrCreate(MakeEnvironmentBRDFRequest());
	}
	static const EShaderInstance* RequireEnvironmentBRDFProgramInstance()
	{
		return REngineShaderInstanceCache::GetManagerSingleton()->RequireInstance(MakeEnvironmentBRDFRequest());
	}

	void RSceneRenderer::RLightLists::ReserveStaging()
	{
		DirectionalLightStaging.Reserve(RCommonSettings::RENDER_DIRECTIONAL_LIGHT_NUM_MAX);
		LocalLightStaging.Reserve(RCommonSettings::RENDER_LOCAL_LIGHT_NUM_MAX);
	}
	void RSceneRenderer::RLightLists::UploadForView(IRRHIDevice* InRenderDevice
		, RRHIStructuredBuffer& InOutDirectionalBuffer, RRHIStructuredBuffer& InOutLocalBuffer
		, const RSceneRenderer::RShadowLightAddressMapType& InShadowAddresses)
	{
		if (!InRenderDevice)
		{
			return;
		}
		// The staging prefix is re-encoded from this view's table, then uploaded. A light the
		// table does not name keeps slot zero, which is the slot table's "casts no shadow"
		// sentinel - that is what makes a view without usable shadow data shade unshadowed
		// rather than sample an atlas it does not own.
		const UINT32 DirectionalNum = EMath::Min(DirectionalLightCount, DirectionalLightStaging.Num<UINT32>());
		for (UINT32 LightIndex = 0u; LightIndex < DirectionalNum; LightIndex++)
		{
			UINT32 ShadowSlot	= 0u;
			UINT32 CascadeCount	= 0u;
			const FShadowLightAddress* ShadowAddress = InShadowAddresses.FindValueAsPtr(DirectionalLightIdentities[LightIndex]);
			if (ShadowAddress)
			{
				ShadowSlot		= ShadowAddress->FirstSlot;
				CascadeCount	= ShadowAddress->ViewNum;
			}
			DirectionalLightStaging[LightIndex].ShadowAddressing = Vector4Int(
				static_cast<INT32>(ShadowSlot), static_cast<INT32>(CascadeCount), 0, 0);
		}

		const UINT32 LocalNum = EMath::Min(LocalLightCount, LocalLightStaging.Num<UINT32>());
		for (UINT32 LightIndex = 0u; LightIndex < LocalNum; LightIndex++)
		{
			UINT32 ShadowSlot = 0u;
			const FShadowLightAddress* ShadowAddress = InShadowAddresses.FindValueAsPtr(LocalLightIdentities[LightIndex]);
			if (ShadowAddress)
			{
				ShadowSlot = ShadowAddress->FirstSlot;
			}
			// Only the shadow slot moves; the type, the cone cosines and the photometric values
			// were encoded once for the frame.
			LocalLightStaging[LightIndex].SpotAndTypeParams.w = static_cast<INT32>(ShadowSlot);
		}

		if ((DirectionalLightCount > 0u) && (DirectionalLightStaging.Num() >= static_cast<INT32>(DirectionalLightCount)))
		{
			InOutDirectionalBuffer.Upload(InRenderDevice, DirectionalLightStaging.GetData()
				, static_cast<UINT32>(sizeof(EDirectionalLightsGPU)) * DirectionalLightCount, 0u);
		}
		if ((LocalLightCount > 0u) && (LocalLightStaging.Num() >= static_cast<INT32>(LocalLightCount)))
		{
			InOutLocalBuffer.Upload(InRenderDevice, LocalLightStaging.GetData()
				, static_cast<UINT32>(sizeof(ELocalLightsGPU)) * LocalLightCount, 0u);
		}
	}

	RSceneRenderer::RSceneRenderer()
		: Scene(nullptr), CurrentCommandList(nullptr), CurrentViewProxy(nullptr), FullScreenProgram(nullptr)
		, SceneColorCopyProgram(nullptr), DepthLinearProgram(nullptr), SceneLightingProgram(nullptr), ShadowMaskProgram(nullptr)
		, FinalOutputView(0u), NeedStencil(FALSE)
		, EnvironmentSHProgram(nullptr), EnvironmentSHBakedSource(nullptr)
		, bIndirectLightingParamsReported(FALSE)
		, PrefilteredEnvironmentMipCount(0u), PrefilteredEnvironmentResolutionExponent(0u)
		, EnvironmentPrefilterBakedSource(nullptr), EnvironmentPrefilterBakedMean(0.f)
		, EnvironmentBRDFLUTUAVView(nullptr), bEnvironmentBRDFLUTBaked(FALSE)
		, EnvironmentPrefilterProgram(nullptr), EnvironmentBRDFProgram(nullptr)
		, EnvironmentPrefilterProgramInstance(nullptr), EnvironmentBRDFProgramInstance(nullptr)
	{
#if ENGINE_EDITOR_ONLY
		{
			DebugWireframePrimitiveManager = RDebugWireframePrimitiveManager::GetManagerSingleton();
		}
#endif
	}
	RSceneRenderer::~RSceneRenderer()
	{
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Check render scene is not normally released.")), (!Scene));
	}
	void RSceneRenderer::Initialize()
	{
		// The view data registry first: the pass registry registers one filtered work list per
		// item pass, and that registration extends the same table.
		FRenderDataRegistry::Initialize();
		FRenderPassRegistry::RegisterViewData();
		RegisterWaterRenderData();
#if ENGINE_EDITOR_ONLY
		{
			// The debug primitive frame is process wide state owned by the window renderer.
			// A secondary renderer never draws it, so it must not build it either.
			if (bManageDebugWireframe != FALSE)
			{
				DebugWireframePrimitiveManager->Initialize();
			}
		}
#endif
		// The renderer wide sampler table. It is built in the register order the shaders
		// declare, so the binding loop below can use the array index as the register:
		// s0..s3 as Components/C_EngineSystem.json states them, s4..s6 as the generated
		// material sampler group does. A table in another order would have a shader sample
		// through the wrong state - a clamp where it declared wrap, a point filter where it
		// declared linear - which is invisible until the sampling artefact shows.
		{
			IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();

			struct RSamplerInitEntry
			{
				RSamplerType  Type;
				RSamplerState State;
			};
			const FLOAT SystemMaxLOD	= 1024.f;
			const FLOAT MaterialMaxLOD	= 16.f;
			const RSamplerInitEntry SamplerConfigs[] =
			{
				{ RSamplerType::SAMPLER_TYPE_LINEAR_WRAP,
					RSamplerState(RFilterType::FILTER_LINEAR,
						RTextureAddressModeType::TEXTURE_ADDRESS_WRAP,
						RTextureAddressModeType::TEXTURE_ADDRESS_WRAP,
						RTextureAddressModeType::TEXTURE_ADDRESS_WRAP,
						SystemMaxLOD) },
				{ RSamplerType::SAMPLER_TYPE_LINEAR_CLAMP,
					RSamplerState(RFilterType::FILTER_LINEAR,
						RTextureAddressModeType::TEXTURE_ADDRESS_CLAMP,
						RTextureAddressModeType::TEXTURE_ADDRESS_CLAMP,
						RTextureAddressModeType::TEXTURE_ADDRESS_CLAMP,
						SystemMaxLOD) },
				{ RSamplerType::SAMPLER_TYPE_POINT_CLAMP,
					RSamplerState(RFilterType::FILTER_POINT,
						RTextureAddressModeType::TEXTURE_ADDRESS_CLAMP,
						RTextureAddressModeType::TEXTURE_ADDRESS_CLAMP,
						RTextureAddressModeType::TEXTURE_ADDRESS_CLAMP,
						SystemMaxLOD) },
				// Border white and a comparison that passes outside the map: a shadow lookup
				// outside the cascade reads "fully lit". The filter stays linear and the
				// comparison function stays NEVER because the engine's filter enum has no
				// comparison variant - the backend would only drop the comparison silently -
				// so the depth test belongs to the sampling code until the RHI grows one.
				{ RSamplerType::SAMPLER_TYPE_SHADOW,
					RSamplerState(RFilterType::FILTER_LINEAR,
						RTextureAddressModeType::TEXTURE_ADDRESS_BORDER,
						RTextureAddressModeType::TEXTURE_ADDRESS_BORDER,
						RTextureAddressModeType::TEXTURE_ADDRESS_BORDER,
						SystemMaxLOD, 0.f, 1u, 0.f,
						Color4(1.f, 1.f, 1.f, 1.f),
						RComparisonFunctionType::COMPARISON_NEVER) },
				{ RSamplerType::SAMPLER_TYPE_MATERIAL_2D,
					RSamplerState(RFilterType::FILTER_LINEAR,
						RTextureAddressModeType::TEXTURE_ADDRESS_WRAP,
						RTextureAddressModeType::TEXTURE_ADDRESS_WRAP,
						RTextureAddressModeType::TEXTURE_ADDRESS_WRAP,
						MaterialMaxLOD) },
				{ RSamplerType::SAMPLER_TYPE_MATERIAL_CUBE,
					RSamplerState(RFilterType::FILTER_LINEAR,
						RTextureAddressModeType::TEXTURE_ADDRESS_WRAP,
						RTextureAddressModeType::TEXTURE_ADDRESS_WRAP,
						RTextureAddressModeType::TEXTURE_ADDRESS_WRAP,
						MaterialMaxLOD) },
				{ RSamplerType::SAMPLER_TYPE_MATERIAL_3D,
					RSamplerState(RFilterType::FILTER_LINEAR,
						RTextureAddressModeType::TEXTURE_ADDRESS_WRAP,
						RTextureAddressModeType::TEXTURE_ADDRESS_WRAP,
						RTextureAddressModeType::TEXTURE_ADDRESS_WRAP,
						MaterialMaxLOD) },
			};
			constexpr UINT32 SamplerConfigCount = PE_ARRAYSIZE(SamplerConfigs);
			for (UINT32 i = 0u; i < SamplerConfigCount; i++)
			{
				// The table's position is the register, so a config out of that order is a
				// source error rather than something to sort out at bind time.
				PE_CHECK((ENGINE_RENDER_CORE_ERROR),
					(PE_TEXT("RenderGraph: the sampler table has to be listed in register order.")),
					(static_cast<UINT32>(SamplerConfigs[i].Type) == i));

				if (Samplers[SamplerConfigs[i].Type].Create(RenderDevice, SamplerConfigs[i].State) == FALSE)
				{
					continue;
				}
			}
		}

		// The pipeline state cache owns the root signature a program's reflection generates,
		// so every proxy has to ask it rather than create a pipeline state of its own.
		{
			IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
			PipelineStateCache.SetDevice(RenderDevice);
		}

		// Phase 4.3.0.4: full-screen + scene-lighting shaders now come from
		// the engine shader assets M_EngineFullScreenTriangle (VS+PS for the
		// blit) and M_EngineSceneLighting (PS for deferred lighting; reuses
		// the FullScreenTriangle VS). Both are loaded once per process.
		{
			// The instances are kept, not only the programs: they are the stable handles a shader
			// reload reaches by re-pointing, and re-reading a program from one is a pure memory
			// read - which is what makes the refresh in OnShaderAssetReplaced legal on this side.
			FullScreenProgramInstance = GetFullScreenProgramInstance();
			FullScreenProgram = (FullScreenProgramInstance ? FullScreenProgramInstance->GetProgram() : nullptr);

			SceneColorCopyProgramInstance = GetSceneColorCopyProgramInstance();
			SceneColorCopyProgram = (SceneColorCopyProgramInstance ? SceneColorCopyProgramInstance->GetProgram() : nullptr);

			DepthLinearProgramInstance = GetDepthLinearProgramInstance();
			DepthLinearProgram = (DepthLinearProgramInstance ? DepthLinearProgramInstance->GetProgram() : nullptr);

			SceneLightingProgramInstance = GetSceneLightingProgramInstance();
			SceneLightingProgram = (SceneLightingProgramInstance ? SceneLightingProgramInstance->GetProgram() : nullptr);

			ShadowMaskProgramInstance = GetShadowMaskProgramInstance();
			ShadowMaskProgram = (ShadowMaskProgramInstance ? ShadowMaskProgramInstance->GetProgram() : nullptr);

			EnvironmentSHProgramInstance = GetEnvironmentSHProgramInstance();
			EnvironmentSHProgram = (EnvironmentSHProgramInstance ? EnvironmentSHProgramInstance->GetProgram() : nullptr);

			EnvironmentPrefilterProgramInstance = GetEnvironmentPrefilterProgramInstance();
			EnvironmentPrefilterProgram = (EnvironmentPrefilterProgramInstance ? EnvironmentPrefilterProgramInstance->GetProgram() : nullptr);

			EnvironmentBRDFProgramInstance = GetEnvironmentBRDFProgramInstance();
			EnvironmentBRDFProgram = (EnvironmentBRDFProgramInstance ? EnvironmentBRDFProgramInstance->GetProgram() : nullptr);
		}

		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Check render scene is not normally released.")), (!Scene));
		Scene = new RScene();

		// The pass objects and the recorder pool. The pool size leaves one core for the
		// game thread and one for the render thread; the device clamps it to what it can
		// actually record, and D3D11 answers one.
		BasePassObject			= EMemory::MakeUnique<FItemPass>(FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_BASE));
		DepthPassObject			= EMemory::MakeUnique<FItemPass>(FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_DEPTH));
		WaterSurfacePassObject	= EMemory::MakeUnique<FWaterSurfacePass>();
		SkyPassObject			= EMemory::MakeUnique<FItemPass>(FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_SKY));
		ShadowMaskPassObject	= EMemory::MakeUnique<FDirectionalShadowMaskPass>(this);
		LightingPassObject		= EMemory::MakeUnique<FLightingPass>(this);
		ForwardPassObject		= EMemory::MakeUnique<FForwardPass>(this);
		SceneColorCopyPassObject = EMemory::MakeUnique<FSceneColorCopyPass>(this);
		DisplayCopyPassObject	= EMemory::MakeUnique<FDisplayCopyPass>(this);
		DepthLinearPassObject	= EMemory::MakeUnique<FDepthLinearPass>(this);
		FinalOutputPassObject	= EMemory::MakeUnique<FFinalOutputPass>(this);
#if !(ENGINE_SHIPPING_MODE)
		ValidateFrameDataGraph();
#endif	// !(ENGINE_SHIPPING_MODE)
		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		if (RenderDevice)
		{
			UINT32 RecorderNum = EThread::GetHardwareThreadNum();
			RecorderNum = ((RecorderNum > 2u) ? (RecorderNum - 1u) : 1u);
			if (RecorderNum > RHI_MAX_RECORD_THREAD_NUM)
			{
				RecorderNum = RHI_MAX_RECORD_THREAD_NUM;
			}
			if (RecorderNum > RenderDevice->GetMaxRecordThreadNum())
			{
				RecorderNum = RenderDevice->GetMaxRecordThreadNum();
			}
			RecordScheduler.Initialize(RenderDevice, RecorderNum);
			FrameData.SetRenderDevice(RenderDevice);
		}
	}
	void RSceneRenderer::OnShaderAssetReplaced(const EName& InShaderName)
	{
		/*
		* Everything this renderer derived from the shader that was just replaced is stale, and this
		* is the thread that owns all of it - so this is where it is dropped. Nothing is rebuilt
		* here: each piece is re-derived from the current asset by its next use, which is what makes
		* dropping enough.
		*
		* Order matters only for the pipeline states: they are dropped from the cache first, before
		* the pointers to them are cleared, so no state is left owned by nobody.
		*/
		PipelineStateCache.InvalidateForShaderName(InShaderName);

		// The programs the engine driven passes run. Their instances were re-pointed to the new
		// object before this command ran, so re-reading the programs is what makes them current -
		// and re-reading is all this may do, because a re-resolution that missed the cache would
		// load, and this runs on the render thread.
		FullScreenProgram = (FullScreenProgramInstance ? FullScreenProgramInstance->GetProgram() : nullptr);
		SceneColorCopyProgram = (SceneColorCopyProgramInstance ? SceneColorCopyProgramInstance->GetProgram() : nullptr);
		DepthLinearProgram = (DepthLinearProgramInstance ? DepthLinearProgramInstance->GetProgram() : nullptr);
		SceneLightingProgram = (SceneLightingProgramInstance ? SceneLightingProgramInstance->GetProgram() : nullptr);
		ShadowMaskProgram = (ShadowMaskProgramInstance ? ShadowMaskProgramInstance->GetProgram() : nullptr);
		EnvironmentSHProgram = (EnvironmentSHProgramInstance ? EnvironmentSHProgramInstance->GetProgram() : nullptr);
		EnvironmentPrefilterProgram = (EnvironmentPrefilterProgramInstance ? EnvironmentPrefilterProgramInstance->GetProgram() : nullptr);
		EnvironmentBRDFProgram = (EnvironmentBRDFProgramInstance ? EnvironmentBRDFProgramInstance->GetProgram() : nullptr);

		// The bakes remember what produced them, and a replaced environment program is a new
		// producer: keeping the latch would leave a cube or table written by the previous
		// program in place for the rest of the session. A material reload does not move these
		// programs, so the latch is only dropped for the three names that own the bakes.
		const BOOL32 bEnvironmentBakeReplaced =
			((InShaderName == EName(PE_TEXT("CS_EnvironmentSH")))
			|| (InShaderName == EName(PE_TEXT("CS_EnvironmentPrefilter")))
			|| (InShaderName == EName(PE_TEXT("CS_EnvironmentBRDF")))) ? TRUE : FALSE;
		if (bEnvironmentBakeReplaced != FALSE)
		{
			EnvironmentSHBakedSource = nullptr;
			EnvironmentPrefilterBakedSource = nullptr;
			EnvironmentPrefilterBakedMean = 0.f;
			bEnvironmentBRDFLUTBaked = FALSE;
		}

		/*
		* The blocks of the renderer's own. They latch the program their layout was read from,
		* and a block does not remember which shader that was - so they are released whenever any
		* shader is replaced. A block with no layout binds nothing and re-initializes from the
		* program it is next used with, so the cost of being wrong here is one rebuild and never a
		* wrong layout.
		*/
		GlobalParameterBlock.ReleaseRenderResources(RRenderResourceManager::GetReleaseDevice());
		IndirectLightingParameterBlock.ReleaseRenderResources(RRenderResourceManager::GetReleaseDevice());
		ShadowMaskParameterBlock.ReleaseRenderResources(RRenderResourceManager::GetReleaseDevice());
		EnvironmentPrefilterParameterBlock.ReleaseRenderResources(RRenderResourceManager::GetReleaseDevice());
		EnvironmentBRDFParameterBlock.ReleaseRenderResources(RRenderResourceManager::GetReleaseDevice());

		/*
		* The modules below cache a program of their own. Each one re-derives it from the instance
		* it holds - the instance is the stable handle - and drops the states it built from the old
		* program, exactly the way this function does for its own.
		*/
		RSkyLightSceneProxy::OnShaderAssetReplaced();
#if ENGINE_EDITOR_ONLY
		if ((bManageDebugWireframe != FALSE) && (DebugWireframePrimitiveManager != nullptr))
		{
			DebugWireframePrimitiveManager->OnShaderAssetReplaced();
		}
		// The overlay belongs to the window renderer: a preview replacing a shader must not
		// reset the main window's overlay state.
		if (IsWindowOutput() != FALSE)
		{
			CImGUIManager::GetManagerSingleton()->OnShaderAssetReplaced();
		}
#endif
	}
	IRRHIPipelineState* RSceneRenderer::ResolveEnginePassPipelineState(const FRenderPass& InPass, const EShaderProgram& InProgram)
	{
		// The state comes from the cache, not from the device directly: that is what pairs the
		// state with the root signature the program's reflection generated, so a pass never
		// draws against a signature its shaders were not compiled for.
		RGraphicsPipelineStateDesc PipelineStateDesc;
		FRenderPassRegistry::FillPipelineStateDesc(InPass.GetPassDesc(), &InProgram, PipelineStateDesc);
		IRRHIPipelineState* PipelineState = PipelineStateCache.GetOrCreateGraphics(PipelineStateDesc);
		if (PipelineState == nullptr)
		{
			// Reported once: a missing state keeps its pass out of the frame silently, which
			// reads exactly like a pass that was skipped on purpose.
			static BOOL32 bReportedMissingState = FALSE;
			if (bReportedMissingState == FALSE)
			{
				bReportedMissingState = TRUE;
				const FRenderPassDesc& PassDescription = InPass.GetPassDesc();
				PE_LOG_ERROR(EString(PE_TEXT("[Renderer] No pipeline state for pass '"))
					+ ((PassDescription.PassName != nullptr) ? EString(PassDescription.PassName) : EString(PE_TEXT("unknown")))
					+ EString(PE_TEXT("'.")));
			}
		}
		return PipelineState;
	}
	void RSceneRenderer::ShutDown()
	{
		// The recorder pool goes first: a worker that is still parked must not observe the
		// device or the frame data after they are released.
		RecordScheduler.Shutdown();
		// Requested views are the renderer's own; they are not in any remove command, so they
		// are unregistered and released here, before the scene teardown.
		ReleaseViewRequests();
		BasePassObject.reset();
		DepthPassObject.reset();
		WaterSurfacePassObject.reset();
		SkyPassObject.reset();
		ShadowMaskPassObject.reset();
		LightingPassObject.reset();
		ForwardPassObject.reset();
		SceneColorCopyPassObject.reset();
		DisplayCopyPassObject.reset();
		DepthLinearPassObject.reset();
		FinalOutputPassObject.reset();
		FrameData.EndFrame();
		FrameData.ReleaseAll();

		// The specular IBL resources and their subresource views go before the device does: the
		// views hand their descriptors back and the textures queue through the device's
		// deferred delete path.
		ReleaseSpecularIBLResources();
		// The offscreen output is a device resource like the bakes above, so it goes before
		// the device does. A window renderer never built one, so this is a no-op there.
		OffscreenOutput.ReleaseGPU(RRenderResourceManager::GetReleaseDevice());
		OffscreenOutputSize = Vector2Int::Zero();

		// The shadow atlases and their slot buffers go with the views that own them, and before the
		// device does: the textures are released through it so the destroy lands after the frames
		// that still reference them.
		ReleaseViewShadowStates();

		// The view data tables hold the scene targets, so they go with the views and before the
		// device does.
		ReleaseViewSceneData();

		// Release pipeline states.
		{
			IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
			// The cached states carry root signatures the device owns, so they go before the
			// device does.
			if (RenderDevice)
			{
				PipelineStateCache.InvalidateAll();
			}

			// Every sampler is a device object; the wrapper only holds the handle.
			for (UINT32 SamplerIndex = 0u; SamplerIndex < RSamplerType::SAMPLER_TYPE_COUNT; SamplerIndex++)
			{
				Samplers[SamplerIndex].ReleaseGPU(RenderDevice);
			}
		}

		{
			// The game side has destroyed its world by the time a renderer is shut down, so the
			// Remove* commands those actors queued are still sitting in the scene's write slot:
			// running them is what unregisters (and deletes) the proxies, and the render thread
			// that would have drained them is gone. Draining both slots here is what makes the
			// scene's own teardown check mean "a proxy nobody removed" instead of "shutdown
			// itself left every proxy registered". The scene is normally drained by its owner's
			// Uninit earlier; this call is the renderer's final guard before it deletes the scene.
			Scene->ClearAll();
			delete Scene;
			Scene = nullptr;
		}

#if ENGINE_EDITOR_ONLY
		{
			// A secondary renderer does not own the debug primitive frame; shutting it down
			// here would tear down state the main view still uses.
			if (bManageDebugWireframe != FALSE)
			{
				DebugWireframePrimitiveManager->ShutDown();
				// The main renderer is the last user of the process wide triangle; the
				// preview renderers are shut down with the editor before this runs.
				RFullScreenTriangle::ReleaseSharedBuffers(RRenderResourceManager::GetReleaseDevice());
			}
		}
#else
		RFullScreenTriangle::ReleaseSharedBuffers(RRenderResourceManager::GetReleaseDevice());
#endif
	}
	RScene* RSceneRenderer::GetRenderScene()
	{
		return Scene;
	}
	void RSceneRenderer::RebuildTargets(UINT32 InWidth, UINT32 InHeight)
	{
		// The views' viewports still hold the old size at this point, so the new one is stated
		// here rather than read back: a target built at the old size would be bound against a
		// viewport of the new size for the frame that follows.
		if (!Scene)
		{
			return;
		}
		const Vector2Int NewSize(static_cast<INT32>(InWidth), static_cast<INT32>(InHeight));
		TArray<RViewProxy*>& ViewProxies = Scene->GetViewProxies().SceneProxies;
		for (INT32 ViewIndex = 0, ViewNum = ViewProxies.Num(); ViewIndex < ViewNum; ViewIndex++)
		{
			RViewProxy* ViewProxy = ViewProxies[ViewIndex];
			// A capture view's size is authored, not the window's; resizing its targets here
			// would bind a viewport neither the component nor its consumer asked for.
			if ((ViewProxy) && (ViewProxy->GetViewKind() != EViewKindType::VIEW_KIND_CAPTURE))
			{
				EnsureViewData(*ViewProxy, NewSize);
			}
		}
	}
	void RSceneRenderer::SetOutputDescription(const FRendererOutputDescription& InOutputDescription)
	{
		OutputDescription = InOutputDescription;
		if (OutputDescription.Type == RRendererOutputType::RENDERER_OUTPUT_WINDOW)
		{
			// A renderer that goes back to the window owns no image of its own, and the
			// target it built belongs to the configuration that is gone.
			OffscreenOutput.ReleaseGPU(RRenderResourceManager::GetReleaseDevice());
			OffscreenOutputSize = Vector2Int::Zero();
		}
	}
	BOOL32 RSceneRenderer::IsWindowOutput() const
	{
		return ((OutputDescription.Type == RRendererOutputType::RENDERER_OUTPUT_WINDOW) ? TRUE : FALSE);
	}
	IRRHITexture* RSceneRenderer::GetOutputColorTexture()
	{
		if ((IsWindowOutput() != FALSE) || (OffscreenOutput.IsRenderResourceValid() == FALSE))
		{
			return nullptr;
		}
		return OffscreenOutput.Texture;
	}
	IRRHITexture* RSceneRenderer::ResolveDeviceOutputTarget(RViewProxy& InView)
	{
		// One owner: the view the frame designated when it built its view set. Every other view
		// gets null, so a second view that names the pass records nothing instead of writing a
		// second copy.
		if (InView.GetUniqueID() != FinalOutputView)
		{
			return nullptr;
		}
		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		if (!RenderDevice)
		{
			return nullptr;
		}
		if (IsWindowOutput() != FALSE)
		{
			return RenderDevice->GetFrameOutput()->GetColorTexture();
		}
		return ResolveOffscreenOutputTarget();
	}
	void RSceneRenderer::InitNewFrame()
	{
		// SwapCommandSlots is called by the GameThread at frame boundary
		// (between WaitForRenderIdle and KickRender) so that here we are
		// guaranteed the front slot is the freshly-published GameThread
		// payload and BackSlot is reserved for the next GameThread tick.

#if ENGINE_EDITOR_ONLY
		// A secondary renderer (the asset preview) does not own the debug primitive frame:
		// draining it here would consume the commands the main view is about to draw.
		if (bManageDebugWireframe != FALSE)
		{
			DebugWireframePrimitiveManager->InitNewFrame();
		}
#endif
		InitRendererSettings();

		// The frame stamp both the view build and the record path use for the data table. It is
		// this renderer's own counter rather than the device frame index, because the view build
		// runs before the device frame begins.
		BuildFrameIndex += 1ull;

		// The world frame starts before the view requests are collected: a feature lapses its
		// per-frame state and submits the root requests the frame pass set is built from.
		if (Scene != nullptr)
		{
			const EGameTimer* GameTimer = EMainManager::GetManagerSingleton()->GetGameTimer();
			FWorldFrameContext Context;
			Context.Scene		= Scene;
			Context.Renderer	= this;
			Context.FrameIndex	= BuildFrameIndex;
			Context.DeltaTime	= ((GameTimer != nullptr) ? static_cast<FLOAT>(GameTimer->GetDeltaTime()) : 0.f);
			Scene->GetWorldRenderManager().BeginWorldFrame(Context);
		}

		// The views a Pass or a render thread system asked for exist before the frame builds
		// its view set, so a capture requested by a pass is collected, culled and recorded in
		// the same frame.
		CollectViewRequests();

		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_INIT_VIEWS);
			InitViews();
		}

		// The light lists are gathered after the views and before the frame's parameters are
		// published, because the counts the gather produces are part of what UpdateGlobalParameters
		// writes. They do not depend on any view: a light list is a global fact, and the per view
		// shadow domains were already culled inside InitViews.
		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_INIT_LIGHTS);
			InitLights();
		}
	}
	void RSceneRenderer::SubmitViewRequest(const FViewRequest& InRequest)
	{
		// A stage body runs after this frame's view set is built, so a request it submits is
		// served by the next frame. That is the one frame latency the request contract states.
		PendingViewRequests.Add(InRequest);
	}
	void RSceneRenderer::ReleaseViewRequest(const UINT64 InKey)
	{
		RViewProxy* ViewProxy = nullptr;
		if (RequestedViews.FindValue(InKey, ViewProxy) == FALSE)
		{
			return;
		}
		RequestedViews.Remove(InKey);
		delete ViewProxy;
	}
	void RSceneRenderer::CollectViewRequests()
	{
		if (Scene == nullptr)
		{
			return;
		}
		TArray<FViewRequest> Requests;
		// The ones a stage body submitted during the previous frame.
		for (UINT32 Index = 0u, Num = PendingViewRequests.Num<UINT32>(); Index < Num; Index++)
		{
			Requests.Add(PendingViewRequests[Index]);
		}
		PendingViewRequests.SetNum(0);

		// The ones the pass objects declare for this frame. A world level pass can ask for a
		// capture view just like an engine tail pass can.
		FViewRequestContext Context;
		Context.Renderer	= this;
		Context.Scene		= Scene;
		Context.FrameIndex	= BuildFrameIndex;
		TArray<const FRenderPass*> PassObjects;
		CollectPassObjects(PassObjects);
		CollectFramePassObjects(PassObjects);
		for (UINT32 Index = 0u, Num = PassObjects.Num<UINT32>(); Index < Num; Index++)
		{
			const FRenderPass* Pass = PassObjects[Index];
			if (Pass != nullptr)
			{
				Pass->DeclareViewRequests(Context, Requests);
			}
		}
		ApplyViewRequests(Requests);
	}
	void RSceneRenderer::ApplyViewRequests(const TArray<FViewRequest>& InRequests)
	{
		if (Scene == nullptr)
		{
			return;
		}
		for (UINT32 Index = 0u, Num = InRequests.Num<UINT32>(); Index < Num; Index++)
		{
			const FViewRequest& Request = InRequests[Index];
			if (Request.Key == 0ull)
			{
				continue;
			}
			RViewProxy* ViewProxy = nullptr;
			if (RequestedViews.FindValue(Request.Key, ViewProxy) == FALSE)
			{
				ViewProxy = nullptr;
			}
			if (ViewProxy == nullptr)
			{
				// One proxy per request, reused across frames so its targets and its parameter
				// block survive while the request stays idle. The renderer owns it; it is not
				// part of the scene's component driven view list.
				ViewProxy = new RViewProxy();
				RequestedViews.Add(Request.Key, ViewProxy);
			}
			ViewProxy->SetViewDescription(Request.Description);
			if (Request.bRequestRender != FALSE)
			{
				ViewProxy->RequestRender();
			}
		}
	}
	void RSceneRenderer::CollectRenderViews(TArray<RViewProxy*>& OutViews) const
	{
		OutViews.SetNum(0);
		if (Scene != nullptr)
		{
			TArray<RViewProxy*>& SceneViews = Scene->GetViewProxies().SceneProxies;
			for (INT32 ViewIndex = 0, ViewNum = SceneViews.Num(); ViewIndex < ViewNum; ViewIndex++)
			{
				if (SceneViews[ViewIndex] != nullptr)
				{
					OutViews.Add(SceneViews[ViewIndex]);
				}
			}
		}
		for (TMap<UINT64, RViewProxy*>::TConstIterator It = RequestedViews.Begin(); It != RequestedViews.End(); It++)
		{
			if (It->second != nullptr)
			{
				OutViews.Add(It->second);
			}
		}
	}
	void RSceneRenderer::ReleaseViewRequests()
	{
		for (TMap<UINT64, RViewProxy*>::TIterator It = RequestedViews.Begin(); It != RequestedViews.End(); It++)
		{
			delete It->second;
		}
		RequestedViews.Empty();
		PendingViewRequests.SetNum(0);
	}
	void RSceneRenderer::Render()
	{
		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		if (!RenderDevice)
		{
			return;
		}

		// The proxies a frame draws bind their engine blocks through the renderer published
		// here. Saving and restoring the previous one is what keeps the ambient handle
		// meaningful for whichever renderer records next: a secondary renderer (the asset
		// preview) publishes itself while it records, and the main scene records after it.
		RSceneRenderer* PreviousActiveRenderer = EMainManager::GetManagerSingleton()->GetActiveSceneRenderer();
		EMainManager::GetManagerSingleton()->SetActiveSceneRenderer(this);

		// The GPU profiler's frame slot is process wide and the window renderer owns it. An
		// offscreen renderer records inside the same device frame, so its passes are not part
		// of that slice and are dropped instead of charged to it.
		EGPUProfiler::GetManagerSingleton()->SetPassRecordingEnabled(static_cast<BOOL8>(IsWindowOutput()));

		const EGameTimer* GameTimer = EMainManager::GetManagerSingleton()->GetGameTimer();
		const FLOAT FrameDeltaTime = ((GameTimer != nullptr) ? static_cast<FLOAT>(GameTimer->GetDeltaTime()) : 0.f);
		FrameData.BeginFrame(RenderDevice->GetCurrentFrameIndex(), FrameDeltaTime);
		FrameData.SetRenderDevice(RenderDevice);
		FrameData.SetViewRequests(&RequestedViews);
		RecordScheduler.BeginFrame(FrameData);

		// Skeletal palette work is a render-thread fact, so aggregate it here rather than
		// reaching into proxies from the game thread. One pass over the current primitives;
		// the counters are published with the rest of the frame's work counts.
		FAnimationPaletteStats AnimationPaletteStats;
		UINT32 CompactAnimationCharacters = 0u;
		UINT32 DenseAnimationCharacters = 0u;
		if (Scene)
		{
			const TArray<RPrimitiveSceneProxy*>& Primitives = Scene->GetPrimitives();
			for (UINT32 PrimitiveIndex = 0u, PrimitiveNum = Primitives.Num<UINT32>(); PrimitiveIndex < PrimitiveNum; PrimitiveIndex++)
			{
				const RPrimitiveSceneProxy* Primitive = Primitives[PrimitiveIndex];
				FAnimationPaletteStats PrimitiveStats;
				if ((Primitive) && (Primitive->GetAnimationPaletteStats(PrimitiveStats)))
				{
					AnimationPaletteStats.ActiveEntryNum += PrimitiveStats.ActiveEntryNum;
					AnimationPaletteStats.TotalEntryNum += PrimitiveStats.TotalEntryNum;
					AnimationPaletteStats.RebuildCount += PrimitiveStats.RebuildCount;
					if (PrimitiveStats.bCompact != FALSE)
					{
						CompactAnimationCharacters += 1u;
					}
					else
					{
						DenseAnimationCharacters += 1u;
					}
				}
			}
		}
		PE_PROFILE_COUNTER(PROFILER_COUNTER_ANIM_PALETTE_ACTIVE, AnimationPaletteStats.ActiveEntryNum);
		PE_PROFILE_COUNTER(PROFILER_COUNTER_ANIM_PALETTE_TOTAL, AnimationPaletteStats.TotalEntryNum);
		PE_PROFILE_COUNTER(PROFILER_COUNTER_ANIM_PALETTE_REBUILDS, AnimationPaletteStats.RebuildCount);
		PE_PROFILE_COUNTER(PROFILER_COUNTER_ANIM_PALETTE_COMPACT_CHARACTERS, CompactAnimationCharacters);
		PE_PROFILE_COUNTER(PROFILER_COUNTER_ANIM_PALETTE_DENSE_CHARACTERS, DenseAnimationCharacters);

		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_SETUP);

			// The per view light lists, encoded and uploaded once the pass states above are known.
			UploadLightListsForViews();

			// Per frame values. A no-op until the first draw gives the block a layout.
			UpdateGlobalParameters();
		}

		// Prepare: the world level passes first. Their state is what a view pass such as the
		// water surface reads while it collects its items, so they cannot run after it.
		PassStatePlan.Reset();
		FramePassInstances.SetNum(0);
		WorldPassInstances.SetNum(0);
		TArray<FPassViewInstance>& PassInstances = FramePassInstances;
		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_PREPARE_FRAME);
			{
				PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_PREPARE_WORLD);
				BuildFramePassInstances(WorldPassInstances);
				PrepareFramePasses(WorldPassInstances);
			}
			{
				PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_PREPARE_BUILD_INSTANCES);
				BuildPassInstances(PassInstances);
			}
			{
				PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_PREPARE_INSTANCES);
				PreparePassInstances(PassInstances);
			}
			FrameData.EndPrepare();
		}

		// From here the frame records: stage sync and task streams, the tail passes and the
		// packet assembly. The prepare above is measured separately, so this row is the actual
		// serialization cost the render thread pays.
		PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_RECORD);

		// Record the shadow stage: its sync list carries the frame's GPU setup and the atlas
		// transitions, then every recorder runs its share of the caster items.
		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_SHADOWS);
			TArray<FRecordTask> ShadowTasks;
			BuildStageTasks(PassInstances, ERenderPassStageType::RENDER_PASS_STAGE_SHADOW, ShadowTasks);
			RecordScheduler.ExecuteStage(ERenderPassStageType::RENDER_PASS_STAGE_SHADOW, ShadowTasks
				, [this](IRCommandList* InList) -> void
				{
					RecordStageSync(ERenderPassStageType::RENDER_PASS_STAGE_SHADOW, InList);
					RecordWorldPassesAtStage(InList, ERenderPassStageType::RENDER_PASS_STAGE_SHADOW);
				});
		}

		// Record the base stage: the GBuffer transitions and clears, then the base items.
		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_BASE_PASS);
			TArray<FRecordTask> BaseTasks;
			BuildStageTasks(PassInstances, ERenderPassStageType::RENDER_PASS_STAGE_BASE, BaseTasks);
			RecordScheduler.ExecuteStage(ERenderPassStageType::RENDER_PASS_STAGE_BASE, BaseTasks
				, [this](IRCommandList* InList) -> void
				{
					RecordStageSync(ERenderPassStageType::RENDER_PASS_STAGE_BASE, InList);
					RecordWorldPassesAtStage(InList, ERenderPassStageType::RENDER_PASS_STAGE_BASE);
				});
		}

		// The engine driven tail records on the frame tail scope and executes after every item
		// list. The scope names the intent; the back-end picks the list and its record mode, so
		// this call is the same on a single-list back-end and a multi-list one.
		IRCommandList* MainList = RenderDevice->AcquireCommandList(ERHIRecordScopeType::RHI_RECORD_SCOPE_FRAME_TAIL);
		if (MainList)
		{
			CurrentCommandList = MainList;
			{
				PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_FINAL_OUTPUT);
				RecordTailPasses(MainList);
			}

			// Close the GPU profile frame before submit so the readback is queued to fill in by
			// the time the frame's fence retires.
			if (IsWindowOutput() != FALSE)
			{
				PE_GPU_PROFILER_END_FRAME(MainList);
			}
			MainList->Close();
			CurrentCommandList = nullptr;
		}

		TArray<IRCommandList*> AllLists = RecordScheduler.GetRecordedLists();
		if (MainList)
		{
			AllLists.Add(MainList);
		}
		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_SUBMIT_PACKET);
			RenderDevice->AppendFrameCommandLists(AllLists.GetData(), AllLists.Num<UINT32>());
		}

		RecordScheduler.EndFrame();
		FrameData.EndFrame();

		// The next renderer to record publishes itself, and the one after that restores this
		// value in turn; keeping it in step is what makes the handle describe the renderer
		// whose frame is current instead of whichever recorded last.
		EMainManager::GetManagerSingleton()->SetActiveSceneRenderer(PreviousActiveRenderer);
	}
	FItemPass::FItemPass(const FRenderPassDesc& InPassDesc)
		: FRenderPass(InPassDesc)
	{
	}
	void FItemPass::CollectItems(const FPassViewContext& InContext, const RViewWorkList& InViewList
		, TArray<FPassItem>& OutItems) const
	{
		FRenderPass::CollectItems(InContext, InViewList, OutItems);
		SortItems(InContext, OutItems);
	}
	BOOL32 FItemPass::IsItemParallel() const
	{
		// The order is decided while collecting, before the scheduler splits the range, so a
		// reordering pass still splits - except the translucent one, which overrides this.
		return TRUE;
	}
	void FItemPass::SortItems(const FPassViewContext& InContext, TArray<FPassItem>& InOutItems) const
	{
		// Opaque geometry is order independent. A pass whose blending needs an order overrides.
		(void)InContext;
		(void)InOutItems;
	}
	void FItemPass::Dispatch(FPassViewContext& InContext) const
	{
		// One pass record per dispatch: a pass split across recorders produces one per recorder
		// and the profiler sums them by name for the frame.
		PE_GPU_PROFILER_SCOPE(InContext.CommandList, GetPassDesc().PassName);
		InContext.BeginRender();
		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_RECORD_ITEMS);
			InContext.ForEachWorkItem([&InContext](const FPassItem& InItem) -> void
			{
				if (InItem.WorkItem)
				{
					InItem.WorkItem->RecordPassItem(InContext, InItem);
				}
			});
		}
		InContext.EndRender();
	}

	FWaterSurfacePass::FWaterSurfacePass()
		: FItemPass(FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_WATER_SURFACE))
	{
	}
	void FWaterSurfacePass::CollectItems(const FPassViewContext& InContext, const RViewWorkList& InViewList
		, TArray<FPassItem>& OutItems) const
	{
		// The world output status is the pass level gate: off, paused without a frozen image,
		// or not prepared yet collects nothing before any body is touched.
		RScene* RenderScene = ((InContext.Renderer != nullptr) ? InContext.Renderer->GetRenderScene() : nullptr);
		const FWorldOutputStatus Status = ((RenderScene != nullptr)
			? RenderScene->GetWorldRenderManager().GetOutputStatus(GetWaterSimulationOutputKey())
			: FWorldOutputStatus());
		if (Status.bHasDrawableOutput == FALSE)
		{
			OutItems.SetNum(0);
			return;
		}

		FRenderPass::CollectItems(InContext, InViewList, OutItems);

		// The body's prepared state is the gate: an invalid body has no image this frame, while
		// a disabled one keeps the image it last produced, so it still passes.
		for (UINT32 Index = 0u; Index < OutItems.Num<UINT32>();)
		{
			const RWaterBodySceneProxy* Body = static_cast<const RWaterBodySceneProxy*>(OutItems[Index].WorkItem);
			if ((Body == nullptr) || (Body->GetBody().IsSimulationValid() == FALSE))
			{
				OutItems.RemoveAt(Index);
				continue;
			}
			Index++;
		}
		SortItems(InContext, OutItems);
	}
	void FWaterSurfacePass::SortItems(const FPassViewContext& InContext, TArray<FPassItem>& InOutItems) const
	{
		if ((!InContext.View) || (InOutItems.Num<UINT32>() < 2u))
		{
			return;
		}
		// Alpha blending is not commutative, so the items go back to front. The primitive
		// bounds centre is enough for water surfaces, which are large flat patches.
		const Vector3 ViewLocation = InContext.View->GetWorldLocation();
		std::sort(InOutItems.GetData(), InOutItems.GetData() + InOutItems.Num<UINT32>()
			, [&ViewLocation](const FPassItem& InLeft, const FPassItem& InRight) -> BOOL32
			{
				const Vector3 LeftLocation = ((InLeft.WorkItem != nullptr) ? InLeft.WorkItem->GetWorldLocation() : Vector3::Zero());
				const Vector3 RightLocation = ((InRight.WorkItem != nullptr) ? InRight.WorkItem->GetWorldLocation() : Vector3::Zero());
				const Vector3 LeftDelta = LeftLocation - ViewLocation;
				const Vector3 RightDelta = RightLocation - ViewLocation;
				const FLOAT LeftDistance = (LeftDelta.x * LeftDelta.x) + (LeftDelta.y * LeftDelta.y) + (LeftDelta.z * LeftDelta.z);
				const FLOAT RightDistance = (RightDelta.x * RightDelta.x) + (RightDelta.y * RightDelta.y) + (RightDelta.z * RightDelta.z);
				return ((LeftDistance > RightDistance) ? TRUE : FALSE);
			});
	}

	// ---- engine driven tail passes ----




	FDirectionalShadowMaskPass::FDirectionalShadowMaskPass(RSceneRenderer* InRenderer)
		: FRenderPass(FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_DIRECTIONAL_SHADOW_MASK))
		, Renderer(InRenderer)
	{
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("FDirectionalShadowMaskPass: a pass needs its renderer.")), (Renderer != nullptr));
	}
	void FDirectionalShadowMaskPass::Dispatch(FPassViewContext& InContext) const
	{
		Renderer->RecordDirectionalShadowMaskPass(InContext);
	}

	FLightingPass::FLightingPass(RSceneRenderer* InRenderer)
		: FRenderPass(FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_LIGHTING))
		, Renderer(InRenderer)
	{
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("FLightingPass: a pass needs its renderer.")), (Renderer != nullptr));
	}
	void FLightingPass::Dispatch(FPassViewContext& InContext) const
	{
		Renderer->RecordLightingPass(InContext);
	}

	FForwardPass::FForwardPass(RSceneRenderer* InRenderer)
		: FRenderPass(FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_FORWARD))
		, Renderer(InRenderer)
	{
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("FForwardPass: a pass needs its renderer.")), (Renderer != nullptr));
	}
	void FForwardPass::Dispatch(FPassViewContext& InContext) const
	{
		Renderer->RecordForwardPass(InContext);
	}

	FSceneColorCopyPass::FSceneColorCopyPass(RSceneRenderer* InRenderer)
		: FRenderPass(FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_SCENE_COLOR_COPY))
		, Renderer(InRenderer)
	{
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("FSceneColorCopyPass: a pass needs its renderer.")), (Renderer != nullptr));
	}
	void FSceneColorCopyPass::Dispatch(FPassViewContext& InContext) const
	{
		Renderer->RecordSceneColorCopyPass(InContext);
	}

	FDisplayCopyPass::FDisplayCopyPass(RSceneRenderer* InRenderer)
		: FRenderPass(FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_DISPLAY_COPY))
		, Renderer(InRenderer)
	{
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("FDisplayCopyPass: a pass needs its renderer.")), (Renderer != nullptr));
	}
	void FDisplayCopyPass::Dispatch(FPassViewContext& InContext) const
	{
		Renderer->RecordDisplayCopyPass(InContext);
	}

	FDepthLinearPass::FDepthLinearPass(RSceneRenderer* InRenderer)
		: FRenderPass(FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_DEPTH_LINEAR))
		, Renderer(InRenderer)
	{
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("FDepthLinearPass: a pass needs its renderer.")), (Renderer != nullptr));
	}
	void FDepthLinearPass::Dispatch(FPassViewContext& InContext) const
	{
		Renderer->RecordDepthLinearPass(InContext);
	}

	FFinalOutputPass::FFinalOutputPass(RSceneRenderer* InRenderer)
		: FRenderPass(FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_FINAL_OUTPUT))
		, Renderer(InRenderer)
	{
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("FFinalOutputPass: a pass needs its renderer.")), (Renderer != nullptr));
	}
	void FFinalOutputPass::Dispatch(FPassViewContext& InContext) const
	{
		Renderer->RecordFinalOutputPass(InContext);
	}

	void RSceneRenderer::BuildShadowInstances(RViewProxy& InParentView, TArray<FPassViewInstance>& OutInstances)
	{
		RViewShadowState** ShadowStatePtr = ViewShadowStates.FindValueAsPtr(InParentView.GetUniqueID());
		if ((ShadowStatePtr == nullptr) || (*ShadowStatePtr == nullptr) || ((*ShadowStatePtr)->bBuiltThisFrame == FALSE))
		{
			return;
		}
		RViewShadowState* ShadowState = *ShadowStatePtr;
		IRRHITexture* AtlasTexture = ShadowState->Atlas.GetTexture();
		if (AtlasTexture == nullptr)
		{
			return;
		}
		for (UINT32 ShadowIndex = 0u, ShadowNum = ShadowState->ShadowViews.Num<UINT32>(); ShadowIndex < ShadowNum; ShadowIndex++)
		{
			RShadowViewProxy* ShadowView = ShadowState->ShadowViews[ShadowIndex];
			if ((ShadowView == nullptr) || (ShadowView->IsUsedThisFrame() == FALSE))
			{
				continue;
			}
			// The tile is the view's depth data, exposed through the view's own domain rather
			// than allocated by the table; the instance builder resolves it like any target.
			ShadowView->SetDepthTarget(AtlasTexture);
			EnsureViewData(*ShadowView);
			if (DepthPassObject->ShouldUseView(*ShadowView) == FALSE)
			{
				continue;
			}
			FPassViewInstance ShadowInstance;
			if (BuildItemPassInstance(*DepthPassObject, *ShadowView, ShadowView->GetViewDataTable()
				, ShadowInstance, ERenderPassStageType::RENDER_PASS_STAGE_SHADOW) != FALSE)
			{
				OutInstances.Add(ShadowInstance);
			}
		}
	}
	void RSceneRenderer::BuildPassInstances(TArray<FPassViewInstance>& OutInstances)
	{
		OutInstances.SetNum(0);
		if (!Scene)
		{
			return;
		}

		// Scene views: every enabled pass of the view, in the dependency-closed order. Only a
		// pass that selects work from the visible list gets an instance; an engine driven pass
		// resolves its own targets inside Dispatch. A view's shadow views are built inside its
		// own iteration, because their depth belongs to that view's shadow state.
		TArray<const FRenderPass*> ViewPasses;
		TArray<RViewProxy*> ViewProxies;
		CollectRenderViews(ViewProxies);
		for (INT32 ViewIndex = 0, ViewNum = ViewProxies.Num(); ViewIndex < ViewNum; ViewIndex++)
		{
			RViewProxy* ViewProxy = ViewProxies[ViewIndex];
			// A view that records no frame this time builds no instance; its prepared items
			// would otherwise reach the stage tasks and draw an image nobody asked for.
			if ((!ViewProxy) || (ViewProxy->ShouldRenderThisFrame() == FALSE))
			{
				continue;
			}

			// The view's shadow views. Their depth pass runs in SHADOW, before this view's own
			// base stage, and each one draws into its parent atlas tile through its external
			// depth data.
			{
				PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_PREPARE_ENSURE_VIEW_DATA);
				BuildShadowInstances(*ViewProxy, OutInstances);
			}

			BuildViewPassSet(*ViewProxy, ViewPasses);
			if (ViewPasses.Num<UINT32>() == 0u)
			{
				continue;
			}
			const EViewport& Viewport = ViewProxy->GetRenderViewport();
			{
				PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_PREPARE_ENSURE_VIEW_DATA);
				EnsureViewDataForPasses(*ViewProxy, ViewPasses
					, Vector2Int(static_cast<INT32>(Viewport.Width), static_cast<INT32>(Viewport.Height)));
			}
			FRenderDataTable& ViewData = ViewProxy->GetViewDataTable();
			for (UINT32 PassIndex = 0u; PassIndex < ViewPasses.Num<UINT32>(); PassIndex++)
			{
				const FRenderPass* Pass = ViewPasses[PassIndex];
				const FRenderPassDesc& PassDesc = Pass->GetPassDesc();
				if (PassDesc.Stage == ERenderPassStageType::RENDER_PASS_STAGE_SHADOW)
				{
					continue;
				}
				if (PassReadsVisibleWorkList(PassDesc) == FALSE)
				{
					continue;
				}
				FPassViewInstance Instance;
				if (BuildItemPassInstance(*Pass, *ViewProxy, ViewData, Instance, PassDesc.Stage) != FALSE)
				{
					OutInstances.Add(Instance);
				}
			}
		}
	}

	void RSceneRenderer::PreparePassInstances(TArray<FPassViewInstance>& InOutInstances)
	{
		UINT32 ShadowItemNum = 0u;
		UINT32 BaseItemNum = 0u;
		UINT32 ShadowViewNum = 0u;
		for (UINT32 InstanceIndex = 0u, InstanceNum = InOutInstances.Num<UINT32>(); InstanceIndex < InstanceNum; InstanceIndex++)
		{
			FPassViewInstance& Instance = InOutInstances[InstanceIndex];
			if ((!Instance.Pass) || (!Instance.View) || (!Instance.ViewData))
			{
				continue;
			}
			FPassViewContext Context;
			Context.View		= Instance.View;
			Context.ViewData	= Instance.ViewData;
			Context.FrameData	= &FrameData;
			Context.PassDesc	= &(Instance.Pass->GetPassDesc());
			Context.Targets		= Instance.Targets;
			Context.SceneData	= &(Instance.View->GetViewDataTable());
			Context.FrameSceneData = &(FrameData.GetFrameDataTable());
			Context.Renderer	= this;
			// The item passes read the view's visible work list through its data table, which is
			// what makes the list a piece of view data instead of a member every pass reaches for.
			RViewWorkList* VisibleWorkList = Context.GetWorkListByKey(FVisibleWorkListId::GetKey());
			if (VisibleWorkList != nullptr)
			{
				PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_PREPARE_COLLECT);
				Instance.Pass->CollectItems(Context, *VisibleWorkList, Instance.Items);
			}
			{
				PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_PREPARE_ITEMS);
				Instance.Pass->PrepareItems(FrameData, Instance.Items);
			}

			// The view and global blocks are consumed by the engine tail as well as by the item
			// draws. An empty view produces no item, so the block is ensured here against the
			// engine program that declares it. Both calls are no-ops once the layout exists.
			IRRHIDevice* RenderDevice = FrameData.GetRenderDevice();
			const EShaderProgram* FallbackProgram = ((SceneLightingProgram) ? SceneLightingProgram : FullScreenProgram);
			if ((RenderDevice) && (FallbackProgram))
			{
				PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_PREPARE_ENSURE_BLOCKS);
				EnsureGlobalParameterBlock(RenderDevice, *FallbackProgram);
				Instance.View->EnsureParameterBlock(RenderDevice, *FallbackProgram);
			}
			if (Instance.Stage == ERenderPassStageType::RENDER_PASS_STAGE_SHADOW)
			{
				ShadowItemNum += Instance.Items.Num<UINT32>();
				ShadowViewNum += 1u;
			}
			else if (Instance.Stage == ERenderPassStageType::RENDER_PASS_STAGE_BASE)
			{
				BaseItemNum += Instance.Items.Num<UINT32>();
			}
		}
		PE_PROFILE_COUNTER(PROFILER_COUNTER_SHADOW_DRAW_CALLS, ShadowItemNum);
		PE_PROFILE_COUNTER(PROFILER_COUNTER_BASE_DRAW_CALLS, BaseItemNum);
		PE_PROFILE_COUNTER(PROFILER_COUNTER_SHADOW_VIEW_NUM, ShadowViewNum);
		PE_PROFILE_COUNTER(PROFILER_COUNTER_PASS_INSTANCE_NUM, InOutInstances.Num<UINT32>());
	}

	void RSceneRenderer::BuildStageTasks(const TArray<FPassViewInstance>& InInstances, const ERenderPassStageType InStage
		, TArray<FRecordTask>& OutTasks) const
	{
		// A task is a half open item range. A view with many casters is split so one huge view
		// cannot leave every other recorder idle; a small view stays one task.
		const UINT32 ItemChunk = 256u;
		for (UINT32 InstanceIndex = 0u, InstanceNum = InInstances.Num<UINT32>(); InstanceIndex < InstanceNum; InstanceIndex++)
		{
			const FPassViewInstance& Instance = InInstances[InstanceIndex];
			if ((!Instance.Pass) || (Instance.Stage != InStage))
			{
				continue;
			}
			const UINT32 ItemNum = Instance.Items.Num<UINT32>();
			if (ItemNum == 0u)
			{
				continue;
			}
			if ((Instance.Pass->IsItemParallel() == FALSE) || (ItemNum <= ItemChunk))
			{
				FRecordTask Task;
				Task.Pass		= Instance.Pass;
				Task.Instance	= &InInstances[InstanceIndex];
				Task.ItemBegin	= 0u;
				Task.ItemEnd	= ItemNum;
				OutTasks.Add(Task);
				continue;
			}
			for (UINT32 ItemBegin = 0u; ItemBegin < ItemNum; ItemBegin += ItemChunk)
			{
				FRecordTask Task;
				Task.Pass		= Instance.Pass;
				Task.Instance	= &InInstances[InstanceIndex];
				Task.ItemBegin	= ItemBegin;
				Task.ItemEnd	= EMath::Min(ItemBegin + ItemChunk, ItemNum);
				OutTasks.Add(Task);
			}
		}
	}

	void RSceneRenderer::RecordStageSync(const ERenderPassStageType InStage, IRCommandList* InCommandList)
	{
		if ((!InCommandList) || (!Scene))
		{
			return;
		}

		if (InStage == ERenderPassStageType::RENDER_PASS_STAGE_SHADOW)
		{
			// The first executed stage opens the GPU profile frame. Only the window renderer
			// owns that frame: an offscreen renderer records inside the same device frame and
			// must not advance the process wide slot.
			if (IsWindowOutput() != FALSE)
			{
				PE_GPU_PROFILER_BEGIN_FRAME(InCommandList);
			}
			// The environment bakes and the renderer wide sampler table are recorded here:
			// they must run before any draw that samples them, and this list executes before
			// the whole frame's item lists.
			CurrentCommandList = InCommandList;
			for (UINT32 SamplerIndex = 0u; SamplerIndex < RSamplerType::SAMPLER_TYPE_COUNT; SamplerIndex++)
			{
				IRRHISampler* SamplerPtr = Samplers[SamplerIndex].Sampler;
				if (!SamplerPtr)
				{
					continue;
				}
				InCommandList->SetSampler(ERHIShaderStage::RHI_SHADER_STAGE_VERTEX, SamplerIndex, SamplerPtr);
				InCommandList->SetSampler(ERHIShaderStage::RHI_SHADER_STAGE_PIXEL, SamplerIndex, SamplerPtr);
				InCommandList->SetSampler(ERHIShaderStage::RHI_SHADER_STAGE_COMPUTE, SamplerIndex, SamplerPtr);
			}
			RenderEnvironmentSH();
			RenderEnvironmentBRDFLUT();
			RenderEnvironmentPrefilter();
			CurrentCommandList = nullptr;
		}

		const FPassStageState& StageState = PassStatePlan.GetStages()[static_cast<UINT32>(InStage)];
		for (UINT32 TransitionIndex = 0u, TransitionNum = StageState.Transitions.Num<UINT32>(); TransitionIndex < TransitionNum; TransitionIndex++)
		{
			const FRHITransition& Transition = StageState.Transitions[TransitionIndex];
			if (!Transition.Resource)
			{
				continue;
			}
			InCommandList->SetResourceState(Transition.Resource, Transition.After);
		}
		for (UINT32 ClearIndex = 0u, ClearNum = StageState.Clears.Num<UINT32>(); ClearIndex < ClearNum; ClearIndex++)
		{
			const FRHIClear& Clear = StageState.Clears[ClearIndex];
			IRRHITexture* Target = static_cast<IRRHITexture*>(Clear.Resource);
			if ((!Target) || (Target->GetResourceType() != ERHIResourceTypeTag::RHI_RESOURCE_TYPE_TEXTURE))
			{
				continue;
			}
			if (Clear.ClearFlags == 0u)
			{
				InCommandList->ClearRenderTarget(Target, Clear.ClearColor);
			}
			else
			{
				InCommandList->ClearDepthStencil(Target, Clear.ClearFlags, Clear.ClearDepth, Clear.ClearStencil);
			}
		}
	}

	void RSceneRenderer::RecordSceneColorCopyPass(FPassViewContext& InContext)
	{
		if ((InContext.CommandList == nullptr) || (InContext.SceneData == nullptr))
		{
			return;
		}
		FRenderDataTable& ViewData = *(InContext.SceneData);
		IRRHITexture* CopyTarget = InContext.GetTexture<FSceneColorCopyTag>();
		IRRHITexture* SceneColorSource = InContext.GetTexture<FSceneColorTag>();
		IRRHIPipelineState* CopyState = ((SceneColorCopyProgram != nullptr)
			? ResolveEnginePassPipelineState(*SceneColorCopyPassObject.get(), *SceneColorCopyProgram)
			: nullptr);
		ViewData.MarkWritten(FSceneColorCopyId::GetKey(), FALSE);

		// The copy exists for the draw that samples it. When the translucent pass of this view
		// selected no work there is no consumer, and the frame pays for no copy.
		BOOL32 bHasConsumer = FALSE;
		for (UINT32 InstanceIndex = 0u, InstanceNum = FramePassInstances.Num<UINT32>(); InstanceIndex < InstanceNum; InstanceIndex++)
		{
			FPassViewInstance& Candidate = FramePassInstances[InstanceIndex];
			if ((Candidate.Pass == WaterSurfacePassObject.get()) && (Candidate.View == InContext.View)
				&& (Candidate.Items.Num<UINT32>() > 0u))
			{
				bHasConsumer = TRUE;
				break;
			}
		}
		if (bHasConsumer == FALSE)
		{
			return;
		}
		if ((CopyState == nullptr) || (SceneColorCopyProgram == nullptr)
			|| (CopyTarget == nullptr) || (SceneColorSource == nullptr))
		{
			// A consumer exists, so a missing piece is a real gap rather than "no work".
			// Reported once: a frame without the copy repeats this every frame.
			static BOOL32 bReportedCopyUnavailable = FALSE;
			if (bReportedCopyUnavailable == FALSE)
			{
				bReportedCopyUnavailable = TRUE;
				PE_LOG_ERROR(EString(PE_TEXT("[Renderer] SceneColorCopy has a consumer but cannot record: state "))
					+ ((CopyState != nullptr) ? EString(PE_TEXT("ok")) : EString(PE_TEXT("missing")))
					+ EString(PE_TEXT(", program "))
					+ ((SceneColorCopyProgram != nullptr) ? EString(PE_TEXT("ok")) : EString(PE_TEXT("missing")))
					+ EString(PE_TEXT(", target "))
					+ ((CopyTarget != nullptr) ? EString(PE_TEXT("ok")) : EString(PE_TEXT("missing")))
					+ EString(PE_TEXT(", source "))
					+ ((SceneColorSource != nullptr) ? EString(PE_TEXT("ok")) : EString(PE_TEXT("missing")))
					+ EString(PE_TEXT(".")));
			}
			return;
		}

		// The material samples the scene colour behind the surface, and a draw cannot sample the
		// target it writes, so the colour is copied into the view's linear copy target first.
		// The copy stays in scene referred luminance so the material can blend it with its own
		// scattering term before the display transform.
		FPassTargets Targets;
		Targets.RenderTargetCount		= 1u;
		Targets.RenderTargets[0]		= CopyTarget;
		Targets.RenderTargetLoadOps[0]	= ERHILoadOp::RHI_LOAD_OP_DONT_CARE;
		Targets.Viewport = InContext.View->GetRenderViewport();
		const EViewport& Viewport = Targets.Viewport;
		Targets.Scissor = ERect(Viewport.TopLeftX, Viewport.TopLeftY, Viewport.TopLeftX + Viewport.Width, Viewport.TopLeftY + Viewport.Height);

		// The copy reads the scene colour and writes the copy target. Both are declared; the
		// RHI decides whether a transition is needed.
		InContext.CommandList->SetResourceState(SceneColorSource, ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);
		InContext.CommandList->SetResourceState(CopyTarget, ERHIResourceState::RHI_RESOURCE_STATE_RENDER_TARGET);
		InContext.BeginRender(Targets, PE_TEXT("SceneColorCopy"));
		{
			EShaderParameterSet Parameters;
			Parameters.SetTexture(EName(), EName(PE_TEXT("CopySourceTexture")), SceneColorSource);
			DrawFullScreen(InContext.CommandList, *SceneColorCopyProgram, CopyState, InContext.View, nullptr
				, Parameters, EName(SHADER_BINDING_SCOPE_COPY));
		}
		InContext.EndRender();

		// The material samples it next; the RHI cannot know that from the pass.
		InContext.CommandList->SetResourceState(CopyTarget, ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);
		ViewData.MarkWritten(FSceneColorCopyId::GetKey(), TRUE);
	}

	void FWaterSurfacePass::Dispatch(FPassViewContext& InContext) const
	{
		if (InContext.CommandList == nullptr)
		{
			return;
		}
		// The base dispatch opens the pass record under this pass's registry name.
		FItemPass::Dispatch(InContext);
	}

	void RSceneRenderer::RecordWorldPassesAtStage(IRCommandList* InCommandList, const ERenderPassStageType InStage)
	{
		if ((InCommandList == nullptr) || (Scene == nullptr))
		{
			return;
		}
		// A world pass belongs to no view, so no view block is current while it records.
		CurrentViewProxy = nullptr;
		for (UINT32 Index = 0u, Num = WorldPassInstances.Num<UINT32>(); Index < Num; Index++)
		{
			const FFramePassInstance& WorldInstance = WorldPassInstances[Index];
			if ((WorldInstance.Pass == nullptr) || (WorldInstance.Stage != InStage))
			{
				continue;
			}
			FPassViewContext PassContext;
			PassContext.FrameData		= &FrameData;
			PassContext.FrameSceneData	= &(FrameData.GetFrameDataTable());
			PassContext.Renderer		= this;
			PassContext.CommandList		= InCommandList;
			PassContext.RecorderIndex	= 0u;
			PassContext.FrameIndex		= FrameData.GetFrameIndex();
			PassContext.StateCache.CommandList = InCommandList;
			WorldInstance.Pass->Dispatch(PassContext);
		}
	}

	void RSceneRenderer::RecordViewTailPasses(IRCommandList* InCommandList)
	{
		if ((!InCommandList) || (!Scene))
		{
			return;
		}
		TArray<RViewProxy*> ViewProxies;
		CollectRenderViews(ViewProxies);

		// The views that record a frame, with the pass set each runs. A view that does not
		// record (an idle capture view) contributes nothing.
		TArray<RViewProxy*> RenderViews;
		TArray<TArray<const FRenderPass*>> ViewPassSets;
		for (INT32 ViewIndex = 0, ViewNum = ViewProxies.Num(); ViewIndex < ViewNum; ViewIndex++)
		{
			RViewProxy* ViewProxy = ViewProxies[ViewIndex];
			if ((ViewProxy == nullptr) || (ViewProxy->ShouldRenderThisFrame() == FALSE))
			{
				continue;
			}
			TArray<const FRenderPass*>& ViewPasses = ViewPassSets.AddDefaultGetRef();
			BuildViewPassSet(*ViewProxy, ViewPasses);
			if (ViewPasses.Num<UINT32>() == 0u)
			{
				ViewPassSets.Pop();
				continue;
			}
			RenderViews.Add(ViewProxy);
		}

		// Stage major: every pass of one stage across every view runs before the next stage, so
		// a pass that consumes another view's output is recorded after the stage producing it.
		// The item stages (shadow, base) already ran on their own lists.
		for (UINT32 StageIndex = static_cast<UINT32>(ERenderPassStageType::RENDER_PASS_STAGE_DEPTH_LINEAR)
			; StageIndex < static_cast<UINT32>(ERenderPassStageType::RENDER_PASS_STAGE_COUNT); StageIndex++)
		{
			const ERenderPassStageType Stage = static_cast<ERenderPassStageType>(StageIndex);
			// World passes run once at their stage boundary, before that stage's view work.
			RecordWorldPassesAtStage(InCommandList, Stage);
			for (UINT32 ViewIndex = 0u, ViewNum = RenderViews.Num<UINT32>(); ViewIndex < ViewNum; ViewIndex++)
			{
				RViewProxy* ViewProxy = RenderViews[ViewIndex];
				const TArray<const FRenderPass*>& ViewPasses = ViewPassSets[ViewIndex];

				const EViewport& Viewport = ViewProxy->GetRenderViewport();
				const EViewport NewViewport(Viewport.TopLeftX, Viewport.TopLeftY, Viewport.Width, Viewport.Height, Viewport.MinDepth, Viewport.MaxDepth);
				InCommandList->SetViewports(&NewViewport, 1u);
				const ERect ViewScissor(Viewport.TopLeftX, Viewport.TopLeftY, Viewport.TopLeftX + Viewport.Width, Viewport.TopLeftY + Viewport.Height);
				InCommandList->SetScissorRects(&ViewScissor, 1u);
				CurrentViewProxy = ViewProxy;

				FPassViewContext Context;
				Context.View			= ViewProxy;
				Context.FrameData		= &FrameData;
				Context.SceneData		= &(ViewProxy->GetViewDataTable());
				Context.FrameSceneData	= &(FrameData.GetFrameDataTable());
				Context.Renderer		= this;
				Context.CommandList		= InCommandList;
				Context.RecorderIndex	= 0u;
				Context.FrameIndex		= FrameData.GetFrameIndex();
				Context.StateCache.CommandList = InCommandList;

				for (UINT32 PassIndex = 0u; PassIndex < ViewPasses.Num<UINT32>(); PassIndex++)
				{
					const FRenderPass* Pass = ViewPasses[PassIndex];
					const FRenderPassDesc& PassDescription = Pass->GetPassDesc();
					if (PassDescription.Stage != Stage)
					{
						continue;
					}
					FPassViewContext PassContext = Context;
					// An item pass records the work the prepare phase selected for it; everything
					// else resolves its own targets and bindings inside Dispatch. A pass reaches
					// this loop only because the view's set contains it - the mask or the
					// dependency closure put it there - so it runs.
					FPassViewInstance* Instance = FindPassInstance(Pass, ViewProxy);
					if (Instance != nullptr)
					{
						if (Instance->Items.Num<UINT32>() == 0u)
						{
							// An item pass with no selected work records nothing, and whatever
							// samples its output finds the "not written" state instead.
							continue;
						}
						PassContext.Instance		= Instance;
						PassContext.ViewData		= Instance->ViewData;
						PassContext.Targets			= Instance->Targets;
						PassContext.WorkItems		= &(Instance->Items);
						PassContext.WorkItemBegin	= 0u;
						PassContext.WorkItemEnd		= Instance->Items.Num<UINT32>();
					}
					Pass->Dispatch(PassContext);
				}
			}
		}
		CurrentViewProxy = nullptr;

#if ENGINE_EDITOR_ONLY
		// The capture image exists now. Converting it here keeps the bindless registration on
		// the render thread, which is where the device is allowed to be touched.
		for (UINT32 ViewIndex = 0u, ViewNum = RenderViews.Num<UINT32>(); ViewIndex < ViewNum; ViewIndex++)
		{
			RViewProxy* ViewProxy = RenderViews[ViewIndex];
			PCaptureComponent* CaptureComponent = ViewProxy->GetCaptureComponent();
			if ((ViewProxy->GetViewKind() != EViewKindType::VIEW_KIND_CAPTURE) || (CaptureComponent == nullptr))
			{
				continue;
			}
			IRRHITexture* OutputTexture = ResolveCaptureOutputTexture(*ViewProxy);
			CaptureComponent->SetOutputTextureId(((OutputTexture != nullptr) ? EngineTextureToImgui(OutputTexture) : ImTextureID_Invalid));
		}
#endif
	}
	IRRHITexture* RSceneRenderer::ResolveCaptureOutputTexture(RViewProxy& InView)
	{
		static const EViewOutputRoleType RolesByPriority[] =
		{
			EViewOutputRoleType::VIEW_OUTPUT_ROLE_SCENE_COLOR_DISPLAY,
			EViewOutputRoleType::VIEW_OUTPUT_ROLE_SCENE_COLOR,
			EViewOutputRoleType::VIEW_OUTPUT_ROLE_SCENE_COLOR_COPY,
			EViewOutputRoleType::VIEW_OUTPUT_ROLE_DEPTH_LINEAR,
			EViewOutputRoleType::VIEW_OUTPUT_ROLE_DEPTH
		};
		FRenderDataTable& ViewData = InView.GetViewDataTable();
		for (UINT32 RoleIndex = 0u; RoleIndex < PE_ARRAYSIZE(RolesByPriority); RoleIndex++)
		{
			const EViewOutputRoleType Role = RolesByPriority[RoleIndex];
			if ((InView.GetCaptureOutputMask() & GetViewOutputRoleMask(Role)) == 0u)
			{
				continue;
			}
			IRRHITexture* Texture = ViewData.GetTexture(GetViewOutputRoleDataKey(Role));
			if (Texture != nullptr)
			{
				return Texture;
			}
		}
		return nullptr;
	}

	void RSceneRenderer::RecordTailPasses(IRCommandList* InCommandList)
	{
		if ((!InCommandList) || (!Scene))
		{
			return;
		}

		// The shading belongs to the view; the overlay belongs to the window. The final output
		// is the last pass of a view that owns the device output, so it is already part of the
		// per view order recorded here.
		RecordViewTailPasses(InCommandList);
#if ENGINE_EDITOR_ONLY
		if (IsWindowOutput() != FALSE)
		{
			ImGuiPass();
		}
#endif
	}

	BOOL32 RSceneRenderer::EnsureGlobalParameterBlock(IRRHIDevice* InRenderDevice, const EShaderProgram& InProgram)
	{
		if (GlobalParameterBlock.IsInitialized())
		{
			return TRUE;
		}
		if (!GlobalParameterBlock.EnsureInitialized(InRenderDevice, InProgram))
		{
			return FALSE;
		}
		// The block has just acquired a layout; publishing now keeps the first frame that
		// binds it from reading buffer defaults.
		UpdateGlobalParameters();
		return TRUE;
	}
	void RSceneRenderer::UpdateGlobalParameters()
	{
		if (!GlobalParameterBlock.IsInitialized())
		{
			// The block has no layout until a program declared it, and no value written
			// before that can reach a buffer. Registration happens on the first draw.
			return;
		}

		const EName BlockName(SHADER_BLOCK_GLOBAL_PARAMS);
		EShaderParameterSet& Parameters = GlobalParameterBlock.GetParameters();
		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();

		const EGameTimer* GameTimer = EMainManager::GetManagerSingleton()->GetGameTimer();
		const FLOAT TotalTime = ((GameTimer != nullptr) ? static_cast<FLOAT>(GameTimer->GetClockTime()) : 0.f);
		const FLOAT DeltaTime = ((GameTimer != nullptr) ? static_cast<FLOAT>(GameTimer->GetDeltaTime()) : 0.f);

		// TimeParams carries (time, delta time, smooth delta time, real time), the engine wide
		// convention for the pair. No shader of the library reads it yet; it is published so
		// the first one that does finds a defined value instead of a buffer default.
		WriteShaderVector4(Parameters, BlockName, EName(SHADER_FIELD_TIME_PARAMS)
			, Vector4(TotalTime, DeltaTime, DeltaTime, TotalTime));
		WriteShaderScalar(Parameters, BlockName, EName(SHADER_FIELD_DELTA_TIME), DeltaTime);

		const UINT32 FrameIndex = RenderDevice ? RenderDevice->GetCurrentFrameIndex() : 0u;
		WriteShaderUIntArray(Parameters, BlockName, EName(SHADER_FIELD_FRAME_INDEX), &FrameIndex, 1u);

		// The frame's flag word. Bit 0 says the shadow mask program is available this frame,
		// so the resolver runs for every view that has shadow data. Whether one particular view
		// actually produced a mask is a per view fact and travels in that view's light list: a
		// light with no shadow address is skipped before any mask is sampled, which is what keeps
		// this one frame wide bit honest for any number of views. The rest of the word is
		// reserved and written as zero.
		UINT32 RenderFlags[4] = { 0u, 0u, 0u, 0u };
		if (ShadowMaskProgram != nullptr)
		{
			RenderFlags[0] |= SHADER_RENDER_FLAG_DIRECTIONAL_SHADOW_MASK_VALID;
		}
		WriteShaderUIntArray(Parameters, BlockName, EName(SHADER_FIELD_RENDER_FLAGS), RenderFlags, 4u);

		// Exposure is not here: it belongs to the view and is published by RViewProxy, because
		// two cameras on the same frame can be exposed differently and this block is one for
		// the whole frame.

		// The counts that address the two light lists. They are published here, with the frame,
		// because the lists are frame wide: the lighting pass binds the same buffers whichever
		// view it is recording, so a count is a property of the frame and not of the view.
		// A count and its list are always produced together by InitLights, so a published count
		// never addresses a list that was not uploaded.
		const UINT32 DirectionalLightCount = LightLists.DirectionalLightCount;
		const UINT32 LocalLightCount = LightLists.LocalLightCount;
		WriteShaderUIntArray(Parameters, BlockName, EName(SHADER_FIELD_DIRECTIONAL_LIGHT_COUNT), &DirectionalLightCount, 1u);
		WriteShaderUIntArray(Parameters, BlockName, EName(SHADER_FIELD_LOCAL_LIGHT_COUNT), &LocalLightCount, 1u);

		GlobalParameterBlock.Upload(RenderDevice);
	}
	void RSceneRenderer::BindGlobalParameters(IRCommandList* InCommandList, const EShaderProgram& InProgram) const
	{
		GlobalParameterBlock.Bind(InCommandList, InProgram);
	}
	void RSceneRenderer::BindEngineParameters(IRCommandList* InCommandList, const EShaderProgram& InProgram, const RViewProxy* InView)
	{
		if (!InCommandList)
		{
			return;
		}
		// The blocks are published during Prepare. This call only replays the bind, which is
		// what keeps a worker record path free of value writes.
		BindGlobalParameters(InCommandList, InProgram);
		if (InView)
		{
			InView->BindParameters(InCommandList, InProgram);
		}
	}
	void RSceneRenderer::DrawFullScreen(IRCommandList* InCommandList, const EShaderProgram& InProgram
		, IRRHIPipelineState* InPipelineState, const RViewProxy* InView
		, const TFunction<void(IRCommandList*, const EShaderProgram&)>& InBindExtra
		, const EShaderParameterSet& InParameters, const EName& InBindingScope)
	{
		if ((!InCommandList) || (!InPipelineState))
		{
			return;
		}
		InCommandList->SetPipelineState(InPipelineState);
		BindEngineParameters(InCommandList, InProgram, InView);
		if (InBindExtra.IsValid() != FALSE)
		{
			InBindExtra(InCommandList, InProgram);
		}
		FullScreenTriangle.BindPrimitiveBuffers(InCommandList, InProgram);

		// Every name lands on the register the program's own pixel stage reflection put it at.
		// A name the plan does not carry is a resource the compiler culled, and binding it
		// would land on another resource's register.
		const EShaderStageEntry* PixelEntry = ResolveShaderStageEntry(InProgram, EShaderStageType::SHADER_STAGE_PIXEL);
		if (PixelEntry)
		{
			BindShaderResources(InCommandList, InParameters, PixelEntry->BindingPlan
				, ERHIShaderStage::RHI_SHADER_STAGE_PIXEL, InBindingScope);
		}
		InCommandList->DrawIndexed(FullScreenTriangle.GetIndexCount(), 1u, 0u, 0, 0u);
	}
	BOOL32 RSceneRenderer::DispatchCompute(IRCommandList* InCommandList, const EShaderProgram& InProgram
		, const EShaderParameterSet& InParameters, const UINT32 InDispatchX, const UINT32 InDispatchY, const UINT32 InDispatchZ
		, const EName& InBindingScope
		, const TFunction<void(IRCommandList*, const EShaderProgram&)>& InBindExtra)
	{
		if ((InCommandList == nullptr) || (InDispatchX == 0u) || (InDispatchY == 0u) || (InDispatchZ == 0u))
		{
			return FALSE;
		}
		// A compute program carries no fixed function state, so its state is the program alone.
		// It still goes through the cache, which is what pairs it with the root signature the
		// program's reflection generated.
		IRRHIPipelineState* ComputeState = PipelineStateCache.GetOrCreateCompute(InProgram);
		if (ComputeState == nullptr)
		{
			return FALSE;
		}
		InCommandList->SetPipelineState(ComputeState);
		// The blocks every dispatch shares, bound after the state for the same reason every
		// other draw binds them after it: switching a signature voids the root bindings.
		BindEngineParameters(InCommandList, InProgram, CurrentViewProxy);
		if (InBindExtra.IsValid() != FALSE)
		{
			InBindExtra(InCommandList, InProgram);
		}
		// Resources go by name through the compute stage's own plan, so neither a register nor
		// a slot is written down at the call site.
		if (BindShaderResources(InCommandList, InParameters, InProgram
			, ENGINE_SHADER_STAGE_MASK_COMPUTE, InBindingScope) == FALSE)
		{
			return FALSE;
		}
		InCommandList->Dispatch(InDispatchX, InDispatchY, InDispatchZ);
		return TRUE;
	}
	IRRHITexture* RSceneRenderer::ResolveOffscreenOutputTarget()
	{
		RViewProxy* OutputView = FindViewProxy(FinalOutputView);
		if (!OutputView)
		{
			return nullptr;
		}

		const EViewport& Viewport = OutputView->GetRenderViewport();
		const UINT32 OutputWidth  = static_cast<UINT32>(EMath::Max(Viewport.Width, 2.f));
		const UINT32 OutputHeight = static_cast<UINT32>(EMath::Max(Viewport.Height, 2.f));
		if ((OffscreenOutput.IsRenderResourceValid() != FALSE)
			&& (OffscreenOutputSize.x == static_cast<INT32>(OutputWidth))
			&& (OffscreenOutputSize.y == static_cast<INT32>(OutputHeight)))
		{
			return OffscreenOutput.Texture;
		}

		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		if (!RenderDevice)
		{
			return nullptr;
		}

		// The format comes from the final output pass row unless the owner named one: a
		// The sink is a view data item now: the owner view resolved it when the frame's data was
		// built, and both output kinds - the back buffer and the offscreen target - arrive here.
		const RFormatType OutputFormat = FDeviceOutputTag::Format;

		OffscreenOutput.ReleaseGPU(RenderDevice);
		if (OffscreenOutput.Create(RenderDevice,
			RTextureDesc(OutputWidth, OutputHeight,
				RBindFlagType::BIND_RENDER_TARGET | RBindFlagType::BIND_SHADER_RESOURCE,
				OutputFormat)) == FALSE)
		{
			return nullptr;
		}

		// The recorded size only moves once the target was built: a failed creation is then
		// retried by the next frame instead of being remembered as done.
		OffscreenOutputSize = Vector2Int(static_cast<INT32>(OutputWidth), static_cast<INT32>(OutputHeight));
		return OffscreenOutput.Texture;
	}

	void RSceneRenderer::RecordDisplayCopy(FPassViewContext& InContext, const FRenderPass& InPass, IRRHITexture* InTarget, const CHAR* InPassName)
	{
		if ((InContext.CommandList == nullptr) || (InTarget == nullptr) || (FullScreenProgram == nullptr))
		{
			return;
		}
		// The state carries the copy program's signature, so the blocks the shader reads are
		// bound after it, never before.
		IRRHIPipelineState* DisplayCopyState = ResolveEnginePassPipelineState(InPass, *FullScreenProgram);
		if (DisplayCopyState == nullptr)
		{
			return;
		}

		RRHIRenderPassDesc Pass;
		Pass.RenderTargetCount				= 1u;
		Pass.RenderTargets[0].Target		= InTarget;
		Pass.RenderTargets[0].LoadOp		= ERHILoadOp::RHI_LOAD_OP_DONT_CARE;
		Pass.RenderTargets[0].StoreOp		= ERHIStoreOp::RHI_STORE_OP_STORE;
		Pass.DepthStencil.Target			= nullptr;
		Pass.PassName						= InPassName;
		InContext.CommandList->BeginRenderPass(Pass);

		// D3D12 has no implicit viewport / scissor from OMSetRenderTargets
		// (D3D11 inherits them from the bound RT). Set both explicitly to
		// the target extents so the FullScreenTriangle actually covers the
		// framebuffer; without this the draw clip-rejects and the target
		// keeps whatever it held before.
		const FLOAT OutputWidth  = static_cast<FLOAT>(InTarget->GetWidth());
		const FLOAT OutputHeight = static_cast<FLOAT>(InTarget->GetHeight());
		const EViewport FullViewport(0.f, 0.f, OutputWidth, OutputHeight, 0.f, 1.f);
		InContext.CommandList->SetViewports(&FullViewport, 1u);
		const ERect FullScissor(0.f, 0.f, OutputWidth, OutputHeight);
		InContext.CommandList->SetScissorRects(&FullScissor, 1u);

		// The blit belongs to a view: it reads that view's scene colour and it applies that
		// view's exposure, so the view block has to be published and bound here. BasePass
		// clears the current view when it finishes, so the blit cannot count on it still being
		// set - and an unbound ViewParams reads as whatever the last user of that root left
		// behind, which for exposure is a stale gain rather than a neutral one.
		EShaderParameterSet Parameters;
		if (InContext.View != nullptr)
		{
			// The last pass wrote the scene colour as a render target; the blit samples it,
			// so it has to be readable before the view is bound. The next frame's base pass
			// transitions it back through its own render pass. A source without a back-end
			// texture would make the view bind below a silent no-op, and the copy would
			// sample whatever the slot held before.
			IRRHITexture* DisplaySource = InContext.GetTexture<FSceneColorTag>();
			if (DisplaySource != nullptr)
			{
				TransitionToShaderReadable(DisplaySource);
				Parameters.SetTexture(EName(), EName(PE_TEXT("CopySourceTexture")), DisplaySource);
			}
			else
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Display copy: the scene colour source is not a usable texture.")));
			}
		}
		DrawFullScreen(InContext.CommandList, *FullScreenProgram, DisplayCopyState, InContext.View
			, nullptr, Parameters, EName(SHADER_BINDING_SCOPE_COPY));

		InContext.CommandList->EndRenderPass();
	}

	void RSceneRenderer::RecordFinalOutputPass(FPassViewContext& InContext)
	{
		if ((InContext.CommandList == nullptr) || (InContext.SceneData == nullptr))
		{
			return;
		}

		// The final copy belongs to the output view: it reads that view's scene colour and
		// applies that view's exposure. The sink is the view's device output data - the window
		// back buffer or the renderer's offscreen target - resolved by the renderer while the
		// frame's data was built. A view that does not own it has no entry, so it records
		// nothing.
		//
		// The pass does not clear: the copy covers every pixel of its target, and the editor
		// overlay draws over the back buffer afterwards, so a clear would only be a full
		// screen write nobody sees. It would also take the slow path on the back buffer,
		// which is a DXGI resource whose optimized clear value the engine cannot register
		// (D3D12 #820). A frame with no output view has no copy either, so the target keeps
		// its previous contents instead of a defined grey.
		IRRHITexture* OutputTarget = InContext.GetTexture<FDeviceOutputTag>();
		if (!OutputTarget)
		{
			return;
		}

		RecordDisplayCopy(InContext, *FinalOutputPassObject.get(), OutputTarget, PE_TEXT("FinalOutput"));

		if (IsWindowOutput() != FALSE)
		{
#if !ENGINE_EDITOR_ONLY
			// Non-editor build: nothing follows FinalOutput, so flip the back buffer straight
			// to PRESENT here. Editor build defers this to ImGuiPass, which needs the buffer
			// in RENDER_TARGET to overlay UI.
			InContext.CommandList->SetResourceState(OutputTarget, ERHIResourceState::RHI_RESOURCE_STATE_PRESENT);
#endif
		}
		else
		{
			// The editor samples this image in the same frame's overlay, so it has to be
			// readable before the list is submitted.
			TransitionToShaderReadable(OutputTarget);
		}
	}
	void RSceneRenderer::RecordDisplayCopyPass(FPassViewContext& InContext)
	{
		if ((InContext.CommandList == nullptr) || (InContext.SceneData == nullptr))
		{
			return;
		}
		FRenderDataTable& ViewData = *(InContext.SceneData);
		ViewData.MarkWritten(FSceneColorDisplayId::GetKey(), FALSE);
		IRRHITexture* DisplayTarget = InContext.GetTexture<FSceneColorDisplayTag>();
		if (DisplayTarget == nullptr)
		{
			// A capture view asked for the display colour and the target did not survive
			// creation; the consumer would sample an unbound slot, so the pass reports instead.
			static BOOL32 bReportedDisplayUnavailable = FALSE;
			if (bReportedDisplayUnavailable == FALSE)
			{
				bReportedDisplayUnavailable = TRUE;
				PE_LOG_ERROR(EString(PE_TEXT("[Renderer] DisplayCopy has no usable target.")));
			}
			return;
		}

		RecordDisplayCopy(InContext, *DisplayCopyPassObject.get(), DisplayTarget, PE_TEXT("DisplayCopy"));

		// The editor and the water simulation sample the image later in the same frame, so it
		// has to be readable before the list is submitted.
		TransitionToShaderReadable(DisplayTarget);
		ViewData.MarkWritten(FSceneColorDisplayId::GetKey(), TRUE);
	}
	void RSceneRenderer::RecordDepthLinearPass(FPassViewContext& InContext)
	{
		if ((InContext.CommandList == nullptr) || (InContext.View == nullptr)
			|| (InContext.SceneData == nullptr) || (DepthLinearProgram == nullptr))
		{
			return;
		}
		FRenderDataTable& ViewData = *(InContext.SceneData);
		ViewData.MarkWritten(FDepthLinearId::GetKey(), FALSE);
		IRRHITexture* LinearTarget = InContext.GetTexture<FDepthLinearTag>();
		IRRHITexture* DepthSource = InContext.GetTexture<FSceneDepthStencilTag>();
		IRRHIPipelineState* LinearState = ResolveEnginePassPipelineState(*DepthLinearPassObject.get(), *DepthLinearProgram);
		if ((LinearState == nullptr) || (LinearTarget == nullptr) || (DepthSource == nullptr))
		{
			// The consumer samples this image later, so a missing piece is a real gap rather
			// than "no work". Reported once, because a frame without the pass repeats it.
			static BOOL32 bReportedDepthLinearUnavailable = FALSE;
			if (bReportedDepthLinearUnavailable == FALSE)
			{
				bReportedDepthLinearUnavailable = TRUE;
				PE_LOG_ERROR(EString(PE_TEXT("[Renderer] DepthLinear cannot record: state "))
					+ ((LinearState != nullptr) ? EString(PE_TEXT("ok")) : EString(PE_TEXT("missing")))
					+ EString(PE_TEXT(", target "))
					+ ((LinearTarget != nullptr) ? EString(PE_TEXT("ok")) : EString(PE_TEXT("missing")))
					+ EString(PE_TEXT(", source "))
					+ ((DepthSource != nullptr) ? EString(PE_TEXT("ok")) : EString(PE_TEXT("missing")))
					+ EString(PE_TEXT(".")));
			}
			return;
		}

		FPassTargets Targets;
		Targets.RenderTargetCount		= 1u;
		Targets.RenderTargets[0]		= LinearTarget;
		Targets.RenderTargetLoadOps[0]	= ERHILoadOp::RHI_LOAD_OP_DONT_CARE;
		Targets.Viewport = InContext.View->GetRenderViewport();
		const EViewport& Viewport = Targets.Viewport;
		Targets.Scissor = ERect(Viewport.TopLeftX, Viewport.TopLeftY, Viewport.TopLeftX + Viewport.Width, Viewport.TopLeftY + Viewport.Height);

		TransitionDepthToShaderReadable(DepthSource);
		InContext.CommandList->SetResourceState(LinearTarget, ERHIResourceState::RHI_RESOURCE_STATE_RENDER_TARGET);
		InContext.BeginRender(Targets, PE_TEXT("DepthLinear"));
		{
			EShaderParameterSet Parameters;
			Parameters.SetTexture(EName(), EName(PE_TEXT("DepthTexture")), DepthSource);
			DrawFullScreen(InContext.CommandList, *DepthLinearProgram, LinearState, InContext.View, nullptr
				, Parameters, EName(SHADER_BINDING_SCOPE_DEPTH_LINEAR));
		}
		InContext.EndRender();

		// The consumer samples it later in the same frame.
		TransitionToShaderReadable(LinearTarget);
		ViewData.MarkWritten(FDepthLinearId::GetKey(), TRUE);
	}
#if ENGINE_EDITOR_ONLY
	void RSceneRenderer::ImGuiPass()
	{
		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		if (!RenderDevice || !CurrentCommandList) { return; }

		IRRHITexture* BackBuffer = RenderDevice->GetFrameOutput()->GetColorTexture();
		if (!BackBuffer) { return; }

		// Overlay editor UI onto the backbuffer. LoadOp = LOAD preserves the
		// FinalOutput blit underneath; depth target is null since ImGui PSO
		// disables depth. PassName lets the GPU profiler tag the pass.
		RRHIRenderPassDesc Pass;
		Pass.RenderTargetCount        = 1u;
		Pass.RenderTargets[0].Target  = BackBuffer;
		Pass.RenderTargets[0].LoadOp  = ERHILoadOp::RHI_LOAD_OP_LOAD;
		Pass.RenderTargets[0].StoreOp = ERHIStoreOp::RHI_STORE_OP_STORE;
		Pass.DepthStencil.Target      = nullptr;
		Pass.PassName                 = PE_TEXT("ImGui");
		CurrentCommandList->BeginRenderPass(Pass);

		// EImGuiRenderer reads ImGui::GetDrawData() (produced earlier on the
		// main thread by PrepareDrawData) and replays it through the active
		// IRCommandList. Failure modes (uninitialized renderer, empty draw
		// list) are silent no-ops.
		CImGUIManager::GetManagerSingleton()->RenderDrawData(CurrentCommandList);

		CurrentCommandList->EndRenderPass();

		// Transition the backbuffer to PRESENT now that the last draw of the
		// frame has landed. Mirrors the non-editor branch in FinalOutputPass.
		CurrentCommandList->SetResourceState(BackBuffer, ERHIResourceState::RHI_RESOURCE_STATE_PRESENT);
	}
#endif
	void RSceneRenderer::TransitionToShaderReadable(IRRHITexture* InTexture)
	{
		if ((!InTexture) || (!CurrentCommandList))
		{
			return;
		}
		CurrentCommandList->SetResourceState(InTexture, ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);
	}
	void RSceneRenderer::TransitionDepthToShaderReadable(IRRHITexture* InTexture)
	{
		if ((!InTexture) || (!CurrentCommandList))
		{
			return;
		}
		// Sampling a depth buffer is a shader read on top of the depth read permission, so
		// the two states travel together; a depth-only read state would leave the view
		// unreadable by the pixel shader.
		const ERHIResourceState ReadState = static_cast<ERHIResourceState>(
			static_cast<UINT16>(ERHIResourceState::RHI_RESOURCE_STATE_DEPTH_READ)
			| static_cast<UINT16>(ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE));
		CurrentCommandList->SetResourceState(InTexture, ReadState);
	}
	void RSceneRenderer::RecordLightingPass(FPassViewContext& InContext)
	{
		// The pass owns its state, and the state carries the signature the lighting program's
		// reflection generated. Nothing can be bound before it, so the pass is skipped when the
		// state could not be built rather than recorded against a signature it does not own.
		const EShaderProgram* LightingProgram = SceneLightingProgram;
		if ((!LightingProgram) || (!InContext.CommandList)
			|| (!InContext.View) || (!InContext.SceneData))
		{
			return;
		}
		IRRHIPipelineState* LightingState = ResolveEnginePassPipelineState(*LightingPassObject.get(), *LightingProgram);
		if (!LightingState)
		{
			return;
		}
		FRenderDataTable& ViewData = *(InContext.SceneData);
		IRRHITexture* SceneColorTarget = ViewData.GetTexture<FSceneColorTag>();
		IRRHITexture* DepthTarget = ViewData.GetTexture<FSceneDepthStencilTag>();

		// The mask this pass reads is this view's own. A view without one is shaded unshadowed:
		// its light list carries no shadow addresses, so the shader never samples, and binding
		// nothing here leaves the plan's null fill in a register nothing reads.
		const BOOL32 bHasShadowMask = IsDirectionalShadowMaskAvailable(InContext.View->GetUniqueID());

		// The pass blends into the scene colour target the base pass filled, so that target has
		// to be usable: a pass recorded against a target it cannot write would add nothing and
		// the frame would come out unlit.
		if (SceneColorTarget == nullptr)
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Lighting: the scene colour target is not a usable render target.")));
			return;
		}

		RRHIRenderPassDesc Pass;
		Pass.RenderTargetCount			= 1u;
		Pass.RenderTargets[0].Target	= SceneColorTarget;
		Pass.RenderTargets[0].LoadOp	= ERHILoadOp::RHI_LOAD_OP_LOAD;	// additive blend onto base pass colour
		Pass.RenderTargets[0].StoreOp	= ERHIStoreOp::RHI_STORE_OP_STORE;
		Pass.DepthStencil.Target		= nullptr;
		Pass.PassName					= PE_TEXT("Lighting");
		InContext.CommandList->BeginRenderPass(Pass);

		// The GBuffers and the depth buffer were render targets until now, so the pass has to
		// put them into a state a pixel shader may read before it binds them. The next frame's
		// base pass transitions them back through its own LoadOp=CLEAR render pass.
		TransitionToShaderReadable(ViewData.GetTexture<FGBufferATag>());
		TransitionToShaderReadable(ViewData.GetTexture<FGBufferBTag>());
		TransitionToShaderReadable(ViewData.GetTexture<FGBufferCTag>());
		TransitionToShaderReadable(ViewData.GetTexture<FGBufferDTag>());
		TransitionToShaderReadable(ViewData.GetTexture<FGBufferETag>());
		TransitionDepthToShaderReadable(DepthTarget);

		// Every texture the lighting program declares lands on the register its own reflection
		// put it at, read from the pixel stage's binding plan: the GBuffer targets this pass
		// reads what the base pass wrote, plus the depth buffer the world position comes back
		// from. A name the plan does not carry is a texture the compiler culled, and binding it
		// would land on another resource's register.
		//
		// The scene colour target is not among them and the program does not declare it: this pass
		// writes that target, and a resource cannot be sampled by the draw that writes it. The base
		// pass's emission reaches the frame through this pass's additive blend instead, so every
		// slot this list fills is a texture the pass actually reads.
		EShaderParameterSet Parameters;
		Parameters.SetTexture(EName(), EName(PE_TEXT("DepthTexture")), DepthTarget);
		Parameters.SetTexture(EName(), EName(PE_TEXT("GBufferATexture")), ViewData.GetTexture<FGBufferATag>());
		Parameters.SetTexture(EName(), EName(PE_TEXT("GBufferBTexture")), ViewData.GetTexture<FGBufferBTag>());
		Parameters.SetTexture(EName(), EName(PE_TEXT("GBufferCTexture")), ViewData.GetTexture<FGBufferCTag>());
		Parameters.SetTexture(EName(), EName(PE_TEXT("GBufferDTexture")), ViewData.GetTexture<FGBufferDTag>());
		Parameters.SetTexture(EName(), EName(PE_TEXT("GBufferETexture")), ViewData.GetTexture<FGBufferETag>());
		// This view's two light lists. The staging is frame wide, but the shadow address each
		// element carries indexes this view's slot table, so the encoded bytes are this view's
		// own. The counts that bound the loops travel in GlobalParams and are the same for
		// every view. The buffers are the view's data entries, filled before the frame records.
		RRHIStructuredBuffer* DirectionalList = ViewData.GetBuffer(FDirectionalLightListId::GetKey());
		RRHIStructuredBuffer* LocalList = ViewData.GetBuffer(FLocalLightListId::GetKey());
		if ((DirectionalList != nullptr) && (LocalList != nullptr))
		{
			Parameters.SetStructuredBuffer(EName(), EName(PE_TEXT("DirectionalLights")), DirectionalList);
			Parameters.SetStructuredBuffer(EName(), EName(PE_TEXT("LocalLights")), LocalList);
		}
		// The environment's coefficients, written by the bake this frame and read here as the
		// indirect term's irradiance. A pass that has no sky, or a frame where the bake could
		// not be recorded, leaves the slot to the resource set's null fill - a null view reads
		// as zero coefficients, which is the environment contributing nothing, rather than as
		// whatever a previous pass left there.
		Parameters.SetStructuredBuffer(EName(), EName(PE_TEXT("EnvironmentSH")), &EnvironmentSHBuffer);
		// The split sum's two halves. Until the prefilter and the LUT have run, the engine
		// defaults stand in: a black cube and a black table mean the specular term is zero,
		// which is a defined "no environment reflection yet" rather than a stale descriptor.
		// The cube default is the one the shader's TextureCube can sample: a 2D array
		// default would be a view whose dimension the declaration cannot use.
		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		if (RenderDevice)
		{
			IRRHITexture* PrefilteredTexture = RenderDevice->GetDefaultTexture(RDefaultBindingTextureType::DEFAULT_BINDING_TEXTURE_CUBE);
			if ((EnvironmentPrefilterBakedSource != nullptr) && (PrefilteredEnvironmentCube.IsRenderResourceValid() != FALSE))
			{
				PrefilteredTexture = PrefilteredEnvironmentCube.Texture;
			}
			IRRHITexture* BRDFLUTTexture = RenderDevice->GetDefaultTexture(RDefaultBindingTextureType::DEFAULT_BINDING_TEXTURE_2D);
			if ((bEnvironmentBRDFLUTBaked != FALSE) && (EnvironmentBRDFLUT.IsRenderResourceValid() != FALSE))
			{
				BRDFLUTTexture = EnvironmentBRDFLUT.Texture;
			}
			Parameters.SetTexture(EName(), EName(PE_TEXT("PrefilteredEnvironmentCube")), PrefilteredTexture);
			Parameters.SetTexture(EName(), EName(PE_TEXT("EnvironmentBRDFLUT")), BRDFLUTTexture);
		}
		// This view's directional shadow mask. A view without one leaves the name out:
		// its light list carries no shadow address, so the shader never samples the
		// channel and the plan's null fill lands in a register nothing reads.
		IRRHITexture* ShadowMaskTarget = ViewData.GetTexture<FDirectionalShadowMaskTag>();
		if ((bHasShadowMask != FALSE) && (ShadowMaskTarget != nullptr))
		{
			Parameters.SetTexture(EName(), EName(PE_TEXT("DirectionalShadowMask0")), ShadowMaskTarget);
		}
		// The atlas and the slot table the local light shadow term samples. Bound from
		// this view's state, like the mask: a slot index addresses one view's table, and
		// the atlas is the one that view's caster pass filled. A view without usable
		// shadow data leaves both unbound, and its light list has no address to sample.
		RViewShadowState** ShadowStatePtr = ((InContext.View != nullptr)
			? ViewShadowStates.FindValueAsPtr(InContext.View->GetUniqueID()) : nullptr);
		if ((bHasShadowMask != FALSE) && (ShadowStatePtr != nullptr) && (*ShadowStatePtr != nullptr))
		{
			IRRHITexture* AtlasTexture = (*ShadowStatePtr)->Atlas.GetTexture();
			if (AtlasTexture)
			{
				Parameters.SetTexture(EName(), EName(PE_TEXT("ShadowMapAtlas")), AtlasTexture);
				Parameters.SetStructuredBuffer(EName(), EName(PE_TEXT("ShadowSlots")), &(*ShadowStatePtr)->SlotBuffer);
			}
		}
		// The indirect pair is this pass's own block; the tool binds it after the state and
		// the shared blocks, which is where the old explicit sequence bound it too.
		DrawFullScreen(InContext.CommandList, *LightingProgram, LightingState, InContext.View
			, [this](IRCommandList* InList, const EShaderProgram& InProgram) -> void
			{
				BindIndirectLightingParameters(InList, InProgram);
			}
			, Parameters, EName(SHADER_BINDING_SCOPE_LIGHTING));

		InContext.CommandList->EndRenderPass();
	}
	BOOL32 RSceneRenderer::IsDirectionalShadowMaskAvailable(const ObjectIdentityType InViewIdentity)
	{
		if ((!Scene) || (!ShadowMaskProgram))
		{
			return FALSE;
		}

		// Every input is per view, and every one of them can legitimately be missing: the view may
		// cast no shadow this frame, its atlas may not exist yet, or its mask target may have
		// failed to create. A false answer is not an error - it makes the view shade unshadowed.
		if (ViewShadowStates.ContainsKey(InViewIdentity) == FALSE)
		{
			return FALSE;
		}
		RViewShadowState* ShadowState = ViewShadowStates[InViewIdentity];
		if ((!ShadowState) || (ShadowState->bBuiltThisFrame == FALSE)
			|| (ShadowState->SlotNum <= 1u) || (ShadowState->Atlas.GetTexture() == nullptr))
		{
			return FALSE;
		}

		// The resolver reads the view's depth and normal and writes the view's mask target, so
		// all three have to be usable.
		RViewProxy* ViewProxy = FindViewProxy(InViewIdentity);
		if (ViewProxy == nullptr)
		{
			return FALSE;
		}
		FRenderDataTable& ViewData = ViewProxy->GetViewDataTable();
		if ((ViewData.GetTexture<FDirectionalShadowMaskTag>() == nullptr)
			|| (ViewData.GetTexture<FGBufferBTag>() == nullptr)
			|| (ViewData.GetTexture<FSceneDepthStencilTag>() == nullptr))
		{
			return FALSE;
		}
		return TRUE;
	}
	void RSceneRenderer::RecordDirectionalShadowMaskPass(FPassViewContext& InContext)
	{
		if ((!InContext.CommandList) || (!InContext.View) || (!InContext.SceneData))
		{
			return;
		}
		const ObjectIdentityType ViewIdentity = InContext.View->GetUniqueID();
		if (IsDirectionalShadowMaskAvailable(ViewIdentity) == FALSE)
		{
			return;
		}

		const EShaderProgram* MaskProgram = ShadowMaskProgram;
		if (!MaskProgram)
		{
			return;
		}
		IRRHIPipelineState* MaskState = ResolveEnginePassPipelineState(*ShadowMaskPassObject.get(), *MaskProgram);
		if (!MaskState)
		{
			return;
		}
		RViewShadowState* ShadowState = ViewShadowStates[ViewIdentity];
		if (!ShadowState)
		{
			return;
		}

		FRenderDataTable& ViewData = *(InContext.SceneData);
		IRRHITexture* AtlasTexture	= ShadowState->Atlas.GetTexture();
		IRRHITexture* MaskTarget	= ViewData.GetTexture<FDirectionalShadowMaskTag>();
		IRRHITexture* NormalTarget	= ViewData.GetTexture<FGBufferBTag>();
		IRRHITexture* DepthTarget	= ViewData.GetTexture<FSceneDepthStencilTag>();
		if ((!AtlasTexture) || (!MaskTarget) || (!NormalTarget) || (!DepthTarget))
		{
			return;
		}

		RRHIRenderPassDesc Pass;
		Pass.RenderTargetCount				= 1u;
		Pass.RenderTargets[0].Target		= MaskTarget;
		Pass.RenderTargets[0].LoadOp		= ERHILoadOp::RHI_LOAD_OP_CLEAR;
		// Cleared to one so a channel no directional light claims reads as fully lit. The pass
		// writes every pixel it covers, so the clear is only what a skipped or partial frame
		// leaves behind - and that value has to be the identity of the shadow term.
		Pass.RenderTargets[0].ClearColor	= Color4(1.f, 1.f, 1.f, 1.f);
		Pass.RenderTargets[0].StoreOp		= ERHIStoreOp::RHI_STORE_OP_STORE;
		Pass.DepthStencil.Target			= nullptr;
		Pass.PassName						= PE_TEXT("DirectionalShadowMask");
		InContext.CommandList->BeginRenderPass(Pass);

		// The mask block belongs to this pass alone: the reciprocal of the mask's pixel size,
		// which is what the shader converts its own pixel coordinate with. The size is the view
		// data table's own, because the mask is created at the view's resolution.
		const TFunction<void(IRCommandList*, const EShaderProgram&)> BindMaskBlock =
			[this, &ViewData](IRCommandList* InList, const EShaderProgram& InProgram) -> void
			{
				IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
				if ((RenderDevice) && (ShadowMaskParameterBlock.EnsureInitialized(RenderDevice, InProgram) != FALSE))
				{
					const Vector2Int& MaskSize = ViewData.GetSize();
					const FLOAT InvMaskSize[2] =
					{
						1.f / static_cast<FLOAT>(EMath::Max(MaskSize.x, 2)),
						1.f / static_cast<FLOAT>(EMath::Max(MaskSize.y, 2)),
					};
					WriteShaderFloatArray(ShadowMaskParameterBlock.GetParameters()
						, EName(SHADER_BLOCK_SHADOW_MASK_PARAMS), EName(SHADER_FIELD_INV_MASK_SIZE), InvMaskSize, 2u);
					ShadowMaskParameterBlock.Upload(RenderDevice);
					ShadowMaskParameterBlock.Bind(InList, InProgram);
				}
			};

		// The depth and the normal were render targets until now, so the pass has to put them
		// into a state a pixel shader may read before it binds them.
		TransitionToShaderReadable(NormalTarget);
		TransitionDepthToShaderReadable(DepthTarget);

		// Every name lands on the register the mask program's own reflection put it at. The atlas
		// and the slot table are the shadow state's; the light list is the frame's, like every
		// other pass that reads it.
		EShaderParameterSet Parameters;
		Parameters.SetTexture(EName(), EName(PE_TEXT("DepthTexture")), DepthTarget);
		Parameters.SetTexture(EName(), EName(PE_TEXT("GBufferBTexture")), NormalTarget);
		Parameters.SetTexture(EName(), EName(PE_TEXT("ShadowMapAtlas")), AtlasTexture);
		// This view's light list: the shadow addresses the resolver follows are the ones this
		// view's slot table was built with. The buffer is the view's data entry.
		RRHIStructuredBuffer* DirectionalList = ViewData.GetBuffer(FDirectionalLightListId::GetKey());
		if (DirectionalList != nullptr)
		{
			Parameters.SetStructuredBuffer(EName(), EName(PE_TEXT("DirectionalLights")), DirectionalList);
		}
		Parameters.SetStructuredBuffer(EName(), EName(PE_TEXT("ShadowSlots")), &ShadowState->SlotBuffer);

		DrawFullScreen(InContext.CommandList, *MaskProgram, MaskState, InContext.View, BindMaskBlock
			, Parameters, EName(SHADER_BINDING_SCOPE_SHADOW_MASK));

		InContext.CommandList->EndRenderPass();

		// The lighting pass samples the mask next, so it leaves the pass readable rather than
		// leaving each consumer to state the same transition.
		TransitionToShaderReadable(MaskTarget);
	}

	void RSceneRenderer::RecordForwardPass(FPassViewContext& InContext)
	{
		if ((!InContext.CommandList) || (!InContext.View) || (!InContext.SceneData))
		{
			return;
		}
		FRenderDataTable& ViewData = *(InContext.SceneData);
		IRRHITexture* SceneColorTarget = ViewData.GetTexture<FSceneColorTag>();
		IRRHITexture* DepthTarget = ViewData.GetTexture<FSceneDepthStencilTag>();
		// Same requirement as the lighting pass: the forward geometry lands on top of the scene
		// colour it reads back, so a target it cannot write would drop the whole pass.
		if (SceneColorTarget == nullptr)
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Forward: the scene colour target is not a usable render target.")));
			return;
		}

		RRHIRenderPassDesc Pass;
		Pass.RenderTargetCount			= 1u;
		Pass.RenderTargets[0].Target	= SceneColorTarget;
		Pass.RenderTargets[0].LoadOp	= ERHILoadOp::RHI_LOAD_OP_LOAD;
		Pass.RenderTargets[0].StoreOp	= ERHIStoreOp::RHI_STORE_OP_STORE;
		Pass.DepthStencil.Target		= DepthTarget;
		Pass.DepthStencil.DepthLoadOp	= ERHILoadOp::RHI_LOAD_OP_LOAD;
		Pass.DepthStencil.DepthStoreOp	= ERHIStoreOp::RHI_STORE_OP_STORE;
		Pass.DepthStencil.StencilLoadOp	= ERHILoadOp::RHI_LOAD_OP_LOAD;
		Pass.DepthStencil.StencilStoreOp= ERHIStoreOp::RHI_STORE_OP_STORE;
		Pass.PassName					= PE_TEXT("Forward");
		InContext.CommandList->BeginRenderPass(Pass);

		// The debug primitives build and bind their own state, so the pass frames the targets
		// and leaves the pipeline state to them. A renderer that does not own the debug
		// primitive frame leaves the pass empty instead of drawing another view's overlay.
#if ENGINE_EDITOR_ONLY
		if (bRenderDebugWireframe != FALSE)
		{
			InContext.CommandList->SetPrimitiveTopology(RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_LINELIST);
			DebugWireframePrimitiveManager->RenderPrimitives_RenderThread(InContext.CommandList, InContext.View);
			InContext.CommandList->SetPrimitiveTopology(RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		}
#endif

		InContext.CommandList->EndRenderPass();
	}
	// Defined with the shadow views below. The base pass list uses the same grouping, and the
	// definition sits there because both callers share it.
	static void SortViewWorkListByShaderInstance(RViewWorkList& InOutWorkList);

	// The category mask every shadow view states. The filter cache learns the signature from the
	// view itself, so this is only used where the shadow view description is built.
	static UINT64 GetShadowViewPrimitiveCategoryMask() noexcept
	{
		return ~(static_cast<UINT64>(ERenderPrimitiveCategoryType::RENDER_PRIMITIVE_CATEGORY_DEBUG)
			| static_cast<UINT64>(ERenderPrimitiveCategoryType::RENDER_PRIMITIVE_CATEGORY_COLLISION)
			| static_cast<UINT64>(ERenderPrimitiveCategoryType::RENDER_PRIMITIVE_CATEGORY_EDITOR_ONLY));
	}

	// A view collects when it renders this frame and has at least one pass to record. The filter
	// cache pre-registration and the collection loop share this rule so they cannot drift.
	static BOOL32 DoesViewCollectThisFrame(const RViewProxy& InView) noexcept
	{
		return ((InView.ShouldRenderThisFrame() != FALSE) && (InView.GetEffectivePassMask() != 0ull)) ? TRUE : FALSE;
	}

	void RSceneRenderer::InitViews()
	{
		// Add, Update, Remove requires
		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_INIT_VIEW_COMMANDS);
			RCommand& AddCommands = Scene->GetAddCommandsForRender();
			RCommand& UpdateCommands = Scene->GetUpdateCommandsForRender();
			RCommand& RemoveCommands = Scene->GetRemoveCommandsForRender();

			AddCommands.DoCommands();
			AddCommands.EmptyQueue();

			UpdateCommands.DoCommands();
			UpdateCommands.EmptyQueue();

			RemoveCommands.DoCommands();
			RemoveCommands.EmptyQueue();
		}

		// Reset view proxies per frame datas
		FinalOutputView = 0u;
		// The light lists are re-encoded from scratch in InitLights, so the per view addresses they
		// read have to be this frame's. Clearing them here rather than at the end of the frame
		// leaves the encoding reading a table that only ever holds views built for the frame.
		ViewShadowAddresses.Empty();
		// A view that stopped being a main view keeps its shadow state, and InitShadowViews never
		// reaches its BeginFrame again. Clearing the flag here is what keeps RenderShadowViews from
		// recording that stale atlas for a view nothing shades.
		for (RViewShadowStateMapType::TIterator StateIt = ViewShadowStates.Begin(); StateIt != ViewShadowStates.End(); StateIt++)
		{
			if (StateIt->second)
			{
				StateIt->second->bBuiltThisFrame = FALSE;
			}
		}
		// The frame's world bounds and caster union, before the shadow views that consume them.
		// The scene commands above are what make it this frame's set of proxies.
		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_INIT_BOUND_CACHE);
			RefreshWorldBoundCache();
		}
		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_INIT_CASTER_BOUNDS);
			CollectSceneCasterBounds();
		}
		TArray<RViewProxy*> ViewProxies;
		CollectRenderViews(ViewProxies);
		PE_PROFILE_COUNTER(PROFILER_COUNTER_VIEW_NUM, ViewProxies.Num<UINT32>());
		{
			UINT32 FinalOutputOwnerNum = 0u;
			UINT32 CaptureViewNum = 0u;
			for (INT32 ViewIndex = 0, ViewNum = ViewProxies.Num(); ViewIndex < ViewNum; ViewIndex++)
			{
				RViewProxy* ViewProxy = ViewProxies[ViewIndex];
#if ENGINE_EDITOR_ONLY
				PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Check renderer failed that view proxy can not be null")), (!!ViewProxy));
				if (!ViewProxy)
				{
					continue;
				}
#endif
				ViewProxy->ResetVisibleWorkList();
				// The frame's effective set starts from the description, or from the engine's
				// default when this is the view that states none (the main camera). What follows
				// are the frame's rules, applied to that derived value rather than to the request.
				ViewProxy->BeginFrameRenderRequest(((ViewProxy->IsMainRenderView() != FALSE) ? MakeEngineDefaultPassMask() : 0ull));
				if (ViewProxy->GetViewKind() == EViewKindType::VIEW_KIND_CAPTURE)
				{
					// The device output has exactly one owner, and a capture view produces view
					// assets. A set that names it is an authoring mistake, not a second owner.
					const UINT64 FinalOutputBit = (1ull << static_cast<UINT64>(ERenderPassType::RENDER_PASS_TYPE_FINAL_OUTPUT));
					if ((ViewProxy->GetEffectivePassMask() & FinalOutputBit) != 0ull)
					{
						ViewProxy->SetEffectivePassMask(ViewProxy->GetEffectivePassMask() & ~FinalOutputBit);
						if (bCaptureViewOutputReported == FALSE)
						{
							bCaptureViewOutputReported = TRUE;
							PE_LOG_ERROR(EString(PE_TEXT("[Renderer] A capture view names the final output pass; the device output stays with the camera view.")));
						}
					}
					// Past the budget a capture view costs a full set of view targets and buys
					// nothing, so it is dropped rather than silently sharing the budget.
					if (CaptureViewNum >= RCommonSettings::RENDER_CAPTURE_VIEW_NUM_MAX)
					{
						ViewProxy->SetEffectivePassMask(0ull);
						if (bCaptureViewCapReported == FALSE)
						{
							bCaptureViewCapReported = TRUE;
							PE_LOG_WARN(EString(PE_TEXT("[Renderer] More capture views than the frame's budget of "))
								+ ToString(RCommonSettings::RENDER_CAPTURE_VIEW_NUM_MAX) + EString(PE_TEXT("; the rest are skipped.")));
						}
					}
					else
					{
						CaptureViewNum++;
					}
				}
				if (ViewProxy->IsPassEnabled(FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_FINAL_OUTPUT)) != FALSE)
				{
					// The owner is the view that runs the device output, not "the main view":
					// a secondary view may own it and a main view may not.
					if (FinalOutputOwnerNum == 0u)
					{
						FinalOutputView = ViewProxy->GetUniqueID();
					}
					FinalOutputOwnerNum++;
				}
			}
			// The device output is a frame wide resource with one owner: two views producing it
			// would record the same copy twice and the second would overwrite the first.
			if ((ViewProxies.Num() > 0) && (FinalOutputOwnerNum != 1u) && (bFinalOutputOwnerReported == FALSE))
			{
				bFinalOutputOwnerReported = TRUE;
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Exactly one view must own the final output pass.")));
			}
		}

		// The filter cache is filled lazily by the views that actually collect this frame, so
		// the frame only has to forget the previous one here. Registering a view states its bit
		// but evaluates nothing; the first collection then builds the table once for all.
		CollectFilterSignatures.SetNum(0);
		PrimitiveCollectFilterMasks.SetNum(0);
		bCollectFilterCacheDirty = FALSE;
		for (INT32 ViewIndex = 0, ViewNum = ViewProxies.Num(); ViewIndex < ViewNum; ViewIndex++)
		{
			RViewProxy* ViewProxy = ViewProxies[ViewIndex];
			if ((ViewProxy != nullptr) && (DoesViewCollectThisFrame(*ViewProxy) != FALSE))
			{
				// The bit is not needed here: registering is what pre-sizes the table.
				(void)RegisterCollectFilterBit(*ViewProxy);
			}
		}

		for (INT32 ViewIndex = 0, ViewNum = ViewProxies.Num(); ViewIndex < ViewNum; ViewIndex++)
		{
			RViewProxy* ViewProxy = ViewProxies[ViewIndex];
#if ENGINE_EDITOR_ONLY
			PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Check renderer failed that view proxy can not be null")), (!!ViewProxy));
			if (!ViewProxy)
			{
				continue;
			}
#endif
			// A view that records nothing collects nothing: an idle capture view owns no list,
			// and its shadow data is not rebuilt either.
			const BOOL32 bRendersThisFrame = DoesViewCollectThisFrame(*ViewProxy);
			if (bRendersThisFrame != FALSE)
			{
				// This view's shadow views. Built before the view's own culling because a shadow view
				// carries its own frustum and its own caster list, and before InitLights because the
				// light lists carry the slot each light landed in.
				{
					PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_INIT_SHADOW_VIEWS);
					InitShadowViews(ViewProxy);
				}

				// The view's own list. A view that runs no pass (an unconfigured secondary camera)
				// would build a list nobody reads, so the pass mask decides instead of the view's
				// role: any view that renders something collects once.
				{
					PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_INIT_CULL);
					CollectViewWorkList(*ViewProxy, ViewProxy->GetVisibleWorkList());
					// Opaque geometry is order independent, so the base pass list is grouped the same
					// way a shadow view groups its casters: one material run costs one material bind,
					// and on D3D12 the root / descriptor work then scales with the material count
					// rather than with the draw count. The shadow path has always done this; the main
					// view list was the one still arriving in scene order.
					SortViewWorkListByShaderInstance(ViewProxy->GetVisibleWorkList());
				}
			}

			// Build this view's data table from the data its enabled passes read. It runs for an
			// idle view too: its targets follow the view, so the frame it next renders into
			// already has them.
			{
				PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_INIT_ENSURE_DATA);
				EnsureViewData(*ViewProxy);
			}
		}

		// Views that no longer exist take their atlas and slot buffer with them. Doing it after the
		// loop is what makes "the scene still has this view" a single lookup per state rather than
		// a flag kept in step with the loop.
		PruneViewShadowStates();
	}
	void RSceneRenderer::InitLights()
	{
		if (!Scene)
		{
			return;
		}
		LightLists.ReserveStaging();

		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_INIT_LIGHTS_DIR);
			GatherDirectionalLights();
		}
		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_INIT_LIGHTS_LOCAL);
			GatherLocalLights();
		}

		// The buffers travel with the counts that address them: a count is only meaningful
		// together with the list it indexes, so the two are produced and published together.
		// The per view upload happens at the start of Render, after the pass states are built:
		// whether a view's shadow data is usable depends on them, and encoding addresses the
		// resolver cannot honour would make the frame inconsistent.

#if ENGINE_EDITOR_ONLY
		ValidateLightBufferLayout();
#endif
	}
	void RSceneRenderer::UploadLightListsForViews()
	{
		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		if ((!RenderDevice) || (!Scene))
		{
			return;
		}

		// One upload per view whose pass set reads the lists. The data table is the authority:
		// the entries exist exactly when an enabled pass declares the read, so a view that
		// shades uploads and a view that does not pays nothing - no pass type is named here.
		const RShadowLightAddressMapType EmptyAddresses;
		TArray<RViewProxy*> ViewProxies;
		CollectRenderViews(ViewProxies);
		for (UINT32 ViewIndex = 0u, ViewNum = ViewProxies.Num<UINT32>(); ViewIndex < ViewNum; ViewIndex++)
		{
			RViewProxy* ViewProxy = ViewProxies[ViewIndex];
			if ((ViewProxy == nullptr) || (ViewProxy->ShouldRenderThisFrame() == FALSE))
			{
				continue;
			}
			FRenderDataTable& ViewData = ViewProxy->GetViewDataTable();
			RRHIStructuredBuffer* DirectionalBuffer = ViewData.GetBuffer(FDirectionalLightListId::GetKey());
			RRHIStructuredBuffer* LocalBuffer = ViewData.GetBuffer(FLocalLightListId::GetKey());
			if ((DirectionalBuffer == nullptr) || (LocalBuffer == nullptr))
			{
				continue;
			}
			const ObjectIdentityType ViewIdentity = ViewProxy->GetUniqueID();
			const RShadowLightAddressMapType* ViewAddresses = nullptr;
			if (IsDirectionalShadowMaskAvailable(ViewIdentity) != FALSE)
			{
				ViewAddresses = ViewShadowAddresses.FindValueAsPtr(ViewIdentity);
			}
			LightLists.UploadForView(RenderDevice, *DirectionalBuffer, *LocalBuffer
				, ((ViewAddresses != nullptr) ? *ViewAddresses : EmptyAddresses));
		}
	}
	void RSceneRenderer::GatherDirectionalLights()
	{
		LightLists.DirectionalLightStaging.Empty();
		LightLists.DirectionalLightIdentities.Empty();
		LightLists.DirectionalLightCount = 0u;

		RSceneProxyMapping<RDirectionalLightSceneProxy>& DirectionalLightSceneProxies = Scene->GetDirectionalLightSceneProxies();
		const UINT32 SceneLightNum = DirectionalLightSceneProxies.GetSceneProxyCount();
		for (UINT32 DirectionalLightIndex = 0u; DirectionalLightIndex < SceneLightNum; DirectionalLightIndex++)
		{
			if (LightLists.DirectionalLightCount >= RCommonSettings::RENDER_DIRECTIONAL_LIGHT_NUM_MAX)
			{
			// The list is full. Dropping the extra lights is the only option a fixed
			// capacity leaves, and it is reported rather than silent because a light that
			// quietly stops lighting is the kind of bug that gets blamed on the shading.
			PE_LOG_WARN(EString(PE_TEXT("[SceneRenderer] The directional light list is full at "))
				+ ToString(RCommonSettings::RENDER_DIRECTIONAL_LIGHT_NUM_MAX) + EString(PE_TEXT(" lights; the rest are dropped.")));
			break;
		}
		RDirectionalLightSceneProxy* LightProxy = DirectionalLightSceneProxies.SceneProxies[DirectionalLightIndex];
#if ENGINE_EDITOR_ONLY
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Check renderer failed that light proxy can not be null")), (!!LightProxy));
			if (!LightProxy)
			{
				continue;
			}
#endif
			EDirectionalLightsGPU& Element = LightLists.DirectionalLightStaging.AddDefaultGetRef();
			// No shadow address here. The address indexes one view's slot table, so it is filled
			// per view by UploadLightListsForViews rather than once for the frame; the identity is
			// recorded beside the element so that upload can find it again.
			EncodeDirectionalLight(LightProxy->GetLightData(), LightProxy->GetWorldRotation(), 0u, 0u, Element);
			LightLists.DirectionalLightIdentities.Add(LightProxy->GetUniqueID());
			LightLists.DirectionalLightCount += 1u;
		}
	}
	void RSceneRenderer::GatherLocalLights()
	{
		LightLists.LocalLightStaging.Empty();
		LightLists.LocalLightIdentities.Empty();
		LightLists.LocalLightCount = 0u;

		// Point and spot share this one list, so the capacity is their sum and the type field in
		// each element is what tells them apart. One index range is what a tiled or clustered
		// cull will want to produce later, and it is one bind and one count rather than two.
		RSceneProxyMapping<RLocalLightSceneProxy>& LocalLightSceneProxies = Scene->GetLocalLightSceneProxies();
		const UINT32 SceneLightNum = LocalLightSceneProxies.GetSceneProxyCount();
		for (UINT32 LocalLightIndex = 0u; LocalLightIndex < SceneLightNum; LocalLightIndex++)
		{
			if (LightLists.LocalLightCount >= RCommonSettings::RENDER_LOCAL_LIGHT_NUM_MAX)
			{
				// The list is full. Dropping the extra lights is the only option a fixed capacity
				// leaves, and it is reported rather than silent because a light that quietly
				// stops lighting is the kind of bug that gets blamed on the shading.
				PE_LOG_WARN(EString(PE_TEXT("[SceneRenderer] The local light list is full at "))
					+ ToString(RCommonSettings::RENDER_LOCAL_LIGHT_NUM_MAX) + EString(PE_TEXT(" lights; the rest are dropped.")));
				break;
			}
			RLocalLightSceneProxy* LightProxy = LocalLightSceneProxies.SceneProxies[LocalLightIndex];
#if ENGINE_EDITOR_ONLY
			PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Check renderer failed that local light proxy can not be null")), (!!LightProxy));
			if (!LightProxy)
			{
				continue;
			}
#endif
			ELocalLightsGPU& Element = LightLists.LocalLightStaging.AddDefaultGetRef();
			// No shadow address, for the same reason the directional gather leaves it out: the
			// first slot of a light's views belongs to one view's slot table, and it is written
			// per view before that view records.
			EncodeLocalLight(LightProxy->GetLightData(), LightProxy->GetWorldLocation(), LightProxy->GetWorldRotation()
				, 0u, Element);
			LightLists.LocalLightIdentities.Add(LightProxy->GetUniqueID());
			LightLists.LocalLightCount += 1u;
		}
	}
	void RSceneRenderer::RenderEnvironmentSH()
	{
		if ((!Scene) || (!CurrentCommandList))
		{
			return;
		}
		if (!EnvironmentSHProgram)
		{
			// The whole indirect term is missing when this happens, and an absence is the hardest
			// thing to attribute from the picture alone, so it is reported rather than skipped
			// quietly. The report is deduplicated, so a session without the program costs one line.
			//
			// Asked for again before that report: the synchronous resolution at start up is the
			// only other caller, and if it ran before the shader's device objects existed the
			// program would stay missing for the session. RequireInstance is the any-thread form -
			// a cache hit once assembled, and a recorded request otherwise.
			if (const EShaderInstance* SHInstance = RequireEnvironmentSHProgramInstance())
			{
				EnvironmentSHProgramInstance = SHInstance;
				EnvironmentSHProgram = SHInstance->GetProgram();
			}
			if (!EnvironmentSHProgram)
			{
				ReportSkippedDraw(EString(PE_TEXT("the environment SH bake")), EString(PE_TEXT("its compute program did not assemble")));
				return;
			}
		}

		// What to project: the sky's environment cube. A frame with no sky has nothing to bake, and
		// the comparison below then does not match, so the next frame that has one bakes.
		const RSkyLightSceneProxy* SkyLight = FindPrimarySkyLight();
		const IRRHITexture* SourceTexture = ((SkyLight != nullptr) ? SkyLight->GetEnvironmentTexture() : nullptr);
		if (!SourceTexture)
		{
			return;
		}
		// The one test that keeps the dispatch off the frame path. A sky light recreated by an
		// edit resolves to a different texture, so a swapped asset and a new sky light are the
		// same case here, and a frame where nothing moved costs one comparison.
		if (SourceTexture == EnvironmentSHBakedSource)
		{
			return;
		}

		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		if (!RenderDevice)
		{
			return;
		}
		if (EnvironmentSHBuffer.IsRenderResourceValid() == FALSE)
		{
			const UINT32 ElementSize = static_cast<UINT32>(sizeof(Vector4));
			EnvironmentSHBuffer.Create(RenderDevice
				, RBufferDesc(static_cast<UINT64>(ElementSize) * RCommonSettings::RENDER_ENVIRONMENT_SH_COEFFICIENT_NUM
					// Both views: the bake writes it as an unordered access view and the lighting
					// pass reads it as a shader resource view. A structured buffer's two views are
					// built independently by the back-end, so one buffer carries both.
					, static_cast<UINT8>(RBindFlagType::BIND_SHADER_RESOURCE | RBindFlagType::BIND_UNORDERED_ACCESS)
					, ElementSize
					, RResourceMiscFlagType::RESOURCE_MISC_BUFFER_STRUCTURED));

			// Created as zeros rather than left holding whatever the allocation came with. The
			// coefficients are read by the lighting pass in the same frame they are written, so a frame
			// where the dispatch cannot be recorded - a cubemap whose resource is not up yet, a plan
			// without the bindings - would otherwise shade the scene with uninitialised floats, which
			// is light from nowhere at best and a NaN at worst.
			Vector4 ZeroCoefficients[RCommonSettings::RENDER_ENVIRONMENT_SH_COEFFICIENT_NUM];
			for (UINT32 CoefficientIndex = 0u; CoefficientIndex < RCommonSettings::RENDER_ENVIRONMENT_SH_COEFFICIENT_NUM; CoefficientIndex++)
			{
				ZeroCoefficients[CoefficientIndex] = Vector4(0.f, 0.f, 0.f, 0.f);
			}
			EnvironmentSHBuffer.Upload(RenderDevice, ZeroCoefficients
				, static_cast<UINT32>(sizeof(Vector4)) * RCommonSettings::RENDER_ENVIRONMENT_SH_COEFFICIENT_NUM, 0u);
		}
		IRRHIBuffer* CoefficientBuffer = EnvironmentSHBuffer.Buffer;
		if (!CoefficientBuffer)
		{
			ReportSkippedDraw(EString(PE_TEXT("the environment SH bake")), EString(PE_TEXT("its coefficient buffer has no render resource")));
			return;
		}
		// A dispatch may only write from the unordered access state and the lighting pass may only
		// read from the shader resource state, so a pair of transitions brackets the dispatch. The
		// test before each one is what keeps a transition whose two states already match from
		// being emitted, which the API refuses rather than ignores.
		CurrentCommandList->SetResourceState(CoefficientBuffer, ERHIResourceState::RHI_RESOURCE_STATE_UNORDERED_ACCESS);

		// A bake is a one-shot compute pass; it gets a profiler bracket of its
		// own so its cost is not folded into whichever frame happens to trigger
		// it. Every early out above leaves before this point.
		PE_GPU_PROFILER_PASS_BEGIN(CurrentCommandList, PE_TEXT("EnvironmentSH"));

		// Bound by name through the compute stage's own plan, so neither a register nor a slot is
		// written down here - the same rule the light lists follow on the pixel stage.
		EShaderParameterSet Parameters;
		Parameters.SetTexture(EName(), EName(PE_TEXT("EnvironmentCube")), SourceTexture);
		Parameters.SetStructuredBuffer(EName(), EName(PE_TEXT("EnvironmentSHOutput")), &EnvironmentSHBuffer, TRUE);

		// One threadgroup: the kernel hands one coefficient to each of nine lanes and lets each
		// scan the whole sample set itself, so there is no reduction, no group shared memory and
		// nothing here to size against the cubemap's resolution.
		const BOOL32 bDispatched = DispatchCompute(CurrentCommandList, *EnvironmentSHProgram, Parameters
			, 1u, 1u, 1u, EName(SHADER_BINDING_SCOPE_ENVIRONMENT_SH));

		PE_GPU_PROFILER_PASS_END(CurrentCommandList);

		CurrentCommandList->SetResourceState(CoefficientBuffer, ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);

		if (bDispatched == FALSE)
		{
			// The dispatch would have read an unbound cube and written zero coefficients, and the
			// bake would then be marked done - the indirect term would stay black for the session.
			ReportSkippedDraw(EString(PE_TEXT("the environment SH bake")), EString(PE_TEXT("its state or bindings are not usable")));
			return;
		}
		EnvironmentSHBakedSource = SourceTexture;

		// One line per bake and a bake only happens when the cube behind the sky changes, so this
		// is the record that the dispatch ran rather than that the pass was skipped.
#if ENGINE_EDITOR_ONLY
		PE_LOG_LOG(EString(PE_TEXT("[SceneRenderer] Baked the environment SH from the sky's cube.")));
#endif	// ENGINE_EDITOR_ONLY
	}
	void RSceneRenderer::ReleaseSpecularIBLResources()
	{
		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();

		if (EnvironmentBRDFLUTUAVView)
		{
			if (RenderDevice)
			{
				RenderDevice->DestroyTextureUAVView(EnvironmentBRDFLUTUAVView);
			}
			EnvironmentBRDFLUTUAVView = nullptr;
		}
		for (UINT32 ViewIndex = 0u; ViewIndex < PrefilteredEnvironmentUAVViews.Num<UINT32>(); ViewIndex++)
		{
			if ((RenderDevice) && (PrefilteredEnvironmentUAVViews[ViewIndex]))
			{
				RenderDevice->DestroyTextureUAVView(PrefilteredEnvironmentUAVViews[ViewIndex]);
			}
		}
		PrefilteredEnvironmentUAVViews.Empty();

		// ReleaseGPU drops the handles when the device is already gone, so one call covers both
		// the shutdown and the device-alive windows.
		PrefilteredEnvironmentCube.ReleaseGPU(RenderDevice);
		EnvironmentBRDFLUT.ReleaseGPU(RenderDevice);
		EnvironmentSHBuffer.ReleaseGPU(RenderDevice);

		PrefilteredEnvironmentMipCount = 0u;
		PrefilteredEnvironmentResolutionExponent = 0u;
		EnvironmentPrefilterBakedSource = nullptr;
		EnvironmentPrefilterBakedMean = 0.f;
		// The coefficients live in the buffer above, so the baked source marker goes with it and
		// a restarted renderer bakes again instead of keeping the previous device's answer.
		EnvironmentSHBakedSource = nullptr;
		bEnvironmentBRDFLUTBaked = FALSE;
	}
	BOOL32 RSceneRenderer::EnsurePrefilteredEnvironmentResources(IRRHIDevice* InRenderDevice, const UINT32 InResolutionExponent)
	{
		if ((!InRenderDevice) || (InResolutionExponent < 4u) || (InResolutionExponent > 10u))
		{
			return FALSE;
		}
		if ((PrefilteredEnvironmentResolutionExponent == InResolutionExponent)
			&& (PrefilteredEnvironmentCube.IsRenderResourceValid() != FALSE))
		{
			return TRUE;
		}

		// The exponent defines the base level; the chain runs down to 1 x 1, so a 256 base has
		// nine levels. Roughness maps linearly onto that chain at sample time.
		const UINT32 BaseResolution = (1u << InResolutionExponent);
		const UINT32 MipCount = (InResolutionExponent + 1u);

		for (UINT32 ViewIndex = 0u; ViewIndex < PrefilteredEnvironmentUAVViews.Num<UINT32>(); ViewIndex++)
		{
			if (PrefilteredEnvironmentUAVViews[ViewIndex])
			{
				InRenderDevice->DestroyTextureUAVView(PrefilteredEnvironmentUAVViews[ViewIndex]);
			}
		}
		PrefilteredEnvironmentUAVViews.Empty();
		PrefilteredEnvironmentCube.ReleaseGPU(InRenderDevice);
		EnvironmentPrefilterBakedSource = nullptr;
		EnvironmentPrefilterBakedMean = 0.f;

		RTextureDesc TextureDesc(BaseResolution, BaseResolution
			, static_cast<UINT8>(static_cast<UINT8>(RBindFlagType::BIND_SHADER_RESOURCE) | static_cast<UINT8>(RBindFlagType::BIND_UNORDERED_ACCESS))
			, RFormatType::FORMAT_R16G16B16A16_FLOAT);
		TextureDesc.MipLevels = MipCount;
		// Six faces carrying the cube flag: the resource is written one mip at a time through
		// 2D array UAV views, since no D3D version has a cube UAV dimension, and it is read back
		// through a cube SRV. That read side is the reason for the flag: a cube view gives the
		// sampling side hardware direction lookup and the seamless filtering across face borders
		// that a 2D array view cannot express. D3D11 needs the flag on the resource; D3D12 takes
		// cube-ness from the view alone, so the same desc serves both.
		TextureDesc.ArraySize = 6u;
		TextureDesc.MiscFlags = static_cast<UINT8>(RResourceMiscFlagType::RESOURCE_MISC_TEXTURECUBE);
		if (InRenderDevice->CreateTexture2DResource(TextureDesc, Color4::Black(), RRHISubresourceData(), PrefilteredEnvironmentCube) == FALSE)
		{
			PrefilteredEnvironmentResolutionExponent = 0u;
			return FALSE;
		}

		for (UINT32 MipIndex = 0u; MipIndex < MipCount; MipIndex++)
		{
			RRHITextureUAVDesc UAVDesc;
			UAVDesc.MipSlice = MipIndex;
			UAVDesc.FirstArraySlice = 0u;
			UAVDesc.ArraySize = 6u;
			IRRHITextureUAVView* View = nullptr;
			if ((InRenderDevice->CreateTextureUAVView(PrefilteredEnvironmentCube.Texture, UAVDesc, &View) == FALSE) || (!View))
			{
				for (UINT32 CreatedIndex = 0u; CreatedIndex < PrefilteredEnvironmentUAVViews.Num<UINT32>(); CreatedIndex++)
				{
					if (PrefilteredEnvironmentUAVViews[CreatedIndex])
					{
						InRenderDevice->DestroyTextureUAVView(PrefilteredEnvironmentUAVViews[CreatedIndex]);
					}
				}
				PrefilteredEnvironmentUAVViews.Empty();
				PrefilteredEnvironmentCube.ReleaseGPU(InRenderDevice);
				PrefilteredEnvironmentResolutionExponent = 0u;
				return FALSE;
			}
			PrefilteredEnvironmentUAVViews.Add(View);
		}

		PrefilteredEnvironmentMipCount = MipCount;
		PrefilteredEnvironmentResolutionExponent = InResolutionExponent;
		return TRUE;
	}
	BOOL32 RSceneRenderer::EnsureBRDFLUTResources(IRRHIDevice* InRenderDevice)
	{
		if (!InRenderDevice)
		{
			return FALSE;
		}
		if ((EnvironmentBRDFLUT.IsRenderResourceValid() != FALSE) && (EnvironmentBRDFLUTUAVView != nullptr))
		{
			return TRUE;
		}
		if (EnvironmentBRDFLUTUAVView)
		{
			InRenderDevice->DestroyTextureUAVView(EnvironmentBRDFLUTUAVView);
			EnvironmentBRDFLUTUAVView = nullptr;
		}
		EnvironmentBRDFLUT.ReleaseGPU(InRenderDevice);
		bEnvironmentBRDFLUTBaked = FALSE;

		// 256 x 256 is the usual size for a DFG table: the function is smooth, and the table is
		// generated once. R16G16_FLOAT keeps the pair exact enough that the fit error is gone.
		RTextureDesc TextureDesc(256u, 256u
			, static_cast<UINT8>(static_cast<UINT8>(RBindFlagType::BIND_SHADER_RESOURCE) | static_cast<UINT8>(RBindFlagType::BIND_UNORDERED_ACCESS))
			, RFormatType::FORMAT_R16G16_FLOAT);
		if (InRenderDevice->CreateTexture2DResource(TextureDesc, Color4::Black(), RRHISubresourceData(), EnvironmentBRDFLUT) == FALSE)
		{
			return FALSE;
		}

		RRHITextureUAVDesc UAVDesc;
		UAVDesc.MipSlice = 0u;
		UAVDesc.FirstArraySlice = 0u;
		UAVDesc.ArraySize = 1u;
		if ((InRenderDevice->CreateTextureUAVView(EnvironmentBRDFLUT.Texture, UAVDesc, &EnvironmentBRDFLUTUAVView) == FALSE)
			|| (!EnvironmentBRDFLUTUAVView))
		{
			EnvironmentBRDFLUT.ReleaseGPU(InRenderDevice);
			return FALSE;
		}
		return TRUE;
	}
	void RSceneRenderer::RenderEnvironmentBRDFLUT()
	{
		if ((!CurrentCommandList) || (bEnvironmentBRDFLUTBaked != FALSE))
		{
			return;
		}
		if (!EnvironmentBRDFProgram)
		{
			// Same retry as the SH bake: the start up resolution is sync, and a program that was
			// not assembled then would never be asked for again, because this bake is one shot.
			if (const EShaderInstance* BRDFInstance = RequireEnvironmentBRDFProgramInstance())
			{
				EnvironmentBRDFProgramInstance = BRDFInstance;
				EnvironmentBRDFProgram = BRDFInstance->GetProgram();
			}
			if (!EnvironmentBRDFProgram)
			{
				ReportSkippedDraw(EString(PE_TEXT("the environment BRDF LUT")), EString(PE_TEXT("its compute program did not assemble")));
				return;
			}
		}
		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		if (!RenderDevice)
		{
			return;
		}
		if (EnsureBRDFLUTResources(RenderDevice) == FALSE)
		{
			// This bake runs once and leaves no other trace, so a failure that only skipped it
			// would look from the picture exactly like a feature nobody implemented: the specular
			// term would sample a black table and contribute zero.
			ReportSkippedDraw(EString(PE_TEXT("the environment BRDF LUT")), EString(PE_TEXT("its lookup table could not be created")));
			return;
		}
		if (EnvironmentBRDFParameterBlock.EnsureInitialized(RenderDevice, *EnvironmentBRDFProgram) == FALSE)
		{
			ReportSkippedDraw(EString(PE_TEXT("the environment BRDF LUT")), EString(PE_TEXT("its parameter block is not declared by its own program")));
			return;
		}
		IRRHITexture* LUTTexture = EnvironmentBRDFLUT.Texture;
		if (!LUTTexture)
		{
			return;
		}

		const UINT32 Resolution = 256u;
		const UINT32 SampleCount = 512u;
		const EName BlockName(PE_TEXT("BRDFLUTParams"));
		EShaderParameterSet& BlockParameters = EnvironmentBRDFParameterBlock.GetParameters();
		WriteShaderUIntArray(BlockParameters, BlockName, EName(PE_TEXT("Resolution")), &Resolution, 1u);
		WriteShaderUIntArray(BlockParameters, BlockName, EName(PE_TEXT("SampleCount")), &SampleCount, 1u);
		EnvironmentBRDFParameterBlock.Upload(RenderDevice);

		CurrentCommandList->SetResourceState(LUTTexture, ERHIResourceState::RHI_RESOURCE_STATE_UNORDERED_ACCESS);

		// One-shot bake, bracketed like the SH bake. Every early out above
		// leaves before this point.
		PE_GPU_PROFILER_PASS_BEGIN(CurrentCommandList, PE_TEXT("EnvironmentBRDF"));

		EShaderParameterSet Parameters;
		Parameters.SetTextureUAV(EName(), EName(PE_TEXT("EnvironmentBRDFLUT")), EnvironmentBRDFLUTUAVView);
		const UINT32 GroupNum = ((Resolution + 7u) / 8u);
		const BOOL32 bDispatched = DispatchCompute(CurrentCommandList, *EnvironmentBRDFProgram, Parameters
			, GroupNum, GroupNum, 1u, EName(SHADER_BINDING_SCOPE_ENVIRONMENT_BRDF)
			, [this](IRCommandList* InList, const EShaderProgram& InProgram) -> void
			{
				EnvironmentBRDFParameterBlock.Bind(InList, InProgram);
			});

		PE_GPU_PROFILER_PASS_END(CurrentCommandList);

		CurrentCommandList->SetResourceState(LUTTexture, ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);

		if (bDispatched == FALSE)
		{
			// Same failure the prefilter guards against: a one-shot bake that dispatched against
			// an unbound table would write nothing and then be marked done.
			ReportSkippedDraw(EString(PE_TEXT("the environment BRDF LUT")), EString(PE_TEXT("its state or bindings are not usable")));
			return;
		}
		bEnvironmentBRDFLUTBaked = TRUE;

#if ENGINE_EDITOR_ONLY
		// The counterpart of the prefilter's line: the two halves of the split sum each say they
		// were produced, so a session that shows no reflection can be told from a session that
		// never baked one.
		PE_LOG_LOG(EString(PE_TEXT("[SceneRenderer] Baked the environment BRDF LUT at "))
			+ ToString(Resolution) + EString(PE_TEXT(" with ")) + ToString(SampleCount) + EString(PE_TEXT(" samples.")));
#endif	// ENGINE_EDITOR_ONLY
	}
	void RSceneRenderer::RenderEnvironmentPrefilter()
	{
		if ((!Scene) || (!CurrentCommandList))
		{
			return;
		}
		if (!EnvironmentPrefilterProgram)
		{
			// Same retry as the SH bake. Without this, a program the start up resolution missed
			// stays null for the session and the prefilter never records its dispatch - which
			// leaves the prefiltered cube at its creation contents and reads as "no environment
			// reflection" for every material.
			if (const EShaderInstance* PrefilterInstance = RequireEnvironmentPrefilterProgramInstance())
			{
				EnvironmentPrefilterProgramInstance = PrefilterInstance;
				EnvironmentPrefilterProgram = PrefilterInstance->GetProgram();
			}
			if (!EnvironmentPrefilterProgram)
			{
				ReportSkippedDraw(EString(PE_TEXT("the environment prefilter")), EString(PE_TEXT("its compute program did not assemble")));
				return;
			}
		}
		const RSkyLightSceneProxy* SkyLight = FindPrimarySkyLight();
		const IRRHITexture* SourceTexture = ((SkyLight != nullptr) ? SkyLight->GetEnvironmentTexture() : nullptr);
		if (!SourceTexture)
		{
			// A scene without a sky is legal, but it is also the first gate that produces a black
			// prefiltered cube, so it is named once per session rather than left to the picture.
			ReportSkippedDraw(EString(PE_TEXT("the environment prefilter")), EString(PE_TEXT("the scene has no sky light with an environment cube")));
			return;
		}
		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		if (!RenderDevice)
		{
			return;
		}

		const UINT32 ResolutionExponent = SkyLight->GetPrefilterResolutionExponent();
		const FLOAT CubeMeanLuminance = ((SkyLight->GetCubeMeanLuminance() > 0.0001f)
			? SkyLight->GetCubeMeanLuminance() : 1.f);
		// One comparison for "nothing moved", a swapped cube, a changed mean and a changed
		// resolution alike: each of them is a different bake.
		if ((SourceTexture == EnvironmentPrefilterBakedSource)
			&& (ResolutionExponent == PrefilteredEnvironmentResolutionExponent)
			&& (CubeMeanLuminance == EnvironmentPrefilterBakedMean))
		{
			return;
		}

		if (EnsurePrefilteredEnvironmentResources(RenderDevice, ResolutionExponent) == FALSE)
		{
			ReportSkippedDraw(EString(PE_TEXT("the environment prefilter")), EString(PE_TEXT("its prefiltered cube could not be created")));
			return;
		}
		if (EnvironmentPrefilterParameterBlock.EnsureInitialized(RenderDevice, *EnvironmentPrefilterProgram) == FALSE)
		{
			// Silent before: a block the program does not declare means the dispatch would run
			// with every MipResolution/SampleCount at zero, which writes at most one texel per
			// face and then marks the bake as done. Naming it here is what keeps that from
			// reading as "the prefilter produced nothing".
			ReportSkippedDraw(EString(PE_TEXT("the environment prefilter")), EString(PE_TEXT("its parameter block is not declared by its own program")));
			return;
		}
		IRRHITexture* PrefilteredTexture = PrefilteredEnvironmentCube.Texture;
		if (!PrefilteredTexture)
		{
			ReportSkippedDraw(EString(PE_TEXT("the environment prefilter")), EString(PE_TEXT("its prefiltered cube has no render texture")));
			return;
		}

		CurrentCommandList->SetResourceState(PrefilteredTexture, ERHIResourceState::RHI_RESOURCE_STATE_UNORDERED_ACCESS);

		// One pass covers every mip: the bracket stays outside the loop so the
		// frame shows a single "EnvironmentPrefilter" cost rather than a
		// same-named row per mip. The loop only breaks, never returns, so the
		// End below is always reached.
		PE_GPU_PROFILER_PASS_BEGIN(CurrentCommandList, PE_TEXT("EnvironmentPrefilter"));

		const EName BlockName(PE_TEXT("PrefilterParams"));
		const UINT32 BaseResolution = (1u << ResolutionExponent);
		const UINT32 SourceCubeResolution = EMath::Max(SourceTexture->GetWidth(), 1u);
		EShaderParameterSet Parameters;
		Parameters.SetTexture(EName(), EName(PE_TEXT("EnvironmentCube")), SourceTexture);
		BOOL32 bAllMipsDispatched = TRUE;
		for (UINT32 MipIndex = 0u; MipIndex < PrefilteredEnvironmentMipCount; MipIndex++)
		{
			if ((MipIndex >= PrefilteredEnvironmentUAVViews.Num<UINT32>()) || (!PrefilteredEnvironmentUAVViews[MipIndex]))
			{
				bAllMipsDispatched = FALSE;
				break;
			}
			const UINT32 MipResolution = EMath::Max(BaseResolution >> MipIndex, 1u);
			// Rough mips have fewer pixels but need more samples to smooth the kernel; the cap
			// keeps a one-shot bake bounded.
			const UINT32 SampleCount = EMath::Min(128u + (MipIndex * 64u), 512u);

			EShaderParameterSet& BlockParameters = EnvironmentPrefilterParameterBlock.GetParameters();
			WriteShaderUIntArray(BlockParameters, BlockName, EName(PE_TEXT("MipIndex")), &MipIndex, 1u);
			WriteShaderUIntArray(BlockParameters, BlockName, EName(PE_TEXT("MipCount")), &PrefilteredEnvironmentMipCount, 1u);
			WriteShaderUIntArray(BlockParameters, BlockName, EName(PE_TEXT("MipResolution")), &MipResolution, 1u);
			WriteShaderUIntArray(BlockParameters, BlockName, EName(PE_TEXT("SourceCubeResolution")), &SourceCubeResolution, 1u);
			WriteShaderUIntArray(BlockParameters, BlockName, EName(PE_TEXT("SampleCount")), &SampleCount, 1u);
			WriteShaderScalar(BlockParameters, BlockName, EName(PE_TEXT("CubeMeanLuminance")), CubeMeanLuminance);
			EnvironmentPrefilterParameterBlock.Upload(RenderDevice);

			Parameters.SetTextureUAV(EName(), EName(PE_TEXT("PrefilteredEnvironmentCube")), PrefilteredEnvironmentUAVViews[MipIndex]);
			const UINT32 GroupNum = ((MipResolution + 7u) / 8u);
			// The binding side refuses a set whose index driven resources have no index
			// fields. Dispatching anyway would write nothing and then mark the bake as done,
			// which is exactly the "prefiltered cube is black" state.
			if (DispatchCompute(CurrentCommandList, *EnvironmentPrefilterProgram, Parameters
				, GroupNum, GroupNum, 6u, EName(SHADER_BINDING_SCOPE_ENVIRONMENT_PREFILTER)
				, [this](IRCommandList* InList, const EShaderProgram& InProgram) -> void
				{
					EnvironmentPrefilterParameterBlock.Bind(InList, InProgram);
				}) == FALSE)
			{
				bAllMipsDispatched = FALSE;
				break;
			}
		}

		PE_GPU_PROFILER_PASS_END(CurrentCommandList);

		CurrentCommandList->SetResourceState(PrefilteredTexture, ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);

		if ((bAllMipsDispatched == FALSE) || (PrefilteredEnvironmentMipCount == 0u))
		{
			// Every mip has to be written before the cube is readable: a partial chain would
			// leave the levels the sampling side reaches at their creation contents. The bake
			// is not marked done, so the next frame tries the whole chain again.
			ReportSkippedDraw(EString(PE_TEXT("the environment prefilter")), EString(PE_TEXT("its mip chain could not be dispatched in full")));
			return;
		}
		EnvironmentPrefilterBakedSource = SourceTexture;
		EnvironmentPrefilterBakedMean = CubeMeanLuminance;

#if ENGINE_EDITOR_ONLY
		PE_LOG_LOG(EString(PE_TEXT("[SceneRenderer] Prefiltered the environment cube at "))
			+ ToString(BaseResolution) + EString(PE_TEXT(" base with ")) + ToString(PrefilteredEnvironmentMipCount)
			+ EString(PE_TEXT(" mips, cube mean ")) + ToString(CubeMeanLuminance) + EString(PE_TEXT(" (divided out).")));
#endif	// ENGINE_EDITOR_ONLY
	}
	RSkyLightSceneProxy* RSceneRenderer::FindPrimarySkyLight() noexcept
	{
		if (!Scene)
		{
			return nullptr;
		}
		// The first sky light that has a cube behind it. Order is the scene's list order, which is
		// not a choice this makes: the frame's environment is whichever one the scene offers first,
		// and a scene with two skies is a scene that will have to decide which one it means.
		RSceneProxyMapping<RSkyLightSceneProxy>& SkyLights = Scene->GetSkyLightProxies();
		for (UINT32 SkyLightIndex = 0u, SkyLightNum = SkyLights.GetSceneProxyCount(); SkyLightIndex < SkyLightNum; SkyLightIndex++)
		{
			RSkyLightSceneProxy* SkyLight = SkyLights.SceneProxies[SkyLightIndex];
			if ((SkyLight != nullptr) && (SkyLight->GetEnvironmentTexture() != nullptr))
			{
				return SkyLight;
			}
		}
		return nullptr;
	}
	void RSceneRenderer::BindIndirectLightingParameters(IRCommandList* InCommandList, const EShaderProgram& InProgram)
	{
		if (!InCommandList)
		{
			return;
		}
		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		if (!RenderDevice)
		{
			return;
		}
		if (!IndirectLightingParameterBlock.EnsureInitialized(RenderDevice, InProgram))
		{
			// The program does not declare the block, so there is nothing to publish into and nothing
			// to bind. A pass that shades declares it; this is a program that does not.
			return;
		}

		const RSkyLightSceneProxy* SkyLight = FindPrimarySkyLight();
		// No sky means no environment, and the block has to carry that rather than the previous
		// frame's values: the pair goes to zero, the indirect term contributes nothing, and a scene
		// without a sky looks like a scene without a sky.
		const Color3 AdjustColor = ((SkyLight != nullptr) ? SkyLight->GetAdjustColor() : Color3::Black());
		const FLOAT AdjustIntensity = ((SkyLight != nullptr) ? SkyLight->GetAdjustIntensity() : 0.f);
		// The normalisation divisor and the prefiltered chain's level count. The first is what
		// makes AdjustIntensity a true mean; the second is what lets the specular term map
		// perceptual roughness onto the chain without querying the texture.
		const FLOAT CubeMeanLuminance = ((SkyLight != nullptr)
			? ((SkyLight->GetCubeMeanLuminance() > 0.0001f) ? SkyLight->GetCubeMeanLuminance() : 1.f) : 1.f);
		const FLOAT PrefilterMipCount = ((PrefilteredEnvironmentMipCount > 0u)
			? static_cast<FLOAT>(PrefilteredEnvironmentMipCount) : 1.f);

		// Said once, because this pair is the number the whole indirect term is multiplied by: an
		// environment that shades nothing is either zero coefficients (the bake wrote nothing) or a
		// zero scale here, and the two are indistinguishable from the picture.
		if ((bIndirectLightingParamsReported == FALSE) && (SkyLight != nullptr))
		{
			bIndirectLightingParamsReported = TRUE;
			PE_LOG_LOG(EString(PE_TEXT("[SceneRenderer] The indirect term is scaled by the sky light's tint ("))
				+ ToString(AdjustColor.r) + EString(PE_TEXT(", ")) + ToString(AdjustColor.g) + EString(PE_TEXT(", "))
				+ ToString(AdjustColor.b) + EString(PE_TEXT(") times intensity ")) + ToString(AdjustIntensity)
				+ EString(PE_TEXT(".")));
		}

		// Written every frame and uploaded only when something moved: the block reports which
		// mirrors are stale, so a still sky costs a comparison rather than a copy.
		const EName BlockName(SHADER_BLOCK_INDIRECT_LIGHTING_PARAMS);
		EShaderParameterSet& Parameters = IndirectLightingParameterBlock.GetParameters();
		WriteShaderVector4(Parameters, BlockName, EName(SHADER_FIELD_SKY_LIGHT_COLOR_LUMINANCE)
			, Vector4(AdjustColor.r, AdjustColor.g, AdjustColor.b, AdjustIntensity));
		WriteShaderScalar(Parameters, BlockName, EName(SHADER_FIELD_SKY_CUBE_MEAN_LUMINANCE), CubeMeanLuminance);
		WriteShaderScalar(Parameters, BlockName, EName(SHADER_FIELD_PREFILTER_MIP_COUNT), PrefilterMipCount);
		IndirectLightingParameterBlock.Upload(RenderDevice);
		IndirectLightingParameterBlock.Bind(InCommandList, InProgram);
	}
	void RSceneRenderer::AddWaterLightingParameters(EShaderParameterSet& InOutOverrides, RViewProxy* InView)
	{
		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		if (!RenderDevice)
		{
			return;
		}

		// The light lists are this view's; the counts that bound the loops travel in GlobalParams
		// and were bound with the rest of the engine block before this call.
		if (InView)
		{
			FRenderDataTable& ViewData = InView->GetViewDataTable();
			RRHIStructuredBuffer* DirectionalList = ViewData.GetBuffer(FDirectionalLightListId::GetKey());
			RRHIStructuredBuffer* LocalList = ViewData.GetBuffer(FLocalLightListId::GetKey());
			if ((DirectionalList != nullptr) && (LocalList != nullptr))
			{
				InOutOverrides.SetStructuredBuffer(EName(), EName(PE_TEXT("DirectionalLights")), DirectionalList);
				InOutOverrides.SetStructuredBuffer(EName(), EName(PE_TEXT("LocalLights")), LocalList);
			}
			// The water program shades in the lighting pass shape, so it reads the same shadow
			// data the deferred pass does: the directional screen space mask and the local light
			// atlas. A view without shadow data leaves the names out; its light list carries no
			// shadow address, so those terms stay one instead of sampling an unbound view.
			const BOOL32 bHasShadowMask = IsDirectionalShadowMaskAvailable(InView->GetUniqueID());
			IRRHITexture* ShadowMaskTarget = ViewData.GetTexture<FDirectionalShadowMaskTag>();
			if ((bHasShadowMask != FALSE) && (ShadowMaskTarget != nullptr))
			{
				InOutOverrides.SetTexture(EName(), EName(PE_TEXT("DirectionalShadowMask0")), ShadowMaskTarget);
			}
			RViewShadowState** ShadowStatePtr = ViewShadowStates.FindValueAsPtr(InView->GetUniqueID());
			if ((bHasShadowMask != FALSE) && (ShadowStatePtr != nullptr) && (*ShadowStatePtr != nullptr))
			{
				IRRHITexture* AtlasTexture = (*ShadowStatePtr)->Atlas.GetTexture();
				if (AtlasTexture)
				{
					InOutOverrides.SetTexture(EName(), EName(PE_TEXT("ShadowMapAtlas")), AtlasTexture);
					InOutOverrides.SetStructuredBuffer(EName(), EName(PE_TEXT("ShadowSlots")), &(*ShadowStatePtr)->SlotBuffer);
				}
			}
		}
		InOutOverrides.SetStructuredBuffer(EName(), EName(PE_TEXT("EnvironmentSH")), &EnvironmentSHBuffer);

		// The split sum's two halves, with the same "not baked yet" defaults the lighting pass
		// uses: a black cube and a black table mean zero reflection, not a stale descriptor.
		IRRHITexture* PrefilteredTexture = RenderDevice->GetDefaultTexture(RDefaultBindingTextureType::DEFAULT_BINDING_TEXTURE_CUBE);
		if ((EnvironmentPrefilterBakedSource != nullptr) && (PrefilteredEnvironmentCube.IsRenderResourceValid() != FALSE))
		{
			PrefilteredTexture = PrefilteredEnvironmentCube.Texture;
		}
		IRRHITexture* BRDFLUTTexture = RenderDevice->GetDefaultTexture(RDefaultBindingTextureType::DEFAULT_BINDING_TEXTURE_2D);
		if ((bEnvironmentBRDFLUTBaked != FALSE) && (EnvironmentBRDFLUT.IsRenderResourceValid() != FALSE))
		{
			BRDFLUTTexture = EnvironmentBRDFLUT.Texture;
		}
		InOutOverrides.SetTexture(EName(), EName(PE_TEXT("PrefilteredEnvironmentCube")), PrefilteredTexture);
		InOutOverrides.SetTexture(EName(), EName(PE_TEXT("EnvironmentBRDFLUT")), BRDFLUTTexture);

		// The scene colour copy this view's translucent pass samples. It was recorded immediately
		// before the pass, so the contents are this frame's pre-water scene colour.
		if (InView)
		{
			// Black when this frame did not record the copy: the material's luma test then emits
			// no refraction correction instead of adding the previous frame's scene.
			IRRHITexture* CopyTexture = RenderDevice->GetDefaultTexture(RDefaultBindingTextureType::DEFAULT_BINDING_TEXTURE_2D);
			FRenderDataTable& ViewData = InView->GetViewDataTable();
			if ((ViewData.IsWritten(FSceneColorCopyId::GetKey()) != FALSE)
				&& (ViewData.GetTexture<FSceneColorCopyTag>() != nullptr))
			{
				CopyTexture = ViewData.GetTexture<FSceneColorCopyTag>();
			}
			InOutOverrides.SetTexture(EName(), EName(PE_TEXT("SceneColorCopy")), CopyTexture);
		}
	}
	void RSceneRenderer::BindWaterIndirectLightingParameters(IRCommandList* InCommandList, const EShaderProgram& InProgram)
	{
		// The indirect block belongs to the lighting pass but the values are frame wide, and the
		// water program declares the same block at its own slot. Publishing here uploads only the
		// mirrors that moved, so calling it per water draw is a comparison rather than a copy.
		BindIndirectLightingParameters(InCommandList, InProgram);
	}
	void RSceneRenderer::ValidateLightBufferLayout()
	{
#if ENGINE_EDITOR_ONLY
		if (!SceneLightingProgram)
		{
			return;
		}
		const EShaderStageEntry* PixelEntry = ResolveShaderStageEntry(*SceneLightingProgram, EShaderStageType::SHADER_STAGE_PIXEL);
		if (!PixelEntry)
		{
			return;
		}

		// The reflected size of a structured buffer's element is its field count times the
		// space one field takes, and a field's ByteOffset is zero for a struct member - the
		// compiler only reports a constant buffer layout. So the size is derived from the
		// formats, which is exactly why every member of both light structs is one 16 byte slot:
		// it makes this sum equal to the field count times sixteen and the comparison below a
		// statement about the order of the list rather than about packing rules.
		const EName ResourceNames[] = { EName(PE_TEXT("DirectionalLights")), EName(PE_TEXT("LocalLights")) };
		const UINT32 CppStrides[] = { static_cast<UINT32>(sizeof(EDirectionalLightsGPU)), static_cast<UINT32>(sizeof(ELocalLightsGPU)) };
		// Every view has its own pair, built from the same descriptors, so one of them stands for
		// all: the first view whose data table holds them is the one compared. A frame with no
		// such view has no pair to check, and the stride comparison is skipped rather than
		// reported as a mismatch.
		RRHIStructuredBuffer* SampledDirectional = nullptr;
		RRHIStructuredBuffer* SampledLocal = nullptr;
		{
			TArray<RViewProxy*> ViewProxies;
			CollectRenderViews(ViewProxies);
			for (UINT32 ViewIndex = 0u, ViewNum = ViewProxies.Num<UINT32>(); ViewIndex < ViewNum; ViewIndex++)
			{
				if (ViewProxies[ViewIndex] == nullptr)
				{
					continue;
				}
				FRenderDataTable& ViewData = ViewProxies[ViewIndex]->GetViewDataTable();
				SampledDirectional = ViewData.GetBuffer(FDirectionalLightListId::GetKey());
				SampledLocal = ViewData.GetBuffer(FLocalLightListId::GetKey());
				if ((SampledDirectional != nullptr) && (SampledLocal != nullptr))
				{
					break;
				}
			}
		}
		const UINT32 GpuStrides[] =
		{
			((SampledDirectional != nullptr) && (SampledDirectional->IsRenderResourceValid() != FALSE))
				? SampledDirectional->StructureByteStride : 0u,
			((SampledLocal != nullptr) && (SampledLocal->IsRenderResourceValid() != FALSE))
				? SampledLocal->StructureByteStride : 0u
		};

		for (UINT32 NameIndex = 0u; NameIndex < PE_ARRAYSIZE(ResourceNames); NameIndex++)
		{
			const EShaderReflectionResource* Resource = PixelEntry->Reflection.FindResource(ResourceNames[NameIndex], FALSE);
			if (!Resource)
			{
				continue;
			}
			UINT32 ShaderStride = 0u;
			for (UINT32 FieldIndex = 0u; FieldIndex < Resource->StructFields.Num<UINT32>(); FieldIndex++)
			{
				const EShaderReflectionField& Field = Resource->StructFields[FieldIndex];
				ShaderStride += (Field.Format.GetElementSlotBytes() * Field.GetElementNum());
			}
			if (ShaderStride != CppStrides[NameIndex])
			{
				PE_LOG_WARN(EString(PE_TEXT("[SceneRenderer] '")) + ResourceNames[NameIndex].ToString()
					+ EString(PE_TEXT("': the shader declares an element of ")) + ToString(ShaderStride)
					+ EString(PE_TEXT(" bytes but the c++ mirror is ")) + ToString(CppStrides[NameIndex])
					+ EString(PE_TEXT(" bytes. Components/C_Lighting.json and LightSceneProxy.h have drifted apart.")));
			}
			if ((GpuStrides[NameIndex] != 0u) && (GpuStrides[NameIndex] != CppStrides[NameIndex]))
			{
				PE_LOG_WARN(EString(PE_TEXT("[SceneRenderer] '")) + ResourceNames[NameIndex].ToString()
					+ EString(PE_TEXT("': the buffer was created with a stride of ")) + ToString(GpuStrides[NameIndex])
					+ EString(PE_TEXT(" but its element struct is ")) + ToString(CppStrides[NameIndex]) + EString(PE_TEXT(" bytes.")));
			}
		}

		// The environment coefficients are declared by the bake program rather than by the lighting
		// pass, so they are checked against that program's compute stage. What is checkable here is
		// the element stride: the element is a bare float4, so unlike the light structs the
		// reflection cannot state how many of them the shader writes. That count lives as a pair of
		// constants - RENDER_ENVIRONMENT_SH_COEFFICIENT_NUM and SH_COEFFICIENT_COUNT - and the
		// comment on the first one is where the pairing is recorded.
		if (EnvironmentSHProgram)
		{
			const EShaderStageEntry* ComputeEntry = ResolveShaderStageEntry(*EnvironmentSHProgram, EShaderStageType::SHADER_STAGE_COMPUTE);
			const EShaderReflectionResource* Resource = (ComputeEntry ? ComputeEntry->Reflection.FindResource(EName(PE_TEXT("EnvironmentSHOutput")), FALSE) : nullptr);
			if (Resource)
			{
				UINT32 ShaderStride = 0u;
				for (UINT32 FieldIndex = 0u; FieldIndex < Resource->StructFields.Num<UINT32>(); FieldIndex++)
				{
					const EShaderReflectionField& Field = Resource->StructFields[FieldIndex];
					ShaderStride += (Field.Format.GetElementSlotBytes() * Field.GetElementNum());
				}
				const UINT32 CppStride = static_cast<UINT32>(sizeof(Vector4));
				if (ShaderStride != CppStride)
				{
					PE_LOG_WARN(EString(PE_TEXT("[SceneRenderer] 'EnvironmentSHOutput': the shader declares an element of "))
						+ ToString(ShaderStride) + EString(PE_TEXT(" bytes but the c++ element is "))
						+ ToString(CppStride) + EString(PE_TEXT(" bytes. Compute/EnvironmentSH/EnvironmentSH.json and the bake's buffer have drifted apart.")));
				}
				const UINT32 GpuStride = ((EnvironmentSHBuffer.IsRenderResourceValid() != FALSE) ? EnvironmentSHBuffer.StructureByteStride : 0u);
				if ((GpuStride != 0u) && (GpuStride != CppStride))
				{
					PE_LOG_WARN(EString(PE_TEXT("[SceneRenderer] 'EnvironmentSHOutput': the buffer was created with a stride of "))
						+ ToString(GpuStride) + EString(PE_TEXT(" but its element is ")) + ToString(CppStride) + EString(PE_TEXT(" bytes.")));
				}
			}
		}

		// The shadow slot table is the same contract in another file: Components/C_Shadows.json
		// declares the element and RenderProxy/ShadowViewProxy.h mirrors it. Checked here because
		// this is the one place that already holds a program reflection and reports drift as a
		// warning; a mismatched slot table would read as a shadow in the wrong place rather than
		// as a failure.
		if (ShadowMaskProgram)
		{
			const EShaderStageEntry* MaskPixelEntry = ResolveShaderStageEntry(*ShadowMaskProgram, EShaderStageType::SHADER_STAGE_PIXEL);
			const EShaderReflectionResource* ShadowSlotResource = (MaskPixelEntry
				? MaskPixelEntry->Reflection.FindResource(EName(PE_TEXT("ShadowSlots")), FALSE) : nullptr);
			if (ShadowSlotResource)
			{
				UINT32 ShaderStride = 0u;
				for (UINT32 FieldIndex = 0u; FieldIndex < ShadowSlotResource->StructFields.Num<UINT32>(); FieldIndex++)
				{
					const EShaderReflectionField& Field = ShadowSlotResource->StructFields[FieldIndex];
					ShaderStride += (Field.Format.GetElementSlotBytes() * Field.GetElementNum());
				}
				const UINT32 CppStride = static_cast<UINT32>(sizeof(EShadowSlotGPU));
				if (ShaderStride != CppStride)
				{
					PE_LOG_WARN(EString(PE_TEXT("[SceneRenderer] 'ShadowSlots': the shader declares an element of "))
						+ ToString(ShaderStride) + EString(PE_TEXT(" bytes but the c++ mirror is "))
						+ ToString(CppStride)
						+ EString(PE_TEXT(" bytes. Components/C_Shadows.json and ShadowViewProxy.h have drifted apart.")));
				}
			}
		}
#endif	// ENGINE_EDITOR_ONLY
	}
	RViewProxy* RSceneRenderer::FindViewProxy(const ObjectIdentityType InViewIdentity) noexcept
	{
		if (!Scene)
		{
			return nullptr;
		}
		TArray<RViewProxy*>& ViewProxies = Scene->GetViewProxies().SceneProxies;
		for (INT32 ViewIndex = 0, ViewNum = ViewProxies.Num(); ViewIndex < ViewNum; ViewIndex++)
		{
			RViewProxy* ViewProxy = ViewProxies[ViewIndex];
			if (ViewProxy && (ViewProxy->GetUniqueID() == InViewIdentity))
			{
				return ViewProxy;
			}
		}
		// The views a request asked for are the renderer's own and are not in the scene list.
		for (TMap<UINT64, RViewProxy*>::TIterator It = RequestedViews.Begin(); It != RequestedViews.End(); It++)
		{
			RViewProxy* ViewProxy = It->second;
			if ((ViewProxy != nullptr) && (ViewProxy->GetUniqueID() == InViewIdentity))
			{
				return ViewProxy;
			}
		}
		return nullptr;
	}
	void RSceneRenderer::EnsureViewData(RViewProxy& InView)
	{
		const EViewport& Viewport = InView.GetRenderViewport();
		const Vector2Int ViewSize(static_cast<INT32>(Viewport.Width), static_cast<INT32>(Viewport.Height));
		EnsureViewData(InView, ViewSize);
	}
	void RSceneRenderer::EnsureViewData(RViewProxy& InView, const Vector2Int& InViewSize)
	{
		TArray<const FRenderPass*> Passes;
		BuildViewPassSet(InView, Passes);
		EnsureViewDataForPasses(InView, Passes, InViewSize);
	}
	void RSceneRenderer::EnsureViewDataForPasses(RViewProxy& InView, const TArray<const FRenderPass*>& InPasses
		, const Vector2Int& InViewSize)
	{
		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		if (RenderDevice == nullptr)
		{
			return;
		}

		// A view owns every piece its pass set refers to, read or write. Read only would drop a
		// target like GBufferF, which the base pass writes as part of its MRT but no pass reads:
		// the pass still has to draw into every slot it declares. A target supplied from outside
		// the view (a shadow view's atlas tile) is named by no pass, so such a view owns nothing.
		TArray<UINT32> DataKeys;
		for (UINT32 PassIndex = 0u, PassNum = InPasses.Num<UINT32>(); PassIndex < PassNum; PassIndex++)
		{
			const FRenderPassDesc& PassDescription = InPasses[PassIndex]->GetPassDesc();
			for (UINT32 AccessIndex = 0u; AccessIndex < PassDescription.DataAccessNum; AccessIndex++)
			{
				const FRenderDataAccess& Access = PassDescription.DataAccesses[AccessIndex];
				if (Access.Scope != ERenderDataScopeType::RENDER_DATA_SCOPE_VIEW)
				{
					continue;
				}
				if (DataKeys.Contains(Access.DataKey) == FALSE)
				{
					DataKeys.Add(Access.DataKey);
				}
			}
		}

		// The images the view hands to its consumer. A depth target is an attachment no pass
		// declares, so a capture view's role is the only thing that allocates one. A view that
		// runs no pass produces no image, so its roles are not allocated either.
		if (InView.GetEffectivePassMask() != 0ull)
		{
			for (UINT32 RoleIndex = 0u; RoleIndex < static_cast<UINT32>(EViewOutputRoleType::VIEW_OUTPUT_ROLE_COUNT); RoleIndex++)
			{
				const EViewOutputRoleType Role = static_cast<EViewOutputRoleType>(RoleIndex);
				if ((InView.GetCaptureOutputMask() & GetViewOutputRoleMask(Role)) == 0u)
				{
					continue;
				}
				const UINT32 DataKey = GetViewOutputRoleDataKey(Role);
				if ((DataKey != 0u) && (DataKeys.Contains(DataKey) == FALSE))
				{
					DataKeys.Add(DataKey);
				}
			}
		}

		// The derived list each item pass reads: the view's visible list narrowed by that
		// pass's own draw filter. It is view data so the filter runs once per frame per pass
		// instead of once per item inside the pass's collection.
		for (UINT32 PassIndex = 0u, PassNum = InPasses.Num<UINT32>(); PassIndex < PassNum; PassIndex++)
		{
			const UINT32 FilteredWorkListKey = FRenderPassRegistry::GetFilteredWorkListKey(InPasses[PassIndex]->GetPassDesc().Type);
			if ((FilteredWorkListKey != 0u) && (DataKeys.Contains(FilteredWorkListKey) == FALSE))
			{
				DataKeys.Add(FilteredWorkListKey);
			}
		}

		InView.GetViewDataTable().Ensure(DataKeys.GetData(), DataKeys.Num<UINT32>(), RenderDevice
			, &InView, InViewSize, NeedStencil, this, BuildFrameIndex);
	}
	void RSceneRenderer::CollectPassObjects(TArray<const FRenderPass*>& OutPasses) const
	{
		OutPasses.SetNum(0);
		if (BasePassObject) OutPasses.Add(BasePassObject.get());
		if (DepthPassObject) OutPasses.Add(DepthPassObject.get());
		if (WaterSurfacePassObject) OutPasses.Add(WaterSurfacePassObject.get());
		if (SkyPassObject) OutPasses.Add(SkyPassObject.get());
		if (ShadowMaskPassObject) OutPasses.Add(ShadowMaskPassObject.get());
		if (LightingPassObject) OutPasses.Add(LightingPassObject.get());
		if (ForwardPassObject) OutPasses.Add(ForwardPassObject.get());
		if (SceneColorCopyPassObject) OutPasses.Add(SceneColorCopyPassObject.get());
		if (DisplayCopyPassObject) OutPasses.Add(DisplayCopyPassObject.get());
		if (DepthLinearPassObject) OutPasses.Add(DepthLinearPassObject.get());
		if (FinalOutputPassObject) OutPasses.Add(FinalOutputPassObject.get());
	}
	void RSceneRenderer::CollectFramePassObjects(TArray<const FRenderPass*>& OutPasses) const
	{
		// Appends: the request collection walks the view passes and the world passes in one
		// array, so both kinds declare their requests in the same pass.
		if (Scene != nullptr)
		{
			Scene->GetWorldRenderManager().CollectPasses(OutPasses);
		}
	}
	static BOOL32 FramePassWritesKey(const TArray<const FRenderPass*>& InPasses, const UINT32 InDataKey)
	{
		for (UINT32 PassIndex = 0u, PassNum = InPasses.Num<UINT32>(); PassIndex < PassNum; PassIndex++)
		{
			const FRenderPassDesc& PassDesc = InPasses[PassIndex]->GetPassDesc();
			for (UINT32 AccessIndex = 0u; AccessIndex < PassDesc.DataAccessNum; AccessIndex++)
			{
				const FRenderDataAccess& Access = PassDesc.DataAccesses[AccessIndex];
				if ((Access.Scope == ERenderDataScopeType::RENDER_DATA_SCOPE_FRAME)
					&& (Access.Access == ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE) && (Access.DataKey == InDataKey))
				{
					return TRUE;
				}
			}
		}
		return FALSE;
	}
	static const FRenderPass* FindFrameDependencyProducer(const TArray<const FRenderPass*>& InFramePasses, const UINT32 InDataKey)
	{
		for (UINT32 PassIndex = 0u, PassNum = InFramePasses.Num<UINT32>(); PassIndex < PassNum; PassIndex++)
		{
			const FRenderPass* Pass = InFramePasses[PassIndex];
			if ((Pass == nullptr) || (Pass->GetPassDesc().bIsDependencyPass == FALSE))
			{
				continue;
			}
			const FRenderPassDesc& PassDesc = Pass->GetPassDesc();
			for (UINT32 AccessIndex = 0u; AccessIndex < PassDesc.DataAccessNum; AccessIndex++)
			{
				const FRenderDataAccess& Access = PassDesc.DataAccesses[AccessIndex];
				if ((Access.Scope == ERenderDataScopeType::RENDER_DATA_SCOPE_FRAME)
					&& (Access.Access == ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE) && (Access.DataKey == InDataKey))
				{
					return Pass;
				}
			}
		}
		return nullptr;
	}
	static BOOL32 IsFrameDataExternal(const UINT32 InDataKey)
	{
		const UINT32 DescIndex = FRenderDataRegistry::FindIndexByKey(InDataKey);
		if (DescIndex == GRenderDataInvalidIndex)
		{
			// A key no descriptor names is not declared external; it has no producer until the
			// pass table declares one.
			return FALSE;
		}
		return FRenderDataRegistry::GetDesc(DescIndex).bIsExternal;
	}
	// The pass list order: stage first, then the declared order, then the type. The frame pass
	// list is sorted with it, so the read audit below asks the same question of a producer.
	static BOOL32 FramePassSortsBefore(const FRenderPassDesc& InLeft, const FRenderPassDesc& InRight)
	{
		if (InLeft.Stage != InRight.Stage)
		{
			return ((InLeft.Stage < InRight.Stage) ? TRUE : FALSE);
		}
		if (InLeft.Order != InRight.Order)
		{
			return ((InLeft.Order < InRight.Order) ? TRUE : FALSE);
		}
		return ((InLeft.Type < InRight.Type) ? TRUE : FALSE);
	}
#if !(ENGINE_SHIPPING_MODE)
	static EString GetPassDisplayName(const FRenderPassDesc& InPassDesc)
	{
		if (InPassDesc.PassName != nullptr)
		{
			return EString(InPassDesc.PassName);
		}
		return EString(PE_TEXT("<unnamed>"));
	}

	void RSceneRenderer::ValidateFrameDataGraph() const
	{
		static BOOL32 bValidated = FALSE;
		if (bValidated != FALSE)
		{
			return;
		}
		bValidated = TRUE;

		const UINT32 PassNum = FRenderPassRegistry::GetPassNum();
		for (UINT32 ReaderIndex = 0u; ReaderIndex < PassNum; ReaderIndex++)
		{
			const FRenderPassDesc& Reader = FRenderPassRegistry::GetDesc(static_cast<ERenderPassType>(ReaderIndex));
			for (UINT32 ReaderAccessIndex = 0u; ReaderAccessIndex < Reader.DataAccessNum; ReaderAccessIndex++)
			{
				const FRenderDataAccess& ReadAccess = Reader.DataAccesses[ReaderAccessIndex];
				if ((ReadAccess.Scope != ERenderDataScopeType::RENDER_DATA_SCOPE_FRAME)
					|| (ReadAccess.Access != ERenderDataAccessType::RENDER_DATA_ACCESS_READ))
				{
					continue;
				}
				if (IsFrameDataExternal(ReadAccess.DataKey) != FALSE)
				{
					continue;
				}
				const FRenderPassDesc* NewestWriter = nullptr;
				for (UINT32 WriterIndex = 0u; WriterIndex < PassNum; WriterIndex++)
				{
					const FRenderPassDesc& Writer = FRenderPassRegistry::GetDesc(static_cast<ERenderPassType>(WriterIndex));
					for (UINT32 WriterAccessIndex = 0u; WriterAccessIndex < Writer.DataAccessNum; WriterAccessIndex++)
					{
						const FRenderDataAccess& WriteAccess = Writer.DataAccesses[WriterAccessIndex];
						if ((WriteAccess.Scope == ERenderDataScopeType::RENDER_DATA_SCOPE_FRAME)
							&& (WriteAccess.Access == ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE)
							&& (WriteAccess.DataKey == ReadAccess.DataKey)
							&& ((NewestWriter == nullptr) || (FramePassSortsBefore(*NewestWriter, Writer) != FALSE)))
						{
							NewestWriter = &Writer;
						}
					}
				}
				if (NewestWriter == nullptr)
				{
					PE_LOG_ERROR(EString(PE_TEXT("[Renderer] Frame data key '")) + ToString(ReadAccess.DataKey)
						+ EString(PE_TEXT("' is read by pass '")) + GetPassDisplayName(Reader)
						+ EString(PE_TEXT("' but no pass declares its write.")));
					continue;
				}
				if (FramePassSortsBefore(*NewestWriter, Reader) == FALSE)
				{
					PE_LOG_ERROR(EString(PE_TEXT("[Renderer] Frame data key '")) + ToString(ReadAccess.DataKey)
						+ EString(PE_TEXT("' is written by pass '")) + GetPassDisplayName(*NewestWriter)
						+ EString(PE_TEXT("' that does not sort before reader '")) + GetPassDisplayName(Reader)
						+ EString(PE_TEXT("'.")));
				}
			}
		}
	}
#endif	// !(ENGINE_SHIPPING_MODE)
	void RSceneRenderer::BuildFramePassInstances(TArray<FFramePassInstance>& OutInstances)
	{
		OutInstances.SetNum(0);
		if (!Scene)
		{
			return;
		}

		TArray<const FRenderPass*> FramePassObjects;
		CollectFramePassObjects(FramePassObjects);
		TArray<const FRenderPass*> FramePasses;
		Scene->GetWorldRenderManager().CollectRequestedPasses(FramePasses);

		// One frame scope read, with the desc that declared it: the audit below compares the
		// producer's place in the pass order against the reader's.
#if !(ENGINE_SHIPPING_MODE)
		struct FFrameReadAudit
		{
			UINT32					Key;
			const FRenderPassDesc*	Reader;
		};
#endif	// !(ENGINE_SHIPPING_MODE)
		// The frame reads every view pass set declares. A world level producer is pulled in when
		// a read has no writer among the passes that already run.
		TArray<UINT32> ViewFrameReads;
#if !(ENGINE_SHIPPING_MODE)
		TArray<FFrameReadAudit> ViewReadAudits;
#endif	// !(ENGINE_SHIPPING_MODE)
		{
			TArray<RViewProxy*> ViewProxies;
			CollectRenderViews(ViewProxies);
			for (UINT32 ViewIndex = 0u, ViewNum = ViewProxies.Num<UINT32>(); ViewIndex < ViewNum; ViewIndex++)
			{
				RViewProxy* View = ViewProxies[ViewIndex];
				if ((View == nullptr) || (View->ShouldRenderThisFrame() == FALSE))
				{
					continue;
				}
				TArray<const FRenderPass*> ViewPasses;
				BuildViewPassSet(*View, ViewPasses);
				for (UINT32 PassIndex = 0u, PassNum = ViewPasses.Num<UINT32>(); PassIndex < PassNum; PassIndex++)
				{
					const FRenderPassDesc& PassDesc = ViewPasses[PassIndex]->GetPassDesc();
					for (UINT32 AccessIndex = 0u; AccessIndex < PassDesc.DataAccessNum; AccessIndex++)
					{
					const FRenderDataAccess& Access = PassDesc.DataAccesses[AccessIndex];
					if ((Access.Scope == ERenderDataScopeType::RENDER_DATA_SCOPE_FRAME)
						&& (Access.Access == ERenderDataAccessType::RENDER_DATA_ACCESS_READ))
					{
						if (ViewFrameReads.Contains(Access.DataKey) == FALSE)
						{
							ViewFrameReads.Add(Access.DataKey);
						}
#if !(ENGINE_SHIPPING_MODE)
						ViewReadAudits.Add({ Access.DataKey, &PassDesc });
#endif	// !(ENGINE_SHIPPING_MODE)
					}
					}
				}
			}
		}

		BOOL32 bChanged = TRUE;
		while (bChanged != FALSE)
		{
			bChanged = FALSE;
			TArray<UINT32> RequiredKeys;
			for (UINT32 PassIndex = 0u, PassNum = FramePasses.Num<UINT32>(); PassIndex < PassNum; PassIndex++)
			{
				const FRenderPassDesc& PassDesc = FramePasses[PassIndex]->GetPassDesc();
				for (UINT32 AccessIndex = 0u; AccessIndex < PassDesc.DataAccessNum; AccessIndex++)
				{
					const FRenderDataAccess& Access = PassDesc.DataAccesses[AccessIndex];
					if ((Access.Scope == ERenderDataScopeType::RENDER_DATA_SCOPE_FRAME)
						&& (Access.Access == ERenderDataAccessType::RENDER_DATA_ACCESS_READ)
						&& (RequiredKeys.Contains(Access.DataKey) == FALSE))
					{
						RequiredKeys.Add(Access.DataKey);
					}
				}
			}
			for (UINT32 Index = 0u, Num = ViewFrameReads.Num<UINT32>(); Index < Num; Index++)
			{
				if (RequiredKeys.Contains(ViewFrameReads[Index]) == FALSE)
				{
					RequiredKeys.Add(ViewFrameReads[Index]);
				}
			}

			for (UINT32 KeyIndex = 0u, KeyNum = RequiredKeys.Num<UINT32>(); KeyIndex < KeyNum; KeyIndex++)
			{
				const UINT32 Key = RequiredKeys[KeyIndex];
				if ((FramePassWritesKey(FramePasses, Key) != FALSE) || (IsFrameDataExternal(Key) != FALSE))
				{
					continue;
				}
				const FRenderPass* Producer = FindFrameDependencyProducer(FramePassObjects, Key);
				if ((Producer != nullptr) && (FramePasses.Contains(Producer) == FALSE))
				{
					FramePasses.Add(Producer);
					bChanged = TRUE;
				}
			}
		}

#if !(ENGINE_SHIPPING_MODE)
		// The frame read audit: a producer that runs at or after its reader hands over the
		// previous frame's value. A key with no declared writer is reported once when the pass
		// table is validated; a declared producer gated out of this frame is frame state.
		{
			TArray<FFrameReadAudit> ReadAudits = ViewReadAudits;
			for (UINT32 PassIndex = 0u, PassNum = FramePasses.Num<UINT32>(); PassIndex < PassNum; PassIndex++)
			{
				const FRenderPassDesc& PassDesc = FramePasses[PassIndex]->GetPassDesc();
				for (UINT32 AccessIndex = 0u; AccessIndex < PassDesc.DataAccessNum; AccessIndex++)
				{
					const FRenderDataAccess& Access = PassDesc.DataAccesses[AccessIndex];
					if ((Access.Scope == ERenderDataScopeType::RENDER_DATA_SCOPE_FRAME)
						&& (Access.Access == ERenderDataAccessType::RENDER_DATA_ACCESS_READ))
					{
						ReadAudits.Add({ Access.DataKey, &PassDesc });
					}
				}
			}
			for (UINT32 ReadIndex = 0u, ReadNum = ReadAudits.Num<UINT32>(); ReadIndex < ReadNum; ReadIndex++)
			{
				const FFrameReadAudit& Read = ReadAudits[ReadIndex];
				if (IsFrameDataExternal(Read.Key) != FALSE)
				{
					continue;
				}
				// The defect does not move between frames, so the key is reported once.
				static TArray<UINT32> ReportedKeys;
				BOOL32 bReported = FALSE;
				for (UINT32 KeyIndex = 0u, KeyNum = ReportedKeys.Num<UINT32>(); KeyIndex < KeyNum; KeyIndex++)
				{
					if (ReportedKeys[KeyIndex] == Read.Key)
					{
						bReported = TRUE;
						break;
					}
				}
				if (bReported != FALSE)
				{
					continue;
				}
				// The newest writer governs: a read between two writes is served correctly only
				// when the later write also ran before it.
				const FRenderPassDesc* NewestWriter = nullptr;
				for (UINT32 PassIndex = 0u, PassNum = FramePasses.Num<UINT32>(); PassIndex < PassNum; PassIndex++)
				{
					const FRenderPassDesc& PassDesc = FramePasses[PassIndex]->GetPassDesc();
					for (UINT32 AccessIndex = 0u; AccessIndex < PassDesc.DataAccessNum; AccessIndex++)
					{
						const FRenderDataAccess& Access = PassDesc.DataAccesses[AccessIndex];
						if ((Access.Scope == ERenderDataScopeType::RENDER_DATA_SCOPE_FRAME)
							&& (Access.Access == ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE)
							&& (Access.DataKey == Read.Key)
							&& ((NewestWriter == nullptr) || (FramePassSortsBefore(*NewestWriter, PassDesc) != FALSE)))
						{
							NewestWriter = &(PassDesc);
						}
					}
				}
				if (NewestWriter == nullptr)
				{
					continue;
				}
				if (FramePassSortsBefore(*NewestWriter, *(Read.Reader)) == FALSE)
				{
					PE_LOG_ERROR(EString(PE_TEXT("[Renderer] Frame data key '")) + ToString(Read.Key)
						+ EString(PE_TEXT("' is written by a pass that does not run before the pass reading it.")));
					ReportedKeys.Add(Read.Key);
				}
			}
		}
#endif	// !(ENGINE_SHIPPING_MODE)

		std::sort(FramePasses.GetData(), FramePasses.GetData() + FramePasses.Num<UINT32>()
			, [](const FRenderPass* InLeft, const FRenderPass* InRight) -> BOOL32
			{
				const FRenderPassDesc& Left = InLeft->GetPassDesc();
				const FRenderPassDesc& Right = InRight->GetPassDesc();
				if (Left.Stage != Right.Stage)
				{
					return ((Left.Stage < Right.Stage) ? TRUE : FALSE);
				}
				if (Left.Order != Right.Order)
				{
					return ((Left.Order < Right.Order) ? TRUE : FALSE);
				}
				return ((Left.Type < Right.Type) ? TRUE : FALSE);
			});

		// The frame data table holds exactly the keys these passes read or write, plus the frame
		// reads the view passes declared. A marker entry costs nothing.
		TArray<UINT32> FrameKeys;
		for (UINT32 PassIndex = 0u, PassNum = FramePasses.Num<UINT32>(); PassIndex < PassNum; PassIndex++)
		{
			const FRenderPassDesc& PassDesc = FramePasses[PassIndex]->GetPassDesc();
			for (UINT32 AccessIndex = 0u; AccessIndex < PassDesc.DataAccessNum; AccessIndex++)
			{
				const FRenderDataAccess& Access = PassDesc.DataAccesses[AccessIndex];
				if ((Access.Scope == ERenderDataScopeType::RENDER_DATA_SCOPE_FRAME) && (FrameKeys.Contains(Access.DataKey) == FALSE))
				{
					FrameKeys.Add(Access.DataKey);
				}
			}
		}
		for (UINT32 Index = 0u, Num = ViewFrameReads.Num<UINT32>(); Index < Num; Index++)
		{
			if (FrameKeys.Contains(ViewFrameReads[Index]) == FALSE)
			{
				FrameKeys.Add(ViewFrameReads[Index]);
			}
		}

		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		if ((RenderDevice != nullptr) && (FrameKeys.Num<UINT32>() > 0u))
		{
			FrameData.GetFrameDataTable().Ensure(FrameKeys.GetData(), FrameKeys.Num<UINT32>(), RenderDevice
				, nullptr, Vector2Int(2, 2), NeedStencil, this, BuildFrameIndex);
		}

		for (UINT32 PassIndex = 0u, PassNum = FramePasses.Num<UINT32>(); PassIndex < PassNum; PassIndex++)
		{
			FFramePassInstance Instance;
			Instance.Pass	= FramePasses[PassIndex];
			Instance.Data	= &(FrameData.GetFrameDataTable());
			Instance.Stage	= Instance.Pass->GetPassDesc().Stage;
			OutInstances.Add(Instance);
		}
	}
	void RSceneRenderer::PrepareFramePasses(TArray<FFramePassInstance>& InOutInstances)
	{
		FFrameRenderContext Context;
		Context.Renderer	= this;
		Context.Scene		= Scene;
		Context.FrameIndex	= BuildFrameIndex;
		Context.DeltaTime	= FrameData.GetFrameDeltaTime();
		for (UINT32 Index = 0u, Num = InOutInstances.Num<UINT32>(); Index < Num; Index++)
		{
			FFramePassInstance& Instance = InOutInstances[Index];
			if (Instance.Pass != nullptr)
			{
				Instance.Pass->PrepareFrame(FrameData, Context);
			}
		}
	}
	FFramePassInstance* RSceneRenderer::FindFramePassInstance(const FRenderPass* InPass)
	{
		for (UINT32 Index = 0u, Num = WorldPassInstances.Num<UINT32>(); Index < Num; Index++)
		{
			if (WorldPassInstances[Index].Pass == InPass)
			{
				return &(WorldPassInstances[Index]);
			}
		}
		return nullptr;
	}
	void RSceneRenderer::BuildViewPassSet(const RViewProxy& InView, TArray<const FRenderPass*>& OutPasses) const
	{
		OutPasses.SetNum(0);
		TArray<const FRenderPass*> PassObjects;
		CollectPassObjects(PassObjects);
		for (UINT32 PassIndex = 0u, PassNum = PassObjects.Num<UINT32>(); PassIndex < PassNum; PassIndex++)
		{
			const FRenderPass* Pass = PassObjects[PassIndex];
			if ((Pass != nullptr) && (Pass->ShouldUseView(InView) != FALSE))
			{
				OutPasses.Add(Pass);
			}
		}

		// The images a view hands to its consumer are required keys too: a role no enabled pass
		// writes is produced by the dependency pass that declares the write, which is how a
		// capture view that asks for the display colour gets the display copy.
		if (InView.GetEffectivePassMask() != 0ull)
		{
			for (UINT32 RoleIndex = 0u; RoleIndex < static_cast<UINT32>(EViewOutputRoleType::VIEW_OUTPUT_ROLE_COUNT); RoleIndex++)
			{
				const EViewOutputRoleType Role = static_cast<EViewOutputRoleType>(RoleIndex);
				if ((InView.GetCaptureOutputMask() & GetViewOutputRoleMask(Role)) == 0u)
				{
					continue;
				}
				const UINT32 DataKey = GetViewOutputRoleDataKey(Role);
				if ((DataKey == 0u) || (IsDataKeyProvided(OutPasses, DataKey) != FALSE))
				{
					continue;
				}
				const FRenderPass* Producer = FindDependencyProducer(DataKey);
				if ((Producer != nullptr) && (OutPasses.Contains(Producer) == FALSE))
				{
					OutPasses.Add(Producer);
				}
			}
		}

		// Dependency closure: a read no enabled pass writes is produced by the dependency pass
		// that declares the write, and that producer joins the set. Only dependency passes are
		// added; a view asks for a regular pass through its mask.
		for (UINT32 PassIndex = 0u; PassIndex < OutPasses.Num<UINT32>(); PassIndex++)
		{
			const FRenderPassDesc& PassDesc = OutPasses[PassIndex]->GetPassDesc();
			for (UINT32 AccessIndex = 0u; AccessIndex < PassDesc.DataAccessNum; AccessIndex++)
			{
				const FRenderDataAccess& Access = PassDesc.DataAccesses[AccessIndex];
				if ((Access.Scope != ERenderDataScopeType::RENDER_DATA_SCOPE_VIEW)
					|| (Access.Access != ERenderDataAccessType::RENDER_DATA_ACCESS_READ))
				{
					continue;
				}
				if (IsDataKeyProvided(OutPasses, Access.DataKey) != FALSE)
				{
					continue;
				}
				const FRenderPass* Producer = FindDependencyProducer(Access.DataKey);
				if ((Producer != nullptr) && (OutPasses.Contains(Producer) == FALSE))
				{
					// A view that takes no shadows leaves the mask unwritten: the lighting pass
					// binds no mask and its light list carries no shadow address.
					if ((InView.GetViewDescription().bUseShadows == FALSE)
						&& (Producer->GetPassDesc().Type == ERenderPassType::RENDER_PASS_TYPE_DIRECTIONAL_SHADOW_MASK))
					{
						continue;
					}
					OutPasses.Add(Producer);
				}
			}
		}

		// The execution order: the stage first (that is the tail order), then the pass's
		// position inside the stage, then the type as a stable tie break.
		std::sort(OutPasses.GetData(), OutPasses.GetData() + OutPasses.Num<UINT32>()
			, [](const FRenderPass* InLeft, const FRenderPass* InRight) -> BOOL32
			{
				const FRenderPassDesc& Left = InLeft->GetPassDesc();
				const FRenderPassDesc& Right = InRight->GetPassDesc();
				if (Left.Stage != Right.Stage)
				{
					return ((Left.Stage < Right.Stage) ? TRUE : FALSE);
				}
				if (Left.Order != Right.Order)
				{
					return ((Left.Order < Right.Order) ? TRUE : FALSE);
				}
				return ((Left.Type < Right.Type) ? TRUE : FALSE);
			});
	}
	const FRenderPass* RSceneRenderer::FindDependencyProducer(const UINT32 InDataKey) const
	{
		TArray<const FRenderPass*> PassObjects;
		CollectPassObjects(PassObjects);
		for (UINT32 PassIndex = 0u, PassNum = PassObjects.Num<UINT32>(); PassIndex < PassNum; PassIndex++)
		{
			const FRenderPass* Pass = PassObjects[PassIndex];
			if (Pass == nullptr)
			{
				continue;
			}
			const FRenderPassDesc& PassDesc = Pass->GetPassDesc();
			if (PassDesc.bIsDependencyPass == FALSE)
			{
				continue;
			}
			for (UINT32 AccessIndex = 0u; AccessIndex < PassDesc.DataAccessNum; AccessIndex++)
			{
			const FRenderDataAccess& Access = PassDesc.DataAccesses[AccessIndex];
			if ((Access.Scope == ERenderDataScopeType::RENDER_DATA_SCOPE_VIEW)
				&& (Access.Access == ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE) && (Access.DataKey == InDataKey))
			{
				return Pass;
			}
			}
		}
		return nullptr;
	}
	FPassViewInstance* RSceneRenderer::FindPassInstance(const FRenderPass* InPass, const RViewProxy* InView)
	{
		if (InPass == nullptr)
		{
			return nullptr;
		}
		for (UINT32 InstanceIndex = 0u, InstanceNum = FramePassInstances.Num<UINT32>(); InstanceIndex < InstanceNum; InstanceIndex++)
		{
			FPassViewInstance& Candidate = FramePassInstances[InstanceIndex];
			if ((Candidate.Pass == InPass) && (Candidate.View == InView))
			{
				return &Candidate;
			}
		}
		return nullptr;
	}
	BOOL32 RSceneRenderer::BuildItemPassInstance(const FRenderPass& InPass, RViewProxy& InView
		, FRenderDataTable& InViewData, FPassViewInstance& OutInstance, const ERenderPassStageType InStage)
	{
		const FRenderPassDesc& PassDesc = InPass.GetPassDesc();
		FPassTargets Targets;
		Targets.Viewport = InView.GetRenderViewport();
		const EViewport& Viewport = Targets.Viewport;
		Targets.Scissor = ERect(Viewport.TopLeftX, Viewport.TopLeftY, Viewport.TopLeftX + Viewport.Width, Viewport.TopLeftY + Viewport.Height);
		Targets.ClearDepth = 1.0f;

		// The pass's written data, in declaration order, is its render target list. That makes
		// the MRT layout a property of the description instead of a table keyed by pass type.
		// The depth key is a write too, but an attachment rather than an MRT slot.
		const UINT32 DepthKey = FSceneDepthStencilId::GetKey();
		for (UINT32 AccessIndex = 0u; AccessIndex < PassDesc.DataAccessNum; AccessIndex++)
		{
			const FRenderDataAccess& Access = PassDesc.DataAccesses[AccessIndex];
			if ((Access.Scope != ERenderDataScopeType::RENDER_DATA_SCOPE_VIEW)
				|| (Access.Access != ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE) || (Access.DataKey == DepthKey))
			{
				continue;
			}
			IRRHITexture* Target = InViewData.GetTexture(Access.DataKey);
			if ((Target == nullptr) || (Targets.RenderTargetCount >= RHI_MAX_RENDER_TARGETS))
			{
				// The pass name is in the message because a missing target is a per pass fact:
				// without it the report cannot say which pass lost its image.
				PE_LOG_ERROR(EString(PE_TEXT("[Renderer] A pass target is not a usable render target. Pass: "))
					+ ((PassDesc.PassName != nullptr) ? EString(PassDesc.PassName) : EString(PE_TEXT("unknown"))));
				return FALSE;
			}
			Targets.RenderTargets[Targets.RenderTargetCount] = Target;
			Targets.ClearColors[Targets.RenderTargetCount] = Color4(0.f, 0.f, 0.f, 0.f);
			Targets.RenderTargetCount++;
		}

		// A pass that runs with depth states its bit count; the target is the depth data the
		// pass writes, which the view either owns or supplies from its domain.
		if (PassDesc.DepthBits != 0u)
		{
			Targets.DepthTarget = InViewData.GetTexture(DepthKey);
			if (Targets.DepthTarget == nullptr)
			{
				PE_LOG_ERROR(EString(PE_TEXT("[Renderer] A pass depth target is not a usable render target. Pass: "))
					+ ((PassDesc.PassName != nullptr) ? EString(PassDesc.PassName) : EString(PE_TEXT("unknown"))));
				return FALSE;
			}
		}

		OutInstance.Pass		= &InPass;
		OutInstance.View		= &InView;
		OutInstance.ViewData	= FrameData.EnsureView(InView);
		OutInstance.Stage		= InStage;
		OutInstance.Targets		= Targets;

		// A scheduler recorded stage owns the clear of what it writes: the stage sync list
		// starts every target from a known value, which is what a later LOAD assumes.
		if ((InStage == ERenderPassStageType::RENDER_PASS_STAGE_BASE)
			|| (InStage == ERenderPassStageType::RENDER_PASS_STAGE_SHADOW))
		{
			for (UINT32 TargetIndex = 0u; TargetIndex < Targets.RenderTargetCount; TargetIndex++)
			{
				PassStatePlan.AddTransition(InStage, Targets.RenderTargets[TargetIndex]
					, ERHIResourceState::RHI_RESOURCE_STATE_RENDER_TARGET);
				FRHIClear ColorClear;
				ColorClear.Resource		= Targets.RenderTargets[TargetIndex];
				ColorClear.ClearFlags	= 0u;
				ColorClear.ClearColor	= Color4(0.f, 0.f, 0.f, 0.f);
				PassStatePlan.AddClear(InStage, ColorClear);
			}
			if (Targets.DepthTarget != nullptr)
			{
				PassStatePlan.AddTransition(InStage, Targets.DepthTarget
					, ERHIResourceState::RHI_RESOURCE_STATE_DEPTH_WRITE);
				FRHIClear DepthClear;
				DepthClear.Resource		= Targets.DepthTarget;
				DepthClear.ClearFlags	= 0x1u;
				DepthClear.ClearDepth	= 1.0f;
				PassStatePlan.AddClear(InStage, DepthClear);
			}
		}
		return TRUE;
	}
	void RSceneRenderer::ReleaseViewSceneData()
	{
		if (!Scene)
		{
			return;
		}
		IRRHIDevice* RenderDevice = RRenderResourceManager::GetReleaseDevice();
		TArray<RViewProxy*>& ViewProxies = Scene->GetViewProxies().SceneProxies;
		for (INT32 ViewIndex = 0, ViewNum = ViewProxies.Num(); ViewIndex < ViewNum; ViewIndex++)
		{
			RViewProxy* ViewProxy = ViewProxies[ViewIndex];
			if (ViewProxy)
			{
				ViewProxy->GetViewDataTable().Release(RenderDevice);
			}
		}
	}
	// ---------------------------------------------------------------------------
	// Shadow views
	// ---------------------------------------------------------------------------

	/*
	* One shadow view the frame is about to build: a light's request, the tile the atlas gave it,
	* and the light it came from.
	*
	* The array of these is built in slot order - each light's requests consecutive - because that
	* is what lets one light reach all of its views from a single address in the light list.
	*/
	struct FShadowViewBuild
	{
		FShadowViewRequest		Request;
		const RBaseSceneProxy*	LightProxy		= nullptr;
		ObjectIdentityType		LightIdentity	= 0u;
		FShadowTile				Tile;
		UINT32					TileSize		= 0u;
		BOOL32					bIsAllocated	= FALSE;
	};

	/*
	* How many builds one light contributed, and where its block starts.
	*
	* Allocation and drop decisions are made per block rather than per request because a light is
	* all or nothing: a point light's six faces are addressed as one range, so keeping five of them
	* would hand the sixth face's projection to whichever light took that slot.
	*/
	struct FShadowLightBlock
	{
		UINT32	StartIndex	= 0u;
		UINT32	ViewNum		= 0u;
	};

	// A local light that may keep a shadow this frame, with the number that ranks it.
	struct FLocalShadowCandidate
	{
		RLocalLightSceneProxy*	LightProxy	= nullptr;
		ObjectIdentityType		Identity	= 0u;
		FLOAT					Coverage	= 0.f;
	};

	/*
	* Identity of a shadow view across frames, which is what lets the renderer rebuild a view
	* instead of allocating a new one (and with it a new ViewParams block) every frame.
	*
	* A frame's state is already per camera view, so the light and the view it asked for identify
	* it completely. The widths are what those values can use: at most four cascades and six point
	* faces, and the kinds are the three the enum states.
	*/
	static UINT64 MakeShadowViewKey(const ObjectIdentityType InLightIdentity, const EShadowViewKindType InKind, const UINT32 InIndex)
	{
		return ((InLightIdentity & 0x000000FFFFFFFFFFull)
			| (static_cast<UINT64>(InIndex & 0xFFu) << 40u)
			| (static_cast<UINT64>(InKind) << 48u));
	}
	// Places one tile, halving the request until the atlas accepts it. A refusal is a budget
	// signal rather than an error: the ladder is 2048, 1024, 512, 256 before a view is dropped.
	static BOOL32 TryAllocateShadowTile(RShadowAtlas& InAtlas, const UINT32 InRequestedSize
		, FShadowTile& OutTile, UINT32& OutSize)
	{
		UINT32 Size = EMath::Max(InRequestedSize, 256u);
		while (Size >= 256u)
		{
			if (InAtlas.AllocateTile(Size, OutTile) != FALSE)
			{
				OutSize = Size;
				return TRUE;
			}
			Size >>= 1u;
		}
		return FALSE;
	}
	// One world bound per primitive for the whole frame, filled before the caster union and the
	// view culls that read it.
	void RSceneRenderer::RefreshWorldBoundCache()
	{
		if (!Scene)
		{
			WorldBoundCache.SetNum(0);
			return;
		}
		const TArray<RPrimitiveSceneProxy*>& Primitives = Scene->GetPrimitives();
		const UINT32 PrimitiveNum = Primitives.Num<UINT32>();
		// The array is index-aligned with the primitive list the cull walks, so a view reads the
		// bound by position instead of hashing a pointer. SetNum keeps the storage across frames
		// when the primitive count is stable, so the usual frame does not reallocate here.
		WorldBoundCache.SetNum(PrimitiveNum);
		for (UINT32 PrimitiveIndex = 0u; PrimitiveIndex < PrimitiveNum; PrimitiveIndex++)
		{
			RPrimitiveSceneProxy* Primitive = Primitives[PrimitiveIndex];
			FWorldBoundCacheEntry& Entry = WorldBoundCache[PrimitiveIndex];
			Entry.bHasBound = FALSE;
			if (Primitive)
			{
				Entry.bHasBound = Primitive->GetWorldBound(Entry.Min, Entry.Max);
			}
		}
	}

	FViewFilterMask RSceneRenderer::RegisterCollectFilterBit(const RViewProxy& InView)
	{
		const FViewFilterSignature Signature = MakeViewFilterSignature(InView);
		for (UINT32 SignatureIndex = 0u, SignatureNum = CollectFilterSignatures.Num<UINT32>(); SignatureIndex < SignatureNum; SignatureIndex++)
		{
			if (CollectFilterSignatures[SignatureIndex] == Signature)
			{
				return (static_cast<FViewFilterMask>(1) << SignatureIndex);
			}
		}
		if (CollectFilterSignatures.Num<UINT32>() >= COLLECT_FILTER_SIGNATURE_NUM_MAX)
		{
			// Past the mask width the view keeps collecting, just without the table.
			return 0;
		}
		CollectFilterSignatures.Add(Signature);
		bCollectFilterCacheDirty = TRUE;
		return (static_cast<FViewFilterMask>(1) << (CollectFilterSignatures.Num<UINT32>() - 1u));
	}

	void RSceneRenderer::RefreshCollectFilterCache()
	{
		bCollectFilterCacheDirty = FALSE;
		if (!Scene)
		{
			PrimitiveCollectFilterMasks.SetNum(0);
			return;
		}
		const TArray<RPrimitiveSceneProxy*>& Primitives = Scene->GetPrimitives();
		const UINT32 PrimitiveNum = Primitives.Num<UINT32>();
		const UINT32 SignatureNum = CollectFilterSignatures.Num<UINT32>();
		// Same storage rule as the bound cache: a stable primitive count reuses the array.
		PrimitiveCollectFilterMasks.SetNum(PrimitiveNum);
		for (UINT32 PrimitiveIndex = 0u; PrimitiveIndex < PrimitiveNum; PrimitiveIndex++)
		{
			FViewFilterMask FilterMask = 0;
			RPrimitiveSceneProxy* Primitive = Primitives[PrimitiveIndex];
			if ((Primitive != nullptr) && (SignatureNum > 0u))
			{
				for (UINT32 SignatureIndex = 0u; SignatureIndex < SignatureNum; SignatureIndex++)
				{
					if (FRenderFilterRegistry::ShouldCollect(CollectFilterSignatures[SignatureIndex]
						, *Primitive, FrameData.GetFrameIndex()) != FALSE)
					{
						FilterMask |= (static_cast<FViewFilterMask>(1) << SignatureIndex);
					}
				}
			}
			PrimitiveCollectFilterMasks[PrimitiveIndex] = FilterMask;
		}
	}

	/*
	* Fills one view's visible work list.
	*
	* The list is the cull's output and every pass that draws the view consumes it. A shadow
	* view adds the caster filter, because a primitive that does not cast is not part of that
	* view's work at all. A proxy that cannot state a bound is kept: a bound that cannot be
	* computed is not evidence of invisibility, and a caster dropped on a guess is a shadow that
	* silently disappears from the frame.
	*/
	void RSceneRenderer::CollectViewWorkList(const RViewProxy& InView, RViewWorkList& OutWorkList
		, RViewWorkBounds* OutBounds)
	{
		if (!Scene)
		{
			return;
		}
		const EFrustum& InViewFrustum = InView.GetViewFrustum();
		// The frustum's own world AABB, used only to clip what a kept item contributes to the
		// union. A caster larger than the shadow view (the ground plane is the usual one) would
		// otherwise dominate the fit with geometry no receiver in this view can see.
		Vector3 FrustumWorldMin(PE_FLOAT32_MAX, PE_FLOAT32_MAX, PE_FLOAT32_MAX);
		Vector3 FrustumWorldMax(-PE_FLOAT32_MAX, -PE_FLOAT32_MAX, -PE_FLOAT32_MAX);
		if (OutBounds)
		{
			for (UINT32 CornerIndex = 0u; CornerIndex < 8u; CornerIndex++)
			{
				FrustumWorldMin = MinVector3(FrustumWorldMin, InViewFrustum.FarNearPlanePoint[CornerIndex]);
				FrustumWorldMax = MaxVector3(FrustumWorldMax, InViewFrustum.FarNearPlanePoint[CornerIndex]);
			}
		}

		// The view registers its own signature here; a new one invalidates the table until the
		// rebuild below. The bit test then replaces the filter decision per view and primitive,
		// while the frustum test still runs per view.
		const FViewFilterMask ViewFilterBit = RegisterCollectFilterBit(InView);
		if (bCollectFilterCacheDirty != FALSE)
		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_INIT_FILTER_CACHE);
			RefreshCollectFilterCache();
		}

		// The scene's primitives. Each one declares what it is and which view kinds and passes
		// may use it; the collection decision itself lives in CollectWorkItem.
		const TArray<RPrimitiveSceneProxy*>& Primitives = Scene->GetPrimitives();
		for (UINT32 PrimitiveIndex = 0u, PrimitiveNum = Primitives.Num<UINT32>(); PrimitiveIndex < PrimitiveNum; PrimitiveIndex++)
		{
			CollectWorkItem(InView, Primitives[PrimitiveIndex], static_cast<INT32>(PrimitiveIndex), ViewFilterBit
				, OutWorkList, OutBounds, FrustumWorldMin, FrustumWorldMax);
		}

		// The sky is a work item too, not a renderer special case. One environment is baked per
		// frame and one draws, so the first valid sky light is the view's sky, and only a view
		// that runs the sky pass collects it. It is not in the primitive cache, so the filter and
		// the bound are answered directly.
		if (InView.IsPassEnabled(FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_SKY)) != FALSE)
		{
			RSceneProxyMapping<RSkyLightSceneProxy>& SkyLights = Scene->GetSkyLightProxies();
			for (UINT32 SkyLightIndex = 0u, SkyLightNum = SkyLights.GetSceneProxyCount(); SkyLightIndex < SkyLightNum; SkyLightIndex++)
			{
				RSkyLightSceneProxy* SkyLight = SkyLights.SceneProxies[SkyLightIndex];
				if ((SkyLight != nullptr) && (SkyLight->IsRenderValid() != FALSE))
				{
					CollectWorkItem(InView, SkyLight, -1, ViewFilterBit
						, OutWorkList, OutBounds, FrustumWorldMin, FrustumWorldMax);
					break;
				}
			}
		}
	}

	void RSceneRenderer::CollectWorkItem(const RViewProxy& InView, RBaseSceneProxy* InWorkItem
		, const INT32 InPrimitiveIndex, const FViewFilterMask InViewFilterBit
		, RViewWorkList& OutList, RViewWorkBounds* OutBounds
		, const Vector3& InFrustumWorldMin, const Vector3& InFrustumWorldMax) const
	{
		if (!InWorkItem)
		{
			return;
		}
		// A primitive in the frame cache answers from the precomputed bit; the sky and any view
		// whose signature the frame did not register answer through the live filter.
		const BOOL32 bHasCachedFilter = ((InPrimitiveIndex >= 0)
			&& (InViewFilterBit != 0)
			&& (static_cast<UINT32>(InPrimitiveIndex) < PrimitiveCollectFilterMasks.Num<UINT32>())) ? TRUE : FALSE;
		BOOL32 bCollected = FALSE;
		if (bHasCachedFilter != FALSE)
		{
			bCollected = (((PrimitiveCollectFilterMasks[static_cast<UINT32>(InPrimitiveIndex)] & InViewFilterBit) != 0) ? TRUE : FALSE);
		}
		else
		{
			// The view's kind, the view's masks, the item's declaration and the global policy are
			// one decision, made in the central filter. The frustum test below is the only part
			// the filter leaves to the caller.
			FRenderFilterContext FilterContext;
			FilterContext.View		= &InView;
			FilterContext.WorkItem	= InWorkItem;
			FilterContext.FrameIndex = FrameData.GetFrameIndex();
			bCollected = FRenderFilterRegistry::ShouldCollect(FilterContext);
		}
		if (bCollected == FALSE)
		{
			return;
		}
		Vector3 BoundMin;
		Vector3 BoundMax;
		BOOL32 bHasBound = FALSE;
		if ((InPrimitiveIndex >= 0) && (static_cast<UINT32>(InPrimitiveIndex) < WorldBoundCache.Num<UINT32>()))
		{
			const FWorldBoundCacheEntry& CachedBound = WorldBoundCache[static_cast<UINT32>(InPrimitiveIndex)];
			bHasBound = CachedBound.bHasBound;
			BoundMin = CachedBound.Min;
			BoundMax = CachedBound.Max;
		}
		else
		{
			// A non primitive work item (the sky) is not in the frame cache.
			bHasBound = InWorkItem->GetWorldBound(BoundMin, BoundMax);
		}
		if ((bHasBound != FALSE)
			&& (InView.GetViewFrustum().IntersectsWorldAABB(BoundMin, BoundMax) == FALSE))
		{
			return;
		}
		OutList.Add(InWorkItem);
		if (OutBounds)
		{
			if (bHasBound != FALSE)
			{
				// The intersection of the item's bound and the frustum's own AABB. It contains
				// every part of the item the view can reach, and cannot exceed the view itself.
				const Vector3 ClippedMin = MaxVector3(BoundMin, InFrustumWorldMin);
				const Vector3 ClippedMax = MinVector3(BoundMax, InFrustumWorldMax);
				OutBounds->Add(ClippedMin, ClippedMax);
			}
			else
			{
				OutBounds->MarkUnknown();
			}
		}
	}
	/*
	* The world space union of this frame's casters, and whether it covers all of them.
	*
	* One pass over the scene's primitives, before any shadow view is built: the union is what a
	* directional cascade's depth range has to reach so an occluder between the light and the
	* slice is in the caster list. The completeness flag is separate from the bound because a
	* primitive that cannot state a bound still casts; the renderer then falls back to the
	* camera's reach rather than trusting a union that does not contain it.
	*/
	void RSceneRenderer::CollectSceneCasterBounds()
	{
		SceneCasterBounds			= EBoundAABB(Vector3::Zero(), Vector3::Zero(), FALSE);
		bSceneCasterBoundsComplete	= TRUE;
		if (!Scene)
		{
			return;
		}
		const TArray<RPrimitiveSceneProxy*>& Primitives = Scene->GetPrimitives();
		for (UINT32 PrimitiveIndex = 0u, PrimitiveNum = Primitives.Num<UINT32>(); PrimitiveIndex < PrimitiveNum; PrimitiveIndex++)
		{
			RPrimitiveSceneProxy* Primitive = Primitives[PrimitiveIndex];
			if ((!Primitive) || (Primitive->IsSceneProxyCastShadow() == FALSE))
			{
				continue;
			}
			Vector3 BoundMin;
			Vector3 BoundMax;
			BOOL32 bHasBound = FALSE;
			if (PrimitiveIndex < WorldBoundCache.Num<UINT32>())
			{
				const FWorldBoundCacheEntry& CachedBound = WorldBoundCache[PrimitiveIndex];
				bHasBound = CachedBound.bHasBound;
				BoundMin = CachedBound.Min;
				BoundMax = CachedBound.Max;
			}
			else
			{
				bHasBound = Primitive->GetWorldBound(BoundMin, BoundMax);
			}
			if (bHasBound != FALSE)
			{
				SceneCasterBounds += EBoundAABB(BoundMin, BoundMax, TRUE);
			}
			else
			{
				bSceneCasterBoundsComplete = FALSE;
			}
		}
	}
	/*
	* Orders a view's list so a run of primitives that share a material stays together. A depth
	* only pass does not depend on draw order, so the reorder is free and is what lets the draw
	* path keep one material binding for the run.
	*/
	static void SortViewWorkListByShaderInstance(RViewWorkList& InOutWorkList)
	{
		TArray<RViewWorkItem>& Items = InOutWorkList.GetItems();
		if (Items.Num<UINT32>() <= 1u)
		{
			return;
		}
		std::sort(Items.GetData(), Items.GetData() + Items.Num<UINT32>()
			, [](const RViewWorkItem& InLeft, const RViewWorkItem& InRight) -> bool
			{
				const UINT64 LeftKey = static_cast<UINT64>(reinterpret_cast<SIZE_T>(InLeft.SortKey));
				const UINT64 RightKey = static_cast<UINT64>(reinterpret_cast<SIZE_T>(InRight.SortKey));
				if (LeftKey != RightKey)
				{
					return (LeftKey < RightKey);
				}
				return (InLeft.Identity < InRight.Identity);
			});
	}
	/*
	* Whether a point light's cube face can contain a receiver the camera sees.
	*
	* The face covers the half space in front of its own direction. If all eight corners of the
	* camera frustum are behind that plane, the whole frustum is behind it (it is convex), so no
	* visible surface lies in that face and the casters for it do not have to be drawn. The slot
	* and its cleared tile stay in the table: the shader maps a point light's face to
	* (first slot + face), and dropping a request would renumber the faces after it.
	*/
	static BOOL32 DoesViewFrustumReachPointFace(const RViewProxy& InView, const Vector3& InLightLocation
		, const FRenderViewDescription& InFaceDescription)
	{
		const Matrix4x4& InverseView = InFaceDescription.ViewMatrix.ViewPart.InverseViewMatrix;
		const Vector3 FaceForward(InverseView(2u, 0u), InverseView(2u, 1u), InverseView(2u, 2u));
		const EFrustum& CameraFrustum = InView.GetViewFrustum();
		for (UINT32 CornerIndex = 0u; CornerIndex < 8u; CornerIndex++)
		{
			if (Vector3::Dot(CameraFrustum.FarNearPlanePoint[CornerIndex] - InLightLocation, FaceForward) > 0.f)
			{
				return TRUE;
			}
		}
		return FALSE;
	}
	/*
	* World size of one shadow texel, which is what turns the receiver's normal offset into metres.
	*
	* An orthographic cascade has one size everywhere, so its near plane's width answers exactly. A
	* perspective view's texel grows with distance, so one number can only be a reference: the
	* midpoint between the two planes is used, which makes the offset right at the middle of the
	* light's range and slightly conservative at either end of it.
	*/
	static FLOAT ComputeShadowWorldTexelSize(const EShadowViewKindType InKind, const EFrustum& InFrustum
		, const Vector3& InViewAnchor, const UINT32 InTileSize)
	{
		const FLOAT TileSize = static_cast<FLOAT>(EMath::Max(InTileSize, 1u));
		const EFrustum& Frustum = InFrustum;
		if (InKind == EShadowViewKindType::SHADOW_VIEW_KIND_DIRECTIONAL_CASCADE)
		{
			const FLOAT OrthographicWidth = Vector3::Length(Frustum.NearPlaneTopLeft - Frustum.NearPlaneTopRight);
			return (OrthographicWidth / TileSize);
		}
		const FLOAT FarWidth		= Vector3::Length(Frustum.FarPlaneTopLeft - Frustum.FarPlaneTopRight);
		const FLOAT FarDistance		= Vector3::Length(Frustum.FarPlaneTopLeft - InViewAnchor);
		const FLOAT NearDistance	= Vector3::Length(Frustum.NearPlaneTopLeft - InViewAnchor);
		if (FarDistance < 1e-4f)
		{
			return 0.f;
		}
		// The frustum's far corners are the ones that carry the field of view, so the width there
		// scaled by the reference distance is the width the reference plane sees.
		const FLOAT ReferenceDistance = 0.5f * (NearDistance + FarDistance);
		return ((FarWidth * (ReferenceDistance / FarDistance)) / TileSize);
	}
	/*
	* Writes one element of the slot table.
	*
	* The matrix travels as its four rows because a parameter cannot carry sixteen scalars in one
	* field; the shader reassembles float4x4(Row0..Row3) and applies mul(Position, ViewProjection),
	* which is the same product the cpu-side matrix states.
	*/
	static void FillShadowSlot(const RShadowViewProxy& InView, const FShadowViewBuild& InBuild
		, const UINT32 InAtlasSize, const RShadowSettings& InSettings, EShadowSlotGPU& OutSlot)
	{
		const Matrix4x4& ViewProjection = InView.GetViewMatrix().ViewProjectionMatrix;
		OutSlot.ViewProjectionRow0 = Vector4(ViewProjection(0u, 0u), ViewProjection(0u, 1u), ViewProjection(0u, 2u), ViewProjection(0u, 3u));
		OutSlot.ViewProjectionRow1 = Vector4(ViewProjection(1u, 0u), ViewProjection(1u, 1u), ViewProjection(1u, 2u), ViewProjection(1u, 3u));
		OutSlot.ViewProjectionRow2 = Vector4(ViewProjection(2u, 0u), ViewProjection(2u, 1u), ViewProjection(2u, 2u), ViewProjection(2u, 3u));
		OutSlot.ViewProjectionRow3 = Vector4(ViewProjection(3u, 0u), ViewProjection(3u, 1u), ViewProjection(3u, 2u), ViewProjection(3u, 3u));

		const FLOAT AtlasSize = static_cast<FLOAT>(EMath::Max(InAtlasSize, 1u));
		const FLOAT TileUV = static_cast<FLOAT>(InBuild.Tile.Size) / AtlasSize;
		OutSlot.AtlasTile = Vector4(TileUV, TileUV
			, InBuild.Tile.Rect.TopLeftX / AtlasSize, InBuild.Tile.Rect.TopLeftY / AtlasSize);

		// The valid flag is what a receiver tests before it reads the projection: a slot whose view
		// could not be built keeps the zeroed staging element and must not be sampled with it.
		const FLOAT TileSize = static_cast<FLOAT>(EMath::Max(InBuild.TileSize, 1u));
		OutSlot.ShadowParams = Vector4(InBuild.Request.SplitDistance, 1.f / TileSize
			, static_cast<FLOAT>(InBuild.Request.Index), 1.f);

		// Only a cascade that has a next one blends; the last cascade has nothing to blend into,
		// and a local light's view has no neighbour at all.
		const BOOL32 bBlends = ((InBuild.Request.Kind == EShadowViewKindType::SHADOW_VIEW_KIND_DIRECTIONAL_CASCADE)
			&& ((InBuild.Request.Index + 1u) < InBuild.Request.Count)) ? TRUE : FALSE;
		const FLOAT BlendFraction = ((bBlends != FALSE) ? InSettings.CascadeBlendFraction : 0.f);
		const FLOAT WorldTexelSize = ComputeShadowWorldTexelSize(InBuild.Request.Kind
			, InView.GetViewFrustum(), InView.GetWorldLocation(), InBuild.TileSize);
		OutSlot.BiasParams = Vector4(InSettings.ConstantDepthBias, InSettings.SlopeScaledDepthBias
			, InSettings.NormalOffsetTexels * WorldTexelSize, BlendFraction);
	}
	// Appends one light's requests as a block of builds. The block is what keeps the light's views
	// consecutive, which is the property the light list address relies on.
	static void AppendShadowBuilds(const RBaseSceneProxy& InLightProxy, const TArray<FShadowViewRequest>& InRequests
		, TArray<FShadowViewBuild>& OutBuilds, TArray<FShadowLightBlock>& OutBlocks)
	{
		if (InRequests.Num<UINT32>() == 0u)
		{
			return;
		}
		FShadowLightBlock Block;
		Block.StartIndex	= OutBuilds.Num<UINT32>();
		Block.ViewNum		= InRequests.Num<UINT32>();
		for (UINT32 RequestIndex = 0u, RequestNum = InRequests.Num<UINT32>(); RequestIndex < RequestNum; RequestIndex++)
		{
			FShadowViewBuild Build;
			Build.Request		= InRequests[RequestIndex];
			Build.LightProxy	= &InLightProxy;
			Build.LightIdentity	= InLightProxy.GetUniqueID();
			OutBuilds.Add(Build);
		}
		OutBlocks.Add(Block);
	}
	// Inserts a candidate in rank order: coverage descending, then identity ascending. Insertion
	// rather than a sort call because the tie break has to be explicit and stable - two equally
	// covered lights that swap places between frames are a shadow that flickers on and off.
	static void InsertShadowCandidate(TArray<FLocalShadowCandidate>& InOutCandidates, const FLocalShadowCandidate& InCandidate)
	{
		const UINT32 CandidateNum = InOutCandidates.Num<UINT32>();
		UINT32 InsertIndex = CandidateNum;
		for (UINT32 CandidateIndex = 0u; CandidateIndex < CandidateNum; CandidateIndex++)
		{
			const FLocalShadowCandidate& Existing = InOutCandidates[CandidateIndex];
			const BOOL32 bRanksBefore = ((InCandidate.Coverage > Existing.Coverage)
				|| ((InCandidate.Coverage == Existing.Coverage) && (InCandidate.Identity < Existing.Identity))) ? TRUE : FALSE;
			if (bRanksBefore != FALSE)
			{
				InsertIndex = CandidateIndex;
				break;
			}
		}
		InOutCandidates.Add(InCandidate);
		for (UINT32 MoveIndex = CandidateNum; MoveIndex > InsertIndex; MoveIndex--)
		{
			InOutCandidates[MoveIndex] = InOutCandidates[MoveIndex - 1u];
		}
		InOutCandidates[InsertIndex] = InCandidate;
	}
	// Asks a light for its views and appends them. A light that answers FALSE is one the frame
	// does not shadow - disabled, not a caster, or of a type without a shadow projection.
	static void AppendLocalShadowBuilds(const TArray<RLocalLightSceneProxy*>& InCandidates, const RViewProxy& InView
		, TArray<FShadowViewBuild>& OutBuilds, TArray<FShadowLightBlock>& OutBlocks)
	{
		for (UINT32 CandidateIndex = 0u, CandidateNum = InCandidates.Num<UINT32>(); CandidateIndex < CandidateNum; CandidateIndex++)
		{
			RLocalLightSceneProxy* LightProxy = InCandidates[CandidateIndex];
			if (!LightProxy)
			{
				continue;
			}
			TArray<FShadowViewRequest> Requests;
			if ((LightProxy->CollectShadowViews(InView, Requests) == FALSE) || (Requests.Num<UINT32>() == 0u))
			{
				continue;
			}
			AppendShadowBuilds(*LightProxy, Requests, OutBuilds, OutBlocks);
		}
	}
	void RSceneRenderer::SelectLocalShadowCandidates(const RViewProxy& InView
		, TArray<RLocalLightSceneProxy*>& OutSpotCandidates, TArray<RLocalLightSceneProxy*>& OutPointCandidates) const
	{
		OutSpotCandidates.Empty();
		OutPointCandidates.Empty();
		if (!Scene)
		{
			return;
		}
		const RShadowSettings* Settings = RShadowSettings::GetSingleton();
		if (Settings->bEnableLocalShadow == FALSE)
		{
			return;
		}

		TArray<FLocalShadowCandidate> SpotCandidates;
		TArray<FLocalShadowCandidate> PointCandidates;
		const EFrustum& ViewFrustum = InView.GetViewFrustum();
		RSceneProxyMapping<RLocalLightSceneProxy>& LocalLights = Scene->GetLocalLightSceneProxies();
		for (UINT32 LightIndex = 0u, LightNum = LocalLights.GetSceneProxyCount(); LightIndex < LightNum; LightIndex++)
		{
			RLocalLightSceneProxy* LightProxy = LocalLights.SceneProxies[LightIndex];
			if (!LightProxy)
			{
				continue;
			}
			const ELightData& LightData = LightProxy->GetLightData();
			if (LightData.CastShadow == FALSE)
			{
				continue;
			}
			// Only the two types with a projection of their own. A directional light is not in this
			// list, and anything else has no shadow view to build.
			const BOOL32 bIsPoint = ((LightData.LightType == ELightType::LIGHT_TYPE_POINT) ? TRUE : FALSE);
			if ((bIsPoint == FALSE) && (LightData.LightType != ELightType::LIGHT_TYPE_SPOT))
			{
				continue;
			}
			// A light whose attenuation sphere misses the camera cannot shadow anything this view
			// sees. Rejecting it here is what keeps it from costing a tile and six caster passes.
			const FLOAT Radius = EMath::Max(LightData.AttenuationRadiusMeters, 1.f);
			if (ViewFrustum.IntersectsSphere(LightProxy->GetWorldLocation(), Radius) == FALSE)
			{
				continue;
			}
			FLocalShadowCandidate Candidate;
			Candidate.LightProxy	= LightProxy;
			Candidate.Identity		= LightProxy->GetUniqueID();
			Candidate.Coverage		= LightProxy->ComputeScreenCoverage(InView);
			if (bIsPoint != FALSE)
			{
				InsertShadowCandidate(PointCandidates, Candidate);
			}
			else
			{
				InsertShadowCandidate(SpotCandidates, Candidate);
			}
		}

		for (UINT32 CandidateIndex = 0u, CandidateNum = SpotCandidates.Num<UINT32>(); CandidateIndex < CandidateNum; CandidateIndex++)
		{
			OutSpotCandidates.Add(SpotCandidates[CandidateIndex].LightProxy);
		}
		for (UINT32 CandidateIndex = 0u, CandidateNum = PointCandidates.Num<UINT32>(); CandidateIndex < CandidateNum; CandidateIndex++)
		{
			OutPointCandidates.Add(PointCandidates[CandidateIndex].LightProxy);
		}
	}
	void RSceneRenderer::InitShadowViews(RViewProxy* InViewProxy)
	{
		if ((!Scene) || (!InViewProxy))
		{
			return;
		}
		// A view pays for a shadow only when something it runs samples one. The resolved pass
		// set answers that: the shadow mask pass is a dependency pass, so a view that reads the
		// mask has it whether the mask bit is in its PassMask or the resolver added it. A view
		// without any of that - an editor camera, a preview - builds no atlas and no casters.
		{
			TArray<const FRenderPass*> ViewPasses;
			BuildViewPassSet(*InViewProxy, ViewPasses);
			if (ViewPasses.Contains(ShadowMaskPassObject.get()) == FALSE)
			{
				return;
			}
		}

		const RShadowSettings* Settings = RShadowSettings::GetSingleton();
		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		RViewShadowState* ShadowState = EnsureViewShadowState(InViewProxy->GetUniqueID());
		if (!ShadowState)
		{
			return;
		}
		ShadowState->BeginFrame();
		// Marked before anything can fail: a view that is a main view this frame owns this
		// frame's state even if the budget later refuses every tile, and RenderShadowViews reads
		// this to tell "rebuilt and empty" apart from "not rebuilt at all".
		ShadowState->bBuiltThisFrame = TRUE;

		// The requests, in slot order: directional cascades, then spot lights, then point lights,
		// each local group ranked by screen coverage. Slot order is also allocation order, so the
		// fixed budget is spent in the order the design states.
		TArray<FShadowViewBuild> Builds;
		TArray<FShadowLightBlock> Blocks;
		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_INIT_SHADOW_REQUESTS);
			RSceneProxyMapping<RDirectionalLightSceneProxy>& DirectionalLights = Scene->GetDirectionalLightSceneProxies();
			for (UINT32 LightIndex = 0u, LightNum = DirectionalLights.GetSceneProxyCount(); LightIndex < LightNum; LightIndex++)
			{
				RDirectionalLightSceneProxy* LightProxy = DirectionalLights.SceneProxies[LightIndex];
				if (!LightProxy)
				{
					continue;
				}
				TArray<FShadowViewRequest> Requests;
				if ((LightProxy->CollectShadowViews(*InViewProxy, Requests) == FALSE) || (Requests.Num<UINT32>() == 0u))
				{
					continue;
				}
				AppendShadowBuilds(*LightProxy, Requests, Builds, Blocks);
			}
		}
		// The per type caps and the drop count are applied here, where the two numbers are in
		// scope: the candidate lists are ranked but not yet trimmed, so the overflow is exactly
		// the difference between the two.
		UINT32 CappedLocalNum = 0u;
		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_INIT_SHADOW_REQUESTS);
			TArray<RLocalLightSceneProxy*> SpotCandidates;
			TArray<RLocalLightSceneProxy*> PointCandidates;
			SelectLocalShadowCandidates(*InViewProxy, SpotCandidates, PointCandidates);
			const UINT32 SpotNum	= EMath::Min(SpotCandidates.Num<UINT32>(), Settings->LocalSpotShadowMaxCount);
			const UINT32 PointNum	= EMath::Min(PointCandidates.Num<UINT32>(), Settings->LocalPointShadowMaxCount);
			CappedLocalNum			= (SpotCandidates.Num<UINT32>() - SpotNum) + (PointCandidates.Num<UINT32>() - PointNum);

			TArray<RLocalLightSceneProxy*> SelectedSpots;
			TArray<RLocalLightSceneProxy*> SelectedPoints;
			for (UINT32 CandidateIndex = 0u; CandidateIndex < SpotNum; CandidateIndex++)
			{
				SelectedSpots.Add(SpotCandidates[CandidateIndex]);
			}
			for (UINT32 CandidateIndex = 0u; CandidateIndex < PointNum; CandidateIndex++)
			{
				SelectedPoints.Add(PointCandidates[CandidateIndex]);
			}
			AppendLocalShadowBuilds(SelectedSpots, *InViewProxy, Builds, Blocks);
			AppendLocalShadowBuilds(SelectedPoints, *InViewProxy, Builds, Blocks);
		}

		if (Builds.Num<UINT32>() == 0u)
		{
			// Nothing to render this frame. The views of the previous frame are pruned rather than
			// kept: a light that was deleted must not leave its depth behind for a slot to point at.
			ShadowState->PruneShadowViews();
			return;
		}

		const UINT32 AtlasSize = Settings->GetAtlasSize();
		if ((!RenderDevice)
			|| (ShadowState->Atlas.EnsureResources(RenderDevice, AtlasSize, Settings->ShadowDepthBits) == FALSE))
		{
			ReportSkippedDraw(EString(PE_TEXT("the shadow atlas")), EString(PE_TEXT("its depth texture could not be created")));
			ShadowState->PruneShadowViews();
			return;
		}

		// Tiles, one block at a time. A block that cannot be placed in full is dropped in full.
		UINT32 DroppedDirectionalNum	= 0u;
		UINT32 DroppedLocalNum			= 0u;
		for (UINT32 BlockIndex = 0u, BlockNum = Blocks.Num<UINT32>(); BlockIndex < BlockNum; BlockIndex++)
		{
			const FShadowLightBlock& Block = Blocks[BlockIndex];
			BOOL32 bBlockFits = TRUE;
			for (UINT32 ViewIndex = 0u; ViewIndex < Block.ViewNum; ViewIndex++)
			{
				FShadowViewBuild& Build = Builds[Block.StartIndex + ViewIndex];
				if (TryAllocateShadowTile(ShadowState->Atlas, Build.Request.RequestedSize
					, Build.Tile, Build.TileSize) == FALSE)
				{
					bBlockFits = FALSE;
					break;
				}
			}
			if (bBlockFits != FALSE)
			{
				for (UINT32 ViewIndex = 0u; ViewIndex < Block.ViewNum; ViewIndex++)
				{
					Builds[Block.StartIndex + ViewIndex].bIsAllocated = TRUE;
				}
				continue;
			}
			// The tiles this block already placed stay reserved: the shelf has no free, and the only
			// frame that reaches this line is one whose budget is exhausted already. The whole block
			// is dropped so a light's slots stay one contiguous range.
			if (Builds[Block.StartIndex].Request.Kind == EShadowViewKindType::SHADOW_VIEW_KIND_DIRECTIONAL_CASCADE)
			{
				DroppedDirectionalNum += Block.ViewNum;
			}
			else
			{
				DroppedLocalNum += Block.ViewNum;
			}
		}

		// The slot table is sized from what the atlas accepted, before any light is told where its
		// views live: a frame whose table cannot be created must hand every light the "no shadow"
		// address rather than an index into a buffer that does not exist.
		UINT32 TotalSlotNum = 1u;
		for (UINT32 BlockIndex = 0u, BlockNum = Blocks.Num<UINT32>(); BlockIndex < BlockNum; BlockIndex++)
		{
			if (Builds[Blocks[BlockIndex].StartIndex].bIsAllocated != FALSE)
			{
				TotalSlotNum += Blocks[BlockIndex].ViewNum;
			}
		}
		if ((TotalSlotNum > 1u) && (ShadowState->EnsureSlotBuffer(RenderDevice, TotalSlotNum) == FALSE))
		{
			ReportSkippedDraw(EString(PE_TEXT("the shadow slot table")), EString(PE_TEXT("its structured buffer could not be created")));
			ShadowState->SlotNum = 0u;
			ShadowState->PruneShadowViews();
			return;
		}

		// The views and the slot table. Slot zero is the "casts no shadow" sentinel, so the first
		// real slot is one; a block only consumes slots when its tiles were placed.
		ShadowState->SlotStaging.AddDefaultGetRef();
		UINT32 NextSlot = 1u;
		// This view's address table. Filled as the slots are handed out and published at the end,
		// so a view that cannot get a usable atlas leaves no half built table behind: an absent
		// table is what makes its light list say "casts no shadow" everywhere.
		RShadowLightAddressMapType LightAddresses;
		for (UINT32 BlockIndex = 0u, BlockNum = Blocks.Num<UINT32>(); BlockIndex < BlockNum; BlockIndex++)
		{
			const FShadowLightBlock& Block = Blocks[BlockIndex];
			if (Builds[Block.StartIndex].bIsAllocated == FALSE)
			{
				continue;
			}
			FShadowLightAddress ShadowAddress;
			ShadowAddress.FirstSlot	= NextSlot;
			ShadowAddress.ViewNum	= Block.ViewNum;
			for (UINT32 ViewIndex = 0u; ViewIndex < Block.ViewNum; ViewIndex++)
			{
				FShadowViewBuild& Build = Builds[Block.StartIndex + ViewIndex];
				EShadowSlotGPU& Slot = ShadowState->SlotStaging.AddDefaultGetRef();

				const UINT64 ViewKey = MakeShadowViewKey(Build.LightIdentity, Build.Request.Kind, Build.Request.Index);
				RShadowViewProxy* ShadowView = ShadowState->FindShadowView(ViewKey);
				if (!ShadowView)
				{
					ShadowView = new RShadowViewProxy();
					ShadowView->SetShadowViewKey(ViewKey);
					ShadowState->AddShadowView(ShadowView);
				}
				FRenderViewDescription ShadowViewDescription;
				if ((!Build.LightProxy)
					|| (Build.LightProxy->BuildShadowViewDomain(*InViewProxy, Build.Request, Build.TileSize
						, SceneCasterBounds, bSceneCasterBoundsComplete
						, ShadowViewDescription) == FALSE))
				{
					// The slot was already counted, so it keeps its zeroed element and reads as
					// invalid; renumbering here would move every later light's address.
					ShadowView->ClearUsed();
					NextSlot += 1u;
					continue;
				}
				// The light states the projection; the renderer states where the view may be
				// written and what it is. The viewport is the atlas tile.
				ShadowViewDescription.ViewInfo.Viewport		= Build.Tile.Rect;
				ShadowViewDescription.Kind					= EViewKindType::VIEW_KIND_SHADOW;
				ShadowViewDescription.bIsMainView			= FALSE;
				ShadowViewDescription.UpdateMode			= EViewUpdateModeType::VIEW_UPDATE_MODE_EVERY_FRAME;
				ShadowViewDescription.EnabledPassMask		= (1ull << static_cast<UINT64>(ERenderPassType::RENDER_PASS_TYPE_DEPTH));
				ShadowViewDescription.CullMode				= EViewCullModeType::VIEW_CULL_MODE_FRONT;
				// A shadow view never collects debug, collision or editor only geometry, regardless
				// of whether the editor currently draws those in a camera view.
				ShadowViewDescription.PrimitiveCategoryMask	= GetShadowViewPrimitiveCategoryMask();
				ShadowViewDescription.bUseShadows			= FALSE;
				ShadowViewDescription.CaptureOutputMask		= 0u;
				ShadowView->SetupShadowView(Build.Request.Kind, Build.LightProxy, NextSlot
					, Build.Request.Index, Build.Request.Count, ShadowViewDescription);
				// After SetupShadowView, which resets the list: the cull fills the list this
				// view's draws will read. A point face the camera cannot reach keeps that list
				// empty: the slot is still valid with a cleared tile, so a receiver that somehow
				// selected it reads "lit" rather than a stale caster.
				const BOOL32 bFaceReachesCamera = ((Build.Request.Kind != EShadowViewKindType::SHADOW_VIEW_KIND_POINT_FACE)
					|| (Build.LightProxy == nullptr)
					|| (DoesViewFrustumReachPointFace(*InViewProxy, Build.LightProxy->GetWorldLocation(), ShadowViewDescription) != FALSE)) ? TRUE : FALSE;
				if (bFaceReachesCamera != FALSE)
				{
					// The list is filled here, once for this view, instead of being scanned
					// again by the pass that records its draws. Only a directional cascade asks
					// for the drawn bounds: an orthographic light is the one whose tile can be
					// fitted to the casters without changing which shadows reach the slice.
					const BOOL32 bIsDirectionalCascade =
						((Build.Request.Kind == EShadowViewKindType::SHADOW_VIEW_KIND_DIRECTIONAL_CASCADE) ? TRUE : FALSE);
					RViewWorkBounds DrawnBounds;
					{
						PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_INIT_SHADOW_CULL);
						CollectViewWorkList(*ShadowView, ShadowView->GetVisibleWorkList(), &DrawnBounds);
					}
					if ((bIsDirectionalCascade != FALSE) && (DrawnBounds.Bounds.IsValid) && (DrawnBounds.bComplete))
					{
						// The conservative box reached every caster; the cull kept the ones that
						// can reach this slice. Fitting the projection to them spends the tile on
						// casters instead of on empty space. The view keeps the domain otherwise:
						// an incomplete union could clip a primitive the cull deliberately kept.
						if (Build.LightProxy->RefitShadowViewDomain(*InViewProxy, Build.Request, Build.TileSize
							, DrawnBounds.Bounds, ShadowViewDescription) != FALSE)
						{
							ShadowView->UpdateShadowViewDomain(ShadowViewDescription);
						}
					}
					SortViewWorkListByShaderInstance(ShadowView->GetVisibleWorkList());
				}
				FillShadowSlot(*ShadowView, Build, AtlasSize, *Settings, Slot);
				NextSlot += 1u;
			}
			LightAddresses.Add(Builds[Block.StartIndex].LightIdentity, ShadowAddress);
		}
		ViewShadowAddresses.Add(InViewProxy->GetUniqueID(), LightAddresses);
		ShadowState->SlotNum = NextSlot;
		if (NextSlot > 1u)
		{
			ShadowState->UploadSlots(RenderDevice);
		}

		const UINT32 DroppedViewNum = DroppedDirectionalNum + DroppedLocalNum;
		ShadowState->DroppedShadowNum = DroppedViewNum;
		if (((DroppedViewNum > 0u) || (CappedLocalNum > 0u)) && (bShadowDropReported == FALSE))
		{
			// Once per session rather than once per frame: a scene that is permanently over budget
			// would otherwise write this line sixty times a second, which buries the first one.
			bShadowDropReported = TRUE;
			PE_LOG_WARN(EString(PE_TEXT("[SceneRenderer] Shadows were dropped this frame: "))
				+ ToString(DroppedViewNum) + EString(PE_TEXT(" view(s) over budget (directional "))
				+ ToString(DroppedDirectionalNum) + EString(PE_TEXT(", local "))
				+ ToString(DroppedLocalNum) + EString(PE_TEXT(")) and "))
				+ ToString(CappedLocalNum) + EString(PE_TEXT(" local light(s) over the per type caps.")));
		}

		ShadowState->PruneShadowViews();
	}
	RViewShadowState* RSceneRenderer::EnsureViewShadowState(const ObjectIdentityType InViewIdentity)
	{
		if (!ViewShadowStates.ContainsKey(InViewIdentity))
		{
			ViewShadowStates.Add(InViewIdentity, nullptr);
		}
		RViewShadowState* ShadowState = ViewShadowStates[InViewIdentity];
		if (!ShadowState)
		{
			ShadowState = new RViewShadowState();
			ViewShadowStates[InViewIdentity] = ShadowState;
		}
		return ShadowState;
	}
	void RSceneRenderer::PruneViewShadowStates()
	{
		// Collected first, because a map cannot be modified while it is being walked.
		TArray<ObjectIdentityType> StaleViewIdentities;
		for (RViewShadowStateMapType::TConstIterator StateIt = ViewShadowStates.Begin(); StateIt != ViewShadowStates.End(); StateIt++)
		{
			if (FindViewProxy(StateIt->first) == nullptr)
			{
				StaleViewIdentities.Add(StateIt->first);
			}
		}
		if (StaleViewIdentities.Num<UINT32>() == 0u)
		{
			return;
		}
		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		for (UINT32 IdentityIndex = 0u, IdentityNum = StaleViewIdentities.Num<UINT32>(); IdentityIndex < IdentityNum; IdentityIndex++)
		{
			RViewShadowState* ShadowState = ViewShadowStates[StaleViewIdentities[IdentityIndex]];
			if (ShadowState)
			{
				ShadowState->Release(RenderDevice);
				delete ShadowState;
			}
			ViewShadowStates.Remove(StaleViewIdentities[IdentityIndex]);
			// The view's address table dies with its state: an address is an index into that
			// state's slot table, and keeping it for a view that is gone would let a later view
			// with a recycled identity read another view's slots.
			ViewShadowAddresses.Remove(StaleViewIdentities[IdentityIndex]);
		}
	}
	void RSceneRenderer::ReleaseViewShadowStates()
	{
		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		for (RViewShadowStateMapType::TIterator StateIt = ViewShadowStates.Begin(); StateIt != ViewShadowStates.End(); StateIt++)
		{
			RViewShadowState* ShadowState = StateIt->second;
			if (ShadowState)
			{
				ShadowState->Release(RenderDevice);
				delete ShadowState;
			}
		}
		ViewShadowStates.Empty();
		ViewShadowAddresses.Empty();
		// A renderer that comes back up has allocated nothing yet, so the first drop is worth
		// reporting again rather than being swallowed by the previous session's report.
		bShadowDropReported = FALSE;
	}
	void RSceneRenderer::InitRendererSettings()
	{
		NeedStencil = IsNeedStencil();
	}
	BOOL32 RSceneRenderer::IsNeedStencil() const
	{
		//TODO
		return FALSE;
	}

};
