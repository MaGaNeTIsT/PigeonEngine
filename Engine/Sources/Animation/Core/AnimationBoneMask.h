#pragma once

#include <CoreMinimal.h>

namespace PigeonEngine
{

	class ESkeleton;
	class FBoneContainer;

	/*
	* A bone-name mask compiled to per-bone weights against one skeleton.
	*
	* An empty name list means the full body. A list selects those bones and their authored
	* weight; a name that does not exist on the target skeleton is skipped. Compile returns
	* FALSE when a non-empty list matches nothing, so the caller can fall back to the full
	* body and log the authoring mistake instead of silently animating nothing.
	*/
	struct FAnimBoneMask
	{
	public:
		EString			Name;
		TArray<EString>	BoneNames;
		FLOAT			Weight = 1.0f;

	public:
		BOOL32 Compile(const ESkeleton& InSkeleton, TArray<FLOAT>& OutWeights) const;
		// Compact weights parallel to InBoneContainer. Empty mask still means the full
		// container body; a non-empty mask with no matching bone returns FALSE.
		BOOL32 Compile(const ESkeleton& InSkeleton, const FBoneContainer& InBoneContainer
			, TArray<FLOAT>& OutWeights) const;
	};

}
