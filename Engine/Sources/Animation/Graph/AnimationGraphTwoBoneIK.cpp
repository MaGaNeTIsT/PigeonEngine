#include <Animation/Graph/AnimationGraphTwoBoneIK.h>

#include <Development/Profiler.h>

namespace PigeonEngine
{

	void FAnimNode_TwoBoneIK::SetInputPoseIndex(INT32 InPoseIndex)
	{
		InputPoseIndex = InPoseIndex;
	}

	INT32 FAnimNode_TwoBoneIK::GetInputPoseIndex() const
	{
		return InputPoseIndex;
	}

	void FAnimNode_TwoBoneIK::SetSettings(const FTwoBoneIKSettings& InSettings, FLOAT InWeight)
	{
		Settings = InSettings;
		Weight = EMath::Clamp(InWeight, 0.0f, 1.0f);
	}

	BOOL32 FAnimNode_TwoBoneIK::HasValidSettings() const
	{
		return (((Weight > 1.0e-4f)
			&& (Settings.UpperBoneIndex >= 0)
			&& (Settings.LowerBoneIndex >= 0)
			&& (Settings.EndBoneIndex >= 0)) ? TRUE : FALSE);
	}

	void FAnimNode_TwoBoneIK::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		if ((InContext.Poses) && (InputPoseIndex >= 0) && (InputPoseIndex < InContext.Poses->Num()))
		{
			OutPose.CopyFrom((*InContext.Poses)[InputPoseIndex]);
		}
		else
		{
			OutPose.Reset(0);
		}
		if (!HasValidSettings())
		{
			return;
		}
		ApplyTwoBoneIKToPose(InContext, Settings, Weight, OutPose);
	}

	BOOL32 ApplyTwoBoneIKToPose(const FAnimEvaluateContext& InContext
		, const FTwoBoneIKSettings& InSettings, FLOAT InWeight, FAnimPose& InOutPose)
	{
		const FLOAT Weight = EMath::Clamp(InWeight, 0.0f, 1.0f);
		if ((!InContext.Skeleton) || (Weight <= 1.0e-4f) || (InOutPose.LocalTransforms.Num() <= 0)
			|| (InSettings.UpperBoneIndex < 0) || (InSettings.LowerBoneIndex < 0)
			|| (InSettings.EndBoneIndex < 0))
		{
			return FALSE;
		}

		PE_PROFILE_SCOPE(PROFILER_SCOPE_ANIM_IK);
		FTwoBoneIKResult Result;
		const FBoneContainer* Container = ((InContext.BoneContainer) && (InContext.BoneContainer->IsValid()))
			? InContext.BoneContainer : nullptr;
		if (Container)
		{
			// The analytic solver walks skeleton parent chains and dense pose indices. Expand
			// the compact pose for this node, solve, then write the two rotations back into
			// the compact output. IK is a targeted late correction, so this is cheaper than
			// making every compact pose consumer skeleton-aware.
			const ESkeleton::EBonePart& Bones = InContext.Skeleton->GetBonePart();
			TArray<EBoneTransform> DensePose;
			DensePose.SetNum(Bones.Num());
			for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
			{
				const EBoneData& Bone = Bones[BoneIndex];
				DensePose[BoneIndex] = EBoneTransform(Bone.DefaultPosition, Bone.DefaultRotation, Bone.DefaultScaling);
			}
			for (INT32 CompactIndex = 0; CompactIndex < InOutPose.LocalTransforms.Num(); CompactIndex++)
			{
				const INT32 SkeletonIndex = Container->GetSkeletonBoneIndex(CompactIndex);
				if ((SkeletonIndex >= 0) && (SkeletonIndex < DensePose.Num()))
				{
					DensePose[SkeletonIndex] = InOutPose.LocalTransforms[CompactIndex];
				}
			}
			if (!FTwoBoneIKSolver::Solve(*InContext.Skeleton, DensePose, InSettings, Result))
			{
				return FALSE;
			}
			const INT32 UpperCompact = Container->GetCompactBoneIndex(InSettings.UpperBoneIndex);
			const INT32 LowerCompact = Container->GetCompactBoneIndex(InSettings.LowerBoneIndex);
			if ((UpperCompact < 0) || (LowerCompact < 0)
				|| (UpperCompact >= InOutPose.LocalTransforms.Num())
				|| (LowerCompact >= InOutPose.LocalTransforms.Num()))
			{
				return FALSE;
			}
			const Quaternion UpperOriginal = InOutPose.LocalTransforms[UpperCompact].Rotation;
			const Quaternion LowerOriginal = InOutPose.LocalTransforms[LowerCompact].Rotation;
			InOutPose.LocalTransforms[UpperCompact].Rotation = Quaternion::SLerp(UpperOriginal, Result.UpperRotation, Weight);
			InOutPose.LocalTransforms[LowerCompact].Rotation = Quaternion::SLerp(LowerOriginal, Result.LowerRotation, Weight);
			return TRUE;
		}

		if (!FTwoBoneIKSolver::Solve(*InContext.Skeleton, InOutPose.LocalTransforms, InSettings, Result))
		{
			return FALSE;
		}
		if ((InSettings.UpperBoneIndex >= InOutPose.LocalTransforms.Num())
			|| (InSettings.LowerBoneIndex >= InOutPose.LocalTransforms.Num()))
		{
			return FALSE;
		}
		const Quaternion UpperOriginal = InOutPose.LocalTransforms[InSettings.UpperBoneIndex].Rotation;
		const Quaternion LowerOriginal = InOutPose.LocalTransforms[InSettings.LowerBoneIndex].Rotation;
		InOutPose.LocalTransforms[InSettings.UpperBoneIndex].Rotation = Quaternion::SLerp(
			UpperOriginal, Result.UpperRotation, Weight);
		InOutPose.LocalTransforms[InSettings.LowerBoneIndex].Rotation = Quaternion::SLerp(
			LowerOriginal, Result.LowerRotation, Weight);
		return TRUE;
	}

}
