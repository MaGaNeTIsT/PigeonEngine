#include <Animation/Runtime/AnimRootMotionController.h>

#include <Animation/Runtime/AnimInstance.h>
#include <Animation/Runtime/AnimationMontage.h>
#include <Animation/Core/AnimationPoseMath.h>
#include <PigeonBase/Object/Actor.h>
#include <PigeonBase/Object/Component/Primitive/SkeletalMeshComponent.h>

namespace PigeonEngine
{
	void FAnimRootMotionController::Reset()
	{
		RootMotionExtractor.Reset();
		LastAppliedRootMotionWorld = FAnimRootMotionDelta();
		AppliedRootMotionVersion += 1u;
		ReferenceComponentWorldMatrix = Matrix4x4::Identity();
		ReferenceComponentWorldRotation = Quaternion::Identity();
		bHasReferenceComponentWorldMatrix = FALSE;
	}

	BOOL32 FAnimRootMotionController::ConsumeAppliedWorld(FAnimRootMotionDelta& OutDelta
		, UINT64& InOutConsumedVersion) const
	{
		if (AppliedRootMotionVersion <= InOutConsumedVersion)
		{
			return FALSE;
		}
		InOutConsumedVersion = AppliedRootMotionVersion;
		if (LastAppliedRootMotionWorld.bHasDelta == FALSE)
		{
			return FALSE;
		}
		OutDelta = LastAppliedRootMotionWorld;
		return TRUE;
	}

	void FAnimRootMotionController::Compute(const EAnimInstance& InAnimInstance, FAnimPose& InOutPose
		, FLOAT InDeltaSeconds, FAnimRootMotionDelta& OutDelta) const
	{
		OutDelta = FAnimRootMotionDelta();
		if ((!bEnabled) || (InDeltaSeconds <= 0.0f))
		{
			return;
		}

		// A full-body montage owns the rendered pose, so it also owns root motion. The graph
		// delta must not pre-empt it; the final pose is differenced below instead.
		const BOOL32 bFullBodyMontage = InAnimInstance.HasFullBodyMontage();
		if (InOutPose.RootMotion.bHasDelta)
		{
			if (bFullBodyMontage == FALSE)
			{
				OutDelta = InOutPose.RootMotion;
				InOutPose.RootMotion = FAnimRootMotionDelta();
				RootMotionExtractor.Reset();
				return;
			}
			InOutPose.RootMotion = FAnimRootMotionDelta();
		}
		// The graph owns root motion through its nodes unless a full-body montage replaced the
		// pose. Legacy clip/blend-space instances have no InAnimInstance.AnimGraph and use pose differencing.
		if ((bFullBodyMontage == FALSE) && (InAnimInstance.AnimGraph != nullptr))
		{
			RootMotionExtractor.Reset();
			return;
		}

		const ESkeleton* Skeleton = (InAnimInstance.Proxy.Binding.IsValid()
			? InAnimInstance.Proxy.Binding.GetSkeleton() : nullptr);
		if ((!Skeleton) && (InAnimInstance.Component) && (InAnimInstance.Component->GetSkeletonAsset()))
		{
			Skeleton = InAnimInstance.Component->GetSkeletonAsset()->GetStoragedResource();
		}
		if ((!Skeleton) || (BoneIndex < 0) || (BoneIndex >= Skeleton->GetBoneCount()))
		{
			return;
		}
		const BOOL32 bCompact = ((InAnimInstance.Proxy.BoneContainer.IsValid()) ? TRUE : FALSE);
		const INT32 PoseRootIndex = (bCompact
			? InAnimInstance.Proxy.BoneContainer.GetCompactBoneIndex(BoneIndex) : BoneIndex);
		if ((PoseRootIndex < 0) || (PoseRootIndex >= InOutPose.LocalTransforms.Num()))
		{
			return;
		}
		const EBoneTransform CurrentLocal = InOutPose.LocalTransforms[PoseRootIndex];
		Vector3 CurrentComponentPosition;
		Quaternion CurrentComponentRotation;
		if (bCompact != FALSE)
		{
			CurrentComponentPosition = EAnimPoseMath::GetBoneComponentPosition(
				InAnimInstance.Proxy.BoneContainer, InOutPose.LocalTransforms, PoseRootIndex);
			CurrentComponentRotation = EAnimPoseMath::GetBoneComponentRotation(
				InAnimInstance.Proxy.BoneContainer, InOutPose.LocalTransforms, PoseRootIndex);
		}
		else
		{
			CurrentComponentPosition = EAnimPoseMath::GetBoneComponentPosition(
				*Skeleton, InOutPose.LocalTransforms, PoseRootIndex);
			CurrentComponentRotation = EAnimPoseMath::GetBoneComponentRotation(
				*Skeleton, InOutPose.LocalTransforms, PoseRootIndex);
		}

		const EAnimMontageInstance* FullBodyMontage = (bFullBodyMontage != FALSE
			? InAnimInstance.FindFullBodyMontage() : nullptr);
		const EAnimationClipPlayer* LoopPlayer = ((FullBodyMontage)
			? &FullBodyMontage->GetClipPlayer() : &InAnimInstance.Proxy.ClipPlayer);
		const ESkeletonBinding* LoopBinding = ((FullBodyMontage)
			? ((FullBodyMontage->GetActiveBindingOverride())
				? FullBodyMontage->GetActiveBindingOverride() : &InAnimInstance.Proxy.Binding) : &InAnimInstance.Proxy.Binding);
		const BOOL32 bLooped = ((LoopPlayer->HasLoopedLastAdvance() != FALSE)
			&& (LoopBinding) && (LoopBinding->IsValid())) ? TRUE : FALSE;
		Vector3 LoopEndComponentPosition = CurrentComponentPosition;
		Quaternion LoopEndComponentRotation = CurrentComponentRotation;
		Vector3 LoopStartComponentPosition = CurrentComponentPosition;
		Quaternion LoopStartComponentRotation = CurrentComponentRotation;
		if (bLooped != FALSE)
		{
			// REPEAT wrapped this frame. Sample the clip's final and time-0 transforms so the
			// seam delta is (previous -> end) + (clip start -> current), with no lost frame.
			auto SampleMotionBone = [&](EAnimationClipPlayer& InPlayer, Vector3& OutPosition
				, Quaternion& OutRotation) -> void
			{
				FAnimPose SamplePose;
				BOOL32 bSampled = FALSE;
				if (bCompact != FALSE)
				{
					SamplePose.ResetToDefault(*Skeleton, InAnimInstance.Proxy.BoneContainer);
					bSampled = InPlayer.Evaluate(*LoopBinding, InAnimInstance.Proxy.BoneContainer, SamplePose);
				}
				else
				{
					SamplePose.ResetToDefault(*Skeleton);
					bSampled = InPlayer.Evaluate(*LoopBinding, SamplePose);
				}
				if ((bSampled == FALSE) || (PoseRootIndex >= SamplePose.LocalTransforms.Num()))
				{
					return;
				}
				if (bCompact != FALSE)
				{
					OutPosition = EAnimPoseMath::GetBoneComponentPosition(
						InAnimInstance.Proxy.BoneContainer, SamplePose.LocalTransforms, PoseRootIndex);
					OutRotation = EAnimPoseMath::GetBoneComponentRotation(
						InAnimInstance.Proxy.BoneContainer, SamplePose.LocalTransforms, PoseRootIndex);
				}
				else
				{
					OutPosition = EAnimPoseMath::GetBoneComponentPosition(
						*Skeleton, SamplePose.LocalTransforms, PoseRootIndex);
					OutRotation = EAnimPoseMath::GetBoneComponentRotation(
						*Skeleton, SamplePose.LocalTransforms, PoseRootIndex);
				}
			};
			EAnimationClipPlayer EndPlayer = *LoopPlayer;
			const FLOAT Duration = EndPlayer.GetClipDurationSeconds();
			EndPlayer.SetPositionSeconds(EMath::Max(Duration - 1.0e-4f, 0.0f));
			SampleMotionBone(EndPlayer, LoopEndComponentPosition, LoopEndComponentRotation);
			EAnimationClipPlayer StartPlayer = *LoopPlayer;
			StartPlayer.SetPositionSeconds(0.0f);
			SampleMotionBone(StartPlayer, LoopStartComponentPosition, LoopStartComponentRotation);
		}

		if (RootMotionExtractor.HasReference() == FALSE)
		{
			switch (RootMotionRootLock)
			{
			case EAnimationRootMotionRootLockType::ANIMATION_ROOT_LOCK_REF_POSE:
			{
				EBoneTransform BindLocal;
				Vector3 BindPosition = Vector3::Zero();
				Quaternion BindRotation = Quaternion::Identity();
				if (EAnimRootMotion::GetBoneBindComponentTransform(*Skeleton, BoneIndex
					, BindLocal, BindPosition, BindRotation))
				{
					RootMotionExtractor.Begin(BindLocal, BindPosition, BindRotation);
				}
				break;
			}
			case EAnimationRootMotionRootLockType::ANIMATION_ROOT_LOCK_ZERO:
			{
				const EBoneTransform ZeroLocal(Vector3::Zero(), Quaternion::Identity(), Vector3::One());
				Vector3 ZeroPosition = Vector3::Zero();
				Quaternion ZeroRotation = Quaternion::Identity();
				if (EAnimRootMotion::GetBoneComponentTransformFromLocal(*Skeleton, BoneIndex
					, ZeroLocal, ZeroPosition, ZeroRotation))
				{
					RootMotionExtractor.Begin(ZeroLocal, ZeroPosition, ZeroRotation);
				}
				break;
			}
			case EAnimationRootMotionRootLockType::ANIMATION_ROOT_LOCK_FIRST_FRAME:
			default:
				RootMotionExtractor.Begin(CurrentLocal, CurrentComponentPosition, CurrentComponentRotation);
				break;
			}
		}
		EBoneTransform LockedLocal;
		FAnimRootMotionDelta Delta;
		RootMotionExtractor.Advance(CurrentLocal, CurrentComponentPosition, CurrentComponentRotation
			, bLooped, LoopEndComponentPosition, LoopEndComponentRotation
			, LoopStartComponentPosition, LoopStartComponentRotation, LockedLocal, Delta);
		InOutPose.LocalTransforms[PoseRootIndex] = LockedLocal;
		OutDelta = Delta;
	}

	void FAnimRootMotionController::Apply(EAnimInstance& InAnimInstance, const FAnimRootMotionDelta& InDelta)
	{
		PSkeletalMeshComponent* Component = InAnimInstance.Component;
		if (!Component)
		{
			return;
		}
		if (bHasReferenceComponentWorldMatrix == FALSE)
		{
			ReferenceComponentWorldMatrix = Component->GetCachedLocalToWorldMatrix();
			ReferenceComponentWorldRotation = Component->GetComponentWorldRotation();
			bHasReferenceComponentWorldMatrix = TRUE;
		}
		if (InDelta.bHasDelta == FALSE)
		{
			return;
		}
		// The pose delta is a rigid transform in component-local space, where the motion bone
		// has been locked to its reference local transform. Convert it to a world-space delta
		// around the component transform captured when this root-motion reference started:
		// World = Component * ReferenceComponentWorldMatrix, DeltaWorld = Reference^-1 * Delta * Reference.
		// Updating the actor/component transform with DeltaWorld preserves the raw clip trajectory
		// even when the motion bone is offset from the origin, the component is scaled, and the
		// actor rotates over multiple frames.
		const Matrix4x4 ComponentSpaceDelta = MakeMatrix4x4(InDelta.DeltaPosition
			, InDelta.DeltaRotation, Vector3::One());
		const Matrix4x4 WorldTransformDelta = ReferenceComponentWorldMatrix.Inverse()
			* ComponentSpaceDelta * ReferenceComponentWorldMatrix;
		const Quaternion WorldDeltaRotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
			Quaternion::Inverse(ReferenceComponentWorldRotation)
			, Quaternion::MultiplyQuaternion(InDelta.DeltaRotation, ReferenceComponentWorldRotation)));

		PSceneComponent* TargetComponent = Component;
		if (PActor* OwnerActor = Component->GetOwnerActor())
		{
			if (PSceneComponent* RootComponent = OwnerActor->GetRootComponent())
			{
				TargetComponent = RootComponent;
			}
		}
		const Vector3 OldWorldLocation = TargetComponent->GetComponentWorldLocation();
		const Matrix4x4 OldWorldMatrix = TargetComponent->GetCachedLocalToWorldMatrix();
		const Matrix4x4 NewWorldMatrix = OldWorldMatrix * WorldTransformDelta;
		TargetComponent->SetComponentWorldTransform(ETransform::FromMatrix(NewWorldMatrix));
		const Vector3 NewWorldLocation = TargetComponent->GetComponentWorldLocation();

		LastAppliedRootMotionWorld = FAnimRootMotionDelta();
		LastAppliedRootMotionWorld.bHasDelta = TRUE;
		LastAppliedRootMotionWorld.DeltaPosition = NewWorldLocation - OldWorldLocation;
		LastAppliedRootMotionWorld.DeltaRotation = WorldDeltaRotation;
		AppliedRootMotionVersion += 1u;
	}

}
