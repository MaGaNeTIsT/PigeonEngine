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
		const UINT64 KindBit = (1ull << static_cast<UINT64>(InContext.View->GetViewKind()));
		return (((KindMask & KindBit) != 0ull) ? TRUE : FALSE);
	}

	static BOOL32 RuleViewCategoryMask(const FRenderFilterContext& InContext)
	{
		const UINT64 ViewMask = InContext.View->GetPrimitiveCategoryMask();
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
		if (InContext.View->GetViewKind() != EViewKindType::VIEW_KIND_SHADOW)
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
		if ((InContext.View->GetFilterFlags() & EViewFilterFlagType::VIEW_FILTER_FLAG_HIDE_DEBUG) != 0ull)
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
		return (((InContext.View->GetFilterFlags() & EViewFilterFlagType::VIEW_FILTER_FLAG_EDITOR) != 0ull) ? TRUE : FALSE);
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

	static const FRenderFilterRule BuiltinRules[] =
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

	BOOL32 FRenderFilterRegistry::ShouldCollect(const FRenderFilterContext& InContext)
	{
		if ((!InContext.View) || (!InContext.WorkItem))
		{
			return FALSE;
		}
		// The item's own declaration runs first: a body that declares itself non-collectable is
		// not asked a policy question afterwards.
		return EvaluateRules(ERenderFilterScopeType::RENDER_FILTER_SCOPE_COLLECT, InContext);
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
		return EvaluateRules(ERenderFilterScopeType::RENDER_FILTER_SCOPE_DRAW, InContext);
	}

	BOOL32 FRenderFilterRegistry::EvaluateRules(const ERenderFilterScopeType InScope, const FRenderFilterContext& InContext)
	{
		for (UINT32 RuleIndex = 0u, RuleNum = static_cast<UINT32>(sizeof(BuiltinRules) / sizeof(BuiltinRules[0])); RuleIndex < RuleNum; RuleIndex++)
		{
			const FRenderFilterRule& Rule = BuiltinRules[RuleIndex];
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
