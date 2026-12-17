#include <Animation/Core/AnimationRootMotion.h>

#include <Animation/Core/AnimationBoneContainer.h>
#include <Animation/Core/AnimationPose.h>
#include <Animation/Core/AnimationPoseMath.h>
#include <Animation/Core/SkeletonBinding.h>
#include <AnimationAsset/AnimationAsset.h>
#include <Development/EditorLogManager.h>
#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{
	namespace
	{
		PE_NODISCARD BOOL32 IsDeltaMeaningful(const FAnimRootMotionDelta& InDelta)
		{
			const FLOAT PositionLengthSq = InDelta.DeltaPosition.LengthSquare();
			// A delta is meaningful when it moves the root or rotates it by a non-negligible
			// angle; small numerical noise stays identity.
			return ((PositionLengthSq > 1.0e-10f)
				|| (EMath::Abs(InDelta.DeltaRotation.w) < 0.999999f)) ? TRUE : FALSE;
		}

		PE_NODISCARD Vector3 ProjectOnGroundPlane(const Vector3& InValue, const Vector3& InUpAxis)
		{
			return InValue - (InUpAxis * Vector3::Dot(InValue, InUpAxis));
		}

		PE_NODISCARD Vector3 NormalizeGroundAxis(const Vector3& InAxis)
		{
			const FLOAT LengthSq = InAxis.LengthSquare();
			return ((LengthSq > 1.0e-8f) ? (InAxis / EMath::Sqrt(LengthSq)) : Vector3(0.0f, 1.0f, 0.0f));
		}

		PE_NODISCARD BOOL32 GetPoseMotionBoneComponent(const ESkeletonBinding& InBinding, INT32 InClipIndex
			, const ESkeleton* InSkeleton, const FBoneContainer* InBoneContainer
			, const TArray<EBoneTransform>& InPose, INT32& OutBoneIndex, INT32& OutCompactIndex
			, Matrix4x4& OutRawComponentMatrix, Matrix4x4& OutParentComponentMatrix)
		{
			if ((!InSkeleton) || (!InBinding.HasClipRootMotion(InClipIndex)))
			{
				return FALSE;
			}
			OutBoneIndex = InBinding.GetClipRootMotionBoneIndex(InClipIndex);
			if (OutBoneIndex < 0)
			{
				return FALSE;
			}
			if ((InBoneContainer) && (InBoneContainer->IsValid()))
			{
				OutCompactIndex = InBoneContainer->GetCompactBoneIndex(OutBoneIndex);
				if ((OutCompactIndex < 0) || (OutCompactIndex >= InPose.Num()))
				{
					return FALSE;
				}
				OutRawComponentMatrix = EAnimPoseMath::GetBoneComponentMatrix(
					*InBoneContainer, InPose, OutCompactIndex);
				const INT32 ParentCompact = InBoneContainer->GetCompactParentIndex(OutCompactIndex);
				OutParentComponentMatrix = ((ParentCompact >= 0) && (ParentCompact < InPose.Num()))
					? EAnimPoseMath::GetBoneComponentMatrix(*InBoneContainer, InPose, ParentCompact)
					: Matrix4x4::Identity();
				return TRUE;
			}
			OutCompactIndex = OutBoneIndex;
			if ((OutBoneIndex < 0) || (OutBoneIndex >= InPose.Num()))
			{
				return FALSE;
			}
			OutRawComponentMatrix = EAnimPoseMath::GetBoneComponentMatrix(*InSkeleton, InPose, OutBoneIndex);
			const ESkeleton::EBonePart& Bones = InSkeleton->GetBonePart();
			const SHORT Parent = ((OutBoneIndex < Bones.Num()) ? Bones[OutBoneIndex].Parent : -1);
			OutParentComponentMatrix = ((Parent >= 0) && (Parent < InPose.Num()))
				? EAnimPoseMath::GetBoneComponentMatrix(*InSkeleton, InPose, static_cast<INT32>(Parent))
				: Matrix4x4::Identity();
			return TRUE;
		}

		PE_NODISCARD BOOL32 MakePoseRootRelativeInternal(const ESkeletonBinding& InBinding, INT32 InClipIndex
			, const ESkeletonAnimationClip& InClip, const ESkeleton* InSkeleton
			, const FBoneContainer* InBoneContainer, TArray<EBoneTransform>& InOutPose)
		{
			if ((!InClip.RootMotion.IsEnabled()) || (!InBinding.HasClipRootMotion(InClipIndex)))
			{
				return FALSE;
			}
			INT32 BoneIndex = -1;
			INT32 CompactIndex = -1;
			Matrix4x4 RawComponentMatrix = Matrix4x4::Identity();
			Matrix4x4 ParentComponentMatrix = Matrix4x4::Identity();
			if (GetPoseMotionBoneComponent(InBinding, InClipIndex, InSkeleton, InBoneContainer
				, InOutPose, BoneIndex, CompactIndex, RawComponentMatrix, ParentComponentMatrix) == FALSE)
			{
				return FALSE;
			}
			Vector3 ReferencePosition = Vector3::Zero();
			Quaternion ReferenceRotation = Quaternion::Identity();
			if (!InBinding.GetClipRootMotionReference(InClipIndex, ReferencePosition, ReferenceRotation))
			{
				return FALSE;
			}
			const EAnimRootMotion::FRigidTransform Reference = { ReferencePosition, ReferenceRotation };
			const EAnimRootMotion::FRigidTransform RawComponent = EAnimRootMotion::FromMatrix(RawComponentMatrix);
			const EAnimRootMotion::FRigidTransform RootTransform
				= EAnimRootMotion::ExtractRootTransform(InClip.RootMotion, Reference, RawComponent);
			const Matrix4x4 DesiredComponentMatrix = RawComponentMatrix
				* EAnimRootMotion::ToMatrix(RootTransform).Inverse();
			const Matrix4x4 DesiredLocalMatrix = DesiredComponentMatrix * ParentComponentMatrix.Inverse();
			const ETransform LocalTransform = ETransform::FromMatrix(DesiredLocalMatrix);
			EBoneTransform& OutLocal = ((InBoneContainer) && (InBoneContainer->IsValid()))
				? InOutPose[CompactIndex] : InOutPose[BoneIndex];
			OutLocal.Position = LocalTransform.GetLocation_Local();
			OutLocal.Rotation = Quaternion::Normalize(LocalTransform.GetRotation_Local());
			OutLocal.Scaling = LocalTransform.GetScaling_Local();
			return TRUE;
		}
	}

	namespace EAnimRootMotion
	{
		Quaternion ExtractYawTwist(const Quaternion& InDeltaRotation, const Vector3& InUpAxis)
		{
			const Quaternion Delta = Quaternion::Normalize(InDeltaRotation);
			const Vector3 UpAxis = NormalizeGroundAxis(InUpAxis);
			const Vector3 VectorPart(Delta.x, Delta.y, Delta.z);
			const FLOAT Projected = Vector3::Dot(VectorPart, UpAxis);
			Quaternion Twist(UpAxis.x * Projected, UpAxis.y * Projected, UpAxis.z * Projected, Delta.w);
			const FLOAT LengthSq = (Twist.x * Twist.x) + (Twist.y * Twist.y)
				+ (Twist.z * Twist.z) + (Twist.w * Twist.w);
			if (LengthSq <= 1.0e-12f)
			{
				return Quaternion::Identity();
			}
			Twist = Quaternion::Normalize(Twist);
			// Keep rotation continuous and shortest around the up axis.
			if (Twist.w < 0.0f)
			{
				Twist = Quaternion(-Twist.x, -Twist.y, -Twist.z, -Twist.w);
			}
			return Twist;
		}

		FRigidTransform ExtractRootTransform(const FAnimationRootMotionProfile& InProfile
			, const FRigidTransform& InReference, const FRigidTransform& InCurrent)
		{
			FRigidTransform Result;
			const Vector3 UpAxis = NormalizeGroundAxis(InProfile.GroundAxis);
			const FLOAT Scale = ((InProfile.Scale > 0.0f) ? InProfile.Scale : 1.0f);
			const BOOL32 bFullTranslation = (InProfile.TranslationMode
				== EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_FULL3D) ? TRUE : FALSE;
			const BOOL32 bFullRotation = (InProfile.RotationMode
				== EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_FULL3D) ? TRUE : FALSE;
			const Quaternion DeltaRotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
				Quaternion::Inverse(Quaternion::Normalize(InReference.Rotation))
				, Quaternion::Normalize(InCurrent.Rotation)));
			if ((bFullTranslation != FALSE) && (bFullRotation != FALSE))
			{
				// Full root bone mode is the ordinary rigid reference-to-current transform.
				Result.Rotation = DeltaRotation;
				const Vector3 RotatedReferencePosition = QuaternionTransformVector(Result.Rotation
					, InReference.Position);
				Result.Position = (InCurrent.Position - RotatedReferencePosition) * Scale;
				return Result;
			}
			switch (InProfile.TranslationMode)
			{
			case EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_FULL3D:
				Result.Position = (InCurrent.Position - InReference.Position) * Scale;
				break;
			case EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_GROUND_PLANE:
				Result.Position = ProjectOnGroundPlane(InCurrent.Position - InReference.Position
					, UpAxis) * Scale;
				break;
			case EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_NONE:
			default:
				Result.Position = Vector3::Zero();
				break;
			}
			switch (InProfile.RotationMode)
			{
			case EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_FULL3D:
				Result.Rotation = DeltaRotation;
				break;
			case EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_YAW:
				Result.Rotation = ExtractYawTwist(DeltaRotation, UpAxis);
				break;
			case EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_NONE:
			default:
				Result.Rotation = Quaternion::Identity();
				break;
			}
			return Result;
		}

		Matrix4x4 ToMatrix(const FRigidTransform& InTransform)
		{
			return MakeMatrix4x4(InTransform.Position, Quaternion::Normalize(InTransform.Rotation)
				, Vector3::One());
		}

		FRigidTransform FromMatrix(const Matrix4x4& InMatrix)
		{
			const ETransform Transform = ETransform::FromMatrix(InMatrix);
			FRigidTransform Result;
			Result.Position = Transform.GetLocation_Local();
			Result.Rotation = Quaternion::Normalize(Transform.GetRotation_Local());
			return Result;
		}

		FAnimRootMotionDelta MakeDelta(const FRigidTransform& InTransform, BOOL32 bInHasDelta)
		{
			FAnimRootMotionDelta Result;
			Result.bHasDelta = bInHasDelta;
			Result.DeltaPosition = InTransform.Position;
			Result.DeltaRotation = Quaternion::Normalize(InTransform.Rotation);
			return Result;
		}

		FAnimRootMotionDelta ComposeDeltas(const FAnimRootMotionDelta& InFirst
			, const FAnimRootMotionDelta& InSecond)
		{
			FAnimRootMotionDelta Result;
			Result.bHasDelta = ((InFirst.bHasDelta != FALSE) || (InSecond.bHasDelta != FALSE)) ? TRUE : FALSE;
			Result.bResetRootMotionReference = ((InFirst.bResetRootMotionReference != FALSE)
				|| (InSecond.bResetRootMotionReference != FALSE)) ? TRUE : FALSE;
			const Matrix4x4 FirstMatrix = MakeMatrix4x4(InFirst.DeltaPosition, InFirst.DeltaRotation, Vector3::One());
			const Matrix4x4 SecondMatrix = MakeMatrix4x4(InSecond.DeltaPosition, InSecond.DeltaRotation, Vector3::One());
			const FRigidTransform Combined = FromMatrix(FirstMatrix * SecondMatrix);
			Result.DeltaPosition = Combined.Position;
			Result.DeltaRotation = Combined.Rotation;
			Result.bHasDelta = IsDeltaMeaningful(Result);
			return Result;
		}

		void BlendDeltas(const FAnimRootMotionDelta& InA, const FAnimRootMotionDelta& InB
			, FLOAT InAlpha, FAnimRootMotionDelta& OutDelta)
		{
			const FLOAT Alpha = EMath::Clamp(InAlpha, 0.0f, 1.0f);
			const BOOL32 bHasA = (InA.bHasDelta != FALSE) ? TRUE : FALSE;
			const BOOL32 bHasB = (InB.bHasDelta != FALSE) ? TRUE : FALSE;
			const BOOL32 bResetA = (InA.bResetRootMotionReference != FALSE) ? TRUE : FALSE;
			const BOOL32 bResetB = (InB.bResetRootMotionReference != FALSE) ? TRUE : FALSE;
			const Vector3 PositionA = (bHasA ? InA.DeltaPosition : Vector3::Zero());
			const Vector3 PositionB = (bHasB ? InB.DeltaPosition : Vector3::Zero());
			const Quaternion RotationA = (bHasA ? InA.DeltaRotation : Quaternion::Identity());
			const Quaternion RotationB = (bHasB ? InB.DeltaRotation : Quaternion::Identity());
			OutDelta = FAnimRootMotionDelta();
			OutDelta.DeltaPosition = Vector3::Lerp(PositionA, PositionB, Alpha);
			OutDelta.DeltaRotation = Quaternion::Normalize(
				Quaternion::SLerp(RotationA, RotationB, Alpha));
			OutDelta.bHasDelta = ((bHasA || bHasB) && (IsDeltaMeaningful(OutDelta) != FALSE)) ? TRUE : FALSE;
			OutDelta.bResetRootMotionReference = ((bResetA || bResetB) ? TRUE : FALSE);
		}

		void BlendPoseRootMotion(const FAnimRootMotionDelta& InA, const FAnimRootMotionDelta& InB
			, FLOAT InAlpha, FAnimRootMotionDelta& OutDelta)
		{
			BlendDeltas(InA, InB, InAlpha, OutDelta);
		}

		void ResetWeightedBlend(FAnimRootMotionDelta& OutDelta, FLOAT& OutTotalWeight)
		{
			OutDelta = FAnimRootMotionDelta();
			OutTotalWeight = 0.0f;
		}

		void AddWeightedDelta(FAnimRootMotionDelta& InOutDelta, FLOAT& InOutTotalWeight
			, const FAnimRootMotionDelta& InDelta, FLOAT InWeight)
		{
			const FLOAT Weight = EMath::Max(InWeight, 0.0f);
			if (Weight <= 0.0f)
			{
				return;
			}
			const Vector3 Position = ((InDelta.bHasDelta != FALSE) ? InDelta.DeltaPosition : Vector3::Zero());
			const BOOL32 bReset = (InDelta.bResetRootMotionReference != FALSE) ? TRUE : FALSE;
			const Quaternion Rotation = ((InDelta.bHasDelta != FALSE) ? InDelta.DeltaRotation : Quaternion::Identity());
			if (InOutTotalWeight <= 1.0e-6f)
			{
				InOutDelta = FAnimRootMotionDelta();
				InOutDelta.bHasDelta = (InDelta.bHasDelta != FALSE) ? TRUE : FALSE;
				InOutDelta.bResetRootMotionReference = bReset;
				InOutDelta.DeltaPosition = Position;
				InOutDelta.DeltaRotation = Rotation;
				InOutTotalWeight = Weight;
				return;
			}
			const FLOAT NewTotal = InOutTotalWeight + Weight;
			const FLOAT Alpha = (NewTotal > 0.0f) ? (Weight / NewTotal) : 0.0f;
			InOutDelta.DeltaPosition = Vector3::Lerp(InOutDelta.DeltaPosition, Position, Alpha);
			InOutDelta.DeltaRotation = Quaternion::Normalize(
				Quaternion::SLerp(InOutDelta.DeltaRotation, Rotation, Alpha));
			InOutDelta.bHasDelta = ((InOutDelta.bHasDelta != FALSE) || (InDelta.bHasDelta != FALSE))
				? TRUE : FALSE;
			InOutDelta.bResetRootMotionReference = ((InOutDelta.bResetRootMotionReference != FALSE) || bReset)
				? TRUE : FALSE;
			InOutTotalWeight = NewTotal;
		}

		BOOL32 SampleClipDelta(const ESkeletonBinding& InBinding, INT32 InClipIndex
			, const ESkeletonAnimationClip& InClip, const TArray<FAnimClipTimeSegment>& InSegments
			, FAnimRootMotionDelta& OutDelta)
		{
			OutDelta = FAnimRootMotionDelta();
			if ((!InClip.RootMotion.IsEnabled()) || (!InBinding.HasClipRootMotion(InClipIndex))
				|| (InSegments.Num() <= 0))
			{
				return FALSE;
			}
			const FLOAT TicksPerSecond = ((InClip.TicksPerSecond > 1.0e-3f)
				? InClip.TicksPerSecond : EEngineSettings::ENGINE_ANIMATION_DEFAULT_TICKS_PER_SECOND);
			if (TicksPerSecond <= 0.0f)
			{
				return FALSE;
			}
			Vector3 ReferencePosition = Vector3::Zero();
			Quaternion ReferenceRotation = Quaternion::Identity();
			if (!InBinding.GetClipRootMotionReference(InClipIndex, ReferencePosition, ReferenceRotation))
			{
				return FALSE;
			}
			const FRigidTransform Reference = { ReferencePosition, ReferenceRotation };
			Matrix4x4 TotalDelta = Matrix4x4::Identity();
			BOOL32 bHasSegment = FALSE;
			for (INT32 SegmentIndex = 0; SegmentIndex < InSegments.Num(); SegmentIndex++)
			{
				const FAnimClipTimeSegment& Segment = InSegments[SegmentIndex];
				if (EMath::Abs(Segment.EndSeconds - Segment.StartSeconds) <= 1.0e-7f)
				{
					continue;
				}
				Vector3 StartPosition = Vector3::Zero();
				Quaternion StartRotation = Quaternion::Identity();
				Vector3 EndPosition = Vector3::Zero();
				Quaternion EndRotation = Quaternion::Identity();
				const FLOAT StartKeyTime = EMath::Clamp(Segment.StartSeconds * TicksPerSecond
					, 0.0f, InClip.Duration);
				const FLOAT EndKeyTime = EMath::Clamp(Segment.EndSeconds * TicksPerSecond
					, 0.0f, InClip.Duration);
				if ((!InBinding.SampleClipRootMotionBoneTransform(InClipIndex, StartKeyTime
						, StartPosition, StartRotation))
					|| (!InBinding.SampleClipRootMotionBoneTransform(InClipIndex, EndKeyTime
						, EndPosition, EndRotation)))
				{
					continue;
				}
				const FRigidTransform StartTransform = { StartPosition, StartRotation };
				const FRigidTransform EndTransform = { EndPosition, EndRotation };
				const FRigidTransform StartRoot = ExtractRootTransform(InClip.RootMotion, Reference, StartTransform);
				const FRigidTransform EndRoot = ExtractRootTransform(InClip.RootMotion, Reference, EndTransform);
				const Matrix4x4 StartRootMatrix = ToMatrix(StartRoot);
				const Matrix4x4 EndRootMatrix = ToMatrix(EndRoot);
				const Matrix4x4 SegmentDelta = StartRootMatrix.Inverse() * EndRootMatrix;
				TotalDelta = TotalDelta * SegmentDelta;
				bHasSegment = TRUE;
			}
			if (bHasSegment == FALSE)
			{
				return FALSE;
			}
			OutDelta = MakeDelta(FromMatrix(TotalDelta), TRUE);
			OutDelta.bHasDelta = IsDeltaMeaningful(OutDelta);
			return TRUE;
		}

		BOOL32 MakePoseRootRelative(const ESkeletonBinding& InBinding, INT32 InClipIndex
			, const ESkeletonAnimationClip& InClip, const ESkeleton* InSkeleton
			, const FBoneContainer* InBoneContainer, FAnimPose& InOutPose)
		{
			return MakePoseRootRelative(InBinding, InClipIndex, InClip, InSkeleton
				, InBoneContainer, InOutPose.LocalTransforms);
		}

		BOOL32 MakePoseRootRelative(const ESkeletonBinding& InBinding, INT32 InClipIndex
			, const ESkeletonAnimationClip& InClip, const ESkeleton* InSkeleton
			, const FBoneContainer* InBoneContainer, TArray<EBoneTransform>& InOutPose)
		{
			return MakePoseRootRelativeInternal(InBinding, InClipIndex, InClip, InSkeleton
				, InBoneContainer, InOutPose);
		}

		BOOL32 AppendClipRootMotionBoneIndex(const ESkeletonBinding& InBinding, INT32 InClipIndex
			, const ESkeleton* InSkeleton, const FBoneContainer* InBoneContainer
			, TArray<INT32>& InOutPoseIndices)
		{
			if ((!InSkeleton) || (!InBinding.HasClipRootMotion(InClipIndex)))
			{
				return FALSE;
			}
			const INT32 BoneIndex = InBinding.GetClipRootMotionBoneIndex(InClipIndex);
			if ((BoneIndex < 0) || (BoneIndex >= InSkeleton->GetBoneCount()))
			{
				return FALSE;
			}
			INT32 PoseIndex = BoneIndex;
			if ((InBoneContainer) && (InBoneContainer->IsValid()))
			{
				PoseIndex = InBoneContainer->GetCompactBoneIndex(BoneIndex);
				if ((PoseIndex < 0) || (PoseIndex >= InBoneContainer->GetBoneNum()))
				{
					return FALSE;
				}
			}
			for (INT32 Index = 0; Index < InOutPoseIndices.Num(); Index++)
			{
				if (InOutPoseIndices[Index] == PoseIndex)
				{
					return FALSE;
				}
			}
			InOutPoseIndices.Add(PoseIndex);
			return TRUE;
		}

		void AppendSkeletonRootBoneIndices(const ESkeleton* InSkeleton
			, const FBoneContainer* InBoneContainer, TArray<INT32>& InOutPoseIndices)
		{
			if (!InSkeleton)
			{
				return;
			}
			const ESkeleton::EBonePart& Bones = InSkeleton->GetBonePart();
			for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
			{
				if (Bones[BoneIndex].Parent >= 0)
				{
					continue;
				}
				INT32 PoseIndex = BoneIndex;
				if ((InBoneContainer) && (InBoneContainer->IsValid()))
				{
					PoseIndex = InBoneContainer->GetCompactBoneIndex(BoneIndex);
					if (PoseIndex < 0)
					{
						continue;
					}
				}
				if ((InOutPoseIndices.Find(PoseIndex) == -1))
				{
					InOutPoseIndices.Add(PoseIndex);
				}
			}
		}

		BOOL32 ComputeClipSwitchRootAlignment(const ESkeleton& InSkeleton
			, const FBoneContainer* InBoneContainer, const FAnimPose& InPreviousPose
			, const FAnimPose& InCurrentPose, INT32 InMotionBoneIndex, const Vector3& InUpAxis
			, FAnimRootMotionDelta& OutDelta, Matrix4x4& OutPreviousPoseRebaseTransform)
		{
			OutDelta = FAnimRootMotionDelta();
			OutPreviousPoseRebaseTransform = Matrix4x4::Identity();
			if ((InMotionBoneIndex < 0) || (InMotionBoneIndex >= InSkeleton.GetBoneCount())
				|| (InPreviousPose.bValid == FALSE) || (InCurrentPose.bValid == FALSE))
			{
				return FALSE;
			}
			Matrix4x4 PreviousMotionMatrix = Matrix4x4::Identity();
			Matrix4x4 CurrentMotionMatrix = Matrix4x4::Identity();
			if ((InBoneContainer) && (InBoneContainer->IsValid()))
			{
				const INT32 CompactIndex = InBoneContainer->GetCompactBoneIndex(InMotionBoneIndex);
				if ((CompactIndex < 0) || (CompactIndex >= InPreviousPose.LocalTransforms.Num())
					|| (CompactIndex >= InCurrentPose.LocalTransforms.Num()))
				{
					return FALSE;
				}
				PreviousMotionMatrix = EAnimPoseMath::GetBoneComponentMatrix(*InBoneContainer
					, InPreviousPose.LocalTransforms, CompactIndex);
				CurrentMotionMatrix = EAnimPoseMath::GetBoneComponentMatrix(*InBoneContainer
					, InCurrentPose.LocalTransforms, CompactIndex);
			}
			else
			{
				if ((InMotionBoneIndex >= InPreviousPose.LocalTransforms.Num())
					|| (InMotionBoneIndex >= InCurrentPose.LocalTransforms.Num()))
				{
					return FALSE;
				}
				PreviousMotionMatrix = EAnimPoseMath::GetBoneComponentMatrix(InSkeleton
					, InPreviousPose.LocalTransforms, InMotionBoneIndex);
				CurrentMotionMatrix = EAnimPoseMath::GetBoneComponentMatrix(InSkeleton
					, InCurrentPose.LocalTransforms, InMotionBoneIndex);
			}
			const Matrix4x4 MotionDeltaMatrix = CurrentMotionMatrix.Inverse() * PreviousMotionMatrix;
			const ETransform MotionDeltaTransform = ETransform::FromMatrix(MotionDeltaMatrix);
			const Vector3 UpAxis = ((InUpAxis.LengthSquare() > 1.0e-6f)
				? Vector3::Normalize(InUpAxis) : Vector3::YVector());
			Vector3 DeltaPosition = MotionDeltaTransform.GetLocation_Local();
			DeltaPosition = DeltaPosition - (UpAxis * Vector3::Dot(DeltaPosition, UpAxis));
			const Quaternion DeltaRotation = ExtractYawTwist(
				Quaternion::Normalize(MotionDeltaTransform.GetRotation_Local()), UpAxis);
			if ((DeltaPosition.LengthSquare() <= 1.0e-10f)
				&& (EMath::Abs(DeltaRotation.w) >= 0.999999f))
			{
				return FALSE;
			}
			const FRigidTransform AlignmentTransform = { DeltaPosition, DeltaRotation };
			const Matrix4x4 AlignmentMatrix = ToMatrix(AlignmentTransform);
			OutPreviousPoseRebaseTransform = AlignmentMatrix.Inverse();
			OutDelta.bHasDelta = TRUE;
			OutDelta.bResetRootMotionReference = TRUE;
			OutDelta.DeltaPosition = DeltaPosition;
			OutDelta.DeltaRotation = DeltaRotation;
			return TRUE;
		}

		void ApplyPoseComponentTransform(const ESkeleton& InSkeleton
			, const FBoneContainer* InBoneContainer, FAnimPose& InOutPose
			, const Matrix4x4& InTransform)
		{
			if (InOutPose.bValid == FALSE)
			{
				return;
			}
			ApplyBoneTransformsComponentTransform(InSkeleton, InBoneContainer
				, InOutPose.LocalTransforms, InTransform);
		}

		void ApplyBoneTransformsComponentTransform(const ESkeleton& InSkeleton
			, const FBoneContainer* InBoneContainer, TArray<EBoneTransform>& InOutTransforms
			, const Matrix4x4& InTransform)
		{
			const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
			for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
			{
				if (Bones[BoneIndex].Parent >= 0)
				{
					continue;
				}
				INT32 PoseIndex = BoneIndex;
				if ((InBoneContainer) && (InBoneContainer->IsValid()))
				{
					PoseIndex = InBoneContainer->GetCompactBoneIndex(BoneIndex);
				}
				if ((PoseIndex < 0) || (PoseIndex >= InOutTransforms.Num()))
				{
					continue;
				}
				EBoneTransform& Local = InOutTransforms[PoseIndex];
				const Matrix4x4 LocalMatrix = MakeMatrix4x4(Local.Position, Local.Rotation, Local.Scaling);
				const ETransform Rebased = ETransform::FromMatrix(LocalMatrix * InTransform);
				Local.Position = Rebased.GetLocation_Local();
				Local.Rotation = Quaternion::Normalize(Rebased.GetRotation_Local());
				Local.Scaling = Rebased.GetScaling_Local();
			}
		}

		BOOL32 ComputeClipSwitchRootAlignmentForClips(const ESkeleton& InSkeleton
			, const FBoneContainer* InBoneContainer
			, const ESkeletonAnimationClip* InPreviousClip
			, const ESkeletonAnimationClip* InCurrentClip
			, const FAnimPose& InPreviousPose, const FAnimPose& InCurrentPose
			, FAnimRootMotionDelta& OutDelta, Matrix4x4& OutPreviousPoseRebaseTransform
			, BOOL32 bInLogMismatch)
		{
			OutDelta = FAnimRootMotionDelta();
			OutPreviousPoseRebaseTransform = Matrix4x4::Identity();
			if ((!InPreviousClip) || (!InCurrentClip))
			{
				return FALSE;
			}
			const BOOL32 bPreviousEnabled = InPreviousClip->RootMotion.IsEnabled();
			const BOOL32 bCurrentEnabled = InCurrentClip->RootMotion.IsEnabled();
			if ((bPreviousEnabled == FALSE) && (bCurrentEnabled == FALSE))
			{
				return FALSE;
			}
			if ((bPreviousEnabled != FALSE) && (bCurrentEnabled != FALSE))
			{
				const Vector3 PreviousUpAxis = NormalizeGroundAxis(InPreviousClip->RootMotion.GroundAxis);
				const Vector3 CurrentUpAxis = NormalizeGroundAxis(InCurrentClip->RootMotion.GroundAxis);
				if ((InPreviousClip->RootMotion.SourceBoneName != InCurrentClip->RootMotion.SourceBoneName)
					|| (EMath::Abs(Vector3::Dot(PreviousUpAxis, CurrentUpAxis)) < 0.999f))
				{
					if (bInLogMismatch != FALSE)
					{
						PE_LOG_WARN(EString(PE_TEXT("Root motion reference transfer skipped: clip '"))
							+ InPreviousClip->ClipName + EString(PE_TEXT("' and clip '"))
							+ InCurrentClip->ClipName
							+ EString(PE_TEXT("' use different motion bones or up axes.")));
					}
					return FALSE;
				}
			}
			const FAnimationRootMotionProfile& AlignmentProfile = ((bPreviousEnabled != FALSE)
				? InPreviousClip->RootMotion : InCurrentClip->RootMotion);
			const USHORT* AlignmentBone = InSkeleton.GetBoneMapping().FindValueAsPtr(
				AlignmentProfile.SourceBoneName);
			if ((!AlignmentBone) || (static_cast<INT32>(*AlignmentBone) >= InSkeleton.GetBoneCount()))
			{
				return FALSE;
			}
			const INT32 AlignmentBoneIndex = static_cast<INT32>(*AlignmentBone);
			const Vector3 AlignmentUpAxis = NormalizeGroundAxis(AlignmentProfile.GroundAxis);
			return ComputeClipSwitchRootAlignment(InSkeleton, InBoneContainer, InPreviousPose
				, InCurrentPose, AlignmentBoneIndex, AlignmentUpAxis, OutDelta
				, OutPreviousPoseRebaseTransform);
		}

		void RemoveSkeletonRootBoneIndices(const ESkeleton& InSkeleton
			, const FBoneContainer* InBoneContainer, TArray<INT32>& InOutPoseIndices)
		{
			const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
			TArray<INT32> RootPoseIndices;
			for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
			{
				if (Bones[BoneIndex].Parent >= 0)
				{
					continue;
				}
				INT32 PoseIndex = BoneIndex;
				if ((InBoneContainer) && (InBoneContainer->IsValid()))
				{
					PoseIndex = InBoneContainer->GetCompactBoneIndex(BoneIndex);
				}
				if (PoseIndex >= 0)
				{
					RootPoseIndices.Add(PoseIndex);
				}
			}
			for (INT32 RemoveIndex = 0; RemoveIndex < RootPoseIndices.Num(); RemoveIndex++)
			{
				for (INT32 Index = InOutPoseIndices.Num() - 1; Index >= 0; Index--)
				{
					if (InOutPoseIndices[Index] == RootPoseIndices[RemoveIndex])
					{
						InOutPoseIndices.RemoveAt(Index);
					}
				}
			}
		}
	}

}
