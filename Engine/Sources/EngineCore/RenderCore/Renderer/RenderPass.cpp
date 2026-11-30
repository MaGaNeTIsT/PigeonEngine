#include "RenderPass.h"

#include <Main/MainManager.h>
#include <RenderProxy/PrimitiveSceneProxy.h>
#include <RenderProxy/ViewProxy.h>
#include <Renderer/RenderData.h>
#include <Renderer/RenderFilter.h>
#include <Renderer/ScenePass.h>
#include <Renderer/SceneRenderer.h>
#include <Renderer/ViewData/ViewDataTable.h>
#include <Renderer/ViewWorkList.h>
#include <RHI/IRCommandList.h>

namespace PigeonEngine
{

	void FPassStatePlan::Reset()
	{
		Stages.SetNum(static_cast<UINT32>(ERenderPassStageType::RENDER_PASS_STAGE_COUNT));
		for (UINT32 StageIndex = 0u, StageNum = Stages.Num<UINT32>(); StageIndex < StageNum; StageIndex++)
		{
			Stages[StageIndex].Stage = static_cast<ERenderPassStageType>(StageIndex);
			Stages[StageIndex].Transitions.SetNum(0);
			Stages[StageIndex].Clears.SetNum(0);
		}
	}

	void FPassStatePlan::AddTransition(const ERenderPassStageType InStage, IRRHIResource* InResource, const ERHIResourceState InAfter)
	{
		FPassStageState* Stage = FindStage(InStage);
		if ((!Stage) || (!InResource))
		{
			return;
		}
		// One transition per resource and stage: several views can draw into one shadow atlas
		// tile set, and the same destination does not need a second barrier.
		for (UINT32 Index = 0u, Num = Stage->Transitions.Num<UINT32>(); Index < Num; Index++)
		{
			if ((Stage->Transitions[Index].Resource == InResource) && (Stage->Transitions[Index].After == InAfter))
			{
				return;
			}
		}
		FRHITransition Transition;
		Transition.Resource	= InResource;
		Transition.After	= InAfter;
		Stage->Transitions.Add(Transition);
	}

	void FPassStatePlan::AddClear(const ERenderPassStageType InStage, const FRHIClear& InClear)
	{
		FPassStageState* Stage = FindStage(InStage);
		if ((!Stage) || (!InClear.Resource))
		{
			return;
		}
		for (UINT32 Index = 0u, Num = Stage->Clears.Num<UINT32>(); Index < Num; Index++)
		{
			if ((Stage->Clears[Index].Resource == InClear.Resource) && (Stage->Clears[Index].ClearFlags == InClear.ClearFlags))
			{
				return;
			}
		}
		Stage->Clears.Add(InClear);
	}

	FPassStageState* FPassStatePlan::FindStage(const ERenderPassStageType InStage)
	{
		const UINT32 StageIndex = static_cast<UINT32>(InStage);
		if (StageIndex >= Stages.Num<UINT32>())
		{
			return nullptr;
		}
		return &(Stages[StageIndex]);
	}

	void FPassViewContext::BeginRender(const CHAR* InPassName) const
	{
		BeginRender(Targets, InPassName);
	}

	void FPassViewContext::BeginRender(const FPassTargets& InTargets, const CHAR* InPassName) const
	{
		if (CommandList == nullptr)
		{
			return;
		}
		RRHIRenderPassDesc Pass;
		Pass.RenderTargetCount = InTargets.RenderTargetCount;
		for (UINT32 TargetIndex = 0u; TargetIndex < InTargets.RenderTargetCount; TargetIndex++)
		{
			Pass.RenderTargets[TargetIndex].Target		= InTargets.RenderTargets[TargetIndex];
			Pass.RenderTargets[TargetIndex].LoadOp		= InTargets.RenderTargetLoadOps[TargetIndex];
			Pass.RenderTargets[TargetIndex].StoreOp		= ERHIStoreOp::RHI_STORE_OP_STORE;
			Pass.RenderTargets[TargetIndex].ClearColor	= InTargets.ClearColors[TargetIndex];
		}
		Pass.DepthStencil.Target		= InTargets.DepthTarget;
		Pass.DepthStencil.DepthLoadOp	= InTargets.DepthLoadOp;
		Pass.DepthStencil.DepthStoreOp	= ERHIStoreOp::RHI_STORE_OP_STORE;
		Pass.DepthStencil.StencilLoadOp	= ERHILoadOp::RHI_LOAD_OP_DONT_CARE;
		Pass.DepthStencil.StencilStoreOp = ERHIStoreOp::RHI_STORE_OP_DONT_CARE;
		Pass.DepthStencil.ClearDepth	= InTargets.ClearDepth;
		Pass.DepthStencil.ClearStencil	= InTargets.ClearStencil;
		Pass.PassName					= InPassName;
		CommandList->BeginRenderPass(Pass);
		CommandList->SetViewports(&InTargets.Viewport, 1u);
		CommandList->SetScissorRects(&InTargets.Scissor, 1u);
	}

	void FPassViewContext::EndRender() const
	{
		if (CommandList != nullptr)
		{
			CommandList->EndRenderPass();
		}
	}

	IRRHITexture* FPassViewContext::GetTextureByKey(const UINT32 InKey) const
	{
		return ((SceneData != nullptr) ? SceneData->GetTexture(InKey) : nullptr);
	}

	RViewWorkList* FPassViewContext::GetWorkListByKey(const UINT32 InKey) const
	{
		return ((SceneData != nullptr) ? SceneData->GetWorkList(InKey) : nullptr);
	}

	IRRHITexture* FPassViewContext::GetFrameTextureByKey(const UINT32 InKey) const
	{
		return ((FrameSceneData != nullptr) ? FrameSceneData->GetTexture(InKey) : nullptr);
	}

	RViewProxy* FPassViewContext::GetRequestedView(const UINT64 InKey) const
	{
		return ((FrameData != nullptr) ? FrameData->FindViewRequest(InKey) : nullptr);
	}

	void FPassViewContext::DispatchCompute(const EShaderProgram& InProgram, const EShaderParameterSet& InParameters
		, const UINT32 InDispatchX, const UINT32 InDispatchY, const UINT32 InDispatchZ, const EName& InBindingScope
		, const TFunction<void(IRCommandList*, const EShaderProgram&)>& InBindExtra) const
	{
		if ((CommandList == nullptr) || (Renderer == nullptr))
		{
			return;
		}
		Renderer->DispatchCompute(CommandList, InProgram, InParameters, InDispatchX, InDispatchY, InDispatchZ
			, InBindingScope, InBindExtra);
	}

	FRenderPass::FRenderPass(const FRenderPassDesc& InPassDesc)
		: PassDesc(&InPassDesc)
	{
	}

	BOOL32 FRenderPass::ShouldUseView(const RViewProxy& InView) const
	{
		return InView.IsPassEnabled(GetPassDesc());
	}

	BOOL32 FRenderPass::ShouldRunFrame(const FFrameRenderContext& InContext) const
	{
		// A view pass does not run on the world level path.
		(void)InContext;
		return FALSE;
	}

	void FRenderPass::PrepareFrame(FFrameRenderData& InFrameData, const FFrameRenderContext& InContext) const
	{
		(void)InFrameData;
		(void)InContext;
	}

	void FRenderPass::DeclareViewRequests(const FViewRequestContext& InContext, TArray<FViewRequest>& OutRequests) const
	{
		// A pass that owns no view of its own adds nothing.
		(void)InContext;
		(void)OutRequests;
	}

	const FRenderPassDesc& FRenderPass::GetPassDesc() const
	{
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("RenderPass: a pass has no description.")), (PassDesc != nullptr));
		return *PassDesc;
	}

	void FRenderPass::CollectItems(const FPassViewContext& InContext, const RViewWorkList& InViewList, TArray<FPassItem>& OutItems) const
	{
		if ((!InContext.View) || (!InContext.ViewData) || (!InContext.FrameData))
		{
			return;
		}

		// The pass reads the list its own filter produced: one evaluation per (view, pass) per
		// frame instead of one per item here. The visible list is the fallback for a pass whose
		// filtered list was not registered.
		RViewWorkList* FilteredList = InContext.GetWorkListByKey(FRenderPassRegistry::GetFilteredWorkListKey(PassDesc->Type));
		const BOOL32 bIsFiltered = ((FilteredList != nullptr) ? TRUE : FALSE);
		const RViewWorkList& SourceList = ((bIsFiltered != FALSE) ? *FilteredList : InViewList);

		// The pass decides which of the view's work items it draws, and the item decides how its
		// own draw model turns that into items. Neither side knows the other's kind: a material
		// primitive resolves its pass data, the sky contributes one engine drawn item.
		const UINT64 FrameIndex = InContext.FrameData->GetFrameIndex();
		for (UINT32 ItemIndex = 0u, ItemNum = SourceList.Num(); ItemIndex < ItemNum; ItemIndex++)
		{
			const RViewWorkItem& ViewItem = SourceList[ItemIndex];
			if (!ViewItem.WorkItem)
			{
				continue;
			}

			if (bIsFiltered == FALSE)
			{
				FRenderFilterContext FilterContext;
				FilterContext.View		= InContext.View;
				FilterContext.PassDesc	= PassDesc;
				FilterContext.WorkItem	= ViewItem.WorkItem;
				FilterContext.FrameIndex = FrameIndex;
				if (ShouldDrawItem(FilterContext) == FALSE)
				{
					continue;
				}
			}

			// The item carries a view selection only when the view overrode its material. Null is
			// the common case, and a null also tells the item its own report is authoritative.
			ViewItem.WorkItem->PreparePassItems(InContext, ViewItem.ShaderInstanceOverride, OutItems);
		}
	}

	void FRenderPass::PrepareItems(FFrameRenderData& InFrameData, TArray<FPassItem>& InOutItems) const
	{
		// The default item path publishes everything it needs while collecting: the view and
		// primitive stamps in FFrameRenderData make those calls idempotent, and the shared
		// shader instance data is published by EnsurePrimitivePass.
		(void)InFrameData;
		(void)InOutItems;
	}

	BOOL32 FRenderPass::ShouldDrawItem(const FRenderFilterContext& InContext) const
	{
		return FRenderFilterRegistry::ShouldDraw(InContext);
	}

}	// namespace PigeonEngine
