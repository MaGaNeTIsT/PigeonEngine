#pragma once

#include <CoreMinimal.h>
#include <Animation/Core/AnimationTypes.h>

namespace PigeonEngine
{

	class EAnimInstance;

	/*
	* Applies one evaluated root-motion delta to the owning actor/component.
	*
	* The evaluated pose is already root-relative and the delta is a component-space
	* transform for this update. Apply captures the mesh component's world transform when the
	* root-motion segment starts so component-space deltas can be converted to world-space
	* right deltas; that is a coordinate conversion, not a pose lock or first-frame reference.
	* Reset() starts a new segment (play/stop/clip/seek).
	*/
	class FAnimRootMotionController
	{
	public:
		void Reset();
		PE_NODISCARD BOOL32 ConsumeAppliedWorld(FAnimRootMotionDelta& OutDelta
			, UINT64& InOutConsumedVersion) const;
		void Apply(EAnimInstance& InAnimInstance, const FAnimRootMotionDelta& InDelta);

		FAnimRootMotionDelta	LastAppliedRootMotionWorld;
		UINT64					AppliedRootMotionVersion = 0u;
		BOOL32					bEnabled = FALSE;

	private:
		Matrix4x4				ReferenceComponentWorldMatrix = Matrix4x4::Identity();
		Quaternion				ReferenceComponentWorldRotation = Quaternion::Identity();
		BOOL32					bHasReferenceComponentWorldMatrix = FALSE;
	};

}
