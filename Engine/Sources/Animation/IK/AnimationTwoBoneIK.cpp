#include <Animation/IK/AnimationTwoBoneIK.h>

#include <Animation/Core/AnimationBoneContainer.h>
#include <Animation/Core/AnimationPoseMath.h>

namespace PigeonEngine
{
	namespace
	{
		constexpr FLOAT TwoBoneIKEpsilon = 1.0e-4f;

		Vector3 GetMatrixTranslation(const Matrix4x4& InMatrix)
		{
			return Vector3(InMatrix._41, InMatrix._42, InMatrix._43);
		}

		/*
		* Shared dense/compact solve. ResolveIndex maps a skeleton bone index to the pose slot
		* (compact slots are resolved through the container); GetComponentMatrix builds that
		* slot's component matrix. The chain is only three bones, so the parent chain is walked
		* once and the lower/end matrices are derived by two local multiplications.
		*/
		template <typename TResolveIndex, typename TGetComponentMatrix>
		BOOL32 SolveInternal(const ESkeleton& InSkeleton, const TArray<EBoneTransform>& InPose
			, const FTwoBoneIKSettings& InSettings, TResolveIndex ResolveIndex
			, TGetComponentMatrix GetComponentMatrix, FTwoBoneIKResult& OutResult)
		{
			OutResult = FTwoBoneIKResult();
			const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
			if ((InSettings.UpperBoneIndex < 0) || (InSettings.UpperBoneIndex >= Bones.Num())
				|| (InSettings.LowerBoneIndex < 0) || (InSettings.LowerBoneIndex >= Bones.Num())
				|| (InSettings.EndBoneIndex < 0) || (InSettings.EndBoneIndex >= Bones.Num()))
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
			const INT32 UpperIndex = ResolveIndex(InSettings.UpperBoneIndex);
			const INT32 LowerIndex = ResolveIndex(InSettings.LowerBoneIndex);
			const INT32 EndIndex = ResolveIndex(InSettings.EndBoneIndex);
			if ((UpperIndex < 0) || (UpperIndex >= InPose.Num())
				|| (LowerIndex < 0) || (LowerIndex >= InPose.Num())
				|| (EndIndex < 0) || (EndIndex >= InPose.Num()))
			{
				return FALSE;
			}

			const INT32 UpperParentIndex = Bones[InSettings.UpperBoneIndex].Parent;
			const INT32 UpperParentPoseIndex = ((UpperParentIndex >= 0) ? ResolveIndex(UpperParentIndex) : -1);
			Matrix4x4 ParentComponent = Matrix4x4::Identity();
			if ((UpperParentPoseIndex >= 0) && (UpperParentPoseIndex < InPose.Num()))
			{
				GetComponentMatrix(UpperParentPoseIndex, ParentComponent);
			}
			const Matrix4x4 UpperComponent = InPose[UpperIndex].ToMatrix4x4() * ParentComponent;
			const ETransform UpperTransform = ETransform::FromMatrix(UpperComponent);
			const Quaternion ParentRotation = Quaternion::Normalize(
				ETransform::FromMatrix(ParentComponent).GetRotation_Local());
			const Vector3 UpperPosition = GetMatrixTranslation(UpperComponent);
			const Vector3 UpperScaling = UpperTransform.GetScaling_Local();
			const Quaternion UpperComponentRotation = Quaternion::Normalize(
				UpperTransform.GetRotation_Local());
			const Matrix4x4 LowerComponent = InPose[LowerIndex].ToMatrix4x4() * UpperComponent;
			const Matrix4x4 EndComponent = InPose[EndIndex].ToMatrix4x4() * LowerComponent;
			const Vector3 LowerPosition = GetMatrixTranslation(LowerComponent);
			const Vector3 EndPosition = GetMatrixTranslation(EndComponent);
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
			const Quaternion NewUpperComponentRotation = Quaternion::Normalize(
				Quaternion::MultiplyQuaternion(UpperComponentRotation, UpperDelta));
			const Matrix4x4 NewUpperComponent = MakeMatrix4x4(UpperPosition
				, NewUpperComponentRotation, UpperScaling);
			const Matrix4x4 NewLowerComponent = InPose[LowerIndex].ToMatrix4x4() * NewUpperComponent;
			const Matrix4x4 NewEndComponent = InPose[EndIndex].ToMatrix4x4() * NewLowerComponent;
			const Vector3 SolvedLowerPosition = GetMatrixTranslation(NewLowerComponent);
			const Vector3 SolvedEndPosition = GetMatrixTranslation(NewEndComponent);
			if ((SolvedEndPosition - SolvedLowerPosition).Length() <= TwoBoneIKEpsilon)
			{
				return FALSE;
			}
			const Quaternion SolvedLowerRotation = Quaternion::Normalize(
				ETransform::FromMatrix(NewLowerComponent).GetRotation_Local());
			const Quaternion LowerDelta = EAnimPoseMath::MakeShortestFromTo(SolvedEndPosition - SolvedLowerPosition
				, DesiredEndPosition - SolvedLowerPosition);
			const Quaternion NewLowerComponentRotation = Quaternion::Normalize(
				Quaternion::MultiplyQuaternion(SolvedLowerRotation, LowerDelta));

			OutResult.UpperRotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
				NewUpperComponentRotation, Quaternion::Inverse(ParentRotation)));
			OutResult.LowerRotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
				NewLowerComponentRotation, Quaternion::Inverse(NewUpperComponentRotation)));
			OutResult.bSolved = TRUE;
			return TRUE;
		}
	}

	BOOL32 FTwoBoneIKSolver::Solve(const ESkeleton& InSkeleton, const TArray<EBoneTransform>& InPose
		, const FTwoBoneIKSettings& InSettings, FTwoBoneIKResult& OutResult)
	{
		auto ResolveIndex = [](INT32 InSkeletonIndex) -> INT32
		{
			return InSkeletonIndex;
		};
		auto GetComponentMatrix = [&InSkeleton, &InPose](INT32 InPoseIndex, Matrix4x4& OutMatrix) -> void
		{
			OutMatrix = EAnimPoseMath::GetBoneComponentMatrix(InSkeleton, InPose, InPoseIndex);
		};
		return SolveInternal(InSkeleton, InPose, InSettings, ResolveIndex, GetComponentMatrix, OutResult);
	}

	BOOL32 FTwoBoneIKSolver::Solve(const FBoneContainer& InBoneContainer, const ESkeleton& InSkeleton
		, const TArray<EBoneTransform>& InPose, const FTwoBoneIKSettings& InSettings
		, FTwoBoneIKResult& OutResult)
	{
		if ((!InBoneContainer.IsValid()) || (InPose.Num() != InBoneContainer.GetBoneNum()))
		{
			return FALSE;
		}
		auto ResolveIndex = [&InBoneContainer](INT32 InSkeletonIndex) -> INT32
		{
			return InBoneContainer.GetCompactBoneIndex(InSkeletonIndex);
		};
		auto GetComponentMatrix = [&InBoneContainer, &InPose](INT32 InPoseIndex, Matrix4x4& OutMatrix) -> void
		{
			OutMatrix = EAnimPoseMath::GetBoneComponentMatrix(InBoneContainer, InPose, InPoseIndex);
		};
		return SolveInternal(InSkeleton, InPose, InSettings, ResolveIndex, GetComponentMatrix, OutResult);
	}

}
