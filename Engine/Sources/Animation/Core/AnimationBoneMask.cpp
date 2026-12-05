#include <Animation/Core/AnimationBoneMask.h>

#include <Animation/Core/AnimationBoneContainer.h>

#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{

	BOOL32 FAnimBoneMask::Compile(const ESkeleton& InSkeleton, TArray<FLOAT>& OutWeights) const
	{
		const INT32 BoneNum = InSkeleton.GetBoneCount();
		OutWeights.SetNum(BoneNum);
		for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
		{
			OutWeights[BoneIndex] = 0.0f;
		}

		const FLOAT MaskWeight = EMath::Clamp(Weight, 0.0f, 1.0f);
		if (BoneNames.Num() <= 0)
		{
			for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
			{
				OutWeights[BoneIndex] = MaskWeight;
			}
			return TRUE;
		}

		INT32 MatchedBoneNum = 0;
		for (INT32 NameIndex = 0; NameIndex < BoneNames.Num(); NameIndex++)
		{
			USHORT BoneIndex = 0u;
			if (InSkeleton.GetBoneMapping().FindValue(BoneNames[NameIndex], BoneIndex)
				&& (static_cast<INT32>(BoneIndex) < BoneNum))
			{
				OutWeights[BoneIndex] = MaskWeight;
				MatchedBoneNum++;
			}
		}
		return ((MatchedBoneNum > 0) ? TRUE : FALSE);
	}

	BOOL32 FAnimBoneMask::Compile(const ESkeleton& InSkeleton, const FBoneContainer& InBoneContainer
		, TArray<FLOAT>& OutWeights) const
	{
		const INT32 BoneNum = InBoneContainer.GetBoneNum();
		OutWeights.SetNum(BoneNum);
		for (INT32 CompactIndex = 0; CompactIndex < BoneNum; CompactIndex++)
		{
			OutWeights[CompactIndex] = 0.0f;
		}

		const FLOAT MaskWeight = EMath::Clamp(Weight, 0.0f, 1.0f);
		if (BoneNames.Num() <= 0)
		{
			for (INT32 CompactIndex = 0; CompactIndex < BoneNum; CompactIndex++)
			{
				OutWeights[CompactIndex] = MaskWeight;
			}
			return TRUE;
		}

		INT32 MatchedBoneNum = 0;
		for (INT32 NameIndex = 0; NameIndex < BoneNames.Num(); NameIndex++)
		{
			USHORT SkeletonBoneIndex = 0u;
			if (InSkeleton.GetBoneMapping().FindValue(BoneNames[NameIndex], SkeletonBoneIndex))
			{
				MatchedBoneNum++;
				const INT32 CompactIndex = InBoneContainer.GetCompactBoneIndex(static_cast<INT32>(SkeletonBoneIndex));
				if ((CompactIndex >= 0) && (CompactIndex < BoneNum))
				{
					OutWeights[CompactIndex] = MaskWeight;
				}
			}
		}
		return ((MatchedBoneNum > 0) ? TRUE : FALSE);
	}

}
