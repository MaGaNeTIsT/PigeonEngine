#include <Animation/IK/AnimationFabrik.h>

#include <Animation/Core/AnimationPoseMath.h>

namespace PigeonEngine
{
	namespace
	{
		constexpr FLOAT FabrikEpsilon = 1.0e-4f;

		BOOL32 NormalizeOrZero(const Vector3& InValue, Vector3& OutDirection)
		{
			const FLOAT Length = InValue.Length();
			if (Length <= FabrikEpsilon)
			{
				OutDirection = Vector3::Zero();
				return FALSE;
			}
			OutDirection = InValue / Length;
			return TRUE;
		}
	}

	BOOL32 FFabrikSolver::Solve(const ESkeleton& InSkeleton, const TArray<EBoneTransform>& InPose
		, const FFabrikSettings& InSettings, FFabrikResult& OutResult)
	{
		OutResult = FFabrikResult();
		const INT32 JointNum = InSettings.ChainBoneIndices.Num();
		if ((JointNum < 2) || (JointNum > 16) || (InPose.Num() <= 0))
		{
			return FALSE;
		}
		const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
		for (INT32 JointIndex = 0; JointIndex < JointNum; JointIndex++)
		{
			const INT32 BoneIndex = InSettings.ChainBoneIndices[JointIndex];
			if ((BoneIndex < 0) || (BoneIndex >= Bones.Num()) || (BoneIndex >= InPose.Num()))
			{
				return FALSE;
			}
			if ((JointIndex > 0)
				&& (Bones[BoneIndex].Parent != InSettings.ChainBoneIndices[JointIndex - 1]))
			{
				return FALSE;
			}
		}

		TArray<Vector3> Joints;
		Joints.SetNum(JointNum);
		TArray<FLOAT> Lengths;
		Lengths.SetNum(JointNum - 1);
		FLOAT TotalLength = 0.0f;
		for (INT32 JointIndex = 0; JointIndex < JointNum; JointIndex++)
		{
			Joints[JointIndex] = EAnimPoseMath::GetBoneComponentPosition(
				InSkeleton, InPose, InSettings.ChainBoneIndices[JointIndex]);
			if (JointIndex > 0)
			{
				const FLOAT Length = (Joints[JointIndex] - Joints[JointIndex - 1]).Length();
				if (Length <= FabrikEpsilon)
				{
					return FALSE;
				}
				Lengths[JointIndex - 1] = Length;
				TotalLength += Length;
			}
		}
		if (TotalLength <= FabrikEpsilon)
		{
			return FALSE;
		}

		if ((!EMath::IsFinite(InSettings.TargetLocation.x)) || (!EMath::IsFinite(InSettings.TargetLocation.y))
			|| (!EMath::IsFinite(InSettings.TargetLocation.z)))
		{
			return FALSE;
		}
		const Vector3 RootPosition = Joints[0];
		Vector3 Target = InSettings.TargetLocation;
		Vector3 ToTarget = Target - RootPosition;
		FLOAT TargetDistance = ToTarget.Length();
		if (TargetDistance <= FabrikEpsilon)
		{
			return FALSE;
		}
		const FLOAT MaxReach = EMath::Max(TotalLength - FabrikEpsilon, FabrikEpsilon);
		if (TargetDistance > MaxReach)
		{
			// FABRIK does not stretch: clamp the effector to the reach sphere.
			Target = RootPosition + ((ToTarget / TargetDistance) * MaxReach);
			TargetDistance = MaxReach;
		}

		const INT32 Iterations = EMath::Clamp(InSettings.Iterations, 1, 32);
		const FLOAT Tolerance = EMath::Max(InSettings.Tolerance, 0.0f);
		for (INT32 Iteration = 0; Iteration < Iterations; Iteration++)
		{
			if ((Joints[JointNum - 1] - Target).Length() <= Tolerance)
			{
				break;
			}

			// Backward pass: pin the effector to the target.
			Joints[JointNum - 1] = Target;
			for (INT32 JointIndex = JointNum - 2; JointIndex >= 0; JointIndex--)
			{
				Vector3 Direction;
				if (!NormalizeOrZero(Joints[JointIndex] - Joints[JointIndex + 1], Direction))
				{
					return FALSE;
				}
				Joints[JointIndex] = Joints[JointIndex + 1] + (Direction * Lengths[JointIndex]);
			}

			// Forward pass: pin the root and rebuild the chain.
			Joints[0] = RootPosition;
			for (INT32 JointIndex = 0; JointIndex < (JointNum - 1); JointIndex++)
			{
				Vector3 Direction;
				if (!NormalizeOrZero(Joints[JointIndex + 1] - Joints[JointIndex], Direction))
				{
					return FALSE;
				}
				Joints[JointIndex + 1] = Joints[JointIndex] + (Direction * Lengths[JointIndex]);
			}
		}

		// Optional pole: rotate the solved chain around the root->target axis so the first
		// interior joint follows the authored bend plane. The effector stays on the target.
		if ((JointNum > 2)
			&& (EMath::IsFinite(InSettings.PoleLocation.x)) && (EMath::IsFinite(InSettings.PoleLocation.y))
			&& (EMath::IsFinite(InSettings.PoleLocation.z))
			&& (InSettings.PoleLocation.Length() > FabrikEpsilon))
		{
			Vector3 Axis;
			if (NormalizeOrZero(Target - RootPosition, Axis))
			{
				Vector3 CurrentDirection = Joints[1] - RootPosition;
				CurrentDirection = CurrentDirection - (Axis * Vector3::Dot(CurrentDirection, Axis));
				Vector3 PoleDirection = InSettings.PoleLocation - RootPosition;
				PoleDirection = PoleDirection - (Axis * Vector3::Dot(PoleDirection, Axis));
				Vector3 CurrentNorm;
				Vector3 PoleNorm;
				if ((NormalizeOrZero(CurrentDirection, CurrentNorm)) && (NormalizeOrZero(PoleDirection, PoleNorm)))
				{
					// Rotate strictly around Axis so antiparallel directions spin 180 degrees
					// about the root->target axis instead of flipping the effector off-target.
					const FLOAT CosAngle = EMath::Clamp(Vector3::Dot(CurrentNorm, PoleNorm), -1.0f, 1.0f);
					const FLOAT SinAngle = Vector3::Dot(Vector3::Cross(CurrentNorm, PoleNorm), Axis);
					const FLOAT PoleAngle = EMath::Atan2(SinAngle, CosAngle);
					const Quaternion PoleRotation = MakeQuaternion(Axis, PoleAngle);
					for (INT32 JointIndex = 1; JointIndex < JointNum; JointIndex++)
					{
						Joints[JointIndex] = RootPosition
							+ QuaternionTransformVector(PoleRotation, Joints[JointIndex] - RootPosition);
					}
				}
			}
		}

		// Rebuild local rotations from the solved joint positions. Recompute child positions
		// after each parent rotation so the next segment uses the actual current pose.
		TArray<EBoneTransform> WorkingPose;
		WorkingPose.SetNum(InPose.Num());
		for (INT32 BoneIndex = 0; BoneIndex < InPose.Num(); BoneIndex++)
		{
			WorkingPose[BoneIndex] = InPose[BoneIndex];
		}
		OutResult.LocalRotations.SetNum(JointNum - 1);
		for (INT32 JointIndex = 0; JointIndex < (JointNum - 1); JointIndex++)
		{
			const INT32 BoneIndex = InSettings.ChainBoneIndices[JointIndex];
			const INT32 ChildBoneIndex = InSettings.ChainBoneIndices[JointIndex + 1];
			const Vector3 JointPosition = EAnimPoseMath::GetBoneComponentPosition(
				InSkeleton, WorkingPose, BoneIndex);
			const Vector3 CurrentChildPosition = EAnimPoseMath::GetBoneComponentPosition(
				InSkeleton, WorkingPose, ChildBoneIndex);
			const Vector3 DesiredChildPosition = Joints[JointIndex + 1];
			const Quaternion Delta = EAnimPoseMath::MakeShortestFromTo(
				CurrentChildPosition - JointPosition, DesiredChildPosition - JointPosition);
			const Quaternion LocalRotation = EAnimPoseMath::ApplyComponentDeltaToLocal(
				InSkeleton, WorkingPose, BoneIndex, JointPosition, Delta);
			WorkingPose[BoneIndex].Rotation = LocalRotation;
			OutResult.LocalRotations[JointIndex] = LocalRotation;
		}
		OutResult.bSolved = TRUE;
		return TRUE;
	}

}
