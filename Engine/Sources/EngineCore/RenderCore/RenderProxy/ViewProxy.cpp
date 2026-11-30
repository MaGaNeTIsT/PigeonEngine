#include "ViewProxy.h"
#include <Renderer/ScenePass.h>
#include <RHI/IRCommandList.h>
#include <RHI/IRRHIDevice.h>
#include <Renderer/RenderScene.h>
#include <Main/MainManager.h>
#include <ShaderAsset/ShaderProgram.h>

namespace PigeonEngine
{

	static void RegisterClassTypes()
	{
		RegisterClassType<RViewProxy, RBaseSceneProxy>();
	}

	PE_REGISTER_CLASS_TYPE(&RegisterClassTypes);

	RViewProxy::RViewProxy(const PCameraComponent* InComponent)
		: bParameterValuesDirty(TRUE)
	{
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), ("Create view proxy failed"), (!!InComponent));
	}
	RViewProxy::RViewProxy()
		: bParameterValuesDirty(TRUE)
	{
	}
	RViewProxy::RViewProxy(const RViewProxy& Other)
		: RBaseSceneProxy(Other), ViewParameterBlock(Other.ViewParameterBlock), ViewDescription(Other.ViewDescription)
		, bParameterValuesDirty(TRUE), bRenderRequested(FALSE), bRenderThisFrame(FALSE)
		, CaptureComponent(Other.CaptureComponent), VisibleWorkList(Other.VisibleWorkList)
	{
	}
	RViewProxy::~RViewProxy()
	{
	}
	void RViewProxy::SetViewDescription(const FRenderViewDescription& InDescription)
	{
		ViewDescription = InDescription;
		// The proxy transform is what ViewParams publishes as the view position and forward
		// axis. Scaling is not part of a view.
		SetProxyWorldTransform(InDescription.Transform.WorldLocation, InDescription.Transform.WorldRotation, Vector3::One());
		bParameterValuesDirty = TRUE;
		UpdateRenderResource();
	}
	BOOL32 RViewProxy::IsMainRenderView() const
	{
		return ViewDescription.bIsMainView;
	}
	RViewWorkList& RViewProxy::GetVisibleWorkList()
	{
		return VisibleWorkList;
	}
	const RViewWorkList& RViewProxy::GetVisibleWorkList() const
	{
		return VisibleWorkList;
	}
	BOOL32 RViewProxy::IsPassEnabled(const FRenderPassDesc& InPassDesc) const
	{
		// Zero states no pass. The renderer hands a main camera the engine's default set, so an
		// unconfigured secondary view costs nothing instead of running the whole pipeline.
		if (EffectivePassMask == 0ull)
		{
			return FALSE;
		}
		const UINT64 PassBit = (1ull << static_cast<UINT64>(InPassDesc.Type));
		return (((EffectivePassMask & PassBit) != 0ull) ? TRUE : FALSE);
	}
	void RViewProxy::BeginFrameRenderRequest(const UINT64 InDefaultPassMask)
	{
		// The frame starts from what the author asked for; a view that asked for nothing takes
		// the renderer's default when it is handed one. A view that takes no shadows drops the
		// resolver here; the renderer then applies the frame's rules to this value, so the
		// description itself is never rewritten.
		EffectivePassMask = ((ViewDescription.EnabledPassMask == 0ull) ? InDefaultPassMask : ViewDescription.EnabledPassMask);
		if (ViewDescription.bUseShadows == FALSE)
		{
			EffectivePassMask &= ~(1ull << static_cast<UINT64>(ERenderPassType::RENDER_PASS_TYPE_DIRECTIONAL_SHADOW_MASK));
		}

		const BOOL32 bRequested = ((ViewDescription.UpdateMode == EViewUpdateModeType::VIEW_UPDATE_MODE_EVERY_FRAME)
			|| (bRenderRequested != FALSE)) ? TRUE : FALSE;
		// A camera and a shadow view are part of every frame; a capture view renders only when
		// its consumer asked for the image.
		bRenderThisFrame = ((ViewDescription.Kind == EViewKindType::VIEW_KIND_CAPTURE) ? bRequested : TRUE);
		bRenderRequested = FALSE;
	}
	ECameraViewInfo& RViewProxy::GetViewInfo()
	{
		return ViewDescription.ViewInfo;
	}
	const ECameraViewInfo& RViewProxy::GetViewInfo() const
	{
		return ViewDescription.ViewInfo;
	}
	EViewport& RViewProxy::GetRenderViewport()
	{
		return (ViewDescription.ViewInfo.Viewport);
	}
	const EViewport& RViewProxy::GetRenderViewport() const
	{
		return (ViewDescription.ViewInfo.Viewport);
	}
	EViewMatrix& RViewProxy::GetViewMatrix()
	{
		return (ViewDescription.ViewMatrix);
	}
	const EViewMatrix& RViewProxy::GetViewMatrix() const
	{
		return (ViewDescription.ViewMatrix);
	}
	EFrustum& RViewProxy::GetViewFrustum()
	{
		return (ViewDescription.ViewFrustum);
	}
	const EFrustum& RViewProxy::GetViewFrustum() const
	{
		return (ViewDescription.ViewFrustum);
	}
	void RViewProxy::ResetVisibleWorkList()
	{
		VisibleWorkList.Reset();
	}
	BOOL32 RViewProxy::ResolveExternalViewData(const UINT32 InDataKey, IRRHITexture*& OutTexture) const
	{
		(void)InDataKey;
		(void)OutTexture;
		return FALSE;
	}
	BOOL32 RViewProxy::EnsureParameterBlock(IRRHIDevice* InRenderDevice, const EShaderProgram& InProgram)
	{
		if (ViewParameterBlock.IsInitialized())
		{
			return TRUE;
		}
		if (!ViewParameterBlock.EnsureInitialized(InRenderDevice, InProgram))
		{
			return FALSE;
		}
		// The values recorded before the layout existed have never reached a gpu buffer;
		// this is the call that turns them into bytes for the first time.
		bParameterValuesDirty = TRUE;
		UpdateRenderResource();
		return TRUE;
	}
	void RViewProxy::UpdateRenderResource()
	{
		if (!bParameterValuesDirty)
		{
			return;
		}
		bParameterValuesDirty = FALSE;

		const EName BlockName(SHADER_BLOCK_VIEW_PARAMS);
		EShaderParameterSet& Parameters = ViewParameterBlock.GetParameters();

		// Matrices are written as they are, never transposed: the shader side matrix is the
		// transpose of the cpu matrix, which is what the library's mul(Matrix, Vector)
		// expects. See the convention note in ShaderEngineParameters.h.
		WriteShaderMatrix(Parameters, BlockName, EName(SHADER_FIELD_VIEW_MATRIX), ViewDescription.ViewMatrix.ViewPart.ViewMatrix);
		WriteShaderMatrix(Parameters, BlockName, EName(SHADER_FIELD_VIEW_INV_MATRIX), ViewDescription.ViewMatrix.ViewPart.InverseViewMatrix);
		WriteShaderMatrix(Parameters, BlockName, EName(SHADER_FIELD_PROJECTION_MATRIX), ViewDescription.ViewMatrix.ProjectionPart.ProjectionMatrix);
		WriteShaderMatrix(Parameters, BlockName, EName(SHADER_FIELD_PROJECTION_INV_MATRIX), ViewDescription.ViewMatrix.ProjectionPart.InverseProjectionMatrix);
		WriteShaderMatrix(Parameters, BlockName, EName(SHADER_FIELD_VIEW_PROJECTION_MATRIX), ViewDescription.ViewMatrix.ViewProjectionMatrix);
		WriteShaderMatrix(Parameters, BlockName, EName(SHADER_FIELD_VIEW_PROJECTION_INV_MATRIX), ViewDescription.ViewMatrix.InverseViewProjectionMatrix);

		const EViewport& RenderViewport = ViewDescription.ViewInfo.Viewport;
		const FLOAT InvViewportWidth	= ((RenderViewport.Width > 0.f) ? (1.f / RenderViewport.Width) : 0.f);
		const FLOAT InvViewportHeight	= ((RenderViewport.Height > 0.f) ? (1.f / RenderViewport.Height) : 0.f);

		// The camera forward axis is the third row of the inverse view matrix: for a row
		// vector view matrix the inverse view is the camera's world matrix, whose rows are
		// the right, up and forward axes.
		const Matrix4x4& InverseView = ViewDescription.ViewMatrix.ViewPart.InverseViewMatrix;
		WriteShaderVector4(Parameters, BlockName, EName(SHADER_FIELD_VIEW_POSITION), Vector4(WorldLocation.x, WorldLocation.y, WorldLocation.z, 1.f));
		WriteShaderVector4(Parameters, BlockName, EName(SHADER_FIELD_VIEW_DIRECTION)
			, Vector4(InverseView(2u, 0u), InverseView(2u, 1u), InverseView(2u, 2u), 0.f));
		// ScreenSize and InvScreenSize are declared float2, so each write states two components.
		// Handing them to WriteShaderVector4 would supply two values the field has no room for,
		// which the parameter set drops while reporting a mismatched write.
		const FLOAT ScreenSizeScalars[2] = { RenderViewport.Width, RenderViewport.Height };
		const FLOAT InvScreenSizeScalars[2] = { InvViewportWidth, InvViewportHeight };
		WriteShaderFloatArray(Parameters, BlockName, EName(SHADER_FIELD_SCREEN_SIZE), ScreenSizeScalars, 2u);
		WriteShaderFloatArray(Parameters, BlockName, EName(SHADER_FIELD_INV_SCREEN_SIZE), InvScreenSizeScalars, 2u);
		WriteShaderVector4(Parameters, BlockName, EName(SHADER_FIELD_NEAR_FAR_PARAMS)
			, Vector4(ViewDescription.ViewMatrix.ProjectionPart.DeviceZToViewZMulAdd.x, ViewDescription.ViewMatrix.ProjectionPart.DeviceZToViewZMulAdd.y, 0.f, 0.f));
		WriteShaderVector4(Parameters, BlockName, EName(SHADER_FIELD_VIEWPORT_RECT)
			, Vector4(RenderViewport.TopLeftX, RenderViewport.TopLeftY, RenderViewport.Width, RenderViewport.Height));

		// Exposure belongs to this view: two cameras on the same scene can be exposed
		// differently, so the gain is published here rather than in the per frame block. The
		// gain is computed on the cpu and carried in .w so the display pipeline is one
		// multiply, while EV100 and ISO ride along for a debug display to read.
		WriteShaderVector4(Parameters, BlockName, EName(SHADER_FIELD_EXPOSURE_PARAMS)
			, Vector4(ViewDescription.ViewInfo.ExposureValue100, ViewDescription.ViewInfo.ISO
				, ViewDescription.ViewInfo.ExposureCompensation, ViewDescription.ViewInfo.GetExposureGain()));

		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		ViewParameterBlock.Upload(RenderDevice);
	}
	void RViewProxy::BindParameters(IRCommandList* InCommandList, const EShaderProgram& InProgram) const
	{
		// Must run after the pipeline state is set: a root signature switch voids every root
		// binding, so a view bound once per frame would be lost by the next material's PSO.
		ViewParameterBlock.Bind(InCommandList, InProgram);
	}

};
