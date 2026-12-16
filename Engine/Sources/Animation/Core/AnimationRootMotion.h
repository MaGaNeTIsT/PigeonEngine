#pragma once

#include <CoreMinimal.h>
#include <SkeletonAsset/SkeletonAsset.h>

#include <Animation/Core/AnimationTypes.h>

namespace PigeonEngine
{

	/*
	* Component-space root-motion extraction shared by the legacy clip path and graph nodes.
	*
	* The motion bone is locked to a caller-selected reference local transform and the actor
	* carries the extracted delta, so a non-root motion bone (pelvis) is not double-applied.
	* Deltas are accumulated in component space; the caller converts them into world/parent
	* space. Supported reference locks mirror the usual root-motion root-lock modes:
	*
	*   FIRST_FRAME: lock the pose motion bone to the first sampled animation transform and
	*                start actor motion at zero delta (no static bind-to-pose teleport).
	*   REF_POSE:    lock the pose motion bone to the skeleton bind local transform; the first
	*                delta includes bind-to-first-pose motion, matching bind-mesh bounds.
	*   ZERO:        lock the pose motion bone local transform to identity.
	*
	* On a REPEAT wrap the caller supplies the clip's final component transform. The seam
	* interval is then split into (previous -> end) + (start -> current), so a loop frame loses
	* no translation instead of being dropped.
	*/
	namespace EAnimRootMotion
	{
		inline BOOL32 GetBoneComponentTransformFromLocal(const ESkeleton& InSkeleton, INT32 InBoneIndex
			, const EBoneTransform& InLocal, Vector3& OutComponentPosition
			, Quaternion& OutComponentRotation)
		{
			const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
			if ((InBoneIndex < 0) || (InBoneIndex >= Bones.Num()))
			{
				return FALSE;
			}
			Matrix4x4 ComponentMatrix = MakeMatrix4x4(InLocal.Position, InLocal.Rotation, InLocal.Scaling);
			Quaternion Rotation = InLocal.Rotation;
			INT32 Current = static_cast<INT32>(Bones[InBoneIndex].Parent);
			INT32 Guard = 0;
			while ((Current >= 0) && (Current < Bones.Num()) && (Guard++ < 1024))
			{
				const EBoneData& CurrentBone = Bones[Current];
				ComponentMatrix = ComponentMatrix * MakeMatrix4x4(CurrentBone.DefaultPosition
					, CurrentBone.DefaultRotation, CurrentBone.DefaultScaling);
				Rotation = Quaternion::MultiplyQuaternion(Rotation, CurrentBone.DefaultRotation);
				Current = static_cast<INT32>(CurrentBone.Parent);
			}
			OutComponentPosition = Vector3(ComponentMatrix._41, ComponentMatrix._42, ComponentMatrix._43);
			OutComponentRotation = Quaternion::Normalize(Rotation);
			return TRUE;
		}

		inline BOOL32 GetBoneBindComponentTransform(const ESkeleton& InSkeleton, INT32 InBoneIndex
			, EBoneTransform& OutLocal, Vector3& OutComponentPosition, Quaternion& OutComponentRotation)
		{
			const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
			if ((InBoneIndex < 0) || (InBoneIndex >= Bones.Num()))
			{
				return FALSE;
			}
			const EBoneData& Bone = Bones[InBoneIndex];
			OutLocal = EBoneTransform(Bone.DefaultPosition, Bone.DefaultRotation, Bone.DefaultScaling);
			return GetBoneComponentTransformFromLocal(InSkeleton, InBoneIndex, OutLocal
				, OutComponentPosition, OutComponentRotation);
		}
	}

	struct FAnimRootMotionExtractor
	{
	public:
		void Reset()
		{
			ReferenceLocal = EBoneTransform::Identity();
			PreviousComponentPosition = Vector3::Zero();
			PreviousComponentRotation = Quaternion::Identity();
			bHasReference = FALSE;
		}

		PE_NODISCARD BOOL32 HasReference() const
		{
			return bHasReference;
		}

		void Begin(const EBoneTransform& InLocal, const Vector3& InComponentPosition
			, const Quaternion& InComponentRotation)
		{
			ReferenceLocal = InLocal;
			PreviousComponentPosition = InComponentPosition;
			PreviousComponentRotation = Quaternion::Normalize(InComponentRotation);
			bHasReference = TRUE;
		}

		/*
		* Advances one frame from the reference selected by Begin. When the reference is the
		* current pose the first sample has no delta and returns FALSE; when the reference is a
		* different lock transform (RefPose/Zero) the first sample carries the lock-to-current
		* delta. OutLockedLocal is always filled from the reference local transform. InLooped
		* takes the final component transform for a REPEAT wrap; otherwise those arguments are
		* ignored.
		*/
		BOOL32 Advance(const EBoneTransform& InLocal, const Vector3& InComponentPosition
			, const Quaternion& InComponentRotation, BOOL32 InLooped
			, const Vector3& InLoopEndPosition, const Quaternion& InLoopEndRotation
			, const Vector3& InLoopStartPosition, const Quaternion& InLoopStartRotation
			, EBoneTransform& OutLockedLocal, FAnimRootMotionDelta& OutDelta)
		{
			OutDelta = FAnimRootMotionDelta();
			if (bHasReference == FALSE)
			{
				Begin(InLocal, InComponentPosition, InComponentRotation);
				OutLockedLocal = ReferenceLocal;
				OutLockedLocal.Scaling = InLocal.Scaling;
				return FALSE;
			}
			OutLockedLocal = ReferenceLocal;
			// Root motion owns translation/rotation; the authored motion-bone scale stays.
			OutLockedLocal.Scaling = InLocal.Scaling;
			const Quaternion CurrentRotation = Quaternion::Normalize(InComponentRotation);
			Vector3 DeltaPosition;
			Quaternion DeltaRotation;
			if (InLooped != FALSE)
			{
				// The post-seam term starts at the clip's time-0 pose, not at the selection/begin
				// pose: a MotionMatching seek can begin mid-clip, but a REPEAT wrap always
				// restarts at 0. Each segment is a rigid transform delta (position includes the
				// rotation lever arm), so a rotated pelvis does not pivot around the actor origin.
				const Quaternion PreRotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
					Quaternion::Inverse(PreviousComponentRotation), InLoopEndRotation));
				const Vector3 PrePosition = InLoopEndPosition
					- QuaternionTransformVector(PreRotation, PreviousComponentPosition);
				const Quaternion PostRotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
					Quaternion::Inverse(InLoopStartRotation), CurrentRotation));
				const Vector3 PostPosition = InComponentPosition
					- QuaternionTransformVector(PostRotation, InLoopStartPosition);
				// Apply the pre-seam delta first, then the post-seam delta.
				DeltaRotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(PreRotation, PostRotation));
				DeltaPosition = QuaternionTransformVector(PostRotation, PrePosition) + PostPosition;
			}
			else
			{
				DeltaRotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
					Quaternion::Inverse(PreviousComponentRotation), CurrentRotation));
				DeltaPosition = InComponentPosition
					- QuaternionTransformVector(DeltaRotation, PreviousComponentPosition);
			}
			PreviousComponentPosition = InComponentPosition;
			PreviousComponentRotation = CurrentRotation;

			const FLOAT PositionLengthSq = (DeltaPosition.x * DeltaPosition.x)
				+ (DeltaPosition.y * DeltaPosition.y) + (DeltaPosition.z * DeltaPosition.z);
			// |w| is 1 for identity (or a +/- quaternion pair); a 180-degree delta has w == 0.
			if ((PositionLengthSq > 1.0e-10f) || (EMath::Abs(DeltaRotation.w) < 0.999999f))
			{
				OutDelta.DeltaPosition = DeltaPosition;
				OutDelta.DeltaRotation = DeltaRotation;
				OutDelta.bHasDelta = TRUE;
			}
			return TRUE;
		}

	private:
		EBoneTransform	ReferenceLocal;
		Vector3			PreviousComponentPosition;
		Quaternion		PreviousComponentRotation;
		BOOL32			bHasReference = FALSE;
	};

}
