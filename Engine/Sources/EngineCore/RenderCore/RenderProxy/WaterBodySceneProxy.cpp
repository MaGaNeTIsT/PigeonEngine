#include "WaterBodySceneProxy.h"

#include <Main/MainManager.h>
#include <RenderProxy/MeshSceneProxy.h>
#include <RenderProxy/PrimitiveSceneProxyFactory.h>
#include <Renderer/RenderScene.h>
#include <Renderer/ScenePass.h>
#include <Renderer/SceneRenderer.h>
#include <Renderer/ViewData/StandardViewData.h>
#include <RenderProxy/ViewProxy.h>
#include <Shader/ShaderAssetBinding.h>
#include <ShaderAsset/ShaderInstance.h>
#include <ShaderAsset/ShaderProgram.h>

namespace PigeonEngine
{

	// The surface draw's engine-side bindings: the simulation state this body published and the
	// view's linear depth. The material's own textures (detail normal, foam, noise) are exposure
	// bindings the material instance feeds, and the scene colour copy is claimed by the lighting
	// scope, which publishes it for this draw through AddWaterLightingParameters.
	static const FShaderBindingClaim GWaterSurfaceBindingClaims[] =
	{
		{ EName(PE_TEXT("WaterHeightWetTex")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("WaterStateTex")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("WaterGroundTex")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("SDFTexture")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("DepthLinearTex")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
	};
	PE_REGISTER_SHADER_BINDING_CLAIMS(GWaterSurfaceBindingClaims, EName(SHADER_BINDING_SCOPE_WATER_SURFACE));

	static void RegisterClassTypes()
	{
		RegisterClassType<RWaterBodySceneProxy, RPrimitiveSceneProxy>();
		RPrimitiveSceneProxyFactory::Register(EName(PE_TEXT("WaterBodyPrimitive"))
			, []() -> RPrimitiveSceneProxy* { return new RWaterBodySceneProxy(); });
	}

	PE_REGISTER_CLASS_TYPE(&RegisterClassTypes);

	RWaterBodySceneProxy::RWaterBodySceneProxy()
	{
		FWorkItemQualification WorkQualification;
		WorkQualification.CategoryMask = static_cast<UINT64>(ERenderPrimitiveCategoryType::RENDER_PRIMITIVE_CATEGORY_WATER);
		WorkQualification.bIsCollectable = TRUE;
		SetQualification(WorkQualification);
	}

	RWaterBodySceneProxy::RWaterBodySceneProxy(const RWaterBodySceneProxy& InOther)
		: RPrimitiveSceneProxy(InOther)
		, Bound(InOther.Bound)
		, WaterRuntimeParameters(InOther.WaterRuntimeParameters)
		, WaterShaderParameters(InOther.WaterShaderParameters)
	{
		// The body and its geometry are per proxy runtime state; a copy starts empty and is
		// rebuilt from the description the first time it is drawn.
		FWorkItemQualification WorkQualification;
		WorkQualification.CategoryMask = static_cast<UINT64>(ERenderPrimitiveCategoryType::RENDER_PRIMITIVE_CATEGORY_WATER);
		WorkQualification.bIsCollectable = TRUE;
		SetQualification(WorkQualification);
	}

	RWaterBodySceneProxy::~RWaterBodySceneProxy()
	{
		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		if (RenderDevice)
		{
			Geometry.Release(RenderDevice);
			WaterRuntimeParameters.ReleaseRenderResources(RenderDevice);
			WaterShaderParameters.ReleaseRenderResources(RenderDevice);
		}
	}

	BOOL32 RWaterBodySceneProxy::IsRenderValid() const
	{
		return TRUE;
	}

	BOOL32 RWaterBodySceneProxy::GetWorldBound(Vector3& OutMin, Vector3& OutMax) const
	{
		if (Bound.bValid == FALSE)
		{
			return FALSE;
		}
		OutMin = Bound.Min;
		OutMax = Bound.Max;
		return TRUE;
	}

	void RWaterBodySceneProxy::ApplyAssets(const FPrimitiveRenderAssetReport& InAssets)
	{
		RPrimitiveSceneProxy::ApplyAssets(InAssets);

		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		if (!RenderDevice)
		{
			return;
		}
		WaterRuntimeParameters.ReleaseRenderResources(RenderDevice);
		WaterShaderParameters.ReleaseRenderResources(RenderDevice);

		const FRenderPassDesc& WaterPassDescription = FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_WATER_SURFACE);
		if (WaterPassDescription.PassName == nullptr)
		{
			return;
		}
		const EShaderInstance* Instance = InAssets.FindMaterialInstance(0u, EName(WaterPassDescription.PassName));
		if (!Instance)
		{
			return;
		}
		const EShaderProgram* Program = Instance->GetProgram();
		if (!Program)
		{
			return;
		}
		if ((WaterRuntimeParameters.EnsureInitialized(RenderDevice, *Program) == FALSE)
			|| (WaterShaderParameters.EnsureInitialized(RenderDevice, *Program) == FALSE))
		{
			return;
		}
		// The runtime block belongs to the body and inherits nothing. The optics block is the
		// material's value layer, so it parents to the instance the proxy resolved.
		WaterShaderParameters.GetParameters().SetParent(&(Instance->GetParameters()));
		WaterShaderParameters.GetParameters().MarkDirty();
	}

	void RWaterBodySceneProxy::ApplyRuntimePayload(const FPrimitiveRenderSnapshot& InSnapshot)
	{
		RPrimitiveSceneProxy::ApplyRuntimePayload(InSnapshot);
		if (InSnapshot.bHasWaterBody != FALSE)
		{
			Body.ApplyDescription(InSnapshot.WaterBody);
			UpdateBound();
		}
	}

	void RWaterBodySceneProxy::OnAddedToRenderScene(RScene& InScene)
	{
		InScene.GetWaterSimulationSystem().RegisterBody(this);
	}

	void RWaterBodySceneProxy::OnRemovedFromRenderScene(RScene& InScene)
	{
		InScene.GetWaterSimulationSystem().UnregisterBody(this);
	}

	void RWaterBodySceneProxy::PreparePassItems(const FPassViewContext& InContext
		, const EShaderInstance* InViewShaderInstanceOverride, TArray<FPassItem>& OutItems)
	{
		// The base asks for the draw group before it resolves the pass data, so the grid has
		// to exist before that walk starts.
		EnsureSurfaceGeometry();
		RPrimitiveSceneProxy::PreparePassItems(InContext, InViewShaderInstanceOverride, OutItems);

		if ((!InContext.PassDesc) || (InContext.PassDesc->Type != ERenderPassType::RENDER_PASS_TYPE_WATER_SURFACE))
		{
			return;
		}
		IRRHIDevice* RenderDevice = InContext.FrameData->GetRenderDevice();
		if ((!RenderDevice) || (WaterRuntimeParameters.IsInitialized() == FALSE))
		{
			return;
		}

		const FWaterBodyDescription& Description = Body.GetDescription();
		EShaderParameterSet& Parameters = WaterRuntimeParameters.GetParameters();
		const EName BlockName(GWaterRuntimeParamBlock);
		const FLOAT AreaLocation[2] = { Description.AreaLocationX, Description.AreaLocationZ };
		const FLOAT AreaSize[2] = { EMath::Max(Description.AreaSizeX, 0.0001f), EMath::Max(Description.AreaSizeZ, 0.0001f) };
		const FLOAT TexelSize[2] =
		{
			1.f / static_cast<FLOAT>(EMath::Max(1u, Description.ResolutionX)),
			1.f / static_cast<FLOAT>(EMath::Max(1u, Description.ResolutionZ))
		};
		const FLOAT WorldPixelSize = EMath::Max(AreaSize[0], 0.0001f) / static_cast<FLOAT>(EMath::Max(1u, Description.ResolutionX));
		WriteShaderFloatArray(Parameters, BlockName, EName(PE_TEXT("WaterAreaLoc")), AreaLocation, 2u);
		WriteShaderFloatArray(Parameters, BlockName, EName(PE_TEXT("WaterAreaSize")), AreaSize, 2u);
		WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("WaterReferenceY")), Description.ReferenceY);
		WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("WaterTime")), Body.GetSimulationTime());
		WriteShaderFloatArray(Parameters, BlockName, EName(PE_TEXT("WaterTexelSize")), TexelSize, 2u);
		// The CFL debug view needs the step and the gravity the simulation actually ran with.
		WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("WaterSimulationDeltaTime")), Body.GetTimeStep());
		WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("WaterGravity")), Body.GetSimulationGravity());
		WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("WaterHeightScale")), Description.WaterHeightScale);
		// The height/wetline texture stores both channels relative to the domain bottom.
		WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("WaterWetHeightOffset")), Description.ReferenceY - Description.GroundDepthMax);
		WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("WaterWorldPixelSize")), WorldPixelSize);
		// The grid is generated at the proxy's local Y=0, so the vertex displacement is measured
		// from the actor's world Y, not from the reference plane the body offsets from it.
		WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("WaterGridBaseY")), GetWorldLocation().y);
		// The pause flag belongs to the simulation. The surface keeps drawing the last image, and
		// this field only scales the height displacement, so it stays at one while drawing.
		WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("WaterEnable")), 1.f);
		// Refraction reads this view's scene colour copy and linear depth. A view without
		// either one turns the term off rather than sampling what was never written; the
		// markers describe the latest recorded frame, which is what the draw samples.
		RViewProxy* View = ((InContext.Instance != nullptr) ? InContext.Instance->View : nullptr);
		BOOL32 bRefractionValid = FALSE;
		if (View != nullptr)
		{
			bRefractionValid = ((View->GetViewDataTable().IsWritten(FSceneColorCopyId::GetKey()) != FALSE)
				&& (InContext.GetTexture<FDepthLinearTag>() != nullptr)) ? TRUE : FALSE;
		}
		WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("WaterRefractionValid")), ((bRefractionValid != FALSE) ? 1.f : 0.f));
		// The SDF is generated by the water feature and sampled by the shoreline; the flag is
		// this body's valid state, so an absent or failed field falls back to the wetline path.
		WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("WaterSDFValid")), ((Body.IsSDFValid() != FALSE) ? 1.f : 0.f));
		WriteShaderScalar(Parameters, BlockName, EName(PE_TEXT("WaterSDFBeachWave")), ((Description.bSDFBeachWaveEnabled != FALSE) ? 1.f : 0.f));
		const FLOAT SDFPosition[2] = { Description.AreaLocationX, Description.AreaLocationZ };
		const FLOAT SDFSize[2] = { AreaSize[0], AreaSize[1] };
		WriteShaderFloatArray(Parameters, BlockName, EName(PE_TEXT("SDFPosition")), SDFPosition, 2u);
		WriteShaderFloatArray(Parameters, BlockName, EName(PE_TEXT("SDFSize")), SDFSize, 2u);
		WaterRuntimeParameters.Upload(RenderDevice);
		// The optics block inherits from the material instance, so its upload is what picks up
		// an editor change on that instance.
		if (WaterShaderParameters.IsInitialized() != FALSE)
		{
			WaterShaderParameters.Upload(RenderDevice);
		}
	}

	void RWaterBodySceneProxy::RecordPassItem(FPassViewContext& InContext, const FPassItem& InItem) const
	{
		// The base record path draws even when BindPassResources refuses. Skip here when the
		// image or the runtime block is missing, so the draw cannot sample a stale texture.
		if ((Body.IsSimulationValid() == FALSE) || (WaterRuntimeParameters.IsInitialized() == FALSE)
			|| (WaterShaderParameters.IsInitialized() == FALSE))
		{
			return;
		}
		RPrimitiveSceneProxy::RecordPassItem(InContext, InItem);
	}

	UINT32 RWaterBodySceneProxy::GetDrawGroupNum() const
	{
		return 1u;
	}

	BOOL32 RWaterBodySceneProxy::GetDrawGroup(const UINT32 InGroupIndex, UINT32& OutSlotIndex
		, UINT32& OutIndexCount, UINT32& OutStartIndex) const
	{
		if (InGroupIndex != 0u)
		{
			return FALSE;
		}
		OutSlotIndex = 0u;
		OutIndexCount = Geometry.GetIndexCount();
		OutStartIndex = 0u;
		return ((OutIndexCount > 0u) ? TRUE : FALSE);
	}

	BOOL32 RWaterBodySceneProxy::ResolveGeometryBinding(FPrimitivePassData& InOutData) const
	{
		EnsureSurfaceGeometry();
		const RRHIIndexBuffer* IndexBuffer = Geometry.GetIndexBuffer();
		if ((IndexBuffer == nullptr) || (IndexBuffer->IsRenderResourceValid() == FALSE) || (InOutData.Program == nullptr))
		{
			return FALSE;
		}
		const RShaderStageResource* VertexStage = ResolveShaderStageResource(*InOutData.Program, EShaderStageType::SHADER_STAGE_VERTEX);
		if (VertexStage == nullptr)
		{
			return FALSE;
		}

		const TArray<RInputLayoutDesc>& Layouts = VertexStage->GetInputLayouts();
		IRRHIBuffer* VertexBuffers[RHI_MAX_VERTEX_BUFFERS] = {};
		UINT32 VertexStrides[RHI_MAX_VERTEX_BUFFERS] = {};
		UINT32 VertexOffsets[RHI_MAX_VERTEX_BUFFERS] = {};
		UINT32 MaxInputSlot = 0u;
		BOOL32 bHasAnyStream = FALSE;
		for (UINT32 LayoutIndex = 0u, LayoutNum = Layouts.Num<UINT32>(); LayoutIndex < LayoutNum; LayoutIndex++)
		{
			const RInputLayoutDesc& Layout = Layouts[LayoutIndex];
			if (Layout.InputSlot >= RHI_MAX_VERTEX_BUFFERS)
			{
				continue;
			}
			MaxInputSlot = EMath::Max(MaxInputSlot, Layout.InputSlot);
			UINT32 SemanticSlot = 0u;
			const EVertexResourceType VertexResourceType = TranslateInputLayoutToVertexResource(Layout, SemanticSlot);
			// The grid carries the first slot of every stream and no UV1, so a higher semantic
			// index has no buffer to bind and is left to the shader's default.
			if (SemanticSlot != 0u)
			{
				continue;
			}
			const RRHIVertexBuffer* VertexBuffer = Geometry.GetVertexBuffer(VertexResourceType);
			if ((VertexBuffer == nullptr) || (VertexBuffer->IsRenderResourceValid() == FALSE))
			{
				continue;
			}
			VertexBuffers[Layout.InputSlot] = VertexBuffer->Buffer;
			VertexStrides[Layout.InputSlot] = VertexBuffer->Stride;
			VertexOffsets[Layout.InputSlot] = 0u;
			bHasAnyStream = TRUE;
		}

		InOutData.Geometry.IndexBuffer = IndexBuffer->Buffer;
		InOutData.Geometry.IndexFormat = IndexBuffer->Format;
		InOutData.Geometry.VertexBufferCount = ((bHasAnyStream != FALSE) ? (MaxInputSlot + 1u) : 0u);
		for (UINT32 BufferIndex = 0u; BufferIndex < InOutData.Geometry.VertexBufferCount; BufferIndex++)
		{
			InOutData.Geometry.VertexBuffers[BufferIndex] = VertexBuffers[BufferIndex];
			InOutData.Geometry.VertexStrides[BufferIndex] = VertexStrides[BufferIndex];
			InOutData.Geometry.VertexOffsets[BufferIndex] = VertexOffsets[BufferIndex];
		}
		// The geometry can be rebuilt when the component's area or tessellation changes, and the
		// buffer pointers are replaced. Caching the binding would keep pointing at the old
		// buffers, so this proxy always rebuilds it during Prepare.
		InOutData.bGeometryBindingCached = FALSE;
		InOutData.CachedGeometryResource = nullptr;
		return ((bHasAnyStream != FALSE) ? TRUE : FALSE);
	}

	BOOL32 RWaterBodySceneProxy::BindGeometry(IRCommandList* InCommandList, const FPrimitivePassData& InData) const
	{
		if ((InCommandList == nullptr) || (InData.Geometry.IndexBuffer == nullptr))
		{
			return FALSE;
		}
		InCommandList->SetIndexBuffer(InData.Geometry.IndexBuffer, InData.Geometry.IndexFormat, 0u);
		if (InData.Geometry.VertexBufferCount > 0u)
		{
			InCommandList->SetVertexBuffers(0u, InData.Geometry.VertexBufferCount
				, InData.Geometry.VertexBuffers, InData.Geometry.VertexStrides, InData.Geometry.VertexOffsets);
		}
		return TRUE;
	}

	BOOL32 RWaterBodySceneProxy::BindPassResources(IRCommandList* InCommandList, const FPassViewContext& InContext
		, const FPrimitivePassData& InData) const
	{
		bWaterResourcesBound = FALSE;
		if ((InCommandList == nullptr) || (!InData.Program) || (!InData.ShaderInstanceData)
			|| (!InData.ShaderInstanceData->Parameters) || (InContext.Renderer == nullptr))
		{
			return FALSE;
		}
		if (Body.IsSimulationValid() == FALSE)
		{
			return FALSE;
		}

		EShaderParameterSet Overrides;
		Overrides.SetTexture(EName(), EName(PE_TEXT("WaterHeightWetTex")), Body.GetHeightWetTexture());
		Overrides.SetTexture(EName(), EName(PE_TEXT("WaterStateTex")), Body.GetStateTexture());
		Overrides.SetTexture(EName(), EName(PE_TEXT("WaterGroundTex")), Body.GetGroundTexture());
		// A body without a generated field binds its ground as the placeholder; the shader only
		// samples it when WaterSDFValid is set, which the same body never reports.
		IRRHITexture* SDFTexture = Body.GetSDFTexture();
		if (SDFTexture == nullptr)
		{
			SDFTexture = Body.GetGroundTexture();
		}
		if (SDFTexture != nullptr)
		{
			Overrides.SetTexture(EName(), EName(PE_TEXT("SDFTexture")), SDFTexture);
		}
		IRRHITexture* LinearDepth = InContext.GetTexture<FDepthLinearTag>();
		if (LinearDepth != nullptr)
		{
			Overrides.SetTexture(EName(), EName(PE_TEXT("DepthLinearTex")), LinearDepth);
		}
		RViewProxy* View = ((InContext.Instance != nullptr) ? InContext.Instance->View : nullptr);
		InContext.Renderer->AddWaterLightingParameters(Overrides, View);
		if (BindShaderResources(InCommandList, *InData.ShaderInstanceData->Parameters, Overrides, *InData.Program
			, ENGINE_SHADER_STAGE_MASK_GRAPHICS, EName(SHADER_BINDING_SCOPE_WATER_SURFACE)) == FALSE)
		{
			return FALSE;
		}
		WaterRuntimeParameters.Bind(InCommandList, *InData.Program);
		WaterShaderParameters.Bind(InCommandList, *InData.Program);
		InContext.Renderer->BindWaterIndirectLightingParameters(InCommandList, *InData.Program);
		bWaterResourcesBound = TRUE;
		return TRUE;
	}

	BOOL32 RWaterBodySceneProxy::DrawGeometry(IRCommandList* InCommandList, const FPrimitivePassData& InData
		, const UINT32 InIndexCount, const UINT32 InStartIndex) const
	{
		// The base record path draws regardless of the binding hook's result. The water draw
		// reads simulation textures, so a failed bind would sample whatever the previous draw
		// left there; the flag set by BindPassResources is the gate that prevents it.
		if (bWaterResourcesBound == FALSE)
		{
			return FALSE;
		}
		return RPrimitiveSceneProxy::DrawGeometry(InCommandList, InData, InIndexCount, InStartIndex);
	}

	BOOL32 RWaterBodySceneProxy::IsEnabled() const
	{
		return Body.IsEnabled();
	}

	void RWaterBodySceneProxy::UpdateBound()
	{
		const FWaterBodyDescription& Description = Body.GetDescription();
		Bound.Min = Vector3(Description.AreaLocationX, Description.ReferenceY - EMath::Max(Description.GroundDepthMax, 0.f)
			, Description.AreaLocationZ);
		Bound.Max = Vector3(Description.AreaLocationX + EMath::Max(Description.AreaSizeX, 0.f)
			, Description.ReferenceY + EMath::Max(Description.WaterMaxHeight, 0.f)
			, Description.AreaLocationZ + EMath::Max(Description.AreaSizeZ, 0.f));
		Bound.bValid = (((Description.AreaSizeX > 0.f) && (Description.AreaSizeZ > 0.f)) ? TRUE : FALSE);
	}

	void RWaterBodySceneProxy::EnsureSurfaceGeometry() const
	{
		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		if (!RenderDevice)
		{
			return;
		}
		const FWaterBodyDescription& Description = Body.GetDescription();
		// The component's area is the authority, so the local grid compensates for the actor's
		// scale. A scaled actor then changes nothing about the simulated domain.
		const Vector3 ActorScaling = GetWorldScaling();
		const FLOAT ScalingX = (EMath::Abs(ActorScaling.x) > 0.0001f) ? EMath::Abs(ActorScaling.x) : 1.f;
		const FLOAT ScalingZ = (EMath::Abs(ActorScaling.z) > 0.0001f) ? EMath::Abs(ActorScaling.z) : 1.f;
		Geometry.Ensure(RenderDevice, Description.SurfaceTessellation, Description.SurfaceTessellation
			, EMath::Max(Description.AreaSizeX, 0.0001f) / ScalingX, EMath::Max(Description.AreaSizeZ, 0.0001f) / ScalingZ);
	}

}	// namespace PigeonEngine
