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
		void SetBoneLODDepth(INT32 InDepth);
		void SetBoneContainer(const FBoneContainer* InBoneContainer);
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
		PE_NODISCARD BOOL32 UsesSlotNode() const;
		PE_NODISCARD BOOL32 UsesIKNode() const;
		void Clear();
		BOOL32 Update(FLOAT InDeltaSeconds);
		// Re-enters the current state after a compatible animation-asset rebind.
		BOOL32 RestartCurrentState();

		PE_NODISCARD EAnimStateMachineInstance* GetInstance() const;
		PE_NODISCARD BOOL32 HasMachine() const;
		// TRUE when a state references an AnimGraph; the node then owns the base pose.
		PE_NODISCARD BOOL32 UsesPerStateSources() const;

		void Pause();
		void Resume();
		void Stop();
		void SetPlayRate(FLOAT InPlayRate);
		void SetPositionSeconds(FLOAT InPositionSeconds);
		void SetLoopMode(EAnimationLoopMode InLoopMode);
		PE_NODISCARD FLOAT GetPositionSeconds() const;
		PE_NODISCARD BOOL32 IsPlaying() const;
		PE_NODISCARD const ESkeletonAnimationClip* GetCurrentClip() const;
		PE_NODISCARD INT32 GetCurrentClipIndex() const;
		// Playing players from the active state (and the outgoing one during a crossfade).
		void GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const;
		void GetNotifyPlayerRefs(TArray<FAnimNotifyPlayerRef>& OutPlayers, FLOAT InBaseWeight = 1.0f) const;

		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;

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
		void SampleStateSource(INT32 InStateIndex, FAnimPose& OutPose);
		void BlendPose(const FAnimPose& InFrom, const FAnimPose& InTo, FLOAT InWeight, FAnimPose& OutPose) const;
		void ResetInertialization();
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
		TArray<const EAnimGraph*> StateGraphAssets;
		TArray<TUniquePtr<FStateRuntime>> StateRuntimes;

		INT32					CurrentStateIndex = -1;
		INT32					PreviousStateIndex = -1;
		FLOAT					CrossFadeDuration = 0.0f;
		FLOAT					CrossFadeRemaining = 0.0f;
		FLOAT					CrossFadeWeight = 1.0f;
		BOOL32					bPaused = FALSE;
		BOOL32					bStopped = FALSE;
		BOOL32					bRestartPending = FALSE;

		FAnimPose				CurrentPose;
		FAnimPose				PreviousPose;
		FAnimPose				InertializedPoseScratch;
		BOOL32					bCurrentPoseValid = FALSE;
		BOOL32					bPreviousPoseValid = FALSE;
		// Inertialization v2a for per-state graph transitions.
		BOOL32					bInertializationEnabled = FALSE;
		FAnimInertializationBlend	Inertialization;
		TArray<EBoneTransform>	LastCurrentPose;
		TArray<EBoneTransform>	CurrentPoseVelocity;
		TArray<Vector3>			CurrentPoseAngularVelocity;
		BOOL32					bHasLastCurrentPose = FALSE;
		TArray<INT32>			InertializationExcludedBones;
	};

	/*
	* StateMachine as a data-graph node.
	*
	* The existing FAnimNode_StateMachine already owns transition/crossfade/per-state pose
	* logic. This adapter only gives it the graph node lifecycle: graph Update advances the
	* machine, graph Evaluate returns its pose, and graph/state-machine controls/LOD/notify
	* are forwarded. Wrapper machines always use per-state pose sources; the legacy
	* IAnimStateMachinePlayback path toward EAnimInstance is not used inside a graph.
	*/
	class FAnimNode_GraphStateMachine final : public FAnimNode
	{
	public:
		BOOL32 Configure(const EAnimStateMachine* InMachine, const ESkeleton* InSkeleton
			, const ESkeletonBinding* InBinding, const ESkeletonAnimation* InAnimation
			, FAnimParameterBlock& InParameters, const FBoneContainer* InBoneContainer
			, const TMap<EString, EString>* InParameterNameMap = nullptr
			, const EAnimGraph* InOwnerGraph = nullptr
			, const FAnimGraphExternalContext* InExternalContext = nullptr);

		virtual void Update(const FAnimUpdateContext& InContext) override;
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;
		virtual void SetBoneContainer(const FBoneContainer* InBoneContainer) override;
		virtual void SetBoneLODDepth(INT32 InDepth) override;
		virtual void Pause() override;
		virtual void Resume() override;
		virtual void Stop() override;
		virtual void SetPlayRate(FLOAT InPlayRate) override;
		virtual void SetPositionSeconds(FLOAT InPositionSeconds) override;
		virtual BOOL32 IsPlaying() const override;
		virtual void GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const override;
		virtual void CollectNotifyPlayers(FLOAT InWeight, TArray<FAnimNotifyPlayerRef>& OutPlayers) const override;
		virtual BOOL32 UsesSlotNode() const override;
		virtual BOOL32 UsesIKNode() const override;
		virtual EAnimStateMachineInstance* GetStateMachineInstance() const override;

	private:
		FAnimNode_StateMachine	StateMachineNode;
		const FBoneContainer*	BoneContainer = nullptr;
	};

}
