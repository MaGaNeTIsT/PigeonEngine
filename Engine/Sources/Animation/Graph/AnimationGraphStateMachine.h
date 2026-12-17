#pragma once

#include <Animation/Graph/AnimationGraph.h>
#include <Animation/Graph/AnimationGraphRuntime.h>
#include <Animation/Graph/AnimationStateMachine.h>

namespace PigeonEngine
{

	class EAnimGraphAsset;
	class ESkeleton;
	class ESkeletonAnimation;
	class ESkeletonBinding;

	/*
	* State machine node.
	*
	* Clip-only machines stay a controller: it owns the per-character
	* EAnimStateMachineInstance and drives the base sequence via IAnimStateMachinePlayback,
	* which keeps the existing crossfade/notify/root-motion path untouched.
	*
	* When any state references an AnimGraph or its own animation asset the node also owns the pose. It keeps one runtime
	* per state, advances only the active state (plus the outgoing state during a crossfade),
	* samples both into poses and blends them. EAnimInstance then feeds the node's pose into
	* the fixed graph as the base pose instead of the base ClipPlayer. A graph state can fall
	* back to its Clip when the graph is missing or does not compile.
	*/
	class FAnimNode_StateMachine final : public FAnimNode, private IAnimStateMachinePlayback
	{
	public:
		void SetPlayback(IAnimStateMachinePlayback* InPlayback);
		/*
		* The pose path needs the same skeleton/binding/animation the other nodes use. Call it
		* after BindAnimation; a changed context discards the per-state players and graph
		* runtimes, and the current state restarts on the next Update.
		*/
		void SetContext(const ESkeleton* InSkeleton, const ESkeletonBinding* InBinding
			, const ESkeletonAnimation* InAnimation, const FBoneContainer* InBoneContainer);
		// Graph-node configuration: forces per-state pose sources and forwards the graph
		// parameter map/owner/external context before SetMachine builds the states.
		BOOL32 ConfigureGraphNode(const EAnimStateMachine* InMachine, const ESkeleton* InSkeleton
			, const ESkeletonBinding* InBinding, const ESkeletonAnimation* InAnimation
			, FAnimParameterBlock& InParameters, const FBoneContainer* InBoneContainer
			, const TMap<EString, EString>* InParameterNameMap = nullptr
			, const EAnimGraph* InOwnerGraph = nullptr
			, const FAnimGraphExternalContext* InExternalContext = nullptr);
		virtual void SetBoneLODDepth(INT32 InDepth) override;
		virtual void SetBoneContainer(const FBoneContainer* InBoneContainer) override;
		// Forces clip states into per-state players so the node can be embedded in a graph.
		void SetForcePerStateSources(BOOL32 bInForce);
		// Lets an owner inject a graph without going through the asset manager (tests, preview).
		void SetGraphOverride(const EString& InName, const EAnimGraph* InGraph);
		// Root AnimGraph asset owning inline SubGraphs for graph-state names.
		void SetOwnerGraph(const EAnimGraph* InGraph);
		void SetExternalContext(const FAnimGraphExternalContext* InContext);

		BOOL32 SetMachine(const EAnimStateMachine* InMachine, FAnimParameterBlock& InOutParameters
			, BOOL32 bInInitializeParameters = TRUE
			, const TMap<EString, EString>* InParameterNameMap = nullptr);
		PE_NODISCARD BOOL32 UsesSlotNode() const override;
		PE_NODISCARD BOOL32 UsesIKNode() const override;
		void Clear();
		BOOL32 Update(FLOAT InDeltaSeconds);
		virtual void Update(const FAnimUpdateContext& InContext) override;
		// Re-enters the current state after a compatible animation-asset rebind.
		BOOL32 RestartCurrentState();

		PE_NODISCARD EAnimStateMachineInstance* GetInstance() const;
		virtual EAnimStateMachineInstance* GetStateMachineInstance() const override;
		PE_NODISCARD BOOL32 HasMachine() const;
		// TRUE when a state references an AnimGraph; the node then owns the base pose.
		PE_NODISCARD BOOL32 UsesPerStateSources() const;

		virtual void Pause() override;
		virtual void Resume() override;
		virtual void Stop() override;
		virtual void SetPlayRate(FLOAT InPlayRate) override;
		virtual void SetPositionSeconds(FLOAT InPositionSeconds) override;
		void SetLoopMode(EAnimationLoopMode InLoopMode);
		PE_NODISCARD FLOAT GetPositionSeconds() const;
		virtual BOOL32 IsPlaying() const override;
		PE_NODISCARD const ESkeletonAnimationClip* GetCurrentClip() const;
		virtual const ESkeletonAnimationClip* GetRootMotionClip() const override
		{
			return GetCurrentClip();
		}
		PE_NODISCARD INT32 GetCurrentClipIndex() const;
		// Playing players from the active state (and the outgoing one during a crossfade).
		virtual void GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const override;
		virtual void CollectNotifyPlayers(FLOAT InWeight, TArray<FAnimNotifyPlayerRef>& OutPlayers) const override;
		void GetNotifyPlayerRefs(TArray<FAnimNotifyPlayerRef>& OutPlayers, FLOAT InBaseWeight = 1.0f) const;

		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;
		virtual void AppendRootMotionExcludedBones(const ESkeleton* InSkeleton
			, const FBoneContainer* InBoneContainer, TArray<INT32>& InOutPoseIndices) const override;

	private:
		struct FStateRuntime
		{
			// Declared first so the lease is released after the players/bindings/runtime above.
			TUniquePtr<FAnimationAssetLease> StateAnimationLease;
			EAnimationClipPlayer			Player;
			TUniquePtr<FAnimGraphRuntime>	GraphRuntime;
			// Per-state animation asset/binding; empty when the state uses the machine's
			// shared animation asset.
			TUniquePtr<ESkeletonBinding>	OwnedBinding;
			const ESkeletonAnimation*		StateAnimation = nullptr;
			const ESkeletonAnimationClip*	Clip = nullptr;
			INT32							ClipIndex = -1;
			BOOL32							bGraphBuildAttempted = FALSE;
			BOOL32							bGraphBuildFailed = FALSE;
			BOOL32							bGraphFallbackLogged = FALSE;
			BOOL32							bStateAssetLoadAttempted = FALSE;
			BOOL32							bStateAssetLoadFailed = FALSE;
		};

		// IAnimStateMachinePlayback
		BOOL32 IsPlaybackReady() const override;
		BOOL32 PlayState(const EAnimStateMachineState& InState, FLOAT InBlendSeconds) override;
		FLOAT GetStateClipDurationSeconds() const override;

		PE_NODISCARD FStateRuntime* GetRuntime(INT32 InStateIndex) const;
		PE_NODISCARD const EAnimGraph* ResolveGraphAsset(const EString& InGraphName, EString& OutError);
		void CollectGraphParameters(const EAnimStateMachine* InMachine, TArray<FAnimParameterInit>& OutParameters);
		BOOL32 EnsureGraphRuntime(INT32 InStateIndex, FStateRuntime& InOutRuntime);
		BOOL32 StartStateSource(INT32 InStateIndex, const EAnimStateMachineState& InState
			, FStateRuntime& InOutRuntime);
		void ClearStateRuntimes();
		void AdvanceStateSource(INT32 InStateIndex, FLOAT InDeltaSeconds);
		void SampleStateSource(INT32 InStateIndex, FAnimPose& OutPose, BOOL32 bInApplyRootMotion = FALSE) const;
		void BlendPose(const FAnimPose& InFrom, const FAnimPose& InTo, FLOAT InWeight, FAnimPose& OutPose) const;
		void ResetInertialization();
		void ResetRootMotionAlignment();
		void RebuildInertializationExcludedBones();

	private:
		TUniquePtr<EAnimStateMachineInstance> Instance;
		IAnimStateMachinePlayback* Playback = nullptr;
		BOOL32					bUsesPerStateSources = FALSE;
		BOOL32					bForcePerStateSources = FALSE;

		const ESkeleton*		Skeleton = nullptr;
		const ESkeletonBinding*	Binding = nullptr;
		const ESkeletonAnimation* Animation = nullptr;
		const FBoneContainer*	BoneContainer = nullptr;

		TMap<EString, const EAnimGraph*> GraphOverrides;
		const EAnimGraph* OwnerGraph = nullptr;
		const FAnimGraphExternalContext* ExternalContext = nullptr;
		// SubGraph parameter remapping applied to graph-state runtimes; empty for root graphs.
		TMap<EString, EString> ParameterNameMap;
		// Resolved once when the machine binds (parameters are unioned then) and reused by the
		// state runtimes, so entering a graph state does not hit the asset manager again.
		TArray<TUniquePtr<TAssetLease<EAnimGraphAsset, EAnimGraphManager>>> StateGraphAssetLeases;
		TArray<const EAnimGraph*> StateGraphAssets;
		TArray<TUniquePtr<FStateRuntime>> StateRuntimes;

		INT32					CurrentStateIndex = -1;
		mutable INT32			PreviousStateIndex = -1;
		FLOAT					CrossFadeDuration = 0.0f;
		mutable FLOAT			CrossFadeRemaining = 0.0f;
		mutable FLOAT			CrossFadeWeight = 1.0f;
		BOOL32					bPaused = FALSE;
		BOOL32					bStopped = FALSE;
		BOOL32					bRestartPending = FALSE;

		FAnimPose				InertializationSourceScratch;
		TArray<EBoneTransform>	InertializationVelocityScratch;
		TArray<Vector3>			InertializationAngularVelocityScratch;
		FLOAT					LastAdvanceDeltaSeconds = 0.0f;
		mutable BOOL32			bTransitionedThisAdvance = FALSE;
		mutable BOOL32			bRestartedThisAdvance = FALSE;
		// Pose sampling, blending and inertia run in const Evaluate; these buffers are the
		// per-instance mutable evaluation scratch it writes.
		mutable FAnimPose		CurrentPose;
		mutable FAnimPose		PreviousPose;
		mutable FAnimPose		InertializedPoseScratch;
		mutable BOOL32			bCurrentPoseValid = FALSE;
		mutable BOOL32			bPreviousPoseValid = FALSE;
		// Inertialization v2a for per-state graph transitions.
		BOOL32					bInertializationEnabled = FALSE;
		mutable FAnimInertializationBlend	Inertialization;
		mutable TArray<EBoneTransform>	LastCurrentPose;
		mutable TArray<EBoneTransform>	CurrentPoseVelocity;
		mutable TArray<Vector3>			CurrentPoseAngularVelocity;
		mutable BOOL32			bHasLastCurrentPose = FALSE;
		UINT32					UpdateSequence = 0u;
		mutable UINT32			LastEvaluatedUpdateSequence = 0xFFFFFFFFu;
		mutable BOOL32			bLastRootMotionEnabled = FALSE;
		TArray<INT32>			InertializationExcludedBones;
		// One-shot clip-reference transfer at a state switch: the outgoing state pose is
		// rebased into the incoming state's frame and the alignment delta is emitted once on
		// the update that started the transition.
		FAnimRootMotionDelta	TransitionAlignmentDelta;
		Matrix4x4				TransitionPreviousPoseRebaseTransform = Matrix4x4::Identity();
		UINT32					TransitionAlignmentUpdateSequence = 0xFFFFFFFFu;
		BOOL32					bHasTransitionAlignment = FALSE;
	};

	/*
	* StateMachine as a data-graph node.
	*
	* The existing FAnimNode_StateMachine already owns transition/crossfade/per-state pose
	* logic. It implements the graph node lifecycle directly: graph Update advances the
	* machine, graph Evaluate returns its pose, and controls/LOD/notify are the same methods.
	* Graph-embedded machines always use per-state pose sources; the legacy
	* IAnimStateMachinePlayback path toward EAnimInstance is not used inside a graph.
	*/
}
