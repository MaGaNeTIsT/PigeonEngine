#pragma once

#include <CoreMinimal.h>

namespace PigeonEngine
{

	class ESkeletonAnimation;
	class ESkeletonAnimationAsset;
	class FAnimMontageStack;
	class EAnimationManager;

	/*
	* Tracks the animation resources one instance keeps alive for the asset manager's retire
	* checks. The holder list is rebuilt only on bind/clear/transition, not every frame.
	*/
	class FAnimAssetHolderTracker
	{
	public:
		FAnimAssetHolderTracker() = default;
		~FAnimAssetHolderTracker();
		FAnimAssetHolderTracker(const FAnimAssetHolderTracker&) = delete;
		FAnimAssetHolderTracker& operator=(const FAnimAssetHolderTracker&) = delete;

		void Refresh(const ESkeletonAnimation* InBaseResource
			, const TArray<const ESkeletonAnimationAsset*>& InBlendSpaceAssets
			, const FAnimMontageStack& InMontageStack);
		void Clear();

	private:
		void AddResource(const ESkeletonAnimation* InResource);

	private:
		TArray<const ESkeletonAnimation*>	HeldResources;
	};
}
