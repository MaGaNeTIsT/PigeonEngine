#pragma once

#include <CoreMinimal.h>
#include <SkeletonAsset/SkeletonAsset.h>

#include <Animation/Core/AnimationTypes.h>

namespace PigeonEngine
{

	/*
	* Component-space root-motion extraction shared by the legacy clip path and graph nodes.
	*
	* The motion bone is locked to its reference local transform and the actor carries the
	* extracted delta, so a non-root motion bone (pelvis) is not double-applied. Deltas are
	* accumulated in component space; the caller converts them into world/parent space.
	*
	* On a REPEAT wrap the caller supplies the clip's final component transform. The seam
	* interval is then split into (previous -> end) + (start -> current), so a loop frame loses
	* no translation instead of being dropped.
	*/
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
		* Advances one frame. Returns FALSE on the first sample (no delta yet); OutLockedLocal
		* is still filled so the caller can keep the pose in place. InLooped takes the final
		* component transform for a REPEAT wrap; otherwise those arguments are ignored.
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
