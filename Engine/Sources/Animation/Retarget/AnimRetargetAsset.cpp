#include <Animation/Retarget/AnimRetargetAsset.h>
#include <Animation/Retarget/AnimRetargetDetail.h>

#include <Animation/Core/AnimationPose.h>
#include <Asset/AnimationAsset/AnimationAsset.h>

namespace PigeonEngine
{
	void FAnimRetargetProfile::Reset()
	{
		SkeletonName = EString();
		Bones.Empty();
		Chains.Empty();
	}

	void FAnimRetargetPose::Reset()
	{
		SkeletonName = EString();
		Bones.Empty();
	}

	BOOL32 FAnimRetargetPose::BuildPose(const ESkeleton& InSkeleton, TArray<EBoneTransform>& OutPose
		, TArray<EString>* OutWarnings) const
	{
		const ESkeleton::EBonePart& BoneParts = InSkeleton.GetBonePart();
		OutPose.SetNum(BoneParts.Num());
		for (INT32 BoneIndex = 0; BoneIndex < BoneParts.Num(); BoneIndex++)
		{
			OutPose[BoneIndex] = EBoneTransform(BoneParts[BoneIndex].DefaultPosition
				, BoneParts[BoneIndex].DefaultRotation, BoneParts[BoneIndex].DefaultScaling);
		}
		for (INT32 PoseIndex = 0; PoseIndex < Bones.Num(); PoseIndex++)
		{
			const INT32 BoneIndex = AnimRetargetDetail::FindBoneIndex(InSkeleton, Bones[PoseIndex].BoneName);
			if (BoneIndex < 0)
			{
				if (OutWarnings)
				{
					OutWarnings->Add(EString(PE_TEXT("Retarget pose bone is missing from the skeleton: "))
						+ Bones[PoseIndex].BoneName);
				}
				continue;
			}
			OutPose[BoneIndex] = Bones[PoseIndex].Transform;
		}
		return TRUE;
	}

	BOOL32 FAnimRetargetPose::CaptureFromPose(const ESkeleton& InSkeleton
		, const TArray<EBoneTransform>& InPose, FLOAT InTolerance)
	{
		if (InPose.Num() != InSkeleton.GetBoneCount())
		{
			return FALSE;
		}
		Reset();
		SkeletonName = InSkeleton.GetSkeletonName();
		const ESkeleton::EBonePart& BoneParts = InSkeleton.GetBonePart();
		for (INT32 BoneIndex = 0; BoneIndex < BoneParts.Num(); BoneIndex++)
		{
			const EBoneTransform Bind(BoneParts[BoneIndex].DefaultPosition
				, BoneParts[BoneIndex].DefaultRotation, BoneParts[BoneIndex].DefaultScaling);
			if (AnimRetargetDetail::IsTransformNearlyEqual(Bind, InPose[BoneIndex], InTolerance) == FALSE)
			{
				FAnimRetargetPoseBone Bone;
				Bone.BoneName = BoneParts[BoneIndex].Name;
				Bone.Transform = InPose[BoneIndex];
				Bones.Add(Bone);
			}
		}
		return TRUE;
	}

	EAnimRetarget::EAnimRetarget()
	{
	}

	EAnimRetarget::~EAnimRetarget()
	{
	}

	BOOL32 EAnimRetarget::IsResourceValid() const
	{
		return IsValid();
	}

	BOOL32 EAnimRetarget::InitResource()
	{
		return TRUE;
	}

	void EAnimRetarget::ReleaseResource()
	{
		Reset();
	}

	void EAnimRetarget::Reset()
	{
		Name = EString();
		SourceSkeletonName = EString();
		TargetSkeletonName = EString();
		SourceProfile.Reset();
		TargetProfile.Reset();
		SourceRetargetPose.Reset();
		TargetRetargetPose.Reset();
		BoneMap.Empty();
		bRetargetRootMotion = TRUE;
		TargetRootMotionBoneName = EString();
		RootMotionScale = 0.0f;
		ComponentBasis = Quaternion::Identity();
		ComponentPositionBones.Empty();
		bAdditive = FALSE;
		bSyncReferenceTime = FALSE;
		SourceReferenceClipName = EString();
		TargetReferenceAnimationAssetName = EString();
		TargetReferenceClipName = EString();
		SourceJson = EString();
	}

	BOOL32 EAnimRetarget::IsValid() const
	{
		if ((SourceSkeletonName.Length() <= 0u) || (TargetSkeletonName.Length() <= 0u))
		{
			return FALSE;
		}
		if (RootMotionScale < 0.0f)
		{
			return FALSE;
		}
		TArray<EString> SourceNames;
		TArray<EString> TargetNames;
		for (INT32 MapIndex = 0; MapIndex < BoneMap.Num(); MapIndex++)
		{
			const FAnimRetargetBoneMapEntry& Entry = BoneMap[MapIndex];
			if ((Entry.SourceBoneName.Length() <= 0u) || (Entry.TargetBoneName.Length() <= 0u))
			{
				return FALSE;
			}
			for (INT32 ExistingIndex = 0; ExistingIndex < SourceNames.Num(); ExistingIndex++)
			{
				if (SourceNames[ExistingIndex] == Entry.SourceBoneName)
				{
					return FALSE;
				}
			}
			for (INT32 ExistingIndex = 0; ExistingIndex < TargetNames.Num(); ExistingIndex++)
			{
				if (TargetNames[ExistingIndex] == Entry.TargetBoneName)
				{
					return FALSE;
				}
			}
			SourceNames.Add(Entry.SourceBoneName);
			TargetNames.Add(Entry.TargetBoneName);
		}
		return TRUE;
	}

	BOOL32 EAnimRetarget::HasCompleteAdditiveSettings() const
	{
		if (bAdditive == FALSE)
		{
			return TRUE;
		}
		return ((SourceReferenceClipName.Length() > 0u)
			&& (TargetReferenceAnimationAssetName.Length() > 0u)
			&& (TargetReferenceClipName.Length() > 0u)) ? TRUE : FALSE;
	}

}
