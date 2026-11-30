#include "BaseSceneProxy.h"
// The default CollectShadowViews takes a TArray<FShadowViewRequest>& parameter, and instantiating
// the array's allocator needs the element type complete. The header can only forward declare it -
// ShadowViewProxy.h includes ViewProxy.h, which includes this header - so the definition lives
// here, in the translation unit that instantiates the array.
#include "ShadowViewProxy.h"
// The work item hooks take a TArray<FPassItem>&, so this is the translation unit that
// instantiates that array; the element type has to be complete before the default bodies.
#include <Renderer/RenderPass.h>

namespace PigeonEngine
{

	static void RegisterClassTypes()
	{
		RegisterClassType<RBaseSceneProxy, EObjectBase>();
	}

	PE_REGISTER_CLASS_TYPE(&RegisterClassTypes);

	RBaseSceneProxy::RBaseSceneProxy()
		: WorldLocation(Vector3::Zero())
		, WorldRotation(Quaternion::Identity())
		, WorldScaling(Vector3::One())
		, LocalToWorldMatrix(Matrix4x4::Identity())
		, Scene(nullptr)
	{
	}
	RBaseSceneProxy::RBaseSceneProxy(const RBaseSceneProxy& Other)
		: WorldLocation(Other.WorldLocation)
		, WorldRotation(Other.WorldRotation)
		, WorldScaling(Other.WorldScaling)
		, LocalToWorldMatrix(Other.LocalToWorldMatrix)
		, Scene(nullptr)
		, Qualification(Other.Qualification)
	{
	}
	RBaseSceneProxy::~RBaseSceneProxy()
	{
	}
	BOOL32 RBaseSceneProxy::CollectShadowViews(const RViewProxy& InView, TArray<FShadowViewRequest>& OutRequests) const
	{
		(void)InView;
		(void)OutRequests;
		return FALSE;
	}
	BOOL32 RBaseSceneProxy::BuildShadowViewDomain(const RViewProxy& InView, const FShadowViewRequest& InRequest
		, const UINT32 InResolution, const EBoundAABB& InCasterBounds, const BOOL32 InAreCasterBoundsComplete
		, FRenderViewDescription& OutDescription) const
	{
		(void)InView;
		(void)InRequest;
		(void)InResolution;
		(void)InCasterBounds;
		(void)InAreCasterBoundsComplete;
		(void)OutDescription;
		return FALSE;
	}
	BOOL32 RBaseSceneProxy::RefitShadowViewDomain(const RViewProxy& InView, const FShadowViewRequest& InRequest
		, const UINT32 InResolution, const EBoundAABB& InDrawnBounds
		, FRenderViewDescription& InOutDescription) const
	{
		(void)InView;
		(void)InRequest;
		(void)InResolution;
		(void)InDrawnBounds;
		(void)InOutDescription;
		return FALSE;
	}
	const Vector3& RBaseSceneProxy::GetWorldLocation() const
	{
		return WorldLocation;
	}
	const Quaternion& RBaseSceneProxy::GetWorldRotation() const
	{
		return WorldRotation;
	}
	const Vector3& RBaseSceneProxy::GetWorldScaling() const
	{
		return WorldScaling;
	}
	const Matrix4x4& RBaseSceneProxy::GetLocalToWorldMatrix() const
	{
		return LocalToWorldMatrix;
	}
	void RBaseSceneProxy::SetProxyWorldTransform(const Vector3& InWorldLocation, const Quaternion& InWorldRotation, const Vector3& InWorldScaling)
	{
		WorldLocation		= InWorldLocation;
		WorldRotation		= InWorldRotation;
		WorldScaling		= InWorldScaling;
		LocalToWorldMatrix	= MakeMatrix4x4(WorldLocation, WorldRotation, WorldScaling);
	}
	const RScene* RBaseSceneProxy::GetRenderScene() const
	{
		return Scene;
	}
	void RBaseSceneProxy::SetRenderScene(const RScene* InScene)
	{
		Scene = nullptr;
		if (!!InScene)
		{
			Scene = InScene;
		}
	}
	BOOL32 RBaseSceneProxy::GetWorldBound(Vector3& OutMin, Vector3& OutMax) const
	{
		// A proxy without a known extent states no bound. The cull keeps it rather than hiding
		// it on a guess; a sky has no bound and must always pass.
		(void)OutMin;
		(void)OutMax;
		return FALSE;
	}
	BOOL32 RBaseSceneProxy::IsShadowCaster() const
	{
		return FALSE;
	}
	const EShaderInstance* RBaseSceneProxy::GetMaterialSortKey() const
	{
		return nullptr;
	}
	BOOL32 RBaseSceneProxy::QualifiesFor(const RViewProxy& InView, const FRenderPassDesc& InPassDesc) const
	{
		// The declaration answers every rule the engine knows. A proxy whose eligibility depends
		// on something else - an asset, a runtime flag - overrides this and keeps that rule here.
		(void)InView;
		(void)InPassDesc;
		return TRUE;
	}
	void RBaseSceneProxy::PreparePassItems(const FPassViewContext& InContext, const EShaderInstance* InViewShaderInstanceOverride
		, TArray<FPassItem>& OutItems)
	{
		// A proxy that draws contributes items; everything else leaves the list alone.
		(void)InContext;
		(void)InViewShaderInstanceOverride;
		(void)OutItems;
	}
	void RBaseSceneProxy::RecordPassItem(FPassViewContext& InContext, const FPassItem& InItem) const
	{
		(void)InContext;
		(void)InItem;
	}

};
