#pragma once

#include <CoreMinimal.h>

#include <Animation/Core/AnimationBoneContainer.h>
#include <Animation/Core/AnimationPose.h>
#include <Animation/Core/AnimationParameters.h>
#include <Animation/Core/SkeletonBinding.h>
#include <Animation/Graph/AnimationGraph.h>
#include <Animation/Graph/AnimationGraphNodes.h>
#include <Animation/Graph/AnimationGraphAimOffset.h>
#include <Animation/Graph/AnimationGraphBlendSpace.h>
#include <Animation/Graph/AnimationGraphLayers.h>
#include <Animation/Graph/AnimationGraphSlot.h>
#include <Animation/Graph/AnimationGraphTwoBoneIK.h>
#include <Animation/Graph/AnimationGraphRuntime.h>
#include <Animation/Graph/AnimationBuiltinGraph.h>
#include <Animation/Runtime/AnimationClipPlayer.h>
#include <Animation/Runtime/AnimMontageController.h>
#include <Animation/Runtime/AnimRootMotionController.h>
#include <Animation/MotionMatching/MotionDatabase.h>
#include <Animation/MotionMatching/AnimationTrajectory.h>
#include <Asset/SkeletonAsset/SkeletonAsset.h>
#include <Asset/AnimationAsset/AnimationAsset.h>

namespace PigeonEngine
{

	/*
	* Evaluation-owned state of an anim instance.
	*
	* Everything a pose node or the root-motion extractor reads during EvaluatePose lives
	* here: binding/bone container/parameters, the fixed graph and its players/nodes/pose
	* slots, the data-driven and built-in graph runtimes, the external graph context and its
	* storage, and the montage stack/controller. Advance (game thread) owns all writes and
	* node wiring; EvaluatePose is const and writes only mutable per-instance scratch plus the
	* caller's bone pool and explicit root-motion output. A worker may evaluate one proxy at a
	* time; the game thread waits before Advance/Commit and render snapshots.
	*
	* Value member of EAnimInstance on purpose: its address is what graph nodes, players and
	* context pointers keep. EAnimInstance is non-copyable/non-movable.
	*/
	struct FAnimInstanceProxy
	{
	public:
		ESkeletonBinding	Binding;
		FBoneContainer		BoneContainer;
		FAnimGraphInstance	Graph;
		FAnimParameterBlock	Parameters;

		EAnimationClipPlayer			ClipPlayer;
		EAnimationClipPlayer			PreviousClipPlayer;
		FAnimNode_SequencePlayer		CurrentClipNode;
		FAnimNode_SequencePlayer		PreviousClipNode;
		FAnimNode_BlendList				CrossFadeNode;
		FAnimNode_InertializedPose		InertializedBaseNode;
		FAnimInertializationBlend		BaseClipInertia;
		FAnimPose						BaseClipInertiaSourcePose;
		FAnimPose						BaseClipInertiaTargetPose;
		FAnimNode_BlendSpace			BlendSpaceNode;
		EAnimationClipPlayer			LayerClipPlayer;
		FAnimNode_SequencePlayer		LayerClipNode;
		FAnimNode_LayeredBlendPerBone	LayeredBlendNode;
		EAnimationClipPlayer			AdditiveClipPlayer;
		EAnimationClipPlayer			AdditiveReferenceClipPlayer;
		FAnimNode_AdditiveSequencePlayer AdditiveSequenceNode;
		FAnimNode_ApplyAdditive			AdditiveApplyNode;
		FAnimNode_AimOffset				AimOffsetNode;
		FAnimNode_ExternalPose			ExternalPoseNode;
		FAnimGraphRuntime				AnimGraphRuntime;
		FAnimationBuiltinGraph			BuiltinGraph;
		FAnimMontageController			MontageController;
		FAnimGraphExternalContext		GraphExternalContext;
		// Stable storage the external context points at for RetargetPose nodes.
		FAnimPose						GraphRetargetSourcePose;
		const ESkeleton*				GraphRetargetSourceSkeleton = nullptr;
		TUniquePtr<TAssetLease<ESkeletonAsset, ESkeletonAssetManager>> GraphRetargetSourceSkeletonLease;
		UINT32							GraphRetargetSourcePoseVersion = 0u;
		FAnimTrajectory					MotionMatchingTrajectory;
		BOOL32							bMotionMatchingInputValid = FALSE;
		FMotionDatabaseFeatureWeights	MotionMatchingWeightOverride;
		BOOL32							bMotionMatchingWeightOverrideValid = FALSE;
		FAnimNode_Slot					MontageSlotNode;
		FAnimNode_TwoBoneIK				TwoBoneIKNode;
		FAnimNode_Output				OutputNode;
		INT32							CurrentPoseIndex = -1;
		INT32							PreviousPoseIndex = -1;
		INT32							BlendPoseIndex = -1;
		INT32							InertializedBasePoseIndex = -1;
		INT32							BlendSpacePoseIndex = -1;
		INT32							LayerClipPoseIndex = -1;
		INT32							LayeredPoseIndex = -1;
		INT32							AdditivePoseIndex = -1;
		INT32							AdditiveAppliedPoseIndex = -1;
		INT32							AimPoseIndex = -1;
		INT32							ExternalPoseIndex = -1;
		INT32							MontageSlotPoseIndex = -1;
		INT32							IKPoseIndex = -1;
		INT32							OutputPoseIndex = -1;
		FAnimRootMotionController		RootMotionController;

	public:
		void Unbind();
	};

}
