#pragma once

#include <CoreMinimal.h>

namespace PigeonEngine
{

	class ESkeleton;

	/*
	* Maps the compact indices a pose uses to the skeleton's bone indices.
	*
	* The current implementation maps every skeleton bone one-to-one. The indirection lets a
	* pose hold a subset (LOD or retargeted bones) without changing node signatures.
	*/
	class FBoneContainer
	{
	public:
		// Full skeleton, identity mapping. Kept for callers that do not use LOD/retargeting.
		void Initialize(const ESkeleton* InSkeleton);
		// Active-mask subset. An empty mask means every bone. Roots and the parents of every
		// included bone are added automatically, so pose math and IK can always walk a
		// compact parent chain.
		void Initialize(const ESkeleton* InSkeleton, const TArray<BOOL32>& InActiveMask);
		void Reset();

		PE_NODISCARD BOOL32 IsValid() const;
		PE_NODISCARD INT32 GetBoneNum() const;
		PE_NODISCARD INT32 GetSkeletonBoneCount() const;
		PE_NODISCARD UINT32 GetVersion() const;
		// -1 when the compact slot / skeleton bone is not part of this container.
		PE_NODISCARD INT32 GetSkeletonBoneIndex(INT32 InCompactIndex) const;
		PE_NODISCARD INT32 GetCompactBoneIndex(INT32 InSkeletonIndex) const;
		// Parent compact index, or -1 for a root / an invalid compact index.
		PE_NODISCARD INT32 GetCompactParentIndex(INT32 InCompactIndex) const;
		// Contiguous form for the compact bone-to-root builder; both are parallel to the pose.
		PE_NODISCARD const TArray<INT32>& GetCompactToSkeletonIndices() const;
		PE_NODISCARD const TArray<INT32>& GetCompactParentIndices() const;

	private:
		const ESkeleton*	Skeleton = nullptr;
		TArray<INT32>		CompactToSkeleton;
		TArray<INT32>		SkeletonToCompact;
		TArray<INT32>		CompactParent;
		UINT32				Version = 0u;
	};

}
