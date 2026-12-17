#pragma once

#include <CoreMinimal.h>

#include <Animation/Core/AnimationPose.h>
#include <Animation/Core/AnimationBoneContainer.h>

namespace PigeonEngine
{

	class ESkeleton;
	class ESkeletonBinding;
	class FBoneContainer;
	class EAnimationClipPlayer;
	class EAnimStateMachineInstance;
	class FAnimGraphRuntime;
	struct EAnimGraphNode;
	struct ESkeletonAnimationClip;

	// Component-local ground probe result shared by the graph external context and the
	// Motion Matching diagnostics.
	struct FAnimFootGroundSample
	{
	public:
		BOOL32	bValid = FALSE;
		Vector3	Position = Vector3::Zero();
		Vector3	Normal = Vector3::YVector();
	};

	/*
	* The per-frame state the game-thread update hands to the pose stage. Keeping it separate
	* from the evaluate context makes it obvious which values Advance owns (time, blend weight)
	* and which are immutable while evaluating (skeleton, binding, bone container).
	*/
	struct FAnimUpdateContext
	{
	public:
		FLOAT	DeltaSeconds		= 0.0f;
		FLOAT	CrossFadeWeight		= 1.0f;
		BOOL32	bCrossFading		= FALSE;
		// Same switch as FAnimEvaluateContext::bRootMotionEnabled so Update-time scratch
		// sampling (layer/additive sources) uses the same pose space as Evaluate.
		BOOL32	bRootMotionEnabled	= FALSE;
		// Previous frame's evaluated pose pool. Set by FAnimGraphInstance::Update and valid
		// only for that call; blend nodes snapshot an outgoing pose from it when their target
		// weight changes. Null on the first frame or when the graph has no pose pool.
		const TArray<FAnimPose>*	PreviousPoses = nullptr;
	};

	/*
	* Everything a node may read while evaluating. Poses points at the graph's own pool, so a
	* blend node can read its inputs without the graph passing each one separately; OutPose (the
	* node's own slot) is passed separately so an input and an output can never alias.
	*/
	struct FAnimCurveParameterWrite
	{
	public:
		INT32	ParameterIndex = -1;
		FLOAT	Value = 0.0f;
	};

	struct FAnimEvaluateContext
	{
	public:
		const ESkeleton*			Skeleton		= nullptr;
		const ESkeletonBinding*		Binding			= nullptr;
		const FBoneContainer*		BoneContainer	= nullptr;
		const TArray<FAnimPose>*	Poses			= nullptr;
		// Runtime root motion extraction switch set by the instance before evaluating
		// source nodes. Source samples strip root-relative channels and emit deltas when true.
		BOOL32						bRootMotionEnabled = FALSE;
		/*
		* Named cross-frame pose storage for CachedPoseSave/Restore nodes. Null when the graph
		* has no cache owner. Evaluate writes here only for those two node types, so evaluation
		* stays a pure pose operation for every other node; the cache is per-instance and
		* single-threaded until the worker work lands.
		*/
		TMap<EString, FAnimPose>*	PoseCache		= nullptr;
		// Curve nodes append deferred graph-parameter writes here; the runtime applies them
		// after the whole pose has evaluated so Evaluate itself stays a pose-only operation.
		TArray<FAnimCurveParameterWrite>*	ParameterWrites = nullptr;
	};

	struct FAnimNotifyPlayerRef
	{
	public:
		const EAnimationClipPlayer*	Player = nullptr;
		FLOAT						Weight = 1.0f;
		BOOL32						bDominant = FALSE;
	};

	/*
	* One node in the pose graph.
	*
	* Update runs on the game thread and may read gameplay inputs; Evaluate must be safe to run
	* on a worker: it reads immutable assets and the context, and writes only OutPose. The first
	* version is a small fixed graph (sequence, blend, output); the interface is the part that
	* later state-machine/slot/IK/motion-matching nodes plug into.
	*/
	class FAnimNode
	{
	public:
		virtual ~FAnimNode() = default;
		virtual void Update(const FAnimUpdateContext& InContext) { (void)InContext; }
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const = 0;
		// Lifecycle forwarded by FAnimGraphRuntime. Leaf pose nodes usually ignore these; a
		// composite node (StateMachine/SubGraph) forwards them to its nested runtimes.
		virtual void SetBoneContainer(const FBoneContainer* InBoneContainer) { (void)InBoneContainer; }
		// Called on the game thread when a MotionDatabase asset is republished. Leaf nodes with
		// database bindings rebind to the new resource; composite nodes leave the default.
		virtual BOOL32 RefreshMotionDatabaseAssets(FAnimGraphRuntime& InRuntime, UINT32 InCatalogVersion)
		{
			(void)InRuntime;
			(void)InCatalogVersion;
			return FALSE;
		}
		virtual void SetBoneLODDepth(INT32 InDepth) { (void)InDepth; }
		virtual void Pause() {}
		virtual void Resume() {}
		virtual void Stop() {}
		virtual void SetPlayRate(FLOAT InPlayRate) { (void)InPlayRate; }
		virtual void SetPositionSeconds(FLOAT InPositionSeconds) { (void)InPositionSeconds; }
		virtual BOOL32 IsPlaying() const { return FALSE; }
		// Appends compact/dense pose indices of root-motion source bones that must not be
		// smeared by inertialization. Composite nodes forward to active children.
		virtual void AppendRootMotionExcludedBones(const ESkeleton* InSkeleton
			, const FBoneContainer* InBoneContainer, TArray<INT32>& InOutPoseIndices) const
		{
			(void)InSkeleton;
			(void)InBoneContainer;
			(void)InOutPoseIndices;
		}
		/*
		* Optional normalized playhead interface used by BlendList phase sync. Only time-based
		* leaf nodes implement it; composite/pose-only nodes leave the defaults. SetNormalizedPhase
		* runs in Update (game thread) and may reset the player's notify window, so it is intended
		* for looping locomotion clips rather than clips with critical gameplay notifies.
		*/
		virtual BOOL32 SupportsPhaseSync() const { return FALSE; }
		virtual FLOAT GetPhaseDurationSeconds() const { return 0.0f; }
		virtual FLOAT GetNormalizedPhase() const { return 0.0f; }
		virtual void SetNormalizedPhase(FLOAT InPhase) { (void)InPhase; }
		// Resolve optional child-node pointers from the runtime's pose-slot table. BlendList
		// overrides this; other nodes ignore it.
		virtual void ResolveInputNodes(const TMap<INT32, FAnimNode*>& InPoseToNode) { (void)InPoseToNode; }
		// Fixed-pipeline stages consumed inside this node; the instance uses these to bypass
		// its own Slot/IK nodes and avoid applying the stage twice.
		virtual BOOL32 UsesSlotNode() const { return FALSE; }
		virtual BOOL32 UsesIKNode() const { return FALSE; }
		virtual EAnimStateMachineInstance* GetStateMachineInstance() const { return nullptr; }
		virtual void GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const
		{
			(void)OutPlayers;
		}
		// Weighted notify collection. Nodes that blend inputs distribute their incoming weight
		// to the input pose slots so inactive branches stop dispatching notifies.
		virtual void CollectNotifyPlayers(FLOAT InWeight, TArray<FAnimNotifyPlayerRef>& OutPlayers) const
		{
			if (InWeight <= 0.0f)
			{
				return;
			}
			TArray<const EAnimationClipPlayer*> Players;
			GetNotifyPlayers(Players);
			for (INT32 PlayerIndex = 0; PlayerIndex < Players.Num(); PlayerIndex++)
			{
				FAnimNotifyPlayerRef Ref;
				Ref.Player = Players[PlayerIndex];
				Ref.Weight = InWeight;
				OutPlayers.Add(Ref);
			}
		}
		// Optional authored-node/input introspection used by cached-pose notify propagation.
		// Only FAnimNode_Graph overrides these.
		virtual const EAnimGraphNode* GetAuthoredNode() const
		{
			return nullptr;
		}
		// Clip currently driving this node's source pose, used by blend/reference transfer
		// logic to resolve root-motion profiles. Null for pure pose combiners.
		virtual const ESkeletonAnimationClip* GetRootMotionClip() const
		{
			return nullptr;
		}
		virtual const TArray<INT32>* GetInputPoseIndicesPtr() const
		{
			return nullptr;
		}
		virtual void DistributeNotifyWeight(FLOAT InWeight, TArray<FLOAT>& InOutPoseWeights) const
		{
			(void)InWeight;
			(void)InOutPoseWeights;
		}

		void SetPoseIndex(INT32 InPoseIndex) { PoseIndex = InPoseIndex; }
		PE_NODISCARD INT32 GetPoseIndex() const { return PoseIndex; }
		void SetEnabled(BOOL32 InIsEnabled)
		{
			bEnabled = InIsEnabled;
		}
		PE_NODISCARD BOOL32 IsEnabled() const { return bEnabled; }

	protected:
		INT32	PoseIndex = -1;
		BOOL32	bEnabled = TRUE;
	};

	/*
	* A flat list of nodes plus the pose buffers they write.
	*
	* Nodes are owned by the anim instance, not by the graph, so the graph can be a value member
	* and rebuilt without moving the player/binding references the nodes hold. Evaluation order
	* is insertion order; a compiled graph can replace it with a topologically sorted array
	* without changing node signatures.
	*/
	class FAnimGraphInstance
	{
	public:
		void Reset();
		void SetBoneNum(INT32 InBoneNum);
		PE_NODISCARD INT32 AllocatePose();
		void AddNode(FAnimNode* InNode);
		void SetOutputPoseIndex(INT32 InPoseIndex);
		PE_NODISCARD INT32 GetOutputPoseIndex() const;

		void Update(const FAnimUpdateContext& InContext);
		// Returns the pose the output node produced. The caller may deform it (montage, IK) and
		// then copy it to the component's bone pool.
		FAnimPose& Evaluate(const FAnimEvaluateContext& InContext) const;

		PE_NODISCARD FAnimPose& GetPose(INT32 InPoseIndex);
		PE_NODISCARD const FAnimPose& GetPose(INT32 InPoseIndex) const;
		PE_NODISCARD const TArray<FAnimPose>& GetPoses() const;

	private:
		mutable TArray<FAnimPose>	Poses;
		TArray<FAnimNode*>			Nodes;
		INT32						OutputPoseIndex = -1;
		INT32						BoneNum = 0;
		// Returned for an invalid index instead of indexing out of bounds. Error paths only.
		mutable FAnimPose			InvalidPose;
	};

}
