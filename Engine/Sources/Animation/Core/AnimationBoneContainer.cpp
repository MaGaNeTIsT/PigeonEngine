#include <Animation/Core/AnimationBoneContainer.h>

#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{

	void FBoneContainer::Initialize(const ESkeleton* InSkeleton)
	{
		TArray<BOOL32> AllActive;
		Initialize(InSkeleton, AllActive);
	}

	void FBoneContainer::Initialize(const ESkeleton* InSkeleton, const TArray<BOOL32>& InActiveMask)
	{
		Reset();
		if ((!InSkeleton) || (InSkeleton->GetBoneCount() <= 0))
		{
			return;
		}

		Skeleton = InSkeleton;
		const ESkeleton::EBonePart& Bones = InSkeleton->GetBonePart();
		const INT32 BoneNum = Bones.Num();
		if (BoneNum <= 0)
		{
			return;
		}

		// Start from the requested mask; an empty mask means every bone. Roots are always
		// included so a container can never produce a pose with no component-space anchor.
		TArray<BOOL32> Included;
		Included.SetNum(BoneNum);
		const BOOL32 bUseMask = ((InActiveMask.Num() == BoneNum) ? TRUE : FALSE);
		for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
		{
			BOOL32 bInclude = ((bUseMask) ? (InActiveMask[BoneIndex] != FALSE) : TRUE);
			if (Bones[BoneIndex].Parent < 0)
			{
				bInclude = TRUE;
			}
			Included[BoneIndex] = (bInclude ? TRUE : FALSE);
		}

		// Parent closure: an active child needs every ancestor in the compact pose for
		// EAnimPoseMath/IK/Aim to walk a complete chain.
		for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
		{
			if (!Included[BoneIndex])
			{
				continue;
			}
			INT32 ParentIndex = Bones[BoneIndex].Parent;
			INT32 Guard = 0;
			while ((ParentIndex >= 0) && (ParentIndex < BoneNum) && (Guard < 1024))
			{
				Included[ParentIndex] = TRUE;
				ParentIndex = Bones[ParentIndex].Parent;
				Guard += 1;
			}
		}

		SkeletonToCompact.SetNum(BoneNum);
		for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
		{
			SkeletonToCompact[BoneIndex] = -1;
		}
		for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
		{
			if (!Included[BoneIndex])
			{
				continue;
			}
			const INT32 CompactIndex = CompactToSkeleton.Num();
			CompactToSkeleton.Add(BoneIndex);
			SkeletonToCompact[BoneIndex] = CompactIndex;
		}

		CompactParent.SetNum(CompactToSkeleton.Num());
		for (INT32 CompactIndex = 0; CompactIndex < CompactToSkeleton.Num(); CompactIndex++)
		{
			const INT32 SkeletonIndex = CompactToSkeleton[CompactIndex];
			const INT32 ParentSkeletonIndex = Bones[SkeletonIndex].Parent;
			CompactParent[CompactIndex] = ((ParentSkeletonIndex >= 0) && (ParentSkeletonIndex < BoneNum))
				? SkeletonToCompact[ParentSkeletonIndex] : -1;
		}
	}

	void FBoneContainer::Reset()
	{
		Skeleton = nullptr;
		CompactToSkeleton.Empty();
		SkeletonToCompact.Empty();
		CompactParent.Empty();
		// Reset is an invalidation even when the object address stays the same; caches keyed
		// by pointer + version must see the change.
		Version += 1u;
	}

	BOOL32 FBoneContainer::IsValid() const
	{
		return ((Skeleton != nullptr) && (CompactToSkeleton.Num() > 0)) ? TRUE : FALSE;
	}

	INT32 FBoneContainer::GetBoneNum() const
	{
		return CompactToSkeleton.Num();
	}

	INT32 FBoneContainer::GetSkeletonBoneCount() const
	{
		return (Skeleton ? Skeleton->GetBoneCount() : 0);
	}

	UINT32 FBoneContainer::GetVersion() const
	{
		return Version;
	}

	INT32 FBoneContainer::GetSkeletonBoneIndex(INT32 InCompactIndex) const
	{
		if ((InCompactIndex < 0) || (InCompactIndex >= CompactToSkeleton.Num()))
		{
			return -1;
		}
		return CompactToSkeleton[InCompactIndex];
	}

	INT32 FBoneContainer::GetCompactBoneIndex(INT32 InSkeletonIndex) const
	{
		if ((InSkeletonIndex < 0) || (InSkeletonIndex >= SkeletonToCompact.Num()))
		{
			return -1;
		}
		return SkeletonToCompact[InSkeletonIndex];
	}

	INT32 FBoneContainer::GetCompactParentIndex(INT32 InCompactIndex) const
	{
		if ((InCompactIndex < 0) || (InCompactIndex >= CompactParent.Num()))
		{
			return -1;
		}
		return CompactParent[InCompactIndex];
	}

	const TArray<INT32>& FBoneContainer::GetCompactToSkeletonIndices() const
	{
		return CompactToSkeleton;
	}

	const TArray<INT32>& FBoneContainer::GetCompactParentIndices() const
	{
		return CompactParent;
	}

}
