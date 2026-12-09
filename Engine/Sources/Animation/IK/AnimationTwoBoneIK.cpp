#include <Animation/IK/AnimationTwoBoneIK.h>

#include <Animation/Core/AnimationPoseMath.h>

namespace PigeonEngine
{
	namespace
	{
		constexpr FLOAT TwoBoneIKEpsilon = 1.0e-4f;
	}

	BOOL32 FTwoBoneIKSolver::Solve(const ESkeleton& InSkeleton, const TArray<EBoneTransform>& InPose
		, const FTwoBoneIKSettings& InSettings, FTwoBoneIKResult& OutResult)
	{
		OutResult = FTwoBoneIKResult();
		const INT32 BoneNum = InPose.Num();
		if ((InSettings.UpperBoneIndex < 0) || (InSettings.UpperBoneIndex >= BoneNum)
			|| (InSettings.LowerBoneIndex < 0) || (InSettings.LowerBoneIndex >= BoneNum)
			|| (InSettings.EndBoneIndex < 0) || (InSettings.EndBoneIndex >= BoneNum))
		{
			return FALSE;
		}
		const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
		if ((InSettings.UpperBoneIndex >= Bones.Num())
			|| (InSettings.LowerBoneIndex >= Bones.Num())
			|| (InSettings.EndBoneIndex >= Bones.Num()))
		{
			return FALSE;
		}
		if ((!EMath::IsFinite(InSettings.TargetLocation.x)) || (!EMath::IsFinite(InSettings.TargetLocation.y))
			|| (!EMath::IsFinite(InSettings.TargetLocation.z))
			|| (!EMath::IsFinite(InSettings.PoleLocation.x)) || (!EMath::IsFinite(InSettings.PoleLocation.y))
			|| (!EMath::IsFinite(InSettings.PoleLocation.z)))
		{
			return FALSE;
		}
		// The analytic solution assumes the three joints form one chain.
		if ((Bones[InSettings.LowerBoneIndex].Parent != InSettings.UpperBoneIndex)
			|| (Bones[InSettings.EndBoneIndex].Parent != InSettings.LowerBoneIndex))
		{
			return FALSE;
		}

		const Vector3 UpperPosition = EAnimPoseMath::GetBoneComponentPosition(InSkeleton, InPose, InSettings.UpperBoneIndex);
		const Vector3 LowerPosition = EAnimPoseMath::GetBoneComponentPosition(InSkeleton, InPose, InSettings.LowerBoneIndex);
		const Vector3 EndPosition = EAnimPoseMath::GetBoneComponentPosition(InSkeleton, InPose, InSettings.EndBoneIndex);
		const FLOAT UpperLength = (LowerPosition - UpperPosition).Length();
		const FLOAT LowerLength = (EndPosition - LowerPosition).Length();
		if ((UpperLength <= TwoBoneIKEpsilon) || (LowerLength <= TwoBoneIKEpsilon))
		{
			return FALSE;
		}

		const Vector3 ToTarget = InSettings.TargetLocation - UpperPosition;
		const FLOAT TargetDistance = ToTarget.Length();
		if (TargetDistance <= TwoBoneIKEpsilon)
		{
			return FALSE;
		}
		const Vector3 Forward = ToTarget / TargetDistance;
		const FLOAT MaxReach = UpperLength + LowerLength - TwoBoneIKEpsilon;
		const FLOAT MinReach = EMath::Min(EMath::Abs(UpperLength - LowerLength) + TwoBoneIKEpsilon, MaxReach);
		const FLOAT ClampedDistance = EMath::Clamp(TargetDistance, MinReach, MaxReach);

		// Law of cosines: the angle between the upper bone and the target direction.
		const FLOAT CosUpperAngle = EMath::Clamp(
			((UpperLength * UpperLength) + (ClampedDistance * ClampedDistance) - (LowerLength * LowerLength))
			/ (2.0f * UpperLength * ClampedDistance), -1.0f, 1.0f);
		const FLOAT SinUpperAngle = EMath::Sqrt(EMath::Max(1.0f - (CosUpperAngle * CosUpperAngle), 0.0f));

		Vector3 PoleDirection = Vector3::Zero();
		if (InSettings.bUsePole != FALSE)
		{
			PoleDirection = InSettings.PoleLocation - UpperPosition;
			PoleDirection = PoleDirection - (Forward * Vector3::Dot(PoleDirection, Forward));
		}
		if (PoleDirection.Length() <= TwoBoneIKEpsilon)
		{
			// No usable pole: keep the current bend plane if there is one.
			PoleDirection = (LowerPosition - UpperPosition)
				- (Forward * Vector3::Dot(LowerPosition - UpperPosition, Forward));
		}
		if (PoleDirection.Length() <= TwoBoneIKEpsilon)
		{
			const Vector3 FallbackAxis = (EMath::Abs(Forward.z) < 0.9f) ? Vector3::ZVector() : Vector3::YVector();
			PoleDirection = Vector3::Cross(Forward, FallbackAxis);
		}
		PoleDirection = Vector3::Normalize(PoleDirection);

		const Vector3 DesiredLowerPosition = UpperPosition
			+ (Forward * (UpperLength * CosUpperAngle))
			+ (PoleDirection * (UpperLength * SinUpperAngle));
		const Vector3 DesiredEndPosition = UpperPosition + (Forward * ClampedDistance);

		const Quaternion UpperDelta = EAnimPoseMath::MakeShortestFromTo(LowerPosition - UpperPosition
			, DesiredLowerPosition - UpperPosition);
		const Quaternion UpperRotation = EAnimPoseMath::ApplyComponentDeltaToLocal(InSkeleton, InPose
			, InSettings.UpperBoneIndex, UpperPosition, UpperDelta);

		// Recompute the lower/end positions with the new upper rotation; the lower bone is a
		// child of the upper one, so its component matrix changes with the parent.
		TArray<EBoneTransform> WorkingPose;
		WorkingPose.SetNum(InPose.Num());
		for (INT32 BoneIndex = 0; BoneIndex < InPose.Num(); BoneIndex++)
		{
			WorkingPose[BoneIndex] = InPose[BoneIndex];
		}
		WorkingPose[InSettings.UpperBoneIndex].Rotation = UpperRotation;

		const Vector3 SolvedLowerPosition = EAnimPoseMath::GetBoneComponentPosition(
			InSkeleton, WorkingPose, InSettings.LowerBoneIndex);
		const Vector3 SolvedEndPosition = EAnimPoseMath::GetBoneComponentPosition(
			InSkeleton, WorkingPose, InSettings.EndBoneIndex);
		if ((SolvedEndPosition - SolvedLowerPosition).Length() <= TwoBoneIKEpsilon)
		{
			return FALSE;
		}
		const Quaternion LowerDelta = EAnimPoseMath::MakeShortestFromTo(SolvedEndPosition - SolvedLowerPosition
			, DesiredEndPosition - SolvedLowerPosition);
		const Quaternion LowerRotation = EAnimPoseMath::ApplyComponentDeltaToLocal(InSkeleton, WorkingPose
			, InSettings.LowerBoneIndex, SolvedLowerPosition, LowerDelta);

		OutResult.bSolved = TRUE;
		OutResult.UpperRotation = UpperRotation;
		OutResult.LowerRotation = LowerRotation;
		return TRUE;
	}

}
