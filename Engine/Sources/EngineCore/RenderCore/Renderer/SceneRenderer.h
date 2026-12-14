#pragma once

#include <CoreMinimal.h>
#include "RenderScene.h"
#include <RHI/RHIResources.h>
#include <RHI/IRRHIDevice.h>
#include <Pipeline/RPipelineStateCache.h>
#include <Shader/ShaderEngineParameters.h>
#include <Shader/ShaderParameter.h>
#include <RenderProxy/RenderSingletonObject.h>
#include <RenderProxy/LightSceneProxy.h>
#include <Renderer/RenderData.h>
#include <Renderer/RenderFilter.h>
#include <Renderer/RenderPass.h>
#include <Renderer/RenderRecordScheduler.h>
#include <Renderer/ViewRequest.h>

namespace PigeonEngine
{

	class EShaderProgram;
	class EShaderInstance;
	class RViewProxy;
	class RBaseSceneProxy;
	class RViewWorkList;
	struct RViewWorkBounds;
	class RLocalLightSceneProxy;
	class RSkyLightSceneProxy;
	class RViewShadowState;
	class IRCommandList;
	class FItemPass;
	class FWaterSurfacePass;
	class FDirectionalShadowMaskPass;
	class FLightingPass;
	class FForwardPass;
	class FSceneColorCopyPass;
	class FDisplayCopyPass;
	class FDepthLinearPass;
	class FFinalOutputPass;

	/*
	* Where a renderer's final image goes.
	*
	* The window output owns the device back buffer and the editor overlay. An offscreen
	* output owns a colour target the renderer builds at its output view's size and leaves
	* shader readable, which is the image an editor panel samples. Everything before the
	* final copy is the same for both, and that is what lets a preview run the whole
	* pipeline instead of a hand written subset of it.
	*/
	enum RRendererOutputType : UINT8
	{
		RENDERER_OUTPUT_WINDOW = 0,
		RENDERER_OUTPUT_OFFSCREEN
	};

	struct FRendererOutputDescription
	{
		RRendererOutputType	Type = RRendererOutputType::RENDERER_OUTPUT_WINDOW;
	};

	class RSceneRenderer : public EManagerBase
	{
	public:
		/*
		* Where a light's shadow views landed in one view's slot table.
		*
		* Keyed by the light proxy's identity because that is what the light list is built from,
		* and a range rather than a count because a directional light's cascades and a point
		* light's six faces are consecutive: the receiver reaches the others from the first slot.
		* FirstSlot zero means the frame allocated no shadow view for the light, which is the
		* "casts no shadow" address the slot table's sentinel occupies.
		*/
		struct FShadowLightAddress
		{
			UINT32	FirstSlot	= 0u;
			UINT32	ViewNum		= 0u;
		};
		using RShadowLightAddressMapType	= TMap<ObjectIdentityType, FShadowLightAddress>;
		using RViewShadowStateMapType		= TMap<ObjectIdentityType, RViewShadowState*>;
		// One address table per main view. A light's first slot is an index into that view's own
		// slot table, so two views can place the same light at different addresses: their atlases
		// allocate independently, and their local light candidates are ranked by their own screen
		// coverage. The table is what the light list is encoded from, per view.
		using RViewShadowAddressMapType		= TMap<ObjectIdentityType, RShadowLightAddressMapType>;
	public:
		/*
		* The cpu staging the two light lists are filled from, and the counts that go with them.
		*
		* The staging is frame wide: a light list is a fact about the scene, and what a view owns
		* is a cascade's projection - which is exactly why a light element carries a shadow map
		* index and no matrix. What the *encoding* depends on is the view, because that index
		* addresses the view's slot table, so the staging is filled once per frame and then encoded
		* into each view's own buffers.
		*/
		class RLightLists
		{
		public:
			// Reserves both staging arrays at their maximum capacity. Idempotent.
			void	ReserveStaging();
			// Encodes every staged element's shadow address from InShadowAddresses, writes the used
			// prefix into the view's light list buffers and uploads. An empty table encodes every
			// light as "casts no shadow", which is what a view whose shadow data is not usable
			// receives: the receiver then skips the shadow term without a per view shader flag.
			// The buffers are the view's own data entries; the renderer owns their contents.
			void	UploadForView(IRRHIDevice* InRenderDevice, RRHIStructuredBuffer& InOutDirectionalBuffer
				, RRHIStructuredBuffer& InOutLocalBuffer, const RShadowLightAddressMapType& InShadowAddresses);
		public:
			TArray<EDirectionalLightsGPU>	DirectionalLightStaging;
			TArray<ELocalLightsGPU>			LocalLightStaging;
			// The proxy identity of each staged element, in staging order. The gather fills them
			// beside the elements because UploadForView has to look up an address per element,
			// and the staging element itself carries no identity.
			TArray<ObjectIdentityType>		DirectionalLightIdentities;
			TArray<ObjectIdentityType>		LocalLightIdentities;
			UINT32							DirectionalLightCount = 0u;
			UINT32							LocalLightCount = 0u;
		};
	public:
		virtual void	Initialize() override;
		virtual void	ShutDown() override;
	#if ENGINE_EDITOR_ONLY
		void			SetManageDebugWireframe(BOOL32 InManageDebugWireframe) { bManageDebugWireframe = InManageDebugWireframe; }
		void			SetRenderDebugWireframe(BOOL32 InRenderDebugWireframe) { bRenderDebugWireframe = InRenderDebugWireframe; }
	#endif
	public:
		RScene*			GetRenderScene();
		void			InitNewFrame();
		void			Render();
		/*
		* Render thread: asks the frame to run a view. A request submitted before the frame's
		* view build is served by that frame; one submitted later, from a stage body, is served
		* by the next. The same key reuses the same view and its targets until it is released.
		*/
		void			SubmitViewRequest(const FViewRequest& InRequest);
		void			ReleaseViewRequest(UINT64 InKey);
		// The single live-device target rebuild entry: a window resize, a render scale change
		// and a swap chain format change all arrive here. Targets that survive keep their
		// descriptor slots through the descriptor pool; the device resource behind them is
		// replaced and the old one retires on the frame boundary.
		void			RebuildTargets(UINT32 InWidth, UINT32 InHeight);
		/*
		* Selects where the frame's final copy lands. The renderer owns an offscreen target:
		* it is built from the output view's viewport on the render thread and rebuilt when
		* that size changes. A window renderer never builds one.
		*/
		void			SetOutputDescription(const FRendererOutputDescription& InOutputDescription);
		PE_NODISCARD BOOL32	IsWindowOutput() const;
		/*
		* The last recorded offscreen image, or null while the renderer is a window renderer.
		* RenderThread only: the target is built and replaced there, and the editor layer knows
		* how to turn it into its own handle. A caller on another thread reads a cached handle.
		*/
		PE_NODISCARD IRRHITexture*	GetOutputColorTexture();
		/*
		* The device output sink for a view, or null when that view does not own it. A view data
		* provider asks this while the frame's data is built; the window back buffer and the
		* renderer's offscreen target are the two answers.
		*/
		PE_NODISCARD IRRHITexture*	ResolveDeviceOutputTarget(RViewProxy& InView);
		/*
		* Render thread: a new asset object was published for InShaderName, so everything derived
		* from the previous one is stale. Called from a command the load thread recorded right after
		* the swap, and it runs before the frame that will use the new object - which is what makes
		* this thread the one that drops what it owns: pipeline states, the engine pass states, the
		* parameter blocks that latched a layout, and the programs the modules below it cached.
		*
		* Dropping is all it does. Every one of those is rebuilt from the current asset by its next
		* use, so there is nothing to restore here.
		*/
		void			OnShaderAssetReplaced(const EName& InShaderName);
	public:
		// The pipeline states of the frame. A proxy asks for one instead of creating its
		// own: the cache is what pairs a program's reflection generated root signature with
		// the pipeline state, and a pipeline created outside it would carry the wrong roots.
		PE_NODISCARD RPipelineStateCache&	GetPipelineStateCache() { return PipelineStateCache; }
		// The view the frame is currently recording, read by a proxy that publishes a value
		// derived from it. Null outside a view's tail.
		PE_NODISCARD RViewProxy*			GetCurrentViewProxy() const { return CurrentViewProxy; }
		// The frame's publish registry. Passes and proxies ask it for the data they consume;
		// only the Prepare phase may resolve or upload through it.
		PE_NODISCARD FFrameRenderData&		GetFrameRenderData() { return FrameData; }
		PE_NODISCARD const FFrameRenderData&	GetFrameRenderData() const { return FrameData; }
	public:
		// Builds the GlobalParams mirrors from the first program that declares the block.
		BOOL32	EnsureGlobalParameterBlock(IRRHIDevice* InRenderDevice, const EShaderProgram& InProgram);
		// Refreshes the per frame values and pushes them into the gpu buffers. A no-op until
		// the block has a layout. The light counts are published here because they are what
		// addresses the two light lists, and the lists are a frame wide fact: every view binds
		// the same buffers and reads the same counts.
		void	UpdateGlobalParameters();
		// Binds the per frame block at the root the program's plan reports.
		void	BindGlobalParameters(IRCommandList* InCommandList, const EShaderProgram& InProgram) const;
		// Binds the blocks every draw shares - the per frame block and the current view's block -
		// at the roots the given program's plan reports. Callers run it after their own pipeline
		// state on purpose: switching a signature voids every root binding, so a pass that bound
		// its blocks before its state would lose them.
		void	BindEngineParameters(IRCommandList* InCommandList, const EShaderProgram& InProgram, const RViewProxy* InView = nullptr);
		/*
		* The binding sequence every full screen engine pass shares: state, shared blocks, the
		* pass's own blocks, the full screen geometry, the pass's resources and one draw.
		*
		* The state goes first because it carries the signature the program's reflection
		* generated, and switching a signature voids every root binding made before it.
		* InBindExtra is where a pass binds what only it has (the shadow mask size, the indirect
		* lighting pair); it runs after the shared blocks and before the geometry.
		*/
		void	DrawFullScreen(IRCommandList* InCommandList, const EShaderProgram& InProgram
			, IRRHIPipelineState* InPipelineState, const RViewProxy* InView
			, const TFunction<void(IRCommandList*, const EShaderProgram&)>& InBindExtra
			, const EShaderParameterSet& InParameters, const EName& InBindingScope);
		// The compute counterpart: resolves the program's state from the cache, binds the
		// shared blocks, the caller's extra block and its resources, then dispatches. FALSE
		// when the state or the bindings are missing, so the caller can report the skip.
		BOOL32	DispatchCompute(IRCommandList* InCommandList, const EShaderProgram& InProgram
			, const EShaderParameterSet& InParameters, UINT32 InDispatchX, UINT32 InDispatchY, UINT32 InDispatchZ
			, const EName& InBindingScope
			, const TFunction<void(IRCommandList*, const EShaderProgram&)>& InBindExtra
				= TFunction<void(IRCommandList*, const EShaderProgram&)>());
		// Adds the per view shading resources a forward material program declares - the two light
		// lists, the environment irradiance, the split sum pair and the water refraction copy - to
		// InOutOverrides. The caller binds them with the material's own set in one call, so the
		// program's single descriptor table carries the material resources, the water simulation
		// outputs and these together. The deferred lighting pass publishes the same values for its
		// own program; a forward pass that shades has its own binding plan slots and has to bind
		// them again. The water surface pass is the caller.
		void	AddWaterLightingParameters(EShaderParameterSet& InOutOverrides, RViewProxy* InView);
		// Binds the renderer's indirect lighting block for a forward program. Separate from the
		// resource set above because the block is a constant buffer, not a table entry.
		void	BindWaterIndirectLightingParameters(IRCommandList* InCommandList, const EShaderProgram& InProgram);
	protected:
		// Builds the pass instances for this frame: one per (item pass, view). The base, depth
		// and translucent passes share one implementation; what a view runs is its pass mask.
		void			BuildPassInstances(TArray<FPassViewInstance>& OutInstances);
		// Prepare: select each instance's items and publish the data they consume.
		void			PreparePassInstances(TArray<FPassViewInstance>& InOutInstances);
		// Prepare: the world level passes this frame runs. They are built after the view pass
		// sets so a frame read from a view pass can pull a producer in.
		void			BuildFramePassInstances(TArray<FFramePassInstance>& OutInstances);
#if !(ENGINE_SHIPPING_MODE)
		// One time pass table validation: every frame read declares a writer that sorts before
		// it. A key no pass declares is an authoring defect, not frame state.
		void			ValidateFrameDataGraph() const;
#endif	// !(ENGINE_SHIPPING_MODE)
		// Prepare: ensure the frame data table and run every frame pass's PrepareFrame.
		void			PrepareFramePasses(TArray<FFramePassInstance>& InOutInstances);
		// The pass objects that run on the world level path.
		void			CollectFramePassObjects(TArray<const FRenderPass*>& OutPasses) const;
		PE_NODISCARD FFramePassInstance*	FindFramePassInstance(const FRenderPass* InPass);
		// Prepare: turn the instances of one stage into record tasks.
		void			BuildStageTasks(const TArray<FPassViewInstance>& InInstances, ERenderPassStageType InStage
			, TArray<FRecordTask>& OutTasks) const;
		// Record: the stage sync list. It owns transitions, clears, the frame's GPU profiler
		// bracket on the first stage, and the engine's per frame GPU setup on the same list.
		void			RecordStageSync(ERenderPassStageType InStage, IRCommandList* InCommandList);
		// Record: the world passes registered at one stage, once per frame, on that stage's
		// command list before the stage's view work.
		void			RecordWorldPassesAtStage(IRCommandList* InCommandList, const ERenderPassStageType InStage);
		// Record: the per view shading tail that runs after every item pass, in pass order:
		// sky, shadow mask, lighting, forward, the scene colour copy and the translucent pass.
		// A renderer that owns only an offscreen view (the asset preview) records this and its
		// own display copy, instead of the window passes below.
		void			RecordViewTailPasses(IRCommandList* InCommandList);
		// Record: the window's engine driven tail - the per view shading above, then the final
		// output blit into the back buffer and the editor overlay.
		void			RecordTailPasses(IRCommandList* InCommandList);
		// The image a capture view hands to its consumer, by the role priority the editor
		// displays: display colour, scene colour, colour copy, depth. Null when the view
		// produced none.
		PE_NODISCARD IRRHITexture*	ResolveCaptureOutputTexture(RViewProxy& InView);
		void			InitViews();
		/*
		* The parent view's shadow pass, in the scheduler model: it enumerates the child shadow
		* views, states each one's depth instance and hands them to the SHADOW stage. The
		* scheduler records the items in parallel; each child draws into its parent atlas tile,
		* which it exposes as its own external depth data.
		*/
		void			BuildShadowInstances(RViewProxy& InParentView, TArray<FPassViewInstance>& OutInstances);
		// Every view the frame renders: the scene's component driven views and the ones a
		// request asked for. The renderer owns the latter, so they are not part of the scene's
		// view list.
		void			CollectRenderViews(TArray<RViewProxy*>& OutViews) const;
		// Collects this frame's view requests: the pending ones submitted from a stage body,
		// then the ones the pass objects declare, and applies them to the view list.
		void			CollectViewRequests();
		void			ApplyViewRequests(const TArray<FViewRequest>& InRequests);
		void			ReleaseViewRequests();
		// The pipeline state a full screen pass runs with: its row's fixed function state and
		// the program that row names. The cache creates one per desc, so two rows that describe
		// the same state share it, and a shader reload is covered by the cache's invalidation.
		PE_NODISCARD IRRHIPipelineState*	ResolveEnginePassPipelineState(const FRenderPass& InPass, const EShaderProgram& InProgram);
		// The offscreen colour target, built to the output view's viewport. Null while the
		// renderer is a window renderer or while the output view has no size yet.
		PE_NODISCARD IRRHITexture*	ResolveOffscreenOutputTarget();
#if ENGINE_EDITOR_ONLY
		void			ImGuiPass();
#endif
	protected:
		/*
		* The engine driven tail passes. Each is called from exactly one pass object's Dispatch,
		* which owns the decision to run it; the body sits here because it binds state this
		* renderer owns (programs, pipeline states, blocks, the shadow and IBL resources). What
		* differs between them is their targets, their bindings and whether they draw one full
		* screen triangle or a range of items.
		*/
		void			RecordDirectionalShadowMaskPass(FPassViewContext& InContext);
		void			RecordLightingPass(FPassViewContext& InContext);
		void			RecordForwardPass(FPassViewContext& InContext);
		void			RecordSceneColorCopyPass(FPassViewContext& InContext);
		void			RecordDisplayCopyPass(FPassViewContext& InContext);
		void			RecordDepthLinearPass(FPassViewContext& InContext);
		void			RecordFinalOutputPass(FPassViewContext& InContext);
		// The body the display copy and the final output share: one full screen triangle that
		// reads the view's scene colour and writes the display referred result into InTarget.
		void			RecordDisplayCopy(FPassViewContext& InContext, const FRenderPass& InPass, IRRHITexture* InTarget, const CHAR* InPassName);
		/*
		* Whether this view has a directional shadow mask the lighting pass may trust. It is what
		* the shadow mask pass gates on and what decides whether the view's light list carries
		* shadow addresses at all, so a view that cannot produce a mask is shaded unshadowed instead
		* of reading a target that was never written.
		*/
		PE_NODISCARD BOOL32	IsDirectionalShadowMaskAvailable(const ObjectIdentityType InViewIdentity);
		/*
		* Encodes the frame's light staging into every main view's own buffers and uploads them.
		* Called once per frame after the gather, before the frame records: a slot index is an index
		* into one view's slot table, so each view needs its own bytes, and the device executes
		* uploads before the frame's command list - which is why the per view split is buffers and
		* not a rewrite between views.
		*/
		void			UploadLightListsForViews();
	protected:
		// Puts a texture into a state a pixel shader may sample, unless it already is in one.
		// A resource a previous pass wrote as a render target has to be transitioned before a
		// later pass binds its view, or the two permissions would be asked for at once.
		void			TransitionToShaderReadable(IRRHITexture* InTexture);
		// Depth buffer counterpart: sampling a depth buffer is a shader read on top of the
		// depth read permission, which is what the combined state says.
		void			TransitionDepthToShaderReadable(IRRHITexture* InTexture);
	protected:
		// Gathers the frame's lights, fills the two gpu lists and publishes their counts. Frame
		// level and not per view: the lists are shared, and a count is only meaningful together
		// with the list it addresses, so both are produced by this one call.
		void			InitLights();
		/*
		* Builds one view's shadow views for this frame.
		*
		* The order is the whole design in one place: rank the local lights that are visible in the
		* main camera, ask every surviving light for the views it needs, hand those requests to the
		* atlas, build a view per request and cull the casters against it, then write the slot table
		* the shading side indexes. Nothing here knows a light type - the requests do, through the
		* kind they carry.
		*/
		void			InitShadowViews(RViewProxy* InViewProxy);		/*
		* The local lights that may keep a shadow this frame, ranked by how much of the view they
		* cover. A light that is outside the main camera, casts no shadow, or is of a type without a
		* shadow projection is not a candidate at all, and no tile or slot is spent on it. The two
		* output arrays are split by type because their caps are independent, and each is ordered by
		* coverage descending with the identity ascending as the tie break, so an unchanged scene
		* ranks the same way every frame.
		*/
		void			SelectLocalShadowCandidates(const RViewProxy& InView
			, TArray<RLocalLightSceneProxy*>& OutSpotCandidates, TArray<RLocalLightSceneProxy*>& OutPointCandidates) const;
		// The shadow state of a view, created on first use. Ownership stays with the renderer.
		RViewShadowState*	EnsureViewShadowState(const ObjectIdentityType InViewIdentity);
		// Releases the states of views the scene no longer has. A view that merely stopped being the
		// main one keeps its atlas: the atlas is sized by options, not by the view's resolution, so
		// recreating it for the next frame that shades that view would cost a full resource rebuild.
		void			PruneViewShadowStates();
		// Releases every atlas and slot buffer. Called on shutdown, before the device goes.
		void			ReleaseViewShadowStates();
		// Rebuilds one view's data table from the data its passes read or write, and creates
		// whatever is missing. Idempotent: the per frame path calls it once per view.
		void			EnsureViewData(RViewProxy& InView);
		// The same for a size the view has not published yet, which is what a resize needs: the
		// viewport still holds the old size while the swap chain already has the new one.
		void			EnsureViewData(RViewProxy& InView, const Vector2Int& InViewSize);
		// The same for an already resolved pass set.
		void			EnsureViewDataForPasses(RViewProxy& InView, const TArray<const FRenderPass*>& InPasses
			, const Vector2Int& InViewSize);
		/*
		* The passes this view runs, in execution order, after the dependency closure: a read
		* that no enabled pass writes is produced by the dependency pass that declares the
		* write, and that producer joins the set. The order is (stage, order), which is also
		* the tail order the passes are recorded in.
		*/
		void			BuildViewPassSet(const RViewProxy& InView, TArray<const FRenderPass*>& OutPasses) const;
		// Every pass object the renderer owns. The per view set and the resolver both read
		// this one list.
		void			CollectPassObjects(TArray<const FRenderPass*>& OutPasses) const;
		// The dependency pass that produces InDataKey, or null when the key has no producer.
		PE_NODISCARD const FRenderPass*	FindDependencyProducer(UINT32 InDataKey) const;
		// The instance prepared for this (pass, view) pair, or null when the pass records no
		// items.
		PE_NODISCARD FPassViewInstance*	FindPassInstance(const FRenderPass* InPass, const RViewProxy* InView);
		// Builds one item pass instance. Targets come from the pass's declared writes and its
		// depth state, not from a table keyed by pass type. The stage is the caller's: the same
		// depth pass runs in SHADOW for a shadow view and in BASE for a camera or capture view.
		PE_NODISCARD BOOL32	BuildItemPassInstance(const FRenderPass& InPass, RViewProxy& InView
			, FRenderDataTable& InViewData, FPassViewInstance& OutInstance, ERenderPassStageType InStage);
		// Releases every view's data before the device goes away.
		void			ReleaseViewSceneData();
		// The proxy of one view, by identity. A view is reached through its identity rather than
		// an index into the list, because that list belongs to the scene and is not promised to
		// keep its order between frames.
		RViewProxy*		FindViewProxy(const ObjectIdentityType InViewIdentity) noexcept;
	protected:
		// Fills the gpu lists from the scene's light proxies and returns nothing: the counts it
		// produces are the ones the frame publishes. Kept separate from InitLights so the
		// gather and the publish can be read apart.
		void			GatherDirectionalLights();
		void			GatherLocalLights();
	protected:
		// Projects the sky's environment cube into the SH buffer, with a compute dispatch. Runs in
		// the frame the cube is first seen and in any frame it changes - and only then, because
		// what the coefficients hold is the environment's shape and not its brightness, so a
		// change to the sky's luminance or tint does not come through here.
		//
		// Recorded before the base pass, which is where the lighting pass that reads the
		// coefficients runs, so a bake lands in the same frame it is asked for.
		void			RenderEnvironmentSH();
		// The sky light the frame's environment comes from. One environment per frame: the
		// coefficients are baked once and every view shades against them, so a second sky light
		// would have nowhere to put its own. Null while the scene has no sky with a usable cube.
		RSkyLightSceneProxy*	FindPrimarySkyLight() noexcept;
		// Refreshes the environment's brightness and tint and binds them where the pass that shades
		// reads them, at the root that program's plan reports. Run after the pass's pipeline state,
		// for the same reason every other block is: switching a signature voids root bindings.
		//
		// These two values are why the bake does not rerun when the sky's brightness changes - the
		// coefficients hold the environment's shape and the scale is applied here - and they are the
		// same pair the sky pass multiplies its cube by.
		void			BindIndirectLightingParameters(IRCommandList* InCommandList, const EShaderProgram& InProgram);
		// Specular IBL: the prefiltered environment cube and the DFG lookup table.
		//
		// The prefilter runs once per (cube, resolution exponent) pair, after the SH bake and
		// before the lighting pass that samples its output. The LUT is independent of the
		// environment and is generated once.
		void			RenderEnvironmentPrefilter();
		// Creates or recreates the prefiltered cube and its per-mip UAV views when the exponent
		// changed. The texture is returned to the caller through the members; FALSE means the
		// device refused a resource and the pass must be skipped.
		BOOL32			EnsurePrefilteredEnvironmentResources(IRRHIDevice* InRenderDevice, const UINT32 InResolutionExponent);
		void			RenderEnvironmentBRDFLUT();
		BOOL32			EnsureBRDFLUTResources(IRRHIDevice* InRenderDevice);
		// Releases the prefiltered cube, the LUT, and every subresource view they own. Called on
		// shutdown and whenever the prefiltered cube is recreated.
		void			ReleaseSpecularIBLResources();
	protected:
		/*
		* Fills one view's visible work list.
		*
		* This is the only place that walks the scene's primitives for a view: the cull decides
		* visibility against the view's own frustum, and every pass that draws the view reads the
		* list that comes out. A shadow view adds the caster filter, because a primitive that does
		* not cast is not part of that view's work at all.
		*
		* A primitive whose bound cannot be computed is kept: a missing bound is not evidence of
		* invisibility, and a caster dropped on a guess is a shadow that silently disappears.
		*
		* OutBounds is optional. When it is given it accumulates the world space union of the
		* primitives the cull kept, clipped to the frustum's own world AABB so a large caster
		* contributes only the part that can matter here. A kept primitive without a bound marks
		* the union incomplete, because a fit built from it could clip that primitive.
		*/
		void			CollectViewWorkList(const RViewProxy& InView, RViewWorkList& OutWorkList
			, RViewWorkBounds* OutBounds = nullptr);
		// One work item's collection decision: the filter, the frustum test and the bounds
		// union. Both the scene's primitives and the sky go through this one function.
		// InPrimitiveIndex is the item's position in Scene::GetPrimitives(), or a negative value
		// for a work item outside that array (the sky). The cached bound and the cached filter
		// bit are only read for an array primitive; the other path evaluates both directly.
		void			CollectWorkItem(const RViewProxy& InView, RBaseSceneProxy* InWorkItem
			, const INT32 InPrimitiveIndex, const FViewFilterMask InViewFilterBit
			, RViewWorkList& OutList, RViewWorkBounds* OutBounds
			, const Vector3& InFrustumWorldMin, const Vector3& InFrustumWorldMax) const;
		// World bounds are view independent, so every primitive is asked once per frame and the
		// views - shadow cascades included - read the cached box instead. The array is indexed
		// like Scene::GetPrimitives(), so a view's cull pays an array read rather than a map
		// lookup per primitive.
		struct FWorldBoundCacheEntry
		{
			Vector3	Min;
			Vector3	Max;
			BOOL32	bHasBound	= FALSE;
		};
		void			RefreshWorldBoundCache();
		// The mask width is also the frame's signature limit; FViewFilterMask states the width.
		PE_CONSTEXPR_STATIC const UINT32 COLLECT_FILTER_SIGNATURE_NUM_MAX = static_cast<UINT32>(sizeof(FViewFilterMask) * 8u);
		/*
		* One bit per registered view signature, indexed like the primitive array. A view's
		* collection is a bit test; the frustum test stays per view. Signatures are discovered
		* from the views as they collect, so nothing here names a view kind.
		*/
		PE_NODISCARD FViewFilterMask	RegisterCollectFilterBit(const RViewProxy& InView);
		void			RefreshCollectFilterCache();
		/*
		* Computes the world space union of every primitive this frame can draw as a caster, and
		* whether that union covers all of them. A directional cascade's conservative box uses it
		* for the near side of its depth range: the camera slice bounds the receivers, and an
		* occluder between the light and a receiver shadows it from anywhere in front of it.
		*
		* Run once per frame, after the scene commands have been applied and before the shadow
		* views are built.
		*/
		void			CollectSceneCasterBounds();
	protected:
		// Debug only: compares the C++ element stride of each light list against the field list
		// the shader reflected, which is the only thing that can catch a layout that drifted
		// between Assets/ShaderSources/Components/C_Lighting.json and LightSceneProxy.h. A
		// mismatch is a silent wrong shading result rather than a failure, which is why the
		// check exists at all.
		void			ValidateLightBufferLayout();
	protected:
		void			InitRendererSettings();
		BOOL32			IsNeedStencil() const;
	public:
		// The renderer wide sampler table, in the register order the shaders declare it:
		// s0..s3 are the system layer's samplers (Components/C_EngineSystem.json) and s4..s6 the
		// generated material sampler group (SamplerMaterial2D / Cube / 3D, stated by
		// EShaderJobBuilder::BuildGeneratedComponents). Every program compiles against this one
		// table, so an entry's position here *is* its register, and a sampler a shader declares
		// by one of these names samples through exactly this state.
		enum RSamplerType : UINT8
		{
			SAMPLER_TYPE_LINEAR_WRAP	= 0,	// s0, SamplerLinearWrap
			SAMPLER_TYPE_LINEAR_CLAMP,			// s1, SamplerLinearClamp
			SAMPLER_TYPE_POINT_CLAMP,			// s2, SamplerPointClamp
			SAMPLER_TYPE_SHADOW,				// s3, SamplerShadow
			SAMPLER_TYPE_MATERIAL_2D,			// s4, SamplerMaterial2D
			SAMPLER_TYPE_MATERIAL_CUBE,			// s5, SamplerMaterialCube
			SAMPLER_TYPE_MATERIAL_3D,			// s6, SamplerMaterial3D
			SAMPLER_TYPE_COUNT
		};
	protected:
		RScene*						Scene;
		RFullScreenTriangle			FullScreenTriangle;
#if ENGINE_EDITOR_ONLY
		RDebugWireframePrimitiveManager* DebugWireframePrimitiveManager;
		BOOL32					bManageDebugWireframe = TRUE;
		BOOL32					bRenderDebugWireframe = TRUE;
#endif
	protected:
		RRHISamplerHandle			Samplers[RSamplerType::SAMPLER_TYPE_COUNT];
		// Active command list for the frame currently being recorded. It is the recorder 0 list
		// the engine driven tail runs on; item passes receive their list through
		// FPassViewContext and never read this member.
		IRCommandList*				CurrentCommandList;
		// The frame's data registry and the recorder scheduler. Both are owned by the renderer
		// and live for its lifetime.
		FFrameRenderData			FrameData;
		FRenderRecordScheduler		RecordScheduler;
		FPassStatePlan				PassStatePlan;
		TUniquePtr<FItemPass>		BasePassObject;
		TUniquePtr<FItemPass>		DepthPassObject;
		TUniquePtr<FWaterSurfacePass>	WaterSurfacePassObject;
		TUniquePtr<FItemPass>		SkyPassObject;
		TUniquePtr<FDirectionalShadowMaskPass>	ShadowMaskPassObject;
		TUniquePtr<FLightingPass>	LightingPassObject;
		TUniquePtr<FForwardPass>	ForwardPassObject;
		TUniquePtr<FSceneColorCopyPass>	SceneColorCopyPassObject;
		TUniquePtr<FDisplayCopyPass>	DisplayCopyPassObject;
		TUniquePtr<FDepthLinearPass>	DepthLinearPassObject;
		TUniquePtr<FFinalOutputPass>	FinalOutputPassObject;
		// This frame's prepared pass instances. The stage scheduler consumes the shadow and base
		// entries; the water surface pass is recorded on the tail list and reads its own entry
		// from here after Prepare has resolved its items.
		TArray<FPassViewInstance>	FramePassInstances;
		// The world level passes prepared for this frame, in (stage, order). The tail records
		// them at their stage, once, instead of once per view.
		TArray<FFramePassInstance>	WorldPassInstances;
		// Views a Pass or a render thread system asked for, by request key. The renderer owns
		// the proxies; a request that stays idle keeps its targets and records nothing.
		TMap<UINT64, RViewProxy*>	RequestedViews;
		TArray<FViewRequest>		PendingViewRequests;
		// The frame stamp the view data tables use. The view build runs before the device frame
		// begins, so the device's frame index cannot serve as one.
		UINT64						BuildFrameIndex = 0ull;
		// Pipeline states of the frame, created on demand from a program and its layout.
		RPipelineStateCache			PipelineStateCache;
		// The GlobalParams block, published once per frame and read by every pass. Named at
		// construction: the name is the block's identity, so there is no unnamed state for a
		// later edit to leave it in (an unnamed block never initializes, uploads or binds).
		RShaderParameterBlock		GlobalParameterBlock{ EName(SHADER_BLOCK_GLOBAL_PARAMS) };
		// The view the frame is recording, set by BasePass for the duration of a view.
		RViewProxy*					CurrentViewProxy;
		// The engine shader programs the fixed-function passes run with. One program
		// carries both stages, so the full screen blit and the deferred lighting pass
		// share M_EngineFullScreenTriangle's vertex shader.
		//
		// The instances are kept next to the programs on purpose: an instance is the stable handle
		// across a shader reload (the process wide cache re-points it), so re-reading its program is
		// how a replaced shader reaches these, and reading is all the refresh may do - it runs on
		// the render thread, where a resolution that missed the cache would load.
		const EShaderInstance*		FullScreenProgramInstance = nullptr;
		const EShaderInstance*		SceneColorCopyProgramInstance = nullptr;
		const EShaderInstance*		DepthLinearProgramInstance = nullptr;
		const EShaderInstance*		SceneLightingProgramInstance = nullptr;
		const EShaderInstance*		ShadowMaskProgramInstance = nullptr;
		const EShaderInstance*		EnvironmentSHProgramInstance = nullptr;
		const EShaderProgram*		FullScreenProgram;
		const EShaderProgram*		SceneColorCopyProgram;
		const EShaderProgram*		DepthLinearProgram;
		const EShaderProgram*		SceneLightingProgram;
		const EShaderProgram*		ShadowMaskProgram;
	protected:
		ObjectIdentityType			FinalOutputView;
		BOOL32						NeedStencil;
		// Where this renderer's final copy goes. The window renderer takes the back buffer;
		// an offscreen renderer takes the target built from the output view.
		FRendererOutputDescription	OutputDescription;
		// The display-referred copy an offscreen renderer hands to its owner, and the size it
		// was built for. Owned here because it is rebuilt on the render thread when the view
		// resizes, and released with the renderer.
		RRHIRenderTexture2D			OffscreenOutput;
		Vector2Int					OffscreenOutputSize = Vector2Int::Zero();
		// Per main view shadow state: the depth atlas, the slot table, and the shadow views that
		// feed them. Keyed by view identity because a cascade belongs to the view it was derived
		// from; a view that is not the main one has no entry.
		RViewShadowStateMapType		ViewShadowStates;
		// Where this frame's lights landed in each view's slot table, filled by InitShadowViews
		// and read when that view's light list is encoded. One table per view because a slot index
		// only means something against the slot table it came from: a rear view mirror view has its
		// own atlas, its own candidates and therefore its own addresses for the same lights.
		RViewShadowAddressMapType	ViewShadowAddresses;
		// TRUE once the budget's first drop has been reported. A frame that has to drop shadow
		// views would otherwise log every frame, which is noise rather than a report.
		BOOL32						bShadowDropReported = FALSE;
		// TRUE once the final output owner count was reported. The frame that builds no view at
		// all must not report it every frame, and a scene that fixes the count later is not a
		// second report.
		BOOL32						bFinalOutputOwnerReported = FALSE;
		// TRUE once a capture view was reported for naming the device output or for exceeding
		// the frame's capture budget. Both are authoring mistakes, so one line is enough.
		BOOL32						bCaptureViewOutputReported = FALSE;
		BOOL32						bCaptureViewCapReported = FALSE;
		// The frame's light staging. Global by design: a light is not a property of a view. What a
		// view owns is the encoding - the shadow addresses - and that lives in its own view data.
		RLightLists					LightLists;
		// This frame's caster union, computed before the shadow views are built. A directional
		// cascade uses it to reach every occluder between the light and its slice; completeness
		// says whether every caster could state a bound, which is what a projection fit may rely
		// on. Authored as a member rather than recomputed per cascade because it is a fact about
		// the frame, not about one light.
		EBoundAABB					SceneCasterBounds;
		BOOL32						bSceneCasterBoundsComplete = TRUE;
		// Rebuilt once per frame in InitViews, before the caster union and every view cull.
		// Indexed like Scene::GetPrimitives().
		TArray<FWorldBoundCacheEntry>	WorldBoundCache;
		// One entry per distinct (kind, category mask, filter flags) triple this frame collects.
		// PrimitiveCollectFilterMasks is indexed like Scene::GetPrimitives(); bit i is set when
		// that primitive passes signature i. A view beyond the mask width evaluates the filter
		// per item instead, which keeps an unexpected view kind correct rather than fast.
		TArray<FViewFilterSignature>	CollectFilterSignatures;
		TArray<FViewFilterMask>			PrimitiveCollectFilterMasks;
		// TRUE when a signature was registered after the masks were built. The next collection
		// rebuilds them, so the cache learns signatures from the views that actually collect.
		BOOL32							bCollectFilterCacheDirty = FALSE;
	protected:
		// The environment's diffuse representation: nine SH radiance coefficients the bake writes
		// with a compute dispatch and the lighting pass reads as irradiance. One buffer for the
		// frame, like the light lists, and for the same reason - the environment is one field that
		// every view is inside of.
		RRHIStructuredBuffer		EnvironmentSHBuffer;
		const EShaderProgram*	EnvironmentSHProgram;
		// The cube the buffer currently holds coefficients of, compared by texture identity. That
		// one comparison is what makes "the sky light was recreated", "the asset was swapped" and
		// "nothing moved" a single test, and it is what keeps the dispatch off the frame path in
		// the frames where nothing did.
		const IRRHITexture*		EnvironmentSHBakedSource;
		// The environment's brightness and tint, for the pass that shades. A block of the
		// renderer's own rather than the sky's: the sky publishes its pair for its own draw, and
		// this one travels with the coefficients the renderer bakes and binds.
		RShaderParameterBlock	IndirectLightingParameterBlock{ EName(SHADER_BLOCK_INDIRECT_LIGHTING_PARAMS) };
		// The directional shadow mask's block: the reciprocal of the mask's pixel size, and
		// nothing else. Every other value the resolver needs is per cascade and arrives in the
		// slot table, which is why this block stays this small - a second copy here would be a
		// second source of truth for a value the slot already carries.
		RShaderParameterBlock	ShadowMaskParameterBlock{ EName(SHADER_BLOCK_SHADOW_MASK_PARAMS) };
		// Whether the pair above has been reported once. It answers "what is the indirect term
		// multiplied by" for a session where the environment looks black, which is otherwise the
		// hardest kind of question to answer from a picture.
		BOOL32					bIndirectLightingParamsReported;
	protected:
		// ---- Specular IBL ----
		// The prefiltered environment: a cube resource whose levels carry the GGX filtered
		// environment shape (mean one). The resource is created with six array slices and the
		// cube misc flag, so the read side is a TextureCube SRV on both back ends - the lighting
		// pass samples it by reflection direction and lets the hardware select the face. Only the
		// write side is an array: no D3D version has a cube UAV, so the bake fills one mip at a
		// time through a six slice 2D array UAV view.
		RRHITexture2D			PrefilteredEnvironmentCube;
		TArray<IRRHITextureUAVView*>	PrefilteredEnvironmentUAVViews;
		UINT32					PrefilteredEnvironmentMipCount;
		UINT32					PrefilteredEnvironmentResolutionExponent;
		// What the current chain was built from. Comparing these is what keeps the bake off the
		// frame path: a different cube, a different mean, or a different exponent rebuilds it.
		const IRRHITexture*		EnvironmentPrefilterBakedSource;
		FLOAT					EnvironmentPrefilterBakedMean;
		// The DFG table: one 2D texture, independent of the environment, generated once.
		RRHITexture2D			EnvironmentBRDFLUT;
		IRRHITextureUAVView*	EnvironmentBRDFLUTUAVView;
		BOOL32					bEnvironmentBRDFLUTBaked;
		const EShaderProgram*	EnvironmentPrefilterProgram;
		const EShaderProgram*	EnvironmentBRDFProgram;
		const EShaderInstance*	EnvironmentPrefilterProgramInstance;
		const EShaderInstance*	EnvironmentBRDFProgramInstance;
		RShaderParameterBlock	EnvironmentPrefilterParameterBlock{ EName(PE_TEXT("PrefilterParams")) };
		RShaderParameterBlock	EnvironmentBRDFParameterBlock{ EName(PE_TEXT("BRDFLUTParams")) };
	public:
		RSceneRenderer();
		virtual ~RSceneRenderer();
	public:
		RSceneRenderer(const RSceneRenderer&) = delete;
		RSceneRenderer& operator=(const RSceneRenderer&) = delete;

		friend class FItemPass;
		friend class FWaterSurfacePass;
		friend class FDirectionalShadowMaskPass;
		friend class FLightingPass;
		friend class FForwardPass;
		friend class FSceneColorCopyPass;
		friend class FDisplayCopyPass;
		friend class FDepthLinearPass;
		friend class FFinalOutputPass;

	};

	/*
	* The item pass: one implementation of FRenderPass over a view's work list.
	*
	* It runs a material's own program per item, so the deferred GBuffer pass, the depth pass
	* and the translucent surface pass are the same implementation with different pass rows.
	* What a subclass may change is the order its collected items are drawn in; everything else
	* - binding the view's targets and replaying the prepared items - is shared.
	*/
	class FItemPass : public FRenderPass
	{
	public:
		explicit FItemPass(const FRenderPassDesc& InPassDesc);
	public:
		virtual void	CollectItems(const FPassViewContext& InContext, const RViewWorkList& InViewList, TArray<FPassItem>& OutItems) const override;
		virtual BOOL32	IsItemParallel() const override;
		virtual void	Dispatch(FPassViewContext& InContext) const override;
	protected:
		virtual void	SortItems(const FPassViewContext& InContext, TArray<FPassItem>& InOutItems) const;
	};

	/*
	* The translucent water surface pass. Same items as the base pass, but alpha blending is
	* not commutative, so the collected items go back to front before they are recorded.
	*/
	class FWaterSurfacePass final : public FItemPass
	{
	public:
		FWaterSurfacePass();
	public:
		// The water items are gated by the body's own simulation state. A disabled body keeps
		// the state it last produced, so its surface stays visible and frozen.
		virtual void	CollectItems(const FPassViewContext& InContext, const RViewWorkList& InViewList
			, TArray<FPassItem>& OutItems) const override;
		virtual BOOL32	IsItemParallel() const override { return FALSE; }
		virtual void	Dispatch(FPassViewContext& InContext) const override;
	protected:
		virtual void	SortItems(const FPassViewContext& InContext, TArray<FPassItem>& InOutItems) const override;
	};

	/*
	* The engine driven tail passes. Each one owns its execution; the renderer only states the
	* view and the command list, and what they differ in is their targets and their bindings.
	* The sky is not here: it is an ordinary item pass that draws the sky proxy the view
	* collected, like a base pass draws a mesh.
	*/

	// The directional shadow resolver: cascade shadows into the view's mask target.
	class FDirectionalShadowMaskPass final : public FRenderPass
	{
	public:
		explicit FDirectionalShadowMaskPass(RSceneRenderer* InRenderer);
	public:
		virtual void	Dispatch(FPassViewContext& InContext) const override;
	private:
		RSceneRenderer*	Renderer;
	};

	// Deferred lighting: one additive full screen pass over the view's GBuffer.
	class FLightingPass final : public FRenderPass
	{
	public:
		explicit FLightingPass(RSceneRenderer* InRenderer);
	public:
		virtual void	Dispatch(FPassViewContext& InContext) const override;
	private:
		RSceneRenderer*	Renderer;
	};

	// Forward geometry and the editor's debug primitives.
	class FForwardPass final : public FRenderPass
	{
	public:
		explicit FForwardPass(RSceneRenderer* InRenderer);
	public:
		virtual void	Dispatch(FPassViewContext& InContext) const override;
	private:
		RSceneRenderer*	Renderer;
	};

	// The linear scene colour copy a translucent pass reads.
	class FSceneColorCopyPass final : public FRenderPass
	{
	public:
		explicit FSceneColorCopyPass(RSceneRenderer* InRenderer);
	public:
		virtual void	Dispatch(FPassViewContext& InContext) const override;
	private:
		RSceneRenderer*	Renderer;
	};

	// The display referred copy a capture view hands to its consumer: the same transform the
	// final output applies, written into the view's own target instead of the device's.
	class FDisplayCopyPass final : public FRenderPass
	{
	public:
		explicit FDisplayCopyPass(RSceneRenderer* InRenderer);
	public:
		virtual void	Dispatch(FPassViewContext& InContext) const override;
	private:
		RSceneRenderer*	Renderer;
	};

	// The linear view depth a capture view hands to its consumer. It reads the view's depth and
	// writes the distance along the view axis, which is what a thickness or a ground height is.
	class FDepthLinearPass final : public FRenderPass
	{
	public:
		explicit FDepthLinearPass(RSceneRenderer* InRenderer);
	public:
		virtual void	Dispatch(FPassViewContext& InContext) const override;
	private:
		RSceneRenderer*	Renderer;
	};

	// The device output copy: the frame's last pass, and the only one that writes outside a view.
	class FFinalOutputPass final : public FRenderPass
	{
	public:
		explicit FFinalOutputPass(RSceneRenderer* InRenderer);
	public:
		virtual void	Dispatch(FPassViewContext& InContext) const override;
	private:
		RSceneRenderer*	Renderer;
	};

};
