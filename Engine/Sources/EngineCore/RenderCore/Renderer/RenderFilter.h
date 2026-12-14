#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>

namespace PigeonEngine
{

	class RViewProxy;
	class RBaseSceneProxy;
	struct FRenderPassDesc;

	/*
	* What a primitive is, for filtering only. A primitive states one or more of these at
	* construction; a view and a pass state which of them they consume. The bits are not a
	* render queue: two primitives in the same category can still be drawn by different passes.
	*/
	enum ERenderPrimitiveCategoryType : UINT64
	{
		RENDER_PRIMITIVE_CATEGORY_STATIC		= 1ull << 0u,
		RENDER_PRIMITIVE_CATEGORY_SKELETAL		= 1ull << 1u,
		RENDER_PRIMITIVE_CATEGORY_GRASS			= 1ull << 2u,
		RENDER_PRIMITIVE_CATEGORY_WATER			= 1ull << 3u,
		RENDER_PRIMITIVE_CATEGORY_DEBUG			= 1ull << 4u,
		RENDER_PRIMITIVE_CATEGORY_COLLISION		= 1ull << 5u,
		RENDER_PRIMITIVE_CATEGORY_EDITOR_ONLY	= 1ull << 6u,
		RENDER_PRIMITIVE_CATEGORY_TRANSPARENT	= 1ull << 7u,
		// The environment. It is a work item a view collects like any other, but its draw is
		// the engine's full screen triangle rather than a material.
		RENDER_PRIMITIVE_CATEGORY_SKY				= 1ull << 9u
	};

	// The categories a pass that draws scene surfaces accepts. A pass states it explicitly
	// rather than accepting everything, so an item that belongs to one engine pass (the sky,
	// the water surface) is never selected by the base pass.
	PE_CONSTEXPR_STATIC UINT64 RENDER_PRIMITIVE_CATEGORY_SURFACE_MASK =
		static_cast<UINT64>(ERenderPrimitiveCategoryType::RENDER_PRIMITIVE_CATEGORY_STATIC)
		| static_cast<UINT64>(ERenderPrimitiveCategoryType::RENDER_PRIMITIVE_CATEGORY_SKELETAL)
		| static_cast<UINT64>(ERenderPrimitiveCategoryType::RENDER_PRIMITIVE_CATEGORY_GRASS)
		| static_cast<UINT64>(ERenderPrimitiveCategoryType::RENDER_PRIMITIVE_CATEGORY_TRANSPARENT);

	/*
	* What a view is. The kind decides the default collection rules: a shadow view collects
	* only casters, a reflection view may hide editor only geometry, and a camera view collects
	* everything its own filter mask allows.
	*/
	enum EViewKindType : UINT8
	{
		VIEW_KIND_CAMERA = 0,
		VIEW_KIND_SHADOW,
		VIEW_KIND_REFLECTION,
		// A view that renders because something asked for its output rather than because it
		// presents. It runs the pass set its description states and leaves its targets readable,
		// which is what a consumer binds.
		VIEW_KIND_CAPTURE,
		VIEW_KIND_COUNT
	};

	/*
	* What one work item declares about itself: the data the collection and the draw filter
	* read before any primitive is asked a question.
	*
	*   ViewKindMask  - the view kinds that may collect the item. Zero means every kind.
	*   CategoryMask  - what the item is. A pass states the categories it accepts, so a pass
	*                   that serves one category (the sky, the water surface) does not need the
	*                   item to name it.
	*
	* The declaration is data so a new item type never edits a comparison table. The one rule
	* the masks cannot express stays a predicate on the primitive, not a second structure.
	*/
	struct FWorkItemQualification
	{
		UINT64	ViewKindMask	= 0ull;
		UINT64	CategoryMask	= 0ull;
		// FALSE for a work item that exists only for a non-drawing stage. A water modifier source
		// lives in the scene so the manager can find it and is never part of a view's list; a
		// water body is collectable because its surface is a normal item. The default is the
		// opt-in direction: a proxy that a view may collect states it.
		BOOL32	bIsCollectable	= FALSE;
	};


	enum EViewFilterFlagType : UINT64
	{
		VIEW_FILTER_FLAG_EDITOR			= 1ull << 0u,
		VIEW_FILTER_FLAG_HIDE_DEBUG		= 1ull << 1u
	};

	/*
	* The view fields the collect rules read. Two views with the same triple collect the same
	* primitives before the frustum test, so the renderer evaluates the filter once per
	* primitive and signature. A rule that reads another view field must add it here.
	*/
	struct FViewFilterSignature
	{
		EViewKindType	ViewKind				= EViewKindType::VIEW_KIND_CAMERA;
		UINT64			PrimitiveCategoryMask	= 0ull;
		UINT64			FilterFlags				= 0ull;
		PE_NODISCARD BOOL32	operator==(const FViewFilterSignature& InOther) const noexcept
		{
			return ((ViewKind == InOther.ViewKind)
				&& (PrimitiveCategoryMask == InOther.PrimitiveCategoryMask)
				&& (FilterFlags == InOther.FilterFlags)) ? TRUE : FALSE;
		}
	};

	PE_NODISCARD FViewFilterSignature MakeViewFilterSignature(const RViewProxy& InView) noexcept;

	// One bit per registered signature. The renderer aggregates a frame's collect decisions
	// into this mask; its width is how many distinct view signatures a frame can track.
	using FViewFilterMask = UINT64;

	/*
	* Which faces a view renders.
	*
	* It belongs to the view rather than to a pass because one view runs several passes and all
	* of them have to agree: a shadow view renders back faces so the depth it writes is the
	* surface the receiver compares against, while a camera renders front faces.
	*/
	enum EViewCullModeType : UINT8
	{
		VIEW_CULL_MODE_DEFAULT = 0,
		VIEW_CULL_MODE_BACK,
		VIEW_CULL_MODE_FRONT,
		VIEW_CULL_MODE_NONE
	};

	enum ERenderFilterScopeType : UINT8
	{
		RENDER_FILTER_SCOPE_COLLECT	= 0,
		RENDER_FILTER_SCOPE_DRAW	= 1
	};

	/*
	* Everything one filter decision may read. View, pass and work item are the three inputs
	* the rules combine; the frame index is carried so a rule that caches can tell frames apart.
	*
	* The context is read only. The filter never mutates a proxy, a pass or a view.
	*/
	struct FRenderFilterContext
	{
		const RViewProxy*			View		= nullptr;
		// What the collect rules read: filled from View by ShouldCollect and ShouldDraw, or from
		// a registered signature when no view exists (the frame wide cache).
		FViewFilterSignature		ViewSignature;
		const FRenderPassDesc*		PassDesc	= nullptr;
		const RBaseSceneProxy*		WorkItem	= nullptr;
		UINT64						FrameIndex	= 0ull;
	};

	using FRenderFilterRuleFunction = BOOL32(*)(const FRenderFilterContext& InContext);

	struct FRenderFilterRule
	{
		ERenderFilterScopeType		Scope		= ERenderFilterScopeType::RENDER_FILTER_SCOPE_COLLECT;
		FRenderFilterRuleFunction	Predicate	= nullptr;
	};

	/*
	* The one place view/primitive/pass filtering rules live.
	*
	* Two decisions, evaluated in a fixed order:
	*   ShouldCollect - may this work item enter this view's work list at all.
	*   ShouldDraw    - may this pass consume this work item from that view.
	*
	* The item's own declaration (FWorkItemQualification) is read first; the built-in rules are
	* a table in RenderFilter.cpp. A new engine wide rule is one function and one row there; an
	* object specific exception is the primitive's single QualifiesFor predicate. No rule is
	* spread over the call sites.
	*/
	class FRenderFilterRegistry final
	{
	public:
		// View x Primitive. The caller runs the frustum test afterwards; this answers only
		// the category and policy questions.
		PE_NODISCARD static BOOL32	ShouldCollect(const FRenderFilterContext& InContext);
		// Signature x Primitive. The same decision without a live view: the renderer evaluates
		// each distinct signature once per frame and the views that state it share the result.
		PE_NODISCARD static BOOL32	ShouldCollect(const FViewFilterSignature& InSignature
			, const RBaseSceneProxy& InWorkItem, const UINT64 InFrameIndex);
		// Pass x View x Primitive. The pass object calls this while it collects its items.
		PE_NODISCARD static BOOL32	ShouldDraw(const FRenderFilterContext& InContext);
	private:
		PE_NODISCARD static BOOL32	EvaluateRules(ERenderFilterScopeType InScope, const FRenderFilterContext& InContext);
	};

}	// namespace PigeonEngine
