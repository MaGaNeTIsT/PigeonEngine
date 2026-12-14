#include <Animation/IK/AnimationFootPlacement.h>

#include <Animation/Core/AnimationPose.h>
#include <Animation/Core/AnimationPoseMath.h>
#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{

	BOOL32 ResolveFootLockChain(const ESkeleton& InSkeleton, INT32 InEndBoneIndex
		, INT32& OutUpperBoneIndex, INT32& OutLowerBoneIndex, INT32& OutEndBoneIndex)
	{
		OutUpperBoneIndex = -1;
		OutLowerBoneIndex = -1;
		OutEndBoneIndex = -1;
		const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
		if ((InEndBoneIndex < 0) || (InEndBoneIndex >= Bones.Num()))
		{
			return FALSE;
		}
		const INT32 LowerIndex = static_cast<INT32>(Bones[InEndBoneIndex].Parent);
		if ((LowerIndex < 0) || (LowerIndex >= Bones.Num()))
		{
			return FALSE;
		}
		const INT32 UpperIndex = static_cast<INT32>(Bones[LowerIndex].Parent);
		if ((UpperIndex < 0) || (UpperIndex >= Bones.Num()))
		{
			return FALSE;
		}
		OutUpperBoneIndex = UpperIndex;
		OutLowerBoneIndex = LowerIndex;
		OutEndBoneIndex = InEndBoneIndex;
		return TRUE;
	}

	void AdvanceFootLockTarget(Vector3& InOutTarget, const FAnimRootMotionDelta& InRootMotion)
	{
		if (InRootMotion.bHasDelta == FALSE)
		{
			return;
		}
		// The actor applies this delta after evaluation; move the component-local target the
		// opposite way so the foot stays planted in world space.
		const Vector3 Unrotated = InOutTarget - InRootMotion.DeltaPosition;
		InOutTarget = QuaternionTransformVector(Quaternion::Inverse(InRootMotion.DeltaRotation), Unrotated);
	}

	BOOL32 ResolveFootGroundHeight(FLOAT InReferenceHeight, FLOAT InGroundHeight
		, FLOAT InMaxStep, FLOAT& OutHeight)
	{
		OutHeight = InReferenceHeight;
		if ((!EMath::IsFinite(InReferenceHeight)) || (!EMath::IsFinite(InGroundHeight))
			|| (!EMath::IsFinite(InMaxStep)) || (InMaxStep < 0.0f))
		{
			return FALSE;
		}
		if (EMath::Abs(InGroundHeight - InReferenceHeight) > InMaxStep)
		{
			return FALSE;
		}
		OutHeight = InGroundHeight;
		return TRUE;
	}

	FLOAT ResolveFootPlacementPelvisOffset(FLOAT InDesiredOffset, FLOAT InMaxOffset)
	{
		if ((!EMath::IsFinite(InDesiredOffset)) || (!EMath::IsFinite(InMaxOffset))
			|| (InMaxOffset < 0.0f))
		{
			return 0.0f;
		}
		return EMath::Clamp(InDesiredOffset, -InMaxOffset, InMaxOffset);
	}

	Quaternion ResolveFootRollDelta(const Vector3& InFootUpAxis, const Vector3& InGroundNormal
		, FLOAT InMaxRollRadians)
	{
		const FLOAT UpLength = InFootUpAxis.Length();
		const FLOAT NormalLength = InGroundNormal.Length();
		if ((UpLength <= 1.0e-4f) || (NormalLength <= 1.0e-4f)
			|| (!EMath::IsFinite(UpLength)) || (!EMath::IsFinite(NormalLength))
			|| (!EMath::IsFinite(InMaxRollRadians)) || (InMaxRollRadians <= 0.0f))
		{
			return Quaternion::Identity();
		}
		const Vector3 FootUp = InFootUpAxis / UpLength;
		const Vector3 GroundNormal = InGroundNormal / NormalLength;
		Quaternion Delta = EAnimPoseMath::MakeShortestFromTo(FootUp, GroundNormal);
		const FLOAT RollAngle = ::acosf(EMath::Clamp(Vector3::Dot(FootUp, GroundNormal)
			, -1.0f, 1.0f));
		if (RollAngle > InMaxRollRadians)
		{
			Delta = Quaternion::SLerp(Quaternion::Identity(), Delta
				, InMaxRollRadians / RollAngle);
		}
		return Quaternion::Normalize(Delta);
	}

}
