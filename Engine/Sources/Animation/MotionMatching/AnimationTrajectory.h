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
		// Optional desired body facing around the ground up axis, relative to the current
		// heading in degrees. When absent the query faces its desired velocity direction.
		FLOAT							DesiredFacingYawDegrees = 0.0f;
		BOOL32							bHasDesiredFacingYaw = FALSE;
		// Incremented by the owner whenever the input changes. A node may cache against it.
		UINT32							Version = 0u;
	};

	/*
	* Builds the local-space desired trajectory. A non-zero yaw rate integrates an arc in
	* the (GroundAxisX, GroundAxisY) ground plane instead of extrapolating a straight line.
	* InOffsets may point at the database's authored offsets; null uses the built-in
	* 0.2/0.4/0.6 defaults for callers that have no database yet.
	*/
	void BuildDesiredTrajectory(const Vector3& InDesiredVelocityLocal
		, FAnimTrajectory& OutTrajectory, FLOAT InDesiredYawRate = 0.0f
		, const TArray<FLOAT>* InOffsets = nullptr
		, const Vector3& InGroundAxisX = Vector3::XVector()
		, const Vector3& InGroundAxisY = Vector3::YVector()
		, const Vector3& InUpAxis = Vector3::ZVector());

}
