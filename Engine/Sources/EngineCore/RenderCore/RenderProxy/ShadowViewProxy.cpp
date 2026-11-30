#include "ShadowViewProxy.h"
#include "BaseSceneProxy.h"
#include <Base/RTTI/RTTIManager.h>
#include <Renderer/ScenePass.h>
#include <Renderer/ViewData/StandardViewData.h>

namespace PigeonEngine
{

	static void RegisterShadowViewProxyClassTypes()
	{
		RegisterClassType<RShadowViewProxy, RViewProxy>();
	}

	PE_REGISTER_CLASS_TYPE(&RegisterShadowViewProxyClassTypes);

	RShadowViewProxy::RShadowViewProxy()
	{
		SetViewKind(EViewKindType::VIEW_KIND_SHADOW);
		// Back faces carry the depth the receiver compares against, so a shadow caster renders
		// front faces away instead of writing the surface that faces the light. The view runs
		// the depth pass and nothing else; the atlas tile is the target the renderer gives it.
		SetCullMode(EViewCullModeType::VIEW_CULL_MODE_FRONT);
		SetEnabledPassMask(1ull << static_cast<UINT64>(ERenderPassType::RENDER_PASS_TYPE_DEPTH));
	}
	RShadowViewProxy::RShadowViewProxy(const RShadowViewProxy& Other)
		: RViewProxy(Other)
		, Kind(Other.Kind)
		, LightProxy(Other.LightProxy)
		, ShadowSlot(Other.ShadowSlot)
		, CascadeIndex(Other.CascadeIndex)
		, CascadeCount(Other.CascadeCount)
		, ShadowViewKey(Other.ShadowViewKey)
		, bUsedThisFrame(FALSE)
	{
	}
	RShadowViewProxy::~RShadowViewProxy()
	{
	}
	void RShadowViewProxy::SetupShadowView(const EShadowViewKindType InKind, const RBaseSceneProxy* InLightProxy
		, const UINT32 InShadowSlot, const UINT32 InCascadeIndex, const UINT32 InCascadeCount
		, const FRenderViewDescription& InDescription)
	{
		Kind			= InKind;
		LightProxy		= InLightProxy;
		ShadowSlot		= InShadowSlot;
		CascadeIndex	= InCascadeIndex;
		CascadeCount	= InCascadeCount;

		// The description carries the light's projection, its world space frustum, the atlas
		// tile as the viewport and the light's anchor and orientation as the transform.
		SetViewDescription(InDescription);
		// The collection fills the list after this; a view that is reused from the previous
		// frame must not keep the previous frame's primitives.
		ResetVisibleWorkList();
		BeginFrameRenderRequest();
		bUsedThisFrame	= TRUE;
	}
	void RShadowViewProxy::UpdateShadowViewDomain(const FRenderViewDescription& InDescription)
	{
		// The refit changes the projection around the same view, so the anchor and orientation
		// stay as SetupShadowView installed them and the collected draw list stays valid.
		SetViewDescription(InDescription);
	}
	BOOL32 RShadowViewProxy::ResolveExternalViewData(const UINT32 InDataKey, IRRHITexture*& OutTexture) const
	{
		// A shadow view owns no image: the depth it draws into is the parent atlas tile the
		// renderer handed it, so the data table exposes that instead of allocating one.
		if ((InDataKey != FSceneDepthStencilId::GetKey()) || (ExternalDepthTarget == nullptr))
		{
			return FALSE;
		}
		OutTexture = ExternalDepthTarget;
		return TRUE;
	}

} // namespace PigeonEngine
