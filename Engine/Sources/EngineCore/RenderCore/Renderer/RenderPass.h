#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>
#include <RenderCommon.h>
#include <Renderer/RenderData.h>
#include <Renderer/ScenePass.h>
#include <Renderer/ViewData/ViewDataTypes.h>
#include <Renderer/ViewRequest.h>
#include <RHI/IRRHIResource.h>
#include <RHI/RHITypes.h>

namespace PigeonEngine
{

	class IRCommandList;
	class IRRHIPipelineState;
	class RViewProxy;
	class RBaseSceneProxy;
	class RScene;
	class RSceneRenderer;
	class EShaderInstance;
	class EShaderProgram;
	class EShaderParameterSet;
	class RViewWorkList;
	class FRenderDataTable;
	class FFrameRenderData;
	class FRenderPass;
	struct RViewWorkItem;
	struct FViewRenderData;
	struct FPrimitivePassData;
	struct FShaderInstanceRenderData;
	struct FBindingSet;
	struct FRenderPassDesc;
	struct FRenderFilterContext;

	/*
	* The targets one pass instance writes. The renderer builds this in Prepare; the record
	* path only replays it. Load operations are part of the value: a stage sync list owns the
	* clears, so a target whose contents must survive says LOAD, and one that is fully
	* overwritten says DONT_CARE.
	*/
	struct FPassTargets
	{
		IRRHITexture*	RenderTargets[RHI_MAX_RENDER_TARGETS]	= {};
		UINT32			RenderTargetCount						= 0u;
		IRRHITexture*	DepthTarget								= nullptr;
		ERHILoadOp		RenderTargetLoadOps[RHI_MAX_RENDER_TARGETS] = {};
		ERHILoadOp		DepthLoadOp								= ERHILoadOp::RHI_LOAD_OP_LOAD;
		Color4			ClearColors[RHI_MAX_RENDER_TARGETS]		= {};
		FLOAT			ClearDepth								= 1.0f;
		UINT8			ClearStencil							= 0u;
		EViewport		Viewport;
		ERect			Scissor;
	};

	/*
	* One unit of work a pass asks a recorder to perform.
	*
	* The same shape serves a graphics draw, a per primitive compute dispatch and a future
	* ray tracing dispatch: the pass interprets the fields it cares about, the scheduler only
	* partitions the array. Nothing here names a draw.
	*/
	struct FPassItem
	{
		// The work item itself. The primitive fields below are filled by a material item; an
		// engine drawn item (the sky) leaves them null and draws from its own RecordPassItem.
		RBaseSceneProxy*			WorkItem				= nullptr;
		FPrimitiveRenderData*		PrimitiveData			= nullptr;
		FPrimitivePassData*			PrimitivePassData		= nullptr;
		FShaderInstanceRenderData*	ShaderInstanceData		= nullptr;
		FBindingSet*				BindingSet				= nullptr;
		UINT32						SlotIndex				= 0u;
		UINT32						IndexCount				= 0u;
		UINT32						StartIndex				= 0u;
		UINT64						ItemFlags				= 0u;
	};

	/*
	* One world level pass instance: a pass in a stage, with the frame data table it reads and
	* writes. No view, no render targets: a frame pass writes resources owned by a proxy or a
	* marker, and states its own transitions in its body.
	*/
	struct FFramePassInstance
	{
		const FRenderPass*		Pass	= nullptr;
		FRenderDataTable*		Data	= nullptr;
		ERenderPassStageType	Stage	= ERenderPassStageType::RENDER_PASS_STAGE_SIMULATION;
	};

	/*
	* A pass instance over one view: the view's data, the targets it writes and the items
	* this pass selected from the view's work list. The renderer owns the array; the
	* scheduler partitions each instance's items into record tasks.
	*/
	struct FPassViewInstance
	{
		const FRenderPass*			Pass		= nullptr;
		RViewProxy*					View		= nullptr;
		FViewRenderData*			ViewData	= nullptr;
		FPassTargets				Targets;
		TArray<FPassItem>			Items;
		// Where this instance is recorded. It belongs to the pair rather than to the pass:
		// one pass can serve views that must run in different stages, because a shadow view's
		// depth has to be in the atlas before the base pass that reads it, while the same pass
		// for a camera view is part of the base stage.
		ERenderPassStageType		Stage		= ERenderPassStageType::RENDER_PASS_STAGE_BASE;
	};

	/*
	* The last bound state of one recorder's command list. A draw that runs with the same
	* program, shader instance and pipeline state as the draw before it can skip the rebind.
	* This is list state, not frame state: every recorder owns its own copy, and the scheduler
	* resets it when the list starts a new pass instance.
	*/
	struct FPrimitiveDrawStateCache
	{
		IRCommandList*			CommandList		= nullptr;
		IRRHIPipelineState*		PipelineState	= nullptr;
		const EShaderInstance*	ShaderInstance	= nullptr;
		const EShaderProgram*	Program			= nullptr;
		const RViewProxy*		View			= nullptr;
	};

	/*
	* The world level half of the frame. A frame pass decides whether it runs from this, and
	* it states where its per frame data is published.
	*/
	struct FFrameRenderContext
	{
		RSceneRenderer*	Renderer	= nullptr;
		RScene*			Scene		= nullptr;
		UINT64			FrameIndex	= 0ull;
		FLOAT			DeltaTime	= 0.f;
	};

	/*
	* The context a pass declares view requests through. A world level pass uses it to ask
	* for a capture view; a view pass that needs none ignores it.
	*/
	struct FViewRequestContext
	{
		RSceneRenderer*	Renderer	= nullptr;
		RScene*			Scene		= nullptr;
		UINT64			FrameIndex	= 0ull;
	};

	/*
	* The context a pass is prepared and recorded through.
	*
	* One type serves both phases: the renderer fills the prepare fields while it builds and
	* collects, and the scheduler fills the record fields before it calls Dispatch. CommandList
	* is the record phase marker: it is null while the renderer is preparing.
	*
	* The framework contributes these tools and nothing else: a pass decides how many draws or
	* dispatches it records and in which order. That is what keeps a future ray tracing or
	* compute pass from having to be expressible as a new kind of work.
	*/
	struct FPassViewContext
	{
		// Prepare. Targets is what the renderer resolved for this instance; a pass that
		// writes somewhere else (the device output) states its own and passes them to
		// BeginRender.
		RViewProxy*				View		= nullptr;
		FViewRenderData*		ViewData	= nullptr;
		FFrameRenderData*		FrameData	= nullptr;
		const FRenderPassDesc*	PassDesc	= nullptr;
		FPassTargets			Targets;
		FRenderDataTable*			SceneData	= nullptr;
		// The frame data table. Null only in a context that was never given one; a frame pass
		// always has it, a view pass uses it for its frame scoped reads.
		FRenderDataTable*			FrameSceneData = nullptr;
		// The renderer that records this frame. A compute pass goes through it for the state a
		// program resolves to; a pass never owns a pipeline state of its own.
		RSceneRenderer*			Renderer	= nullptr;
	public:
		// Record. CommandList is null while the renderer is preparing.
		IRCommandList*			CommandList		= nullptr;
		UINT32					RecorderIndex	= 0u;
		UINT64					FrameIndex		= 0ull;
		const FPassViewInstance*	Instance	= nullptr;
		FPrimitiveDrawStateCache	StateCache;
		// This dispatch's work. The scheduler gives a recorder one half open range of the
		// instance's items; a tail pass that runs in one go states the whole array.
		const TArray<FPassItem>*	WorkItems	= nullptr;
		UINT32						WorkItemBegin = 0u;
		UINT32						WorkItemEnd	= 0u;
	public:
		// Binds the instance targets, then sets the viewport and the scissor it carries.
		void	BeginRender(const CHAR* InPassName = nullptr) const;
		// The same for targets the pass resolved itself.
		void	BeginRender(const FPassTargets& InTargets, const CHAR* InPassName) const;
		void	EndRender() const;

		template<typename _TFunction>
		void	ForEachWorkItem(_TFunction&& InFunction) const
		{
			if (WorkItems == nullptr)
			{
				return;
			}
			for (UINT32 ItemIndex = WorkItemBegin; ItemIndex < WorkItemEnd; ItemIndex++)
			{
				InFunction((*WorkItems)[ItemIndex]);
			}
		}

		// The view data the pass reads, by typed id. A pass that reads data its access list
		// does not name gets a null, which is the same answer a missing target gives.
		PE_NODISCARD IRRHITexture*			GetTextureByKey(UINT32 InKey) const;
		PE_NODISCARD RViewWorkList*	GetWorkListByKey(UINT32 InKey) const;
		// The frame data a world level pass publishes or consumes, by typed id.
		PE_NODISCARD IRRHITexture*			GetFrameTextureByKey(UINT32 InKey) const;

		// A view this frame runs because a Pass or a render thread system requested it, by
		// the request's key. Null when nothing requested that key this frame.
		PE_NODISCARD RViewProxy*	GetRequestedView(UINT64 InKey) const;

		// Record: one compute dispatch of a whole pass body. The program's state comes from the
		// cache, the resources from the caller, and the dispatch dimensions are the caller's:
		// a kernel's thread group is compiled in, the number of groups is not.
		void	DispatchCompute(const EShaderProgram& InProgram, const EShaderParameterSet& InParameters
			, UINT32 InDispatchX, UINT32 InDispatchY, UINT32 InDispatchZ, const EName& InBindingScope
			, const TFunction<void(IRCommandList*, const EShaderProgram&)>& InBindExtra
				= TFunction<void(IRCommandList*, const EShaderProgram&)>()) const;

		template<typename _TTagType>
		PE_NODISCARD IRRHITexture* GetTexture() const
		{
			return GetTextureByKey(TRenderDataId<_TTagType>::GetKey());
		}
		template<typename _TTagType>
		PE_NODISCARD IRRHITexture* GetFrameTexture() const
		{
			return GetFrameTextureByKey(TRenderDataId<_TTagType>::GetKey());
		}
	};

	/*
	* One resource transition or clear a stage owns. The before state is read when the stage's
	* sync list is recorded, so a plan states only the destination.
	*/
	struct FRHITransition
	{
		IRRHIResource*		Resource	= nullptr;
		ERHIResourceState	After		= ERHIResourceState::RHI_RESOURCE_STATE_COMMON;
	};

	struct FRHIClear
	{
		IRRHIResource*		Resource	= nullptr;
		UINT8			ClearFlags	= 0u;
		Color4			ClearColor	= Color4(0.f, 0.f, 0.f, 0.f);
		FLOAT			ClearDepth	= 1.0f;
		UINT8			ClearStencil	= 0u;
	};

	struct FPassStageState
	{
		ERenderPassStageType	Stage = ERenderPassStageType::RENDER_PASS_STAGE_SHADOW;
		TArray<FRHITransition>	Transitions;
		TArray<FRHIClear>		Clears;
	};

	/*
	* The frame's state plan.
	*
	* The model is deliberately two sided. A stage recorded by the scheduler (SHADOW, BASE)
	* owns one sync command list: passes state what the stage writes, the renderer records the
	* transitions and clears there with IMMEDIATE state tracking, and the recorder lists run
	* EXTERNAL and never transition. A tail pass is recorded inline on the frame tail list, so
	* it states its own transitions in its body through the renderer's helpers; there is no
	* second sync list per tail stage, and pretending there is would only add latency.
	*/
	class FPassStatePlan final
	{
	public:
		void	Reset();
		void	AddTransition(ERenderPassStageType InStage, IRRHIResource* InResource, ERHIResourceState InAfter);
		void	AddClear(ERenderPassStageType InStage, const FRHIClear& InClear);
		PE_NODISCARD const TArray<FPassStageState>& GetStages() const { return Stages; }
	private:
		PE_NODISCARD FPassStageState*	FindStage(ERenderPassStageType InStage);
		TArray<FPassStageState>			Stages;
	};

	/*
	* A pass: a description and its own execution.
	*
	* Describe states the data the pass reads and writes, which is what the view data table and
	* the dependency resolver consume. Dispatch is the whole execution: one draw, several
	* draws, a compute dispatch or any mix of them, in whatever order the pass needs. The
	* framework never inspects what Dispatch does, which is why there is no pass kind enum.
	*
	* CollectItems and PrepareItems are the part the scheduler needs before recording: which
	* of the view's visible work this pass performs, and what that work has to publish.
	*/
	class FRenderPass
	{
	public:
		explicit FRenderPass(const FRenderPassDesc& InPassDesc);
		virtual ~FRenderPass() = default;

		FRenderPass(const FRenderPass&) = delete;
		FRenderPass& operator=(const FRenderPass&) = delete;

	public:
		// The data half: what this pass reads and writes, and how the scheduler places it.
		// Every pass is built from its registry row, so that row is the description.
		PE_NODISCARD const FRenderPassDesc&	GetPassDesc() const;

		// Whether this pass runs for the given view. The default reads the view's pass mask,
		// which is the data driven answer; a pass whose requirements go beyond the mask
		// overrides it.
		PE_NODISCARD virtual BOOL32	ShouldUseView(const RViewProxy& InView) const;

		// Whether this world level pass runs this frame. A view pass leaves the default FALSE.
		PE_NODISCARD virtual BOOL32	ShouldRunFrame(const FFrameRenderContext& InContext) const;
		// Prepare: publish or upload the per frame data this pass owns. Runs before the view
		// passes collect their items, so a connected world state is visible to them.
		virtual void	PrepareFrame(FFrameRenderData& InFrameData, const FFrameRenderContext& InContext) const;

		// Prepare: the views this pass needs the frame to run. The renderer collects them
		// before it builds the frame's views, so a requested view exists for the same frame's
		// passes; a request submitted after that point is served by the next frame.
		virtual void	DeclareViewRequests(const FViewRequestContext& InContext, TArray<FViewRequest>& OutRequests) const;

		// Prepare: select the pass's work from the view's visible list. The default applies
		// the central filter and resolves the item data.
		virtual void	CollectItems(const FPassViewContext& InContext, const RViewWorkList& InViewList, TArray<FPassItem>& OutItems) const;
		// Prepare: resolve or upload anything the selected items need beyond the default.
		virtual void	PrepareItems(FFrameRenderData& InFrameData, TArray<FPassItem>& InOutItems) const;
		// Record: whether the item range may be split across recorders.
		PE_NODISCARD virtual BOOL32	IsItemParallel() const { return TRUE; }

		// The pass's whole execution on the context's command list.
		virtual void	Dispatch(FPassViewContext& InContext) const = 0;

	protected:
		// The one predicate hook: a rule that cannot be expressed as a category mask.
		PE_NODISCARD virtual BOOL32	ShouldDrawItem(const FRenderFilterContext& InContext) const;

	protected:
		const FRenderPassDesc*	PassDesc = nullptr;
	};

}	// namespace PigeonEngine
