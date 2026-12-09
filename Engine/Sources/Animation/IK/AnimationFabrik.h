#pragma once

#include <CoreMinimal.h>
#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{

	class FBoneContainer;

	/*
	* FABRIK input. ChainBoneIndices is ordered root -> end and must be a direct parent
	* chain. Target/Pole are component-local, matching the graph IK target convention.
	* The solver rotates the first N-1 bones; the end joint is the effector.
	*/
	struct FFabrikSettings
	{
	public:
		TArray<INT32>	ChainBoneIndices;
		Vector3			TargetLocation = Vector3::Zero();
		Vector3			PoleLocation = Vector3::Zero();
		INT32			Iterations = 8;
		FLOAT			Tolerance = 1.0f;
		BOOL32			bUsePole = FALSE;
	};

	struct FFabrikResult
	{
	public:
		BOOL32				bSolved = FALSE;
		// Parallel to ChainBoneIndices[0 .. N-2].
		TArray<Quaternion>	LocalRotations;
	};

	class FFabrikSolver
	{
	public:
		static BOOL32 Solve(const ESkeleton& InSkeleton, const TArray<EBoneTransform>& InPose
			, const FFabrikSettings& InSettings, FFabrikResult& OutResult);
		// Compact-pose overload. Settings indices stay skeleton indices.
		static BOOL32 Solve(const FBoneContainer& InBoneContainer, const ESkeleton& InSkeleton
			, const TArray<EBoneTransform>& InPose, const FFabrikSettings& InSettings
			, FFabrikResult& OutResult);
	};

}
