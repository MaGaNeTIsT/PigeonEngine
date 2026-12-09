#include <Animation/MotionMatching/AnimationTrajectory.h>

#include <EngineCommon.h>

namespace PigeonEngine
{

	namespace
	{
		const FLOAT GTrajectoryFutureOffsets[] = { 0.2f, 0.4f, 0.6f };
		constexpr INT32 GTrajectoryFutureOffsetNum
			= static_cast<INT32>(sizeof(GTrajectoryFutureOffsets) / sizeof(GTrajectoryFutureOffsets[0]));
		constexpr FLOAT GTrajectoryYawEpsilon = 1.0e-4f;
	}

	void BuildDesiredTrajectory(const Vector3& InDesiredVelocityLocal
		, FAnimTrajectory& OutTrajectory, FLOAT InDesiredYawRate
		, const TArray<FLOAT>* InOffsets
		, const Vector3& InGroundAxisX, const Vector3& InGroundAxisY, const Vector3& InUpAxis)
	{
		Vector3 AxisX = InGroundAxisX;
		Vector3 AxisY = InGroundAxisY;
		Vector3 UpAxis = InUpAxis;
		AxisX = ((AxisX.Length() > 1.0e-4f) ? Vector3::Normalize(AxisX) : Vector3::XVector());
		AxisY = ((AxisY.Length() > 1.0e-4f) ? Vector3::Normalize(AxisY) : Vector3::YVector());
		UpAxis = ((UpAxis.Length() > 1.0e-4f) ? Vector3::Normalize(UpAxis) : Vector3::ZVector());
		const BOOL32 bUseOffsets = ((InOffsets) && (InOffsets->Num() > 0)) ? TRUE : FALSE;
		const INT32 SampleNum = (bUseOffsets != FALSE) ? InOffsets->Num() : GTrajectoryFutureOffsetNum;

		const FLOAT Forward = Vector3::Dot(InDesiredVelocityLocal, AxisX);
		const FLOAT Side = Vector3::Dot(InDesiredVelocityLocal, AxisY);
		const Vector3 PlaneVelocity = (AxisX * Forward) + (AxisY * Side);
		const Vector3 VerticalVelocity = InDesiredVelocityLocal - PlaneVelocity;
		const BOOL32 bArc = (EMath::Abs(InDesiredYawRate) > GTrajectoryYawEpsilon) ? TRUE : FALSE;

		OutTrajectory.Samples.SetNum(SampleNum);
		for (INT32 SampleIndex = 0; SampleIndex < SampleNum; SampleIndex++)
		{
			const FLOAT Time = ((bUseOffsets != FALSE)
				? (*InOffsets)[SampleIndex] : GTrajectoryFutureOffsets[SampleIndex]);
			FAnimTrajectorySample& Sample = OutTrajectory.Samples[SampleIndex];
			Sample.Time = Time;
			if (bArc == FALSE)
			{
				Sample.Position = InDesiredVelocityLocal * Time;
				Sample.Velocity = InDesiredVelocityLocal;
				continue;
			}
			// Integrate a velocity vector that rotates with the requested yaw rate. The
			// closed form keeps this allocation-free and exact for the authored offsets.
			const FLOAT Angle = InDesiredYawRate * Time;
			const FLOAT SinAngle = EMath::Sin(Angle);
			const FLOAT CosAngle = EMath::Cos(Angle);
			const FLOAT LocalX = ((Forward * SinAngle) + (Side * (CosAngle - 1.0f))) / InDesiredYawRate;
			const FLOAT LocalY = ((Forward * (1.0f - CosAngle)) + (Side * SinAngle)) / InDesiredYawRate;
			Sample.Position = (AxisX * LocalX) + (AxisY * LocalY) + (VerticalVelocity * Time);
			const Vector3 RotatedPlaneVelocity = (AxisX * ((Forward * CosAngle) - (Side * SinAngle)))
				+ (AxisY * ((Forward * SinAngle) + (Side * CosAngle)));
			Sample.Velocity = RotatedPlaneVelocity + VerticalVelocity;
		}
		OutTrajectory.DesiredVelocity = InDesiredVelocityLocal;
		OutTrajectory.DesiredYawRate = InDesiredYawRate;
		OutTrajectory.Version += 1u;
	}

}
