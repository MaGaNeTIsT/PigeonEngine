#include <Animation/Core/AnimationPoseMath.h>

#include <Animation/Core/AnimationBoneContainer.h>

namespace PigeonEngine
{
	namespace
	{
		constexpr FLOAT PoseMathEpsilon = 1.0e-4f;
		constexpr FLOAT PoseMathPi = 3.14159265358979323846f;
	}

	namespace EAnimPoseMath
	{
		Matrix4x4 GetBoneComponentMatrix(const ESkeleton& InSkeleton, const TArray<EBoneTransform>& InPose
			, INT32 InBoneIndex)
		{
			const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
			if ((InBoneIndex < 0) || (InBoneIndex >= InPose.Num()) || (InBoneIndex >= Bones.Num()))
			{
				return Matrix4x4::Identity();
			}
			Matrix4x4 Result = InPose[InBoneIndex].ToMatrix4x4();
			SHORT ParentIndex = Bones[InBoneIndex].Parent;
			INT32 Guard = 0;
			while ((ParentIndex >= 0) && (ParentIndex < InPose.Num()) && (ParentIndex < Bones.Num()) && (Guard < 1024))
			{
				Result = Result * InPose[ParentIndex].ToMatrix4x4();
				ParentIndex = Bones[ParentIndex].Parent;
				Guard += 1;
			}
			return Result;
		}

		Matrix4x4 GetBoneComponentMatrix(const FBoneContainer& InBoneContainer
			, const TArray<EBoneTransform>& InPose, INT32 InCompactBoneIndex)
		{
			if ((InCompactBoneIndex < 0) || (InCompactBoneIndex >= InPose.Num()))
			{
				return Matrix4x4::Identity();
			}
			Matrix4x4 Result = InPose[InCompactBoneIndex].ToMatrix4x4();
			INT32 ParentIndex = InBoneContainer.GetCompactParentIndex(InCompactBoneIndex);
			INT32 Guard = 0;
			while ((ParentIndex >= 0) && (ParentIndex < InPose.Num()) && (Guard < 1024))
			{
				Result = Result * InPose[ParentIndex].ToMatrix4x4();
				ParentIndex = InBoneContainer.GetCompactParentIndex(ParentIndex);
				Guard += 1;
			}
			return Result;
		}

		Vector3 GetBoneComponentPosition(const FBoneContainer& InBoneContainer
			, const TArray<EBoneTransform>& InPose, INT32 InCompactBoneIndex)
		{
			const Matrix4x4 BoneMatrix = GetBoneComponentMatrix(InBoneContainer, InPose, InCompactBoneIndex);
			return Vector3(BoneMatrix._41, BoneMatrix._42, BoneMatrix._43);
		}

		Vector3 GetBoneComponentPosition(const ESkeleton& InSkeleton, const TArray<EBoneTransform>& InPose
			, INT32 InBoneIndex)
		{
			const Matrix4x4 BoneMatrix = GetBoneComponentMatrix(InSkeleton, InPose, InBoneIndex);
			return Vector3(BoneMatrix._41, BoneMatrix._42, BoneMatrix._43);
		}

		Quaternion GetBoneComponentRotation(const ESkeleton& InSkeleton
			, const TArray<EBoneTransform>& InPose, INT32 InBoneIndex)
		{
			const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
			if ((InBoneIndex < 0) || (InBoneIndex >= InPose.Num()) || (InBoneIndex >= Bones.Num()))
			{
				return Quaternion::Identity();
			}
			// Row-vector DirectXMath convention: XMQuaternionMultiply(q1, q2) applies q1 then q2,
			// matching M_bone * M_parent * ... * M_root in GetBoneComponentMatrix.
			Quaternion Rotation = Quaternion::Identity();
			INT32 Current = InBoneIndex;
			INT32 Guard = 0;
			while ((Current >= 0) && (Current < InPose.Num()) && (Current < Bones.Num()) && (Guard++ < 1024))
			{
				Rotation = Quaternion::MultiplyQuaternion(Rotation, InPose[Current].Rotation);
				Current = static_cast<INT32>(Bones[Current].Parent);
			}
			return Quaternion::Normalize(Rotation);
		}

		Quaternion GetBoneComponentRotation(const FBoneContainer& InBoneContainer
			, const TArray<EBoneTransform>& InPose, INT32 InCompactBoneIndex)
		{
			if ((InCompactBoneIndex < 0) || (InCompactBoneIndex >= InPose.Num()))
			{
				return Quaternion::Identity();
			}
			Quaternion Rotation = Quaternion::Identity();
			INT32 Current = InCompactBoneIndex;
			INT32 Guard = 0;
			while ((Current >= 0) && (Current < InPose.Num()) && (Guard++ < 1024))
			{
				Rotation = Quaternion::MultiplyQuaternion(Rotation, InPose[Current].Rotation);
				Current = InBoneContainer.GetCompactParentIndex(Current);
			}
			return Quaternion::Normalize(Rotation);
		}

		Matrix4x4 MakeRotationAround(const Vector3& InPivot, const Quaternion& InRotation)
		{
			const Vector3 NegativePivot(-InPivot.x, -InPivot.y, -InPivot.z);
			const Matrix4x4 ToPivot = MakeMatrix4x4(NegativePivot, Quaternion::Identity(), Vector3::One());
			const Matrix4x4 Rotation = MakeMatrix4x4(Vector3::Zero(), InRotation, Vector3::One());
			const Matrix4x4 FromPivot = MakeMatrix4x4(InPivot, Quaternion::Identity(), Vector3::One());
			// Row vectors: translate to the pivot, rotate, translate back.
			return (ToPivot * Rotation * FromPivot);
		}

		Quaternion ApplyComponentDeltaToLocal(const ESkeleton& InSkeleton, const TArray<EBoneTransform>& InPose
			, INT32 InBoneIndex, const Vector3& InPivot, const Quaternion& InDelta)
		{
			const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
			if ((InBoneIndex < 0) || (InBoneIndex >= InPose.Num()) || (InBoneIndex >= Bones.Num()))
			{
				return Quaternion::Identity();
			}
			const Matrix4x4 BoneComponent = GetBoneComponentMatrix(InSkeleton, InPose, InBoneIndex);
			const SHORT ParentIndex = Bones[InBoneIndex].Parent;
			const Matrix4x4 ParentComponent = ((ParentIndex >= 0) && (ParentIndex < InPose.Num()) && (ParentIndex < Bones.Num()))
				? GetBoneComponentMatrix(InSkeleton, InPose, ParentIndex)
				: Matrix4x4::Identity();
			const Matrix4x4 NewLocal = BoneComponent * MakeRotationAround(InPivot, InDelta) * ParentComponent.Inverse();
			const ETransform LocalTransform = ETransform::FromMatrix(NewLocal);
			return Quaternion::Normalize(LocalTransform.GetRotation_Local());
		}

		Quaternion ApplyComponentDeltaToLocal(const FBoneContainer& InBoneContainer
			, const TArray<EBoneTransform>& InPose, INT32 InCompactBoneIndex, const Vector3& InPivot
			, const Quaternion& InDelta)
		{
			if ((InCompactBoneIndex < 0) || (InCompactBoneIndex >= InPose.Num()))
			{
				return Quaternion::Identity();
			}
			const Matrix4x4 BoneComponent = GetBoneComponentMatrix(InBoneContainer, InPose, InCompactBoneIndex);
			const INT32 ParentIndex = InBoneContainer.GetCompactParentIndex(InCompactBoneIndex);
			const Matrix4x4 ParentComponent = ((ParentIndex >= 0) && (ParentIndex < InPose.Num()))
				? GetBoneComponentMatrix(InBoneContainer, InPose, ParentIndex)
				: Matrix4x4::Identity();
			const Matrix4x4 NewLocal = BoneComponent * MakeRotationAround(InPivot, InDelta) * ParentComponent.Inverse();
			const ETransform LocalTransform = ETransform::FromMatrix(NewLocal);
			return Quaternion::Normalize(LocalTransform.GetRotation_Local());
		}

		void ComputePoseVelocity(const TArray<EBoneTransform>& InPrevious
			, const TArray<EBoneTransform>& InCurrent, FLOAT InDeltaSeconds
			, TArray<EBoneTransform>& OutVelocity, TArray<Vector3>& OutAngularVelocity)
		{
			// SetNum(0) keeps the output buffers; these are steady-state scratch arrays.
			OutVelocity.SetNum(0);
			OutAngularVelocity.SetNum(0);
			if ((InDeltaSeconds <= 1.0e-5f) || (InPrevious.Num() <= 0)
				|| (InPrevious.Num() != InCurrent.Num()))
			{
				return;
			}
			OutVelocity.SetNum(InCurrent.Num());
			OutAngularVelocity.SetNum(InCurrent.Num());
			for (INT32 BoneIndex = 0; BoneIndex < InCurrent.Num(); BoneIndex++)
			{
				const EBoneTransform& Current = InCurrent[BoneIndex];
				const EBoneTransform& Previous = InPrevious[BoneIndex];
				EBoneTransform& Velocity = OutVelocity[BoneIndex];
				Velocity.Position = (Current.Position - Previous.Position) / InDeltaSeconds;
				Velocity.Scaling = (Current.Scaling - Previous.Scaling) / InDeltaSeconds;
				Velocity.Rotation = Quaternion::Identity();
				OutAngularVelocity[BoneIndex] = Vector3::Zero();

				Quaternion Delta = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
					Quaternion::Inverse(Previous.Rotation), Current.Rotation));
				if (Delta.w < 0.0f)
				{
					Delta = Quaternion(-Delta.x, -Delta.y, -Delta.z, -Delta.w);
				}
				const FLOAT W = EMath::Clamp(Delta.w, -1.0f, 1.0f);
				const FLOAT SinHalf = EMath::Sqrt(EMath::Max(0.0f, 1.0f - (W * W)));
				const FLOAT Angle = 2.0f * EMath::ACos(W);
				if ((Angle > PoseMathEpsilon) && (SinHalf > PoseMathEpsilon))
				{
					const Vector3 Axis(Delta.x / SinHalf, Delta.y / SinHalf, Delta.z / SinHalf);
					OutAngularVelocity[BoneIndex] = Axis * (Angle / InDeltaSeconds);
				}
			}
		}

		Quaternion MakeShortestFromTo(const Vector3& InFrom, const Vector3& InTo)
		{
			if ((InFrom.Length() <= PoseMathEpsilon) || (InTo.Length() <= PoseMathEpsilon))
			{
				return Quaternion::Identity();
			}
			const Vector3 FromDirection = Vector3::Normalize(InFrom);
			const Vector3 ToDirection = Vector3::Normalize(InTo);
			const FLOAT Dot = EMath::Clamp(Vector3::Dot(FromDirection, ToDirection), -1.0f, 1.0f);
			const Vector3 Cross = Vector3::Cross(FromDirection, ToDirection);
			const FLOAT Sin = Cross.Length();
			if (Sin > 1.0e-6f)
			{
				// Build the axis-angle directly instead of relying on MakeQuaternion's 1e-3
				// cross-length dead zone, which turns small but real rotations into identity.
				return MakeQuaternion(Cross / Sin, EMath::ACos(Dot));
			}
			if (Dot >= 0.0f)
			{
				return Quaternion::Identity();
			}
			// Antiparallel: pick a stable perpendicular axis for the 180-degree case.
			const Vector3 FallbackAxis = (EMath::Abs(FromDirection.z) < 0.9f) ? Vector3::ZVector() : Vector3::YVector();
			Vector3 Axis = Vector3::Cross(FromDirection, FallbackAxis);
			if (Axis.Length() <= PoseMathEpsilon)
			{
				Axis = Vector3::Cross(FromDirection, Vector3::XVector());
			}
			if (Axis.Length() <= PoseMathEpsilon)
			{
				return Quaternion::Identity();
			}
			return MakeQuaternion(Vector3::Normalize(Axis), PoseMathPi);
		}
	}

}
