#pragma once

#include <CoreMinimal.h>
#include <Animation/MotionMatching/MotionDatabase.h>

namespace PigeonEngine
{

	/*
	* Rebuilds component-space future root points from the 21-dim MotionDatabase features.
	* Feature slots [2..7] already contain root offsets projected on GroundAxisX/Y, so callers
	* must not reinterpret the UI velocity axes as component XYZ. The current preview root is
	* used as the anchor because baked frames do not store an absolute root position.
	*/
	inline void BuildMotionFeatureTrajectoryPoints(const EAnimMotionDatabase& InDatabase
		, const Vector3& InRootComponentPosition, const FLOAT* InFeatures
		, INT32 InFeatureNum, TArray<Vector3>& OutPoints)
	{
		OutPoints.Empty();
		if ((!InFeatures) || (InFeatureNum < 8) || (InDatabase.TrajectoryOffsets.Num() <= 0))
		{
			return;
		}
		Vector3 AxisX = InDatabase.GroundAxisX;
		Vector3 AxisY = InDatabase.GroundAxisY;
		AxisX = ((AxisX.Length() > 1.0e-4f) ? Vector3::Normalize(AxisX) : Vector3::XVector());
		AxisY = ((AxisY.Length() > 1.0e-4f) ? Vector3::Normalize(AxisY) : Vector3::YVector());
		const INT32 SampleNum = EMath::Min(3, InDatabase.TrajectoryOffsets.Num());
		OutPoints.SetNum(SampleNum);
		for (INT32 SampleIndex = 0; SampleIndex < SampleNum; SampleIndex++)
		{
			const FLOAT OffsetX = InFeatures[2 + SampleIndex * 2 + 0];
			const FLOAT OffsetY = InFeatures[2 + SampleIndex * 2 + 1];
			OutPoints[SampleIndex] = InRootComponentPosition + AxisX * OffsetX + AxisY * OffsetY;
		}
	}

}
