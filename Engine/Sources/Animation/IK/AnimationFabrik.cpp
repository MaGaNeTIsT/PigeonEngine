#include <Animation/IK/AnimationFabrik.h>

#include <Animation/Core/AnimationBoneContainer.h>
#include <Animation/Core/AnimationPoseMath.h>

namespace PigeonEngine
{
	namespace
	{
		constexpr FLOAT FabrikEpsilon = 1.0e-4f;
		constexpr INT32 FabrikMaxJoints = 16;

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

		Vector3 GetMatrixTranslation(const Matrix4x4& InMatrix)
		{
			return Vector3(InMatrix._41, InMatrix._42, InMatrix._43);
		}

		/*
		* Shared dense/compact FABRIK solve. The chain is capped at 16 joints, so every joint,
		* length and component matrix lives on the stack. Component matrices are built once from
		* the root parent, and local rotations are rebuilt by carrying the new parent rotation
		* forward; no full working pose is copied.
		*/
		template <typename TResolveIndex, typename TGetComponentMatrix>
		BOOL32 SolveInternal(const ESkeleton& InSkeleton, const TArray<EBoneTransform>& InPose
			, const FFabrikSettings& InSettings, TResolveIndex ResolveIndex
			, TGetComponentMatrix GetComponentMatrix, FFabrikResult& OutResult)
		{
			OutResult.bSolved = FALSE;
			OutResult.LocalRotations.SetNum(0);
			const INT32 JointNum = InSettings.ChainBoneIndices.Num();
			if ((JointNum < 2) || (JointNum > FabrikMaxJoints) || (InPose.Num() <= 0))
			{
				return FALSE;
			}
			const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
			INT32 ChainPoseIndices[FabrikMaxJoints] = {};
			for (INT32 JointIndex = 0; JointIndex < JointNum; JointIndex++)
			{
				const INT32 BoneIndex = InSettings.ChainBoneIndices[JointIndex];
				if ((BoneIndex < 0) || (BoneIndex >= Bones.Num()))
				{
					return FALSE;
				}
				if ((JointIndex > 0)
					&& (Bones[BoneIndex].Parent != InSettings.ChainBoneIndices[JointIndex - 1]))
				{
					return FALSE;
				}
				ChainPoseIndices[JointIndex] = ResolveIndex(BoneIndex);
				if ((ChainPoseIndices[JointIndex] < 0) || (ChainPoseIndices[JointIndex] >= InPose.Num()))
				{
					return FALSE;
				}
			}

			const INT32 RootBoneIndex = InSettings.ChainBoneIndices[0];
			const INT32 RootParentIndex = Bones[RootBoneIndex].Parent;
			const INT32 RootParentPoseIndex = ((RootParentIndex >= 0) ? ResolveIndex(RootParentIndex) : -1);
			Matrix4x4 ParentComponent = Matrix4x4::Identity();
			if ((RootParentPoseIndex >= 0) && (RootParentPoseIndex < InPose.Num()))
			{
				GetComponentMatrix(RootParentPoseIndex, ParentComponent);
			}

			Vector3 Joints[FabrikMaxJoints];
			FLOAT Lengths[FabrikMaxJoints];
			Matrix4x4 ChainComponents[FabrikMaxJoints];
			FLOAT TotalLength = 0.0f;
			for (INT32 JointIndex = 0; JointIndex < JointNum; JointIndex++)
			{
				const Matrix4x4& Parent = ((JointIndex == 0) ? ParentComponent : ChainComponents[JointIndex - 1]);
				ChainComponents[JointIndex] = InPose[ChainPoseIndices[JointIndex]].ToMatrix4x4() * Parent;
				Joints[JointIndex] = GetMatrixTranslation(ChainComponents[JointIndex]);
				if (JointIndex > 0)
				{
					const FLOAT Length = (Joints[JointIndex] - Joints[JointIndex - 1]).Length();
					// A coincident segment carries no direction but must not abort the whole chain.
					// Keep length 0 and let the passes leave that joint attached to its neighbor.
					Lengths[JointIndex - 1] = ((Length > FabrikEpsilon) ? Length : 0.0f);
					TotalLength += Lengths[JointIndex - 1];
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

			const BOOL32 bUnreachable = ((TargetDistance >= MaxReach) ? TRUE : FALSE);
			if (bUnreachable != FALSE)
			{
				// The target is outside the reach sphere: FABRIK would converge to the same
				// straight chain, so lay it out directly in O(N).
				Vector3 Direction;
				if (NormalizeOrZero(Target - RootPosition, Direction))
				{
					FLOAT Cumulative = 0.0f;
					for (INT32 JointIndex = 1; JointIndex < JointNum; JointIndex++)
					{
						Cumulative += Lengths[JointIndex - 1];
						Joints[JointIndex] = RootPosition + (Direction * Cumulative);
					}
				}
			}
			else
			{
				// A perfectly straight chain and a collinear target leave the fold plane undefined,
				// which makes both passes oscillate. Seed a small perpendicular offset first.
				Vector3 ToTargetDirection;
				Vector3 FirstSegment;
				if ((NormalizeOrZero(Target - RootPosition, ToTargetDirection))
					&& (NormalizeOrZero(Joints[1] - Joints[0], FirstSegment))
					&& (EMath::Abs(Vector3::Dot(ToTargetDirection, FirstSegment)) > 0.9999f))
				{
					Vector3 BendDirection = Vector3::Cross(ToTargetDirection, Vector3::ZVector());
					if (BendDirection.Length() <= FabrikEpsilon)
					{
						BendDirection = Vector3::Cross(ToTargetDirection, Vector3::YVector());
					}
					if (BendDirection.Length() <= FabrikEpsilon)
					{
						BendDirection = Vector3::Cross(ToTargetDirection, Vector3::XVector());
					}
					if (NormalizeOrZero(BendDirection, BendDirection))
					{
						Joints[1] = Joints[1] + (BendDirection * EMath::Max(Lengths[0] * 0.01f, FabrikEpsilon));
					}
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
						if (Lengths[JointIndex] <= FabrikEpsilon)
						{
							Joints[JointIndex] = Joints[JointIndex + 1];
							continue;
						}
						if (!NormalizeOrZero(Joints[JointIndex] - Joints[JointIndex + 1], Direction))
						{
							continue;
						}
						Joints[JointIndex] = Joints[JointIndex + 1] + (Direction * Lengths[JointIndex]);
					}

					// Forward pass: pin the root and rebuild the chain.
					Joints[0] = RootPosition;
					for (INT32 JointIndex = 0; JointIndex < (JointNum - 1); JointIndex++)
					{
						Vector3 Direction;
						if (Lengths[JointIndex] <= FabrikEpsilon)
						{
							Joints[JointIndex + 1] = Joints[JointIndex];
							continue;
						}
						if (!NormalizeOrZero(Joints[JointIndex + 1] - Joints[JointIndex], Direction))
						{
							continue;
						}
						Joints[JointIndex + 1] = Joints[JointIndex] + (Direction * Lengths[JointIndex]);
					}
				}
			}

			// Optional pole: rotate the solved chain around the root->target axis so the first
			// interior joint follows the authored bend plane. The effector stays on the target.
			if ((JointNum > 2) && (InSettings.bUsePole != FALSE)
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

			// Rebuild local rotations parent-to-child. The bone's component rotation is carried
			// forward, so the child vector uses the updated parent without a working-pose copy.
			OutResult.LocalRotations.SetNum(JointNum - 1);
			Quaternion ParentRotation = Quaternion::Normalize(
				ETransform::FromMatrix(ParentComponent).GetRotation_Local());
			for (INT32 JointIndex = 0; JointIndex < (JointNum - 1); JointIndex++)
			{
				const EBoneTransform& BoneLocal = InPose[ChainPoseIndices[JointIndex]];
				const EBoneTransform& ChildLocal = InPose[ChainPoseIndices[JointIndex + 1]];
				const Quaternion BoneComponentRotation = Quaternion::Normalize(
					Quaternion::MultiplyQuaternion(BoneLocal.Rotation, ParentRotation));
				const Vector3 CurrentChildPosition = Joints[JointIndex]
					+ QuaternionTransformVector(BoneComponentRotation, ChildLocal.Position);
				const Quaternion Delta = EAnimPoseMath::MakeShortestFromTo(
					CurrentChildPosition - Joints[JointIndex], Joints[JointIndex + 1] - Joints[JointIndex]);
				const Quaternion NewComponentRotation = Quaternion::Normalize(
					Quaternion::MultiplyQuaternion(BoneComponentRotation, Delta));
				OutResult.LocalRotations[JointIndex] = Quaternion::Normalize(
					Quaternion::MultiplyQuaternion(NewComponentRotation, Quaternion::Inverse(ParentRotation)));
				ParentRotation = NewComponentRotation;
			}
			OutResult.bSolved = TRUE;
			return TRUE;
		}
	}

	BOOL32 FFabrikSolver::Solve(const ESkeleton& InSkeleton, const TArray<EBoneTransform>& InPose
		, const FFabrikSettings& InSettings, FFabrikResult& OutResult)
	{
		auto ResolveIndex = [](INT32 InSkeletonIndex) -> INT32
		{
			return InSkeletonIndex;
		};
		auto GetComponentMatrix = [&InSkeleton, &InPose](INT32 InPoseIndex, Matrix4x4& OutMatrix) -> void
		{
			OutMatrix = EAnimPoseMath::GetBoneComponentMatrix(InSkeleton, InPose, InPoseIndex);
		};
		return SolveInternal(InSkeleton, InPose, InSettings, ResolveIndex, GetComponentMatrix, OutResult);
	}

	BOOL32 FFabrikSolver::Solve(const FBoneContainer& InBoneContainer, const ESkeleton& InSkeleton
		, const TArray<EBoneTransform>& InPose, const FFabrikSettings& InSettings
		, FFabrikResult& OutResult)
	{
		if ((!InBoneContainer.IsValid()) || (InPose.Num() != InBoneContainer.GetBoneNum()))
		{
			return FALSE;
		}
		auto ResolveIndex = [&InBoneContainer](INT32 InSkeletonIndex) -> INT32
		{
			return InBoneContainer.GetCompactBoneIndex(InSkeletonIndex);
		};
		auto GetComponentMatrix = [&InBoneContainer, &InPose](INT32 InPoseIndex, Matrix4x4& OutMatrix) -> void
		{
			OutMatrix = EAnimPoseMath::GetBoneComponentMatrix(InBoneContainer, InPose, InPoseIndex);
		};
		return SolveInternal(InSkeleton, InPose, InSettings, ResolveIndex, GetComponentMatrix, OutResult);
	}

}
