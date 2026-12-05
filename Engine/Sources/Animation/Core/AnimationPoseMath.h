#pragma once

#include <CoreMinimal.h>
#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{

	class FBoneContainer;

	/*
	* Component-space pose math shared by graph nodes that deform bones.
	*
	* Local transforms are relative to the parent, so a component-space rotation around a
	* bone has to be converted back through the bone's parent chain. These helpers keep that
	* conversion in one place instead of repeating it in every solver/node.
	*/
	namespace EAnimPoseMath
	{
		PE_NODISCARD Matrix4x4 GetBoneComponentMatrix(const ESkeleton& InSkeleton
			, const TArray<EBoneTransform>& InPose, INT32 InBoneIndex);
		PE_NODISCARD Matrix4x4 GetBoneComponentMatrix(const FBoneContainer& InBoneContainer
			, const TArray<EBoneTransform>& InPose, INT32 InCompactBoneIndex);
		// Component-space rotation accumulated from the root (scale ignored). Used by foot roll.
		PE_NODISCARD Quaternion GetBoneComponentRotation(const ESkeleton& InSkeleton
			, const TArray<EBoneTransform>& InPose, INT32 InBoneIndex);
		PE_NODISCARD Quaternion GetBoneComponentRotation(const FBoneContainer& InBoneContainer
			, const TArray<EBoneTransform>& InPose, INT32 InCompactBoneIndex);
		PE_NODISCARD Vector3 GetBoneComponentPosition(const ESkeleton& InSkeleton
			, const TArray<EBoneTransform>& InPose, INT32 InBoneIndex);
		PE_NODISCARD Vector3 GetBoneComponentPosition(const FBoneContainer& InBoneContainer
			, const TArray<EBoneTransform>& InPose, INT32 InCompactBoneIndex);
		PE_NODISCARD Matrix4x4 MakeRotationAround(const Vector3& InPivot, const Quaternion& InRotation);
		// Returns the local rotation that produces InDelta (a component-space rotation around
		// InPivot) on InBoneIndex. Only the rotation is returned; positions are unchanged.
		PE_NODISCARD Quaternion ApplyComponentDeltaToLocal(const ESkeleton& InSkeleton
			, const TArray<EBoneTransform>& InPose, INT32 InBoneIndex, const Vector3& InPivot
			, const Quaternion& InDelta);
		PE_NODISCARD Quaternion ApplyComponentDeltaToLocal(const FBoneContainer& InBoneContainer
			, const TArray<EBoneTransform>& InPose, INT32 InCompactBoneIndex, const Vector3& InPivot
			, const Quaternion& InDelta);
		/*
		* Finite-difference velocity between two local poses. OutVelocity keeps the transform
		* layout expected by inertialization; OutAngularVelocity stores axis-angle radians per
		* second because a quaternion field cannot represent an angular velocity unambiguously.
		*/
		void ComputePoseVelocity(const TArray<EBoneTransform>& InPrevious
			, const TArray<EBoneTransform>& InCurrent, FLOAT InDeltaSeconds
			, TArray<EBoneTransform>& OutVelocity, TArray<Vector3>& OutAngularVelocity);
		// Shortest rotation from InFrom to InTo; handles the antiparallel case explicitly.
		PE_NODISCARD Quaternion MakeShortestFromTo(const Vector3& InFrom, const Vector3& InTo);
	}

}
