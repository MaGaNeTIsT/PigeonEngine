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
		if ((!InDelta.bHasDelta) || (!InAnimInstance.Component))
		{
			return;
		}
		// Root motion is authored in the skeleton/component space. The mesh can be rotated
		// relative to its owner (axis conversion, facing offsets) and scaled relative to the
		// world (metre-authored sources placed in a centimetre world), so apply the component
		// scale before the world rotation.
		const Quaternion ComponentWorldRotation = InAnimInstance.Component->GetComponentWorldRotation();
		const Vector3 ComponentWorldScale = InAnimInstance.Component->GetComponentWorldScale();
		const Vector3 ScaledDeltaPosition(InDelta.DeltaPosition.x * ComponentWorldScale.x
			, InDelta.DeltaPosition.y * ComponentWorldScale.y
			, InDelta.DeltaPosition.z * ComponentWorldScale.z);
		const Vector3 WorldDeltaPosition = QuaternionTransformVector(ComponentWorldRotation, ScaledDeltaPosition);
		const Quaternion WorldDeltaRotation = Quaternion::MultiplyQuaternion(ComponentWorldRotation
			, Quaternion::MultiplyQuaternion(InDelta.DeltaRotation, Quaternion::Inverse(ComponentWorldRotation)));
		LastAppliedRootMotionWorld = FAnimRootMotionDelta();
		LastAppliedRootMotionWorld.bHasDelta = TRUE;
		LastAppliedRootMotionWorld.DeltaPosition = WorldDeltaPosition;
		LastAppliedRootMotionWorld.DeltaRotation = WorldDeltaRotation;
		AppliedRootMotionVersion += 1u;
		if (PActor* OwnerActor = InAnimInstance.Component->GetOwnerActor())
		{
			if (WorldDeltaPosition.Length() > 1e-6f)
			{
				OwnerActor->SetActorLocation(OwnerActor->GetActorLocation() + WorldDeltaPosition);
			}
			// The delta is a world-space rotation applied after the actor's current rotation.
			OwnerActor->SetActorRotation(Quaternion::MultiplyQuaternion(OwnerActor->GetActorRotation()
				, WorldDeltaRotation));
		}
		else
		{
			const ETransform& CurrentTransform = InAnimInstance.Component->GetTransform();
			if (PSceneComponent* Parent = InAnimInstance.Component->GetParentComponent())
			{
				// The written transform is parent-local, so convert the world delta into the
				// parent's space first instead of mixing spaces.
				const Quaternion ParentWorldRotation = Parent->GetComponentWorldRotation();
				const Vector3 ParentWorldScale = Parent->GetComponentWorldScale();
				auto SafeScale = [](FLOAT InValue) -> FLOAT
				{
					return ((EMath::Abs(InValue) > 1.0e-6f) ? InValue : 1.0f);
				};
				const Vector3 ParentLocalDelta = QuaternionTransformVector(
					Quaternion::Inverse(ParentWorldRotation)
					, Vector3(WorldDeltaPosition.x / SafeScale(ParentWorldScale.x)
						, WorldDeltaPosition.y / SafeScale(ParentWorldScale.y)
						, WorldDeltaPosition.z / SafeScale(ParentWorldScale.z)));
				const Quaternion ParentLocalRotation = Quaternion::MultiplyQuaternion(
					Quaternion::Inverse(ParentWorldRotation)
					, Quaternion::MultiplyQuaternion(WorldDeltaRotation, ParentWorldRotation));
				ETransform NewTransform(CurrentTransform.GetLocation_Local() + ParentLocalDelta
					, Quaternion::MultiplyQuaternion(CurrentTransform.GetRotation_Local(), ParentLocalRotation)
					, CurrentTransform.GetScaling_Local());
				InAnimInstance.Component->SetComponentTransform(NewTransform);
			}
			else
			{
				ETransform NewTransform(CurrentTransform.GetLocation_Local() + WorldDeltaPosition
					, Quaternion::MultiplyQuaternion(CurrentTransform.GetRotation_Local(), WorldDeltaRotation)
					, CurrentTransform.GetScaling_Local());
				InAnimInstance.Component->SetComponentTransform(NewTransform);
			}
		}
	}


}
