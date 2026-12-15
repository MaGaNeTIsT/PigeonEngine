#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>
#include <SkeletonAsset/SkeletonAsset.h>

#include <Animation/Core/AnimationTypes.h>

namespace PigeonEngine
{
	namespace AnimRetargetDetail
	{

		PE_NODISCARD inline BOOL32 IsTransformNearlyEqual(const EBoneTransform& InA
			, const EBoneTransform& InB, FLOAT InTolerance)
		{
			if (Vector3::DistanceSquare(InA.Position, InB.Position) > (InTolerance * InTolerance))
			{
				return FALSE;
			}
			if (Vector3::DistanceSquare(InA.Scaling, InB.Scaling) > (InTolerance * InTolerance))
			{
				return FALSE;
			}
			const FLOAT Dot = (InA.Rotation.x * InB.Rotation.x) + (InA.Rotation.y * InB.Rotation.y)
				+ (InA.Rotation.z * InB.Rotation.z) + (InA.Rotation.w * InB.Rotation.w);
			return ((EMath::Abs(Dot) >= (1.0f - InTolerance)) ? TRUE : FALSE);
		}

		PE_NODISCARD inline INT32 FindBoneIndex(const ESkeleton& InSkeleton, const EString& InBoneName)
		{
			const USHORT* Found = InSkeleton.GetBoneMapping().FindValueAsPtr(InBoneName);
			if ((!Found) || (*Found >= static_cast<USHORT>(InSkeleton.GetBoneCount())))
			{
				return -1;
			}
			return static_cast<INT32>(*Found);
		}

	}	// namespace AnimRetargetDetail
}	// namespace PigeonEngine
