#pragma once

#include <CoreMinimal.h>
#include <Animation/Core/AnimationTypes.h>
#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{

	class ESkeletonBinding;
	struct ESkeletonAnimationClip;
	struct FAnimPose;
	class ESkeleton;
	class FBoneContainer;

	/*
	* Pure root-motion channel math and clip sampling.
	*
	* Root motion is sampled from a clip's motion bone curves and a per-clip profile. The
	* clip's component-space transform at time zero is its canonical root reference: a pose
	* sampled at any time is converted to a root-relative pose by removing the channels the
	* profile assigns to root motion, and an advance samples interval deltas directly from
	* clip time. Looping, reverse playback and seeks are therefore functions of the clip
	* timeline, not of a previous evaluated pose or a runtime root lock.
	*/
	namespace EAnimRootMotion
	{
		struct FRigidTransform
		{
		public:
			Vector3		Position = Vector3::Zero();
			Quaternion	Rotation = Quaternion::Identity();
		};

		PE_NODISCARD Quaternion ExtractYawTwist(const Quaternion& InDeltaRotation, const Vector3& InUpAxis);
		/*
		* Extracts the root channel of InCurrent relative to InReference. Full translation and
		* full rotation together use the rigid reference-to-current transform; when channels
		* are filtered they are decoupled: translation uses the motion bone position delta
		* (projected for ground mode, with no rotation lever arm) and rotation uses either the
		* full orientation delta or its swing-twist yaw component around the profile up axis.
		*/
		PE_NODISCARD FRigidTransform ExtractRootTransform(const FAnimationRootMotionProfile& InProfile
			, const FRigidTransform& InReference, const FRigidTransform& InCurrent);
		PE_NODISCARD Matrix4x4 ToMatrix(const FRigidTransform& InTransform);
		PE_NODISCARD FRigidTransform FromMatrix(const Matrix4x4& InMatrix);

		// Delta helpers used by source nodes and pose blending/combination.
		PE_NODISCARD FAnimRootMotionDelta MakeDelta(const FRigidTransform& InTransform, BOOL32 bInHasDelta = TRUE);
		PE_NODISCARD FAnimRootMotionDelta ComposeDeltas(const FAnimRootMotionDelta& InFirst
			, const FAnimRootMotionDelta& InSecond);
		void BlendDeltas(const FAnimRootMotionDelta& InA, const FAnimRootMotionDelta& InB
			, FLOAT InAlpha, FAnimRootMotionDelta& OutDelta);
		// Two-input blend treating a missing delta as identity; used by the legacy Blender node.
		void BlendPoseRootMotion(const FAnimRootMotionDelta& InA, const FAnimRootMotionDelta& InB
			, FLOAT InAlpha, FAnimRootMotionDelta& OutDelta);
		void ResetWeightedBlend(FAnimRootMotionDelta& OutDelta, FLOAT& OutTotalWeight);
		void AddWeightedDelta(FAnimRootMotionDelta& InOutDelta, FLOAT& InOutTotalWeight
			, const FAnimRootMotionDelta& InDelta, FLOAT InWeight);

		/*
		* Samples the accumulated component-space delta for a sequence of clip time segments.
		* Each segment computes D(start)^-1 * D(end) where D is the absolute root transform
		* relative the clip's time-zero reference; segments compose in playback order.
		*/
		PE_NODISCARD BOOL32 SampleClipDelta(const ESkeletonBinding& InBinding, INT32 InClipIndex
			, const ESkeletonAnimationClip& InClip, const TArray<FAnimClipTimeSegment>& InSegments
			, FAnimRootMotionDelta& OutDelta);
		/*
		* Converts the raw motion bone in InOutPose to a root-relative transform. The caller
		* supplies the raw component-space motion bone transform sampled from the pose; the
		* reference is read from the binding's clip cache.
		*/
		PE_NODISCARD BOOL32 MakePoseRootRelative(const ESkeletonBinding& InBinding, INT32 InClipIndex
			, const ESkeletonAnimationClip& InClip, const ESkeleton* InSkeleton
			, const FBoneContainer* InBoneContainer, FAnimPose& InOutPose);
		/*
		* Converts a pose's configured motion bone to root-relative form using its current
		* component transform. Returns FALSE when the profile is disabled or the source bone is
		* unavailable in the current pose/container.
		*/
		PE_NODISCARD BOOL32 MakePoseRootRelative(const ESkeletonBinding& InBinding, INT32 InClipIndex
			, const ESkeletonAnimationClip& InClip, const ESkeleton* InSkeleton
			, const FBoneContainer* InBoneContainer, TArray<EBoneTransform>& InOutPose);
		/*
		* Appends the compact (or dense, without a valid container) motion-bone index of a
		* clip root-motion profile to InOutPoseIndices. Returns TRUE when an index was added.
		*/
		PE_NODISCARD BOOL32 AppendClipRootMotionBoneIndex(const ESkeletonBinding& InBinding
			, INT32 InClipIndex, const ESkeleton* InSkeleton, const FBoneContainer* InBoneContainer
			, TArray<INT32>& InOutPoseIndices);
		/*
		* Appends parentless skeleton bone indices. Pose blending/inertialization keeps these
		* root bones pinned; a non-root motion source bone (for example pelvis) is pose data and
		* must blend with its clip, because the extracted root motion lives in RootMotion.
		*/
		void AppendSkeletonRootBoneIndices(const ESkeleton* InSkeleton
			, const FBoneContainer* InBoneContainer, TArray<INT32>& InOutPoseIndices);
		/*
		* Aligns the incoming clip's root-relative frame to the outgoing pose at a clip switch.
		* Root-relative poses are anchored to each clip's own start reference; when a
		* root-motion clip hands off to a loop with a different reference pose, the horizontal
		* and yaw offset between the two motion bones must move the actor root instead of
		* sliding the mesh. OutDelta is the one-shot component-space root-motion correction
		* (horizontal translation + yaw only, with reference reset) and
		* OutPreviousPoseRebaseTransform re-expresses the outgoing pose in the incoming frame.
		* Returns FALSE when the alignment is negligible or the motion bone is unavailable.
		*/
		PE_NODISCARD BOOL32 ComputeClipSwitchRootAlignment(const ESkeleton& InSkeleton
			, const FBoneContainer* InBoneContainer, const FAnimPose& InPreviousPose
			, const FAnimPose& InCurrentPose, INT32 InMotionBoneIndex, const Vector3& InUpAxis
			, FAnimRootMotionDelta& OutDelta, Matrix4x4& OutPreviousPoseRebaseTransform);
		/*
		* Clip-profile wrapper around ComputeClipSwitchRootAlignment. Both clips must be
		* root-motion enabled and resolve to the same source bone and up axis; mismatched
		* profiles skip the transfer instead of mixing unrelated reference frames. Callers that
		* invoke this on every sampled blend-space frame pass bInLogMismatch = FALSE to avoid
		* repeating the warning.
		*/
		PE_NODISCARD BOOL32 ComputeClipSwitchRootAlignmentForClips(const ESkeleton& InSkeleton
			, const FBoneContainer* InBoneContainer
			, const struct ESkeletonAnimationClip* InPreviousClip
			, const struct ESkeletonAnimationClip* InCurrentClip
			, const FAnimPose& InPreviousPose, const FAnimPose& InCurrentPose
			, FAnimRootMotionDelta& OutDelta, Matrix4x4& OutPreviousPoseRebaseTransform
			, BOOL32 bInLogMismatch = TRUE);
		/*
		* Applies a component-space rigid right-delta to every root bone of InOutPose so the
		* whole pose is transformed by InTransform (M_bone -> M_bone * InTransform).
		*/
		void ApplyPoseComponentTransform(const ESkeleton& InSkeleton
			, const FBoneContainer* InBoneContainer, FAnimPose& InOutPose
			, const Matrix4x4& InTransform);
		// Same transform on a bare local-transform array (for inertialization source snapshots).
		void ApplyBoneTransformsComponentTransform(const ESkeleton& InSkeleton
			, const FBoneContainer* InBoneContainer, TArray<EBoneTransform>& InOutTransforms
			, const Matrix4x4& InTransform);
		// Removes parentless skeleton bones from a pose-index exclusion list so a rebase
		// carried on the skeleton root participates in blending/inertialization.
		void RemoveSkeletonRootBoneIndices(const ESkeleton& InSkeleton
			, const FBoneContainer* InBoneContainer, TArray<INT32>& InOutPoseIndices);
	}

}
