#include <Animation/Graph/AnimationGraphAimOffset.h>

#include <Animation/Core/AnimationPoseMath.h>

#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{

	void FAnimNode_AimOffset::SetInputPoseIndex(INT32 InPoseIndex)
	{
		InputPoseIndex = InPoseIndex;
	}

	void FAnimNode_AimOffset::SetSettings(const FAimOffsetSettings& InSettings, FLOAT InWeight)
	{
		Settings = InSettings;
		Weight = EMath::Clamp(InWeight, 0.0f, 1.0f);
	}

	void FAnimNode_AimOffset::SetWeight(FLOAT InWeight)
	{
		Weight = EMath::Clamp(InWeight, 0.0f, 1.0f);
	}

	void FAnimNode_AimOffset::SetAngles(FLOAT InYawDegrees, FLOAT InPitchDegrees)
	{
		Settings.YawDegrees = InYawDegrees;
		Settings.PitchDegrees = InPitchDegrees;
	}

	BOOL32 FAnimNode_AimOffset::HasValidSettings() const
	{
		return (((Settings.BoneIndices.Num() > 0)
			&& (Settings.BoneIndices.Num() == Settings.BoneWeights.Num())) ? TRUE : FALSE);
	}

	FLOAT FAnimNode_AimOffset::GetWeight() const
	{
		return Weight;
	}

	void FAnimNode_AimOffset::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		const TArray<FAnimPose>* Poses = InContext.Poses;
		if ((!Poses) || (!InContext.Skeleton) || (InputPoseIndex < 0) || (InputPoseIndex >= Poses->Num()))
		{
			OutPose.Reset(0);
			return;
		}
		OutPose.CopyFrom((*Poses)[InputPoseIndex]);
		if ((Weight <= 1.0e-5f) || (!HasValidSettings()))
		{
			return;
		}

		const ESkeleton& Skeleton = *InContext.Skeleton;
		const FBoneContainer* Container = InContext.BoneContainer;
		if (Skeleton.GetBonePart().Num() <= 0)
		{
			return;
		}
		const FLOAT YawRadians = EMath::DegreesToRadians(Settings.YawDegrees);
		const FLOAT PitchRadians = EMath::DegreesToRadians(Settings.PitchDegrees);
		if ((EMath::Abs(YawRadians) <= 1.0e-6f) && (EMath::Abs(PitchRadians) <= 1.0e-6f))
		{
			return;
		}

		for (INT32 ChainIndex = 0; ChainIndex < Settings.BoneIndices.Num(); ChainIndex++)
		{
			const INT32 SkeletonBoneIndex = Settings.BoneIndices[ChainIndex];
			if ((SkeletonBoneIndex < 0) || (SkeletonBoneIndex >= Skeleton.GetBonePart().Num()))
			{
				continue;
			}
			const INT32 BoneIndex = (Container
				? Container->GetCompactBoneIndex(SkeletonBoneIndex) : SkeletonBoneIndex);
			if ((BoneIndex < 0) || (BoneIndex >= OutPose.LocalTransforms.Num()))
			{
				continue;
			}
			const FLOAT Alpha = EMath::Clamp(Weight * Settings.BoneWeights[ChainIndex], 0.0f, 1.0f);
			if (Alpha <= 1.0e-5f)
			{
				continue;
			}

			const Vector3 UpAxis = ((Settings.UpAxis.Length() > 1.0e-5f)
				? Vector3::Normalize(Settings.UpAxis) : Vector3::YVector());
			const Vector3 RightAxis = ((Settings.RightAxis.Length() > 1.0e-5f)
				? Vector3::Normalize(Settings.RightAxis) : Vector3::XVector());
			const Quaternion YawRotation = MakeQuaternion(UpAxis, YawRadians * Alpha);
			const Quaternion PitchRotation = MakeQuaternion(RightAxis, PitchRadians * Alpha);
			const Quaternion Delta = Quaternion::Normalize(Quaternion::MultiplyQuaternion(YawRotation, PitchRotation));

			// The pivot is the bone's current component-space position; the pose may already
			// contain the parent links' rotations from earlier chain entries.
			if (Container)
			{
				const Vector3 Pivot = EAnimPoseMath::GetBoneComponentPosition(
					*Container, OutPose.LocalTransforms, BoneIndex);
				OutPose.LocalTransforms[BoneIndex].Rotation = EAnimPoseMath::ApplyComponentDeltaToLocal(
					*Container, OutPose.LocalTransforms, BoneIndex, Pivot, Delta);
			}
			else
			{
				const Vector3 Pivot = EAnimPoseMath::GetBoneComponentPosition(
					Skeleton, OutPose.LocalTransforms, BoneIndex);
				OutPose.LocalTransforms[BoneIndex].Rotation = EAnimPoseMath::ApplyComponentDeltaToLocal(
					Skeleton, OutPose.LocalTransforms, BoneIndex, Pivot, Delta);
			}
		}
	}

}
