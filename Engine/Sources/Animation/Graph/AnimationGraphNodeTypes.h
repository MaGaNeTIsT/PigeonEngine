#pragma once

#include <Animation/Graph/AnimationGraphNodeBase.h>
#include <Animation/Graph/AnimationGraphAimOffset.h>
#include <Animation/Graph/AnimationGraphBlendSpace.h>

namespace PigeonEngine
{

	// Single-clip source node. Phase sync is exposed so a BlendList can align locomotion.
	class FAnimNode_GraphSequence final : public FAnimNode_GraphBase
	{
	public:
		virtual BOOL32 Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
			, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
			, const ESkeletonAnimation* InNodeAnimation = nullptr
			, const FBoneContainer* InBoneContainer = nullptr) override;
		virtual void Update(const FAnimUpdateContext& InContext) override;
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;
		virtual const ESkeletonAnimationClip* GetRootMotionClip() const override;
		virtual void Pause() override;
		virtual void Resume() override;
		virtual void Stop() override;
		virtual void SetPlayRate(FLOAT InPlayRate) override;
		virtual void SetPositionSeconds(FLOAT InPositionSeconds) override;
		PE_NODISCARD virtual BOOL32 IsPlaying() const override;
		virtual void GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const override;
		virtual void CollectNotifyPlayers(FLOAT InWeight, TArray<FAnimNotifyPlayerRef>& OutPlayers) const override;
		virtual BOOL32 SupportsPhaseSync() const override;
		virtual FLOAT GetPhaseDurationSeconds() const override;
		virtual FLOAT GetNormalizedPhase() const override;
		virtual void SetNormalizedPhase(FLOAT InPhase) override;

	private:
		EAnimationClipPlayer	SourcePlayer;
	};

	// Multi-input blend node. Legacy two-input crossfade, N-input normalized weights and the
	// per-branch inertial transition all live here; inputs are graph pose slots.
	class FAnimNode_GraphBlendList final : public FAnimNode_GraphBase
	{
	public:
		virtual BOOL32 Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
			, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
			, const ESkeletonAnimation* InNodeAnimation = nullptr
			, const FBoneContainer* InBoneContainer = nullptr) override;
		virtual void SetBoneContainer(const FBoneContainer* InBoneContainer) override;
		virtual void Update(const FAnimUpdateContext& InContext) override;
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;
		virtual const ESkeletonAnimationClip* GetRootMotionClip() const override;
		virtual void Stop() override;
		virtual void SetPositionSeconds(FLOAT InPositionSeconds) override;
		virtual void DistributeNotifyWeight(FLOAT InWeight, TArray<FLOAT>& InOutPoseWeights) const override;

	private:
		void ResetBlendListTransition();
		PE_NODISCARD BOOL32 IsLegacyBlendList() const;
		BOOL32 ResolveBlendListWeights(TArray<FLOAT>& OutWeights) const;
		BOOL32 BlendBlendListInputs(const TArray<FAnimPose>& InPoses
			, const TArray<FLOAT>& InWeights, FAnimPose& OutPose
			, BOOL32 bPreserveSingleRootMotion) const;

	private:
		TArray<INT32>			InputWeightParameterIndices;
		FAnimMultiPoseInertializationBlend BlendListMultiInertia;
		TArray<FAnimInertializationSource> PendingBlendListSources;
		TArray<TArray<EBoneTransform>> LastBlendListInputTransforms;
		TArray<INT32>			BlendListExcludedBonesScratch;
		FLOAT					LastBlendListUpdateDelta = 0.0f;
		TArray<FLOAT>			LastBlendListWeights;
		// Root reference transfer across a dominant input switch: outgoing snapshot and
		// per-input rebases into the current dominant input frame.
		UINT64					BlendListUpdateSerial = 0u;
		mutable BOOL32			bBlendListAlignmentPending = FALSE;
		INT32					PendingOldDominantInputIndex = -1;
		INT32					PendingNewDominantInputIndex = -1;
		UINT64					PendingBlendListAlignmentUpdateSerial = 0xFFFFFFFFFFFFFFFFull;
		mutable UINT64			BlendListAlignmentComputedUpdateSerial = 0xFFFFFFFFFFFFFFFFull;
		mutable FAnimRootMotionDelta BlendListAlignmentDelta;
		mutable Matrix4x4		PendingOutgoingRebaseTransform = Matrix4x4::Identity();
		mutable BOOL32			bHasPendingOutgoingRebase = FALSE;
		FAnimPose				PendingOutgoingPose;
		mutable TArray<Matrix4x4> InputRebaseTransformsScratch;
		mutable TArray<BOOL32>	InputRebaseValidScratch;
	};

	// Per-bone layer node: samples its clip on the game thread into a scratch pose and only
	// blends weighted bones into the base during evaluation.
	class FAnimNode_GraphLayer final : public FAnimNode_GraphBase
	{
	public:
		virtual BOOL32 Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
			, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
			, const ESkeletonAnimation* InNodeAnimation = nullptr
			, const FBoneContainer* InBoneContainer = nullptr) override;
		virtual void SetBoneLODDepth(INT32 InDepth) override;
		virtual void SetBoneContainer(const FBoneContainer* InBoneContainer) override;
		virtual void Update(const FAnimUpdateContext& InContext) override;
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;
		virtual void Pause() override;
		virtual void Resume() override;
		virtual void Stop() override;
		virtual void SetPlayRate(FLOAT InPlayRate) override;
		virtual void SetPositionSeconds(FLOAT InPositionSeconds) override;
		PE_NODISCARD virtual BOOL32 IsPlaying() const override;
		virtual void GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const override;
		virtual void CollectNotifyPlayers(FLOAT InWeight, TArray<FAnimNotifyPlayerRef>& OutPlayers) const override;

	private:
		void RebuildBoneMask();
		void UpdateScratch(BOOL32 bInApplyRootMotion);

	private:
		EAnimationClipPlayer	SourcePlayer;
		TArray<FLOAT>			BoneWeights;
		FAnimPose				ScratchPose;
		BOOL32					bLastRootMotionEnabled = FALSE;
	};

	// Additive delta node: samples source/reference clips in Update and applies the per-bone
	// delta during evaluation.
	class FAnimNode_GraphAdditive final : public FAnimNode_GraphBase
	{
	public:
		virtual BOOL32 Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
			, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
			, const ESkeletonAnimation* InNodeAnimation = nullptr
			, const FBoneContainer* InBoneContainer = nullptr) override;
		virtual void SetBoneLODDepth(INT32 InDepth) override;
		virtual void SetBoneContainer(const FBoneContainer* InBoneContainer) override;
		virtual void AppendRootMotionExcludedBones(const ESkeleton* InSkeleton
			, const FBoneContainer* InBoneContainer, TArray<INT32>& InOutPoseIndices) const override;
		virtual void Update(const FAnimUpdateContext& InContext) override;
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;
		virtual void Pause() override;
		virtual void Resume() override;
		virtual void Stop() override;
		virtual void SetPlayRate(FLOAT InPlayRate) override;
		virtual void SetPositionSeconds(FLOAT InPositionSeconds) override;
		PE_NODISCARD virtual BOOL32 IsPlaying() const override;
		virtual void GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const override;
		virtual void CollectNotifyPlayers(FLOAT InWeight, TArray<FAnimNotifyPlayerRef>& OutPlayers) const override;

	private:
		void RebuildBoneMask();
		void UpdateScratch(BOOL32 bInApplyRootMotion);

	private:
		EAnimationClipPlayer	SourcePlayer;
		EAnimationClipPlayer	ReferencePlayer;
		TArray<FLOAT>			BoneWeights;
		FAnimPose				ScratchPose;
		FAnimPose				ReferencePose;
		BOOL32					bLastRootMotionEnabled = FALSE;
	};

	// Blend-space source node: owns the sample players and forwards the graph lifecycle.
	class FAnimNode_GraphBlendSpace final : public FAnimNode_GraphBase
	{
	public:
		virtual BOOL32 Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
			, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
			, const ESkeletonAnimation* InNodeAnimation = nullptr
			, const FBoneContainer* InBoneContainer = nullptr) override;
		virtual BOOL32 BindBlendSpace(const EAnimBlendSpace* InBlendSpace
			, const TArray<const ESkeletonAnimation*>& InSampleAnimations) override;
		virtual void SetBoneLODDepth(INT32 InDepth) override;
		virtual void SetBoneContainer(const FBoneContainer* InBoneContainer) override;
		virtual void AppendRootMotionExcludedBones(const ESkeleton* InSkeleton
			, const FBoneContainer* InBoneContainer, TArray<INT32>& InOutPoseIndices) const override;
		virtual void Update(const FAnimUpdateContext& InContext) override;
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;
		virtual const ESkeletonAnimationClip* GetRootMotionClip() const override;
		virtual void Pause() override;
		virtual void Resume() override;
		virtual void Stop() override;
		virtual void SetPlayRate(FLOAT InPlayRate) override;
		virtual void SetPositionSeconds(FLOAT InPositionSeconds) override;
		PE_NODISCARD virtual BOOL32 IsPlaying() const override;
		virtual void GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const override;
		virtual void CollectNotifyPlayers(FLOAT InWeight, TArray<FAnimNotifyPlayerRef>& OutPlayers) const override;

	private:
		FAnimNode_BlendSpace	BlendSpaceNode;
		INT32					SampleXParameterIndex = -1;
		INT32					SampleYParameterIndex = -1;
	};

	// Aim-offset node: resolves the authored spine chain once and only updates angles per frame.
	class FAnimNode_GraphAimOffset final : public FAnimNode_GraphBase
	{
	public:
		virtual BOOL32 Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
			, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
			, const ESkeletonAnimation* InNodeAnimation = nullptr
			, const FBoneContainer* InBoneContainer = nullptr) override;
		virtual void SetInputPoseIndices(const TArray<INT32>& InInputPoseIndices) override;
		virtual void Update(const FAnimUpdateContext& InContext) override;
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;

	private:
		FAnimNode_AimOffset	AimNode;
		INT32				YawParameterIndex = -1;
		INT32				PitchParameterIndex = -1;
	};

	// Output is the graph result slot: plain passthrough of its first input.
	class FAnimNode_GraphOutput final : public FAnimNode_GraphBase
	{
	public:
		virtual BOOL32 Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
			, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
			, const ESkeletonAnimation* InNodeAnimation = nullptr
			, const FBoneContainer* InBoneContainer = nullptr) override;
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;
	};

	// Cross-frame pose cache save/restore. Save stores a dense skeleton snapshot; Restore
	// scatters it into the current compact container and never replays root motion.
	class FAnimNode_GraphCachedPose final : public FAnimNode_GraphBase
	{
	public:
		virtual BOOL32 Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
			, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
			, const ESkeletonAnimation* InNodeAnimation = nullptr
			, const FBoneContainer* InBoneContainer = nullptr) override;
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;

	private:
		BOOL32		bSave = FALSE;
		EString		CacheName;
	};

}
