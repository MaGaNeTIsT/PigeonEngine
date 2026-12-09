#pragma once

#include <Animation/Graph/AnimGraph.h>
#include <Asset/AnimationAsset/AnimationAsset.h>
#include <Animation/Retarget/AnimRetarget.h>
#include <Animation/MotionMatching/MotionDatabase.h>
#include <Animation/MotionMatching/MotionDatabaseBake.h>
#include <Animation/Graph/AnimationGraph.h>
#include <Animation/Graph/AnimationGraphMotionMatching.h>
#include <Animation/Graph/AnimationGraphBlendSpace.h>
#include <Animation/Graph/AnimationGraphAimOffset.h>
#include <Animation/Core/AnimationParameters.h>
#include <Animation/IK/AnimationTwoBoneIK.h>
#include <Animation/Graph/AnimationGraphTwoBoneIK.h>
#include <Animation/Graph/AnimationGraphFabrik.h>
#include <Animation/Core/SkeletonBinding.h>
#include <Animation/Core/AnimationRootMotion.h>

namespace PigeonEngine
{

	class ESkeleton;
	class ESkeletonAnimation;
	class ESkeletonAnimationAsset;
	class EAnimBlendSpace;
	class EAnimBlendSpaceAsset;
	class EAnimStateMachine;
	class EAnimGraphAsset;
	class ESkeletonAsset;
	class EAnimRetargetAsset;
	class EMotionDatabaseAsset;
	class FAnimMontageStack;

	class EAnimMontageInstance;
	struct FAnimGraphCompilePlan;
	struct FAnimGraphExternalContext;
	class EAnimMotionDatabase;

	/*
	* One compiled node of a data-driven graph.
	*
	* The asset node carries the authored fields; this object owns the per-instance state
	* (players, compiled mask, blend-space node, aim settings) and implements the same
	* Update/Evaluate contract as the fixed nodes. InputPoseIndices are the graph pose slots
	* of the node's inputs, filled after the compiler has ordered all nodes.
	*/
	class FAnimNode_Graph : public FAnimNode
	{
	public:
		// InNodeAnimation overrides the animation asset the node's clip names resolve
		// against; null keeps the graph's shared binding.
		BOOL32 Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
			, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
			, const ESkeletonAnimation* InNodeAnimation = nullptr
			, const FBoneContainer* InBoneContainer = nullptr);
		BOOL32 BindBlendSpace(const EAnimBlendSpace* InBlendSpace
			, const TArray<const ESkeletonAnimation*>& InSampleAnimations);
		void SetInputPoseIndices(const TArray<INT32>& InInputPoseIndices);
		// Optional child-node pointers parallel to InputPoseIndices. BlendList phase sync uses
		// them; inputs outside the same graph runtime (or unsupported node types) stay null.
		void SetInputNodes(const TArray<FAnimNode*>& InInputNodes);
		virtual void ResolveInputNodes(const TMap<INT32, FAnimNode*>& InPoseToNode) override;
		void SetBoneLODDepth(INT32 InDepth) override;
		void SetBoneContainer(const FBoneContainer* InBoneContainer) override;

		void Pause() override;
		void Resume() override;
		void Stop() override;
		void SetPlayRate(FLOAT InPlayRate) override;
		void SetPositionSeconds(FLOAT InPositionSeconds) override;
		PE_NODISCARD BOOL32 IsPlaying() const override;
		// Playing players whose clip notifies should be dispatched this frame.
		void GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const override;
		virtual void CollectNotifyPlayers(FLOAT InWeight, TArray<FAnimNotifyPlayerRef>& OutPlayers) const override;
		virtual void DistributeNotifyWeight(FLOAT InWeight, TArray<FLOAT>& InOutPoseWeights) const override;
		const EAnimGraphNode* GetAuthoredNode() const override { return Node; }
		const TArray<INT32>* GetInputPoseIndicesPtr() const override { return &InputPoseIndices; }

		virtual void Update(const FAnimUpdateContext& InContext) override;
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;
		virtual BOOL32 SupportsPhaseSync() const override;
		virtual FLOAT GetPhaseDurationSeconds() const override;
		virtual FLOAT GetNormalizedPhase() const override;
		virtual void SetNormalizedPhase(FLOAT InPhase) override;

	private:
		PE_NODISCARD FLOAT GetParameterFloat(INT32 InParameterIndex, FLOAT InFallback) const;
		PE_NODISCARD FLOAT GetWeight() const;
		BOOL32 ResolveClip(const EString& InClipName, const ESkeletonAnimationClip*& OutClip, INT32& OutClipIndex) const;
		void UpdateLayerScratch();
		void UpdateAdditiveScratch();
		PE_NODISCARD BOOL32 IsLegacyBlendList() const;
		BOOL32 ResolveBlendListWeights(TArray<FLOAT>& OutWeights) const;
		void ResetBlendListTransition();
		// Weighted N-way pose/curve blend shared by normal Evaluate and the inertia target.
		// A single dominant input can keep its root motion; multi-input blends zero it.
		BOOL32 BlendBlendListInputs(const TArray<FAnimPose>& InPoses
			, const TArray<FLOAT>& InWeights, FAnimPose& OutPose, BOOL32 bPreserveSingleRootMotion) const;

	private:
		const EAnimGraphNode*	Node = nullptr;
		const ESkeleton*		Skeleton = nullptr;
		const ESkeletonBinding*	Binding = nullptr;
		// Set when the node names a different animation asset than the graph; the node then
		// resolves and samples its clip through this binding.
		TUniquePtr<ESkeletonBinding> OwnedBinding;
		const FBoneContainer*	BoneContainer = nullptr;
		UINT32					BoneContainerVersion = 0u;
		INT32					BoneLODDepth = 0;
		FAnimParameterBlock*	Parameters = nullptr;
		TArray<INT32>			InputPoseIndices;
		TArray<FAnimNode*>		InputNodes;

		EAnimationClipPlayer	SourcePlayer;
		EAnimationClipPlayer	ReferencePlayer;
		TArray<FLOAT>			BoneWeights;
		FAnimNode_BlendSpace	BlendSpaceNode;
		FAnimNode_AimOffset		AimNode;
		// BlendList inertial transition. Update snapshots each contributing branch from the
		// graph's previous pose pool; Evaluate applies the per-input offsets.
		FAnimMultiPoseInertializationBlend BlendListMultiInertia;
		TArray<FAnimInertializationSource> PendingBlendListSources;
		// Previous frame's input transforms, used to derive per-branch velocity at the frame a
		// weight change starts. Parallel to InputPoseIndices.
		TArray<TArray<EBoneTransform>> LastBlendListInputTransforms;
		TArray<INT32>			BlendListExcludedBonesScratch;
		FLOAT					LastBlendListUpdateDelta = 0.0f;
		TArray<FLOAT>			LastBlendListWeights;
		// Layer source / additive delta, sampled on the game thread in Update so Evaluate only
		// combines poses.
		FAnimPose				ScratchPose;
		FAnimPose				ReferencePose;

		INT32					WeightParameterIndex = -1;
		// BlendList N-input mode only; parallel to Node->InputWeightParameters.
		TArray<INT32>			InputWeightParameterIndices;
		INT32					SampleXParameterIndex = -1;
		INT32					SampleYParameterIndex = -1;
		INT32					YawParameterIndex = -1;
		INT32					PitchParameterIndex = -1;
		EString					CacheName;
	};

	/*
	* One full source-skeleton pose injected for RetargetPose nodes. The instance owns the
	* buffers; Version changes whenever the pose is set or cleared so nodes only re-solve when
	* the input changed.
	*/
	struct FAnimGraphExternalPose
	{
	public:
		const ESkeleton*			Skeleton = nullptr;
		const TArray<EBoneTransform>*	LocalTransforms = nullptr;
		const TArray<FAnimCurveValue>*	Curves = nullptr;
		UINT32					Version = 0u;
	};

	/*
	* Instance-owned inputs that graph nodes reuse instead of duplicating fixed-pipeline state.
	* The instance updates it on the game thread before graph Update; nodes copy what they need
	* so Evaluate remains worker-safe.
	*/
	struct FAnimGraphExternalContext
	{
	public:
		FAnimMontageStack*		MontageStack = nullptr;
		BOOL32					bTwoBoneIKValid = FALSE;
		FTwoBoneIKSettings		TwoBoneIKSettings;
		FLOAT					TwoBoneIKWeight = 0.0f;
		FAnimGraphExternalPose	RetargetSourcePose;
		// Stable instance-owned trajectory; null when Motion Matching has no input this frame.
		const FAnimTrajectory*	MotionMatchingTrajectory = nullptr;
		// Gameplay intent (stance/air/landing) consumed by the MM role policy.
		FMotionMatchingIntent	MotionMatchingIntent;
		BOOL32					bMotionMatchingIntentValid = FALSE;
		// Optional per-instance search weights; null uses the database recipe.
		const FMotionDatabaseFeatureWeights*	MotionMatchingWeightOverride = nullptr;
		// <0 uses the recipe; 0 disables foot lock; 1 applies the authored weight.
		FLOAT						MotionMatchingFootLockWeightOverride = -1.0f;
		// Component-local ground samples computed by EAnimInstance from the previous pose.
		FAnimFootGroundSample	FootGround[2];
	};

	/*
	* Graph Slot node: evaluates the instance's shared montage stack at this point in the
	* graph. The stack clock is advanced once by EAnimInstance.
	*/
	class FAnimNode_GraphSlot final : public FAnimNode
	{
	public:
		void Configure(FAnimMontageStack* InStack, const EString& InSlotName);
		void SetInputPoseIndex(INT32 InPoseIndex);
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;
		virtual BOOL32 UsesSlotNode() const override;
		virtual void DistributeNotifyWeight(FLOAT InWeight, TArray<FLOAT>& InOutPoseWeights) const override;

	private:
		FAnimMontageStack*	Stack = nullptr;
		EString				SlotName;
		INT32				InputPoseIndex = -1;
	};

	/*
	* Graph TwoBoneIK node: uses the component's existing two-bone settings, copied into the
	* node on Update so Evaluate only reads instance-local values.
	*/
	class FAnimNode_GraphTwoBoneIK final : public FAnimNode
	{
	public:
		void Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
			, const FAnimParameterBlock* InParameters, const FAnimGraphExternalContext* InContext);
		void SetInputPoseIndex(INT32 InPoseIndex);
		virtual void Update(const FAnimUpdateContext& InContext) override;
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;
		virtual BOOL32 UsesIKNode() const override;
		virtual void DistributeNotifyWeight(FLOAT InWeight, TArray<FLOAT>& InOutPoseWeights) const override;

	private:
		const FAnimGraphExternalContext*	ExternalContext = nullptr;
		const FAnimParameterBlock*			Parameters = nullptr;
		FLOAT								NodeWeight = 1.0f;
		INT32								WeightParameterIndex = -1;
		INT32								TargetParameterIndex = -1;
		INT32								PoleParameterIndex = -1;
		FTwoBoneIKSettings					AuthoredSettings;
		BOOL32								bHasAuthoredSettings = FALSE;
		FTwoBoneIKSettings					Settings;
		FLOAT								Weight = 0.0f;
		BOOL32								bSettingsValid = FALSE;
		INT32								InputPoseIndex = -1;
		FAnimNode_TwoBoneIK					IKNode;
	};

	/*
	* Graph Curve node. Sample reads a curve from the input pose and appends a deferred graph
	* parameter write; Set writes a curve into the output pose.
	*/
	class FAnimNode_GraphFabrik final : public FAnimNode
	{
	public:
		void Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
			, const FAnimParameterBlock* InParameters);
		void SetInputPoseIndex(INT32 InPoseIndex);
		virtual void Update(const FAnimUpdateContext& InContext) override;
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;
		virtual BOOL32 UsesIKNode() const override;
		virtual void DistributeNotifyWeight(FLOAT InWeight, TArray<FLOAT>& InOutPoseWeights) const override;

	private:
		const FAnimParameterBlock*	Parameters = nullptr;
		FLOAT						NodeWeight = 1.0f;
		INT32						WeightParameterIndex = -1;
		INT32						TargetParameterIndex = -1;
		INT32						PoleParameterIndex = -1;
		BOOL32						bHasAuthoredSettings = FALSE;
		FLOAT						Weight = 0.0f;
		INT32						InputPoseIndex = -1;
		FAnimNode_Fabrik			FabrikNode;
	};

	class FAnimNode_GraphCurve final : public FAnimNode
	{
	public:
		void Configure(const EAnimGraphNode& InNode, const FAnimParameterBlock* InParameters);
		void SetInputPoseIndex(INT32 InPoseIndex);
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;
		virtual void DistributeNotifyWeight(FLOAT InWeight, TArray<FLOAT>& InOutPoseWeights) const override;

	private:
		const FAnimParameterBlock*	Parameters = nullptr;
		EString	CurveName;
		EString	CurveMode;
		INT32	ParameterIndex = -1;
		FLOAT	Value = 0.0f;
		FLOAT	Scale = 1.0f;
		FLOAT	Offset = 0.0f;
		INT32	InputPoseIndex = -1;
	};

	/*
	* The compiled graph owned by one EAnimInstance.
	*
	* Build allocates one FAnimNode_Graph per asset node in topological order, resolves clips
	* against the component's binding, loads BlendSpace assets/samples, and wires pose slots.
	* The runtime keeps the loaded animation/blend-space asset pointers alive for its node
	* bindings; the graph resource itself stays owned by the asset manager/instance.
	*/
	class FAnimGraphRuntime
	{
	public:
		BOOL32 Build(const EAnimGraph* InGraph, const ESkeleton* InSkeleton
			, const ESkeletonBinding& InBinding, FAnimParameterBlock& InParameters, EString& OutError
			, const FBoneContainer* InBoneContainer = nullptr
			, const TMap<EString, EString>* InParameterNameMap = nullptr
			, const EAnimGraph* InOwnerGraph = nullptr
			, const FAnimGraphExternalContext* InExternalContext = nullptr);
		// Lets a test or preview supply a node animation asset that is not in the asset
		// manager. Build prefers an override over loading by name.
		void SetAnimationAssetOverride(const EString& InAssetName, const ESkeletonAnimation* InAnimation);
		void SetStateMachineOverride(const EString& InAssetName, const EAnimStateMachine* InMachine);
		// Lets a test or preview inject a child graph that is not in the asset manager.
		void SetSubGraphOverride(const EString& InAssetName, const EAnimGraph* InGraph);
		// Lets a test or preview supply the source skeleton/retarget definition a Retarget or
		// RetargetPose node names. Build prefers the override over loading by name.
		void SetSkeletonOverride(const EString& InSkeletonName, const ESkeleton* InSkeleton);
		void SetRetargetAssetOverride(const EString& InAssetName, const EAnimRetarget* InRetarget);
		void SetMotionDatabaseOverride(const EString& InAssetName, const EAnimMotionDatabase* InDatabase);
		// Drops every by-name override. Preview panels clear them after Build so a draft
		// pointer cannot outlive the frame that supplied it.
		void ClearOverrides();
		void Clear();
		void SetBoneLODDepth(INT32 InDepth);
		// Rebuilds the pose domain after a LOD/container change. Existing nodes keep their
		// asset state; pose buffers and cached poses are discarded.
		void SetBoneContainer(const FBoneContainer* InBoneContainer);

		void Update(FLOAT InDeltaSeconds);
		PE_NODISCARD const FAnimPose* Evaluate(const FBoneContainer* InBoneContainer);
		PE_NODISCARD BOOL32 IsBuilt() const;
		PE_NODISCARD BOOL32 IsPlaying() const;
		PE_NODISCARD BOOL32 UsesSlotNode() const;
		PE_NODISCARD BOOL32 UsesIKNode() const;
		PE_NODISCARD EAnimStateMachineInstance* GetFirstStateMachineInstance() const;
		PE_NODISCARD FAnimNode_GraphMotionMatching* GetFirstMotionMatchingNode() const;
		// Applies compiled curve bindings from a just-evaluated pose. Parameters reach the
		// nodes on the next Update, so this is a one-frame curve→parameter loop.
		void ApplyCurveParameters(const FAnimPose& InPose);

		void Pause();
		void Resume();
		void Stop();
		void SetPlayRate(FLOAT InPlayRate);
		void SetPositionSeconds(FLOAT InPositionSeconds);
		void GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const;
		void GetNotifyPlayerRefs(TArray<FAnimNotifyPlayerRef>& OutPlayers, FLOAT InBaseWeight = 1.0f) const;

	private:
		// Consumes an immutable plan: allocates pose slots, loads node assets and configures
		// nodes in plan order. External SubGraph placeholders recurse with the child graph's
		// own plan; the child output pose becomes the placeholder's output.
		BOOL32 CompilePlan(const FAnimGraphCompilePlan& InPlan, const EString& InPrefix
			, const TMap<EString, EString>* InParameterNameMap
			, TArray<INT32>& OutNodePoseIndices, INT32& OutOutputPoseIndex, EString& OutError);
		BOOL32 ResolveSubGraph(const EAnimGraph& InCurrentGraph, const EString& InAssetName
			, const EAnimGraph*& OutGraph, EString& OutError);
		BOOL32 BuildChildParameterMapFromScope(const EAnimGraph& InParentGraph
			, const EAnimGraphNode& InSubGraphNode, const EAnimGraph& InChildGraph
			, const TMap<EString, EString>& InParentToPlanRoot
			, const TMap<EString, EString>* InParameterNameMap
			, TMap<EString, EString>& OutChildToRoot, EString& OutError) const;
		BOOL32 ResolveSkeletonResource(const EString& InSkeletonName
			, const ESkeleton*& OutSkeleton, EString& OutError);
		BOOL32 ResolveRetargetResource(const EString& InAssetName
			, const EAnimRetarget*& OutRetarget, EString& OutError);

	private:
		const EAnimGraph*			GraphAsset = nullptr;
		// Root asset for inline SubGraph/StateMachine lookup. Equals GraphAsset for the root
		// graph; state/inline graph runtimes keep the original owner so sibling definitions are
		// still visible.
		const EAnimGraph*			OwnerGraph = nullptr;
		const FAnimGraphExternalContext*	ExternalContext = nullptr;
		BOOL32					bHasSlotNode = FALSE;
		const ESkeleton*			Skeleton = nullptr;
		const ESkeletonBinding*		Binding = nullptr;
		const FBoneContainer*		BoneContainer = nullptr;
		UINT32					BoneContainerVersion = 0u;
		FAnimParameterBlock*		Parameters = nullptr;
		// Declared first so leases outlive the graph nodes/players that reference the assets.
		TArray<TUniquePtr<FAnimationAssetLease>> AnimationAssetLeases;
		FAnimGraphInstance			Graph;
		TArray<TUniquePtr<FAnimNode>> Nodes;
		// Runtime copies of child graph nodes whose parameter names/cache keys are remapped.
		TArray<TUniquePtr<EAnimGraphNode>> OwnedAssetNodes;
		TArray<const ESkeletonAnimationAsset*> AnimationAssets;
		TMap<EString, const ESkeletonAnimation*> AnimationOverrides;
		TMap<EString, const EAnimStateMachine*> StateMachineOverrides;
		TMap<EString, const EAnimGraph*> SubGraphOverrides;
		TMap<EString, const ESkeleton*> SkeletonOverrides;
		TMap<EString, const EAnimRetarget*> RetargetOverrides;
		TMap<EString, const EAnimMotionDatabase*> MotionDatabaseOverrides;
		FAnimNode_GraphMotionMatching* FirstMotionMatchingNode = nullptr;
		TArray<const EAnimGraphAsset*> GraphAssets;
		TArray<const EAnimBlendSpaceAsset*> BlendSpaceAssets;
		TArray<const ESkeletonAsset*> SkeletonAssets;
		TArray<const EAnimRetargetAsset*> RetargetAssets;
		TArray<const EMotionDatabaseAsset*> MotionDatabaseAssets;
		// Flattened curve bindings; ParameterIndex is already resolved in the root block.
		TArray<EAnimGraphCurveBinding> CompiledCurveBindings;
		TMap<EString, FAnimPose> PoseCache;
		// Notify queries run on the game thread and reuse these buffers instead of allocating
		// a map/list per call.
		mutable TArray<FLOAT> NotifyPoseWeightsScratch;
		mutable TArray<FAnimNotifyPlayerRef> NotifyPlayerRefsScratch;
	};

}
