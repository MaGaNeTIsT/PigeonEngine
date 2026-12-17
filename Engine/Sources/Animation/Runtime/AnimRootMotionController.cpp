#include <Animation/Runtime/AnimRootMotionController.h>

#include <Animation/Runtime/AnimInstance.h>
#include <PigeonBase/Object/Actor.h>
#include <PigeonBase/Object/Component/Primitive/SkeletalMeshComponent.h>

namespace PigeonEngine
{
	void FAnimRootMotionController::Reset()
	{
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

	void FAnimRootMotionController::Apply(EAnimInstance& InAnimInstance, const FAnimRootMotionDelta& InDelta)
	{
		PSkeletalMeshComponent* Component = InAnimInstance.Component;
		if ((!Component) || (bEnabled == FALSE))
		{
			return;
		}
		if ((bHasReferenceComponentWorldMatrix == FALSE) || (InDelta.bResetRootMotionReference != FALSE))
		{
			ReferenceComponentWorldMatrix = Component->GetCachedLocalToWorldMatrix();
			ReferenceComponentWorldRotation = Component->GetComponentWorldRotation();
			bHasReferenceComponentWorldMatrix = TRUE;
		}
		if ((InDelta.bHasDelta == FALSE)
			|| ((InDelta.DeltaPosition.LengthSquare() <= 1.0e-12f)
				&& (EMath::Abs(InDelta.DeltaRotation.w) >= 0.999999f)))
		{
			return;
		}
		// Convert the component-space update delta into a world-space right delta around the
		// segment's mesh reference transform. Pose from the source node is already root-relative.
		const Matrix4x4 ComponentSpaceDelta = MakeMatrix4x4(InDelta.DeltaPosition
			, Quaternion::Normalize(InDelta.DeltaRotation), Vector3::One());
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
