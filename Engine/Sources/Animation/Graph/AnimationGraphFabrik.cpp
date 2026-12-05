#include <Animation/Graph/AnimationGraphFabrik.h>

#include <Development/Profiler.h>

namespace PigeonEngine
{

	void FAnimNode_Fabrik::SetInputPoseIndex(INT32 InPoseIndex)
	{
		InputPoseIndex = InPoseIndex;
	}

	INT32 FAnimNode_Fabrik::GetInputPoseIndex() const
	{
		return InputPoseIndex;
	}

	void FAnimNode_Fabrik::SetSettings(const FFabrikSettings& InSettings, FLOAT InWeight)
	{
		Settings = InSettings;
		Weight = EMath::Clamp(InWeight, 0.0f, 1.0f);
	}

	BOOL32 FAnimNode_Fabrik::HasValidSettings() const
	{
		if ((Weight <= 1.0e-4f) || (Settings.ChainBoneIndices.Num() < 2))
		{
			return FALSE;
		}
		for (INT32 BoneIndex = 0; BoneIndex < Settings.ChainBoneIndices.Num(); BoneIndex++)
		{
			if (Settings.ChainBoneIndices[BoneIndex] < 0)
			{
				return FALSE;
			}
		}
		return TRUE;
	}

	void FAnimNode_Fabrik::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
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
		ApplyFabrikToPose(InContext, Settings, Weight, OutPose);
	}

	BOOL32 ApplyFabrikToPose(const FAnimEvaluateContext& InContext
		, const FFabrikSettings& InSettings, FLOAT InWeight, FAnimPose& InOutPose)
	{
		const FLOAT Weight = EMath::Clamp(InWeight, 0.0f, 1.0f);
		if ((!InContext.Skeleton) || (Weight <= 1.0e-4f) || (InOutPose.LocalTransforms.Num() <= 0)
			|| (InSettings.ChainBoneIndices.Num() < 2))
		{
			return FALSE;
		}

		PE_PROFILE_SCOPE(PROFILER_SCOPE_ANIM_IK);
		const FBoneContainer* Container = ((InContext.BoneContainer) && (InContext.BoneContainer->IsValid()))
			? InContext.BoneContainer : nullptr;
		FFabrikResult Result;
		if (Container)
		{
			// IK is a late correction; expand the compact pose, solve in skeleton space, then
			// write only the chain rotations back.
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
			if (!FFabrikSolver::Solve(*InContext.Skeleton, DensePose, InSettings, Result))
			{
				return FALSE;
			}
			BOOL32 bWroteRotation = FALSE;
			for (INT32 JointIndex = 0; JointIndex < Result.LocalRotations.Num(); JointIndex++)
			{
				const INT32 CompactIndex = Container->GetCompactBoneIndex(InSettings.ChainBoneIndices[JointIndex]);
				if ((CompactIndex < 0) || (CompactIndex >= InOutPose.LocalTransforms.Num()))
				{
					continue;
				}
				const Quaternion Original = InOutPose.LocalTransforms[CompactIndex].Rotation;
				InOutPose.LocalTransforms[CompactIndex].Rotation = Quaternion::SLerp(
					Original, Result.LocalRotations[JointIndex], Weight);
				bWroteRotation = TRUE;
			}
			return bWroteRotation;
		}

		if (!FFabrikSolver::Solve(*InContext.Skeleton, InOutPose.LocalTransforms, InSettings, Result))
		{
			return FALSE;
		}
		BOOL32 bWroteRotation = FALSE;
		for (INT32 JointIndex = 0; JointIndex < Result.LocalRotations.Num(); JointIndex++)
		{
			const INT32 BoneIndex = InSettings.ChainBoneIndices[JointIndex];
			if ((BoneIndex < 0) || (BoneIndex >= InOutPose.LocalTransforms.Num()))
			{
				continue;
			}
			const Quaternion Original = InOutPose.LocalTransforms[BoneIndex].Rotation;
			InOutPose.LocalTransforms[BoneIndex].Rotation = Quaternion::SLerp(
				Original, Result.LocalRotations[JointIndex], Weight);
			bWroteRotation = TRUE;
		}
		return bWroteRotation;
	}

}
