#pragma once

#include <Animation/Graph/AnimGraph.h>
#include <Asset/AnimationAsset/AnimationAsset.h>
#include <Animation/Retarget/AnimRetarget.h>
#include <Animation/MotionMatching/MotionDatabase.h>
#include <Animation/MotionMatching/MotionDatabaseBake.h>
#include <Animation/Graph/AnimationGraph.h>
#include <Animation/Graph/AnimationGraphNodeBase.h>
#include <Asset/AnimGraphAsset/AnimGraphAsset.h>
#include <Asset/AnimationBlendSpaceAsset/AnimationBlendSpaceAsset.h>
#include <Asset/AnimRetargetAsset/AnimRetargetAsset.h>
#include <Asset/MotionDatabaseAsset/MotionDatabaseAsset.h>
#include <Asset/SkeletonAsset/SkeletonAsset.h>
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
	* Compatibility facade for the compiled graph node API used by direct tests and preview
	* code. Configure selects the typed node implementation; all behavior lives there.
	*/
	class FAnimNode_Graph final : public FAnimNode
	{
	public:
		FAnimNode_Graph();
		virtual ~FAnimNode_Graph() override;
		BOOL32 Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
			, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
			, const ESkeletonAnimation* InNodeAnimation = nullptr
			, const FBoneContainer* InBoneContainer = nullptr);
		BOOL32 BindBlendSpace(const EAnimBlendSpace* InBlendSpace
			, const TArray<const ESkeletonAnimation*>& InSampleAnimations);
		void SetInputPoseIndices(const TArray<INT32>& InInputPoseIndices);
		void SetInputNodes(const TArray<FAnimNode*>& InInputNodes);
		virtual void ResolveInputNodes(const TMap<INT32, FAnimNode*>& InPoseToNode) override;
		virtual void AppendRootMotionExcludedBones(const ESkeleton* InSkeleton
			, const FBoneContainer* InBoneContainer, TArray<INT32>& InOutPoseIndices) const override;
		void SetBoneLODDepth(INT32 InDepth) override;
		void SetBoneContainer(const FBoneContainer* InBoneContainer) override;
		void Pause() override;
		void Resume() override;
		void Stop() override;
		void SetPlayRate(FLOAT InPlayRate) override;
		void SetPositionSeconds(FLOAT InPositionSeconds) override;
		PE_NODISCARD BOOL32 IsPlaying() const override;
		void GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const override;
		virtual void CollectNotifyPlayers(FLOAT InWeight, TArray<FAnimNotifyPlayerRef>& OutPlayers) const override;
		virtual void DistributeNotifyWeight(FLOAT InWeight, TArray<FLOAT>& InOutPoseWeights) const override;
		virtual const EAnimGraphNode* GetAuthoredNode() const override;
		virtual const TArray<INT32>* GetInputPoseIndicesPtr() const override;
		virtual const ESkeletonAnimationClip* GetRootMotionClip() const override;
		virtual void Update(const FAnimUpdateContext& InContext) override;
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;
		virtual BOOL32 SupportsPhaseSync() const override;
		virtual FLOAT GetPhaseDurationSeconds() const override;
		virtual FLOAT GetNormalizedPhase() const override;
		virtual void SetNormalizedPhase(FLOAT InPhase) override;

	private:
		void SyncImplementationPoseIndex();

	private:
		TUniquePtr<FAnimNode_GraphBase> Impl;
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
		EName	CurveName;
		BOOL32	bSetMode = FALSE;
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
		// Rebinds motion matching nodes after a MotionDatabase asset publish. Returns TRUE when
		// at least one node switched to a newer database resource.
		BOOL32 RefreshMotionDatabaseAssets(UINT32 InCatalogVersion);
		// Runtime-owned asset acquisitions used by nodes during a live recipe refresh. New
		// leases are kept by the runtime so the old graph and in-flight poses stay valid.
		BOOL32 AcquireRefreshedMotionDatabaseAsset(const EString& InAssetName
			, const EMotionDatabaseAsset*& OutAsset, EString& OutError);
		BOOL32 AcquireRefreshedAnimationResource(const EString& InAssetName
			, const ESkeletonAnimation*& OutAnimation, EString& OutError);
		void SetBoneLODDepth(INT32 InDepth);
		// Rebuilds the pose domain after a LOD/container change. Existing nodes keep their
		// asset state; pose buffers and cached poses are discarded.
		void SetBoneContainer(const FBoneContainer* InBoneContainer);

		void Update(FLOAT InDeltaSeconds, BOOL32 bInRootMotionEnabled = FALSE);
		PE_NODISCARD const FAnimPose* Evaluate(const FBoneContainer* InBoneContainer
			, BOOL32 bApplyRootMotion = FALSE) const;
		PE_NODISCARD BOOL32 IsBuilt() const;
		PE_NODISCARD BOOL32 IsPlaying() const;
		PE_NODISCARD BOOL32 UsesSlotNode() const;
		PE_NODISCARD BOOL32 UsesIKNode() const;
		PE_NODISCARD EAnimStateMachineInstance* GetFirstStateMachineInstance() const;
		PE_NODISCARD FAnimNode_GraphMotionMatching* GetFirstMotionMatchingNode() const;
		// Root-motion source clip of the graph output (or the last active source node).
		PE_NODISCARD const ESkeletonAnimationClip* GetRootMotionClip() const;
		// Applies compiled curve bindings from a just-evaluated pose. Parameters reach the
		// nodes on the next Update, so this is a one-frame curve→parameter loop.
		void ApplyCurveParameters(const FAnimPose& InPose) const;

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
		TUniquePtr<TAssetLease<EAnimGraphAsset, EAnimGraphManager>> RootGraphLease;
		TArray<TUniquePtr<TAssetLease<EAnimGraphAsset, EAnimGraphManager>>> GraphAssetLeases;
		TArray<TUniquePtr<TAssetLease<EAnimBlendSpaceAsset, EAnimBlendSpaceManager>>> BlendSpaceAssetLeases;
		TArray<TUniquePtr<TAssetLease<EAnimRetargetAsset, EAnimRetargetManager>>> RetargetAssetLeases;
		TArray<TUniquePtr<TAssetLease<EMotionDatabaseAsset, EMotionDatabaseManager>>> MotionDatabaseAssetLeases;
		TArray<TUniquePtr<TAssetLease<ESkeletonAsset, ESkeletonAssetManager>>> SkeletonAssetLeases;
		TArray<TUniquePtr<FAnimationAssetLease>> AnimationAssetLeases;
		mutable FAnimGraphInstance	Graph;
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
		UINT32						LastMotionDatabaseCatalogVersion = 0u;
		// Flattened curve bindings; ParameterIndex is already resolved in the root block.
		TArray<EAnimGraphCurveBinding> CompiledCurveBindings;
		mutable TMap<EString, FAnimPose> PoseCache;
		// Notify queries run on the game thread and reuse these buffers instead of allocating
		// a map/list per call.
		mutable TArray<FLOAT> NotifyPoseWeightsScratch;
		mutable TArray<FAnimNotifyPlayerRef> NotifyPlayerRefsScratch;
	};

}
