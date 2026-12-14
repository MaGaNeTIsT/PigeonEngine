#include <Animation/Runtime/AnimAssetHolderTracker.h>

#include <Animation/Graph/AnimationGraphSlot.h>
#include <Animation/Runtime/AnimationMontage.h>
#include <AnimationAsset/AnimationAsset.h>

namespace PigeonEngine
{

	FAnimAssetHolderTracker::~FAnimAssetHolderTracker()
	{
		Clear();
	}

	void FAnimAssetHolderTracker::AddResource(const ESkeletonAnimation* InResource)
	{
		if ((InResource) && (HeldResources.Find(InResource) == static_cast<UINT32>(-1)))
		{
			HeldResources.Add(InResource);
		}
	}

	void FAnimAssetHolderTracker::Refresh(const ESkeletonAnimation* InBaseResource
		, const TArray<const ESkeletonAnimationAsset*>& InBlendSpaceAssets
		, const FAnimMontageStack& InMontageStack)
	{
		TArray<const ESkeletonAnimation*> NewResources;
		auto Collect = [&NewResources](const ESkeletonAnimation* InResource) -> void
		{
			if ((InResource) && (NewResources.Find(InResource) == static_cast<UINT32>(-1)))
			{
				NewResources.Add(InResource);
			}
		};
		Collect(InBaseResource);
		for (INT32 AssetIndex = 0; AssetIndex < InBlendSpaceAssets.Num(); AssetIndex++)
		{
			if (InBlendSpaceAssets[AssetIndex])
			{
				Collect(InBlendSpaceAssets[AssetIndex]->GetStoragedResource());
			}
		}
		for (INT32 MontageIndex = 0; MontageIndex < InMontageStack.GetMontageNum(); MontageIndex++)
		{
			if (const EAnimMontageInstance* Montage = InMontageStack.GetMontageAt(MontageIndex))
			{
				Collect(Montage->GetBoundAnimation());
				Collect(Montage->GetOutgoingBoundAnimation());
			}
		}
		EAnimationManager* Manager = EAnimationManager::GetManagerSingleton();
		for (INT32 OldIndex = 0; OldIndex < HeldResources.Num(); OldIndex++)
		{
			const ESkeletonAnimation* OldResource = HeldResources[OldIndex];
			if ((OldResource) && (NewResources.Find(OldResource) == static_cast<UINT32>(-1)))
			{
				Manager->RemoveAnimationAssetHolder(OldResource);
			}
		}
		for (INT32 NewIndex = 0; NewIndex < NewResources.Num(); NewIndex++)
		{
			if (HeldResources.Find(NewResources[NewIndex]) == static_cast<UINT32>(-1))
			{
				Manager->AddAnimationAssetHolder(NewResources[NewIndex]);
			}
		}
		HeldResources.SetNum(NewResources.Num());
		for (INT32 Index = 0; Index < NewResources.Num(); Index++)
		{
			HeldResources[Index] = NewResources[Index];
		}
	}

	void FAnimAssetHolderTracker::Clear()
	{
		EAnimationManager* Manager = EAnimationManager::GetManagerSingleton();
		for (INT32 Index = 0; Index < HeldResources.Num(); Index++)
		{
			if (HeldResources[Index])
			{
				Manager->RemoveAnimationAssetHolder(HeldResources[Index]);
			}
		}
		HeldResources.SetNum(0);
	}

}
