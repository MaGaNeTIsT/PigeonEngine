#pragma once

#include <CoreMinimal.h>
#include <Renderer/RenderFilter.h>

namespace PigeonEngine
{

	class RScene;
	class RViewProxy;
	class EShaderInstance;
	class FFrameRenderData;
	struct FShadowViewRequest;
	struct FRenderViewDescription;
	struct EBoundAABB;
	struct FRenderPassDesc;
	struct FPassItem;
	struct FPassViewContext;

	class RBaseSceneProxy : public EObjectBase
	{
	public:
		const Vector3&		GetWorldLocation() const;
		const Quaternion&	GetWorldRotation() const;
		const Vector3&		GetWorldScaling() const;
		const Matrix4x4&	GetLocalToWorldMatrix() const;
	public:
		void	SetProxyWorldTransform(const Vector3& InWorldLocation, const Quaternion& InWorldRotation, const Vector3& InWorldScaling);
	public:
		/*
		* Work item: what a view can collect and a pass can draw.
		*
		* The base holds the declaration and the defaults - not collectable, no bound, no
		* material - so a proxy overrides only the parts its own draw model needs. A primitive
		* answers all of them; the sky answers the draw alone; a light (which is not drawn by a
		* view pass) leaves the declaration and never enters a view's list.
		*/
		PE_NODISCARD const FWorkItemQualification&	GetQualification() const { return Qualification; }
		void										SetQualification(const FWorkItemQualification& InQualification) { Qualification = InQualification; }
		// FALSE when the item cannot state a bound; the cull keeps it rather than dropping it.
		PE_NODISCARD virtual BOOL32	GetWorldBound(Vector3& OutMin, Vector3& OutMax) const;
		PE_NODISCARD virtual BOOL32	IsShadowCaster() const;
		// Grouping key for the view's material sort. Null for an item without a material.
		PE_NODISCARD virtual const EShaderInstance*	GetMaterialSortKey() const;
		// The one predicate hook: eligibility the three masks cannot express.
		PE_NODISCARD virtual BOOL32	QualifiesFor(const RViewProxy& InView, const FRenderPassDesc& InPassDesc) const;
		// Prepare one pass's work for this item, appending what that pass will record.
		virtual void	PreparePassItems(const FPassViewContext& InContext, const EShaderInstance* InViewShaderInstanceOverride
			, TArray<FPassItem>& OutItems);
		// Record the prepared item. The default records nothing: an item that draws overrides.
		virtual void	RecordPassItem(FPassViewContext& InContext, const FPassItem& InItem) const;
	public:
		/*
		* Shadow views this proxy asks for, given a camera view. A light answers with one request
		* per view it needs - one per cascade, one for a spot, six for a point - and every other
		* proxy kind answers FALSE. The renderer does not know which light type it is holding: it
		* allocates a tile, asks BuildShadowViewDomain to fit the projection to the tile it got,
		* and records the depth pass.
		*/
		virtual BOOL32	CollectShadowViews(const RViewProxy& InView, TArray<FShadowViewRequest>& OutRequests) const;
		/*
		* Builds the view and projection for one request at the resolution actually allocated.
		* The description's transform is the view's world position and orientation, which is what
		* the ViewParams publish needs; its viewport is filled by the renderer with the tile
		* rectangle.
		*
		* InCasterBounds is the world space union of every primitive the frame can draw as a
		* caster, and InAreCasterBoundsComplete says whether that union covers them all. An
		* orthographic (directional) light uses it for the depth range its cascade must cover: an
		* occluder anywhere between the light and the receiver shadows it, so the slice alone
		* does not bound the casters. A perspective light has its own shape and ignores it.
		*/
		virtual BOOL32	BuildShadowViewDomain(const RViewProxy& InView, const FShadowViewRequest& InRequest
			, const UINT32 InResolution, const EBoundAABB& InCasterBounds, const BOOL32 InAreCasterBoundsComplete
			, FRenderViewDescription& OutDescription) const;
		/*
		* Re-fits an orthographic shadow view's projection to the geometry its cull actually
		* kept. A directional cascade implements it: an orthographic light preserves an
		* occluder's light space x and y in the shadow it casts, so a box around the drawn
		* casters also contains every shadow they can cast, and fitting to it spends the tile's
		* texels on geometry rather than on the empty corners of the slice fitted sphere.
		*
		* FALSE keeps the domain BuildShadowViewDomain produced. That is the answer for a
		* perspective view (spot, point face), for an empty or incomplete union, and for every
		* proxy that is not a light.
		*/
		virtual BOOL32	RefitShadowViewDomain(const RViewProxy& InView, const FShadowViewRequest& InRequest
			, const UINT32 InResolution, const EBoundAABB& InDrawnBounds
			, FRenderViewDescription& InOutDescription) const;
	protected:
		Vector3		WorldLocation;
		Quaternion	WorldRotation;
		Vector3		WorldScaling;
		Matrix4x4	LocalToWorldMatrix;
	public:
		const RScene*	GetRenderScene() const;
		// Defined in the cpp, so it is not declared inline: an inline declaration whose only
		// definition lives in another translation unit emits no symbol for its callers.
		void			SetRenderScene(const RScene* InScene);
	protected:
		const RScene*	Scene;
		// What this proxy declares to the view collection. The default is the non collectable
		// one, so a proxy opts in by setting it - never by forgetting to opt out.
		FWorkItemQualification	Qualification;

		RENDER_PROXY_CLASS_BODY(RBaseSceneProxy)

	};

};
