#include "RenderFilter.h"

#include <PhysicsConfig/PhysicsConfig.h>
#include <RenderProxy/BaseSceneProxy.h>
#include <RenderProxy/ViewProxy.h>
#include <Renderer/ScenePass.h>

namespace PigeonEngine
{

	/*
	* Collection rules. The order is the contract: a rule that rejects stops the evaluation,
	* and the cheap declaration tests come before the ones that inspect a proxy.
	*/

	static BOOL32 RuleWorkItemCollectable(const FRenderFilterContext& InContext)
	{
		return InContext.WorkItem->GetQualification().bIsCollectable;
	}

	static BOOL32 RuleWorkItemViewKind(const FRenderFilterContext& InContext)
	{
		const UINT64 KindMask = InContext.WorkItem->GetQualification().ViewKindMask;
		if (KindMask == 0ull)
		{
			// An item that states no kind is visible to every view kind its category rules allow.
			return TRUE;
		}
		const UINT64 KindBit = (1ull << static_cast<UINT64>(InContext.ViewSignature.ViewKind));
		return (((KindMask & KindBit) != 0ull) ? TRUE : FALSE);
	}

	static BOOL32 RuleViewCategoryMask(const FRenderFilterContext& InContext)
	{
		const UINT64 ViewMask = InContext.ViewSignature.PrimitiveCategoryMask;
		if (ViewMask == 0ull)
		{
			// A view that states no mask accepts every category. This is the default for a
			// camera view, so the common case costs one comparison here.
			return TRUE;
		}
		return (((ViewMask & InContext.WorkItem->GetQualification().CategoryMask) != 0ull) ? TRUE : FALSE);
	}

	static BOOL32 RuleShadowCaster(const FRenderFilterContext& InContext)
	{
		if (InContext.ViewSignature.ViewKind != EViewKindType::VIEW_KIND_SHADOW)
		{
			return TRUE;
		}
		return InContext.WorkItem->IsShadowCaster();
	}

	static BOOL32 RuleDebugDrawEnabled(const FRenderFilterContext& InContext)
	{
		const UINT64 CategoryMask = InContext.WorkItem->GetQualification().CategoryMask;
		const UINT64 DebugMask = (ERenderPrimitiveCategoryType::RENDER_PRIMITIVE_CATEGORY_DEBUG
			| ERenderPrimitiveCategoryType::RENDER_PRIMITIVE_CATEGORY_COLLISION);
		if ((CategoryMask & DebugMask) == 0ull)
		{
			return TRUE;
		}
		if ((InContext.ViewSignature.FilterFlags & EViewFilterFlagType::VIEW_FILTER_FLAG_HIDE_DEBUG) != 0ull)
		{
			return FALSE;
		}
#if ENGINE_EDITOR_ONLY
		return ((FPhysicsCommonSettings::GetSingleton()->bDrawCollision != FALSE) ? TRUE : FALSE);
#else
		return TRUE;
#endif
	}

	static BOOL32 RuleEditorOnly(const FRenderFilterContext& InContext)
	{
		if ((InContext.WorkItem->GetQualification().CategoryMask & ERenderPrimitiveCategoryType::RENDER_PRIMITIVE_CATEGORY_EDITOR_ONLY) == 0ull)
		{
			return TRUE;
		}
		return (((InContext.ViewSignature.FilterFlags & EViewFilterFlagType::VIEW_FILTER_FLAG_EDITOR) != 0ull) ? TRUE : FALSE);
	}

	/*
	* Draw rules. Pass x View membership is checked by the pass object first; this table
	* covers the part the item declares about itself and the global policy.
	*/

	static BOOL32 RulePassCategoryMask(const FRenderFilterContext& InContext)
	{
		const UINT64 PassMask = InContext.PassDesc->PrimitiveCategoryMask;
		if (PassMask == 0ull)
		{
			return TRUE;
		}
		return (((PassMask & InContext.WorkItem->GetQualification().CategoryMask) != 0ull) ? TRUE : FALSE);
	}

	static const FRenderFilterRule GBuiltinRules[] =
	{
		{ ERenderFilterScopeType::RENDER_FILTER_SCOPE_COLLECT,	&RuleWorkItemCollectable },
		{ ERenderFilterScopeType::RENDER_FILTER_SCOPE_COLLECT,	&RuleWorkItemViewKind },
		{ ERenderFilterScopeType::RENDER_FILTER_SCOPE_COLLECT,	&RuleViewCategoryMask },
		{ ERenderFilterScopeType::RENDER_FILTER_SCOPE_COLLECT,	&RuleShadowCaster },
		{ ERenderFilterScopeType::RENDER_FILTER_SCOPE_COLLECT,	&RuleDebugDrawEnabled },
		{ ERenderFilterScopeType::RENDER_FILTER_SCOPE_COLLECT,	&RuleEditorOnly },
		{ ERenderFilterScopeType::RENDER_FILTER_SCOPE_DRAW,		&RulePassCategoryMask },
		{ ERenderFilterScopeType::RENDER_FILTER_SCOPE_DRAW,		&RuleDebugDrawEnabled },
		{ ERenderFilterScopeType::RENDER_FILTER_SCOPE_DRAW,		&RuleEditorOnly }
	};

	FViewFilterSignature MakeViewFilterSignature(const RViewProxy& InView) noexcept
	{
		FViewFilterSignature Signature;
		Signature.ViewKind				= InView.GetViewKind();
		Signature.PrimitiveCategoryMask	= InView.GetPrimitiveCategoryMask();
		Signature.FilterFlags			= InView.GetFilterFlags();
		return Signature;
	}

	BOOL32 FRenderFilterRegistry::ShouldCollect(const FRenderFilterContext& InContext)
	{
		if ((!InContext.View) || (!InContext.WorkItem))
		{
			return FALSE;
		}
		// The collect rules read the signature, so a live view is reduced to it once here rather
		// than every rule asking the view for one field.
		FRenderFilterContext EffectiveContext = InContext;
		EffectiveContext.ViewSignature = MakeViewFilterSignature(*InContext.View);
		// The item's own declaration runs first: a body that declares itself non-collectable is
		// not asked a policy question afterwards.
		return EvaluateRules(ERenderFilterScopeType::RENDER_FILTER_SCOPE_COLLECT, EffectiveContext);
	}

	BOOL32 FRenderFilterRegistry::ShouldCollect(const FViewFilterSignature& InSignature
		, const RBaseSceneProxy& InWorkItem, const UINT64 InFrameIndex)
	{
		FRenderFilterContext Context;
		Context.ViewSignature	= InSignature;
		Context.WorkItem		= &InWorkItem;
		Context.FrameIndex		= InFrameIndex;
		return EvaluateRules(ERenderFilterScopeType::RENDER_FILTER_SCOPE_COLLECT, Context);
	}

	BOOL32 FRenderFilterRegistry::ShouldDraw(const FRenderFilterContext& InContext)
	{
		if ((!InContext.View) || (!InContext.WorkItem) || (!InContext.PassDesc))
		{
			return FALSE;
		}
		if (InContext.View->IsPassEnabled(*InContext.PassDesc) == FALSE)
		{
			return FALSE;
		}
		// The one predicate hook: an item whose eligibility is not expressible by the three
		// masks answers it here, and only for the passes the view already enabled.
		if (InContext.WorkItem->QualifiesFor(*InContext.View, *InContext.PassDesc) == FALSE)
		{
			return FALSE;
		}
		FRenderFilterContext EffectiveContext = InContext;
		EffectiveContext.ViewSignature = MakeViewFilterSignature(*InContext.View);
		return EvaluateRules(ERenderFilterScopeType::RENDER_FILTER_SCOPE_DRAW, EffectiveContext);
	}

	BOOL32 FRenderFilterRegistry::EvaluateRules(const ERenderFilterScopeType InScope, const FRenderFilterContext& InContext)
	{
		for (UINT32 RuleIndex = 0u, RuleNum = static_cast<UINT32>(sizeof(GBuiltinRules) / sizeof(GBuiltinRules[0])); RuleIndex < RuleNum; RuleIndex++)
		{
			const FRenderFilterRule& Rule = GBuiltinRules[RuleIndex];
			if (Rule.Scope != InScope)
			{
				continue;
			}
			if ((Rule.Predicate) && (Rule.Predicate(InContext) == FALSE))
			{
				return FALSE;
			}
		}
		return TRUE;
	}

}	// namespace PigeonEngine
