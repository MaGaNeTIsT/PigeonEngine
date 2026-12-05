#pragma once

#include <CoreMinimal.h>

namespace PigeonEngine
{

	/*
	* A future trajectory sample in component-local space. Motion Matching compares these
	* desired samples against the baked root trajectory of candidate clips; the same type is
	* intended for Motion Warping later.
	*/
	struct FAnimTrajectorySample
	{
	public:
		FLOAT	Time = 0.0f;
		Vector3	Position;
		Vector3	Velocity;
	};

	struct FAnimTrajectory
	{
	public:
		TArray<FAnimTrajectorySample>	Samples;
		Vector3							DesiredVelocity;
		// Signed body turn intent in radians/second; consumed by the MM turn-rate cost.
		FLOAT							DesiredYawRate = 0.0f;
		// Incremented by the owner whenever the input changes. A node may cache against it.
		UINT32							Version = 0u;
	};

	// Builds the fixed 0.2/0.4/0.6s future samples from a constant local desired velocity.
	void BuildDesiredTrajectory(const Vector3& InDesiredVelocityLocal
		, FAnimTrajectory& OutTrajectory, FLOAT InDesiredYawRate = 0.0f);

}
