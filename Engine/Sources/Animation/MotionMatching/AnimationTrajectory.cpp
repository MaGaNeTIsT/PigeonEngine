#include <Animation/MotionMatching/AnimationTrajectory.h>

namespace PigeonEngine
{

	namespace
	{
		const FLOAT GTrajectoryFutureOffsets[] = { 0.2f, 0.4f, 0.6f };
		constexpr INT32 GTrajectoryFutureOffsetNum
			= static_cast<INT32>(sizeof(GTrajectoryFutureOffsets) / sizeof(GTrajectoryFutureOffsets[0]));
	}

	void BuildDesiredTrajectory(const Vector3& InDesiredVelocityLocal
		, FAnimTrajectory& OutTrajectory, FLOAT InDesiredYawRate)
	{
		OutTrajectory.Samples.SetNum(GTrajectoryFutureOffsetNum);
		for (INT32 SampleIndex = 0; SampleIndex < GTrajectoryFutureOffsetNum; SampleIndex++)
		{
			const FLOAT Time = GTrajectoryFutureOffsets[SampleIndex];
			FAnimTrajectorySample& Sample = OutTrajectory.Samples[SampleIndex];
			Sample.Time = Time;
			Sample.Position = Vector3(InDesiredVelocityLocal.x * Time
				, InDesiredVelocityLocal.y * Time, InDesiredVelocityLocal.z * Time);
			Sample.Velocity = InDesiredVelocityLocal;
		}
		OutTrajectory.DesiredVelocity = InDesiredVelocityLocal;
		OutTrajectory.DesiredYawRate = InDesiredYawRate;
	}

}
