#pragma once

#include <CoreMinimal.h>
#include <Animation/Core/AnimationRootMotion.h>

namespace PigeonEngine
{

	/*
	* Root-motion state owned separately from the instance. Compute/apply logic still lives on
	* EAnimInstance until the controller extraction is completed; this keeps the extraction
	* incremental and the public API unchanged.
	*/
	class FAnimRootMotionController
	{
	public:
		FAnimRootMotionDelta		PendingRootMotion;
		FAnimRootMotionDelta		LastAppliedRootMotionWorld;
		UINT64						AppliedRootMotionVersion = 0u;
		BOOL32						bEnabled = FALSE;
		INT32						BoneIndex = 0;
		FAnimRootMotionExtractor	RootMotionExtractor;
	};

}
