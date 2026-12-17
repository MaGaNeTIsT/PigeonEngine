#include "MovementComponent.h"
#include "../../../../../../../EngineThirdParty/JoltPhysics/Headers/Shapes.h"
#include "../../../../../../../EngineThirdParty/JoltPhysics/Headers/PhysicsManager.h"
#include "../../../../../../../EngineThirdParty/JoltPhysics/Headers/Character/CharacterVirtual.h"
#include "../../../../../../../EngineThirdParty/JoltPhysics/Headers/Character/CharacterBase.h"
#include "PigeonBase/Object/World/World.h"
#include "PigeonBase/Object/Component/Primitive/SkeletalMeshComponent.h"
#include <Animation/Runtime/AnimInstance.h>
#include "Base/Math/Math.h"

namespace PigeonEngine
{
	namespace
	{
		Vector3 GetCharacterWorldUp(const PCharacter* InCharacter)
		{
			if (InCharacter && InCharacter->GetWorld())
			{
				return InCharacter->GetWorld()->GetUpVector();
			}

			return Vector3::YVector();
		}
	}

	PMovementComponent::~PMovementComponent()
	{
	}

	void PMovementComponent::Init()
	{
		PActorComponent::Init();
	}

	void PMovementComponent::BeginAddedToScene(PWorld* World)
	{
		PActorComponent::BeginAddedToScene(World);
		if (CharacterActor)
		{
			LastSyncedPosition = CharacterActor->GetActorLocation();
			LastSyncedRotation = CharacterActor->GetActorRotation();
			bHasSyncedTransform = TRUE;
			bMotionMatchingGrounded = FALSE;
		}
		RegisterPostPhysicsTick();
		// Root-motion consumption must run after the skeletal mesh's animation tick.
		SetTickPriority(100);
		RegisterAnimationTick();
	}

	void PMovementComponent::RemovedFromScene()
	{
		UnregisterAnimationTick();
		UnregisterPostPhysicsTick();
		CachedRootMotionAnimInstance = nullptr;
		ConsumedRootMotionVersion = 0u;
		bHasSyncedTransform = FALSE;
		LastSyncedPosition = Vector3::Zero();
		LastSyncedRotation = Quaternion::Identity();
		PActorComponent::RemovedFromScene();
	}

	void PMovementComponent::Uninit()
	{
		PActorComponent::Uninit();
	}

	void PMovementComponent::HandlePostPhysicsTick(FLOAT deltaTime)
	{
		(void)deltaTime;
		if (!CharacterActor)
		{
			return;
		}

		if (FCharacterVirtual* Character = CharacterActor->GetPhysicsCharacter())
		{
			const Vector3 WorldUp = GetCharacterWorldUp(CharacterActor);
			const BOOL32 bWasGrounded = bMotionMatchingGrounded;
			bMotionMatchingGrounded = ((Character->IsSupported()) ? TRUE : FALSE);
			MotionMatchingVerticalSpeed = Vector3::Dot(Character->GetLinearVelocity(), WorldUp);
			if ((bWasGrounded == FALSE) && (bMotionMatchingGrounded != FALSE))
			{
				bPendingLandIntent = TRUE;
			}
			const Vector3 NewPosition = Character->GetPosition();
			const Quaternion NewRotation = Character->GetRotation();
			if (!bHasSyncedTransform || PhysicsUtility::HasTransformChanged(NewPosition, NewRotation, LastSyncedPosition, LastSyncedRotation))
			{
				CharacterActor->SetActorLocation(NewPosition);
				CharacterActor->SetActorRotation(NewRotation);
				LastSyncedPosition = NewPosition;
				LastSyncedRotation = NewRotation;
				bHasSyncedTransform = TRUE;
			}
		}
	}

	void PMovementComponent::HandleInput(const ECharacterMoveInput& Input)
	{
		if ((CharacterActor) && (CharacterActor->MotionMatchingEnabled != FALSE))
		{
			const FLOAT ForwardInput = EMath::Clamp(Input.YInput, -1.f, 1.f);
			const FLOAT TurnInput = EMath::Clamp(Input.XInput, -1.f, 1.f);
			MotionMatchingForwardInput = ForwardInput;
			MotionMatchingTurnInput = TurnInput;
			bMotionMatchingRunInput = (Input.bRun != FALSE) ? TRUE : FALSE;
			const FLOAT StandingSpeed = (bMotionMatchingRunInput != FALSE)
				? CharacterActor->MotionMatchingRunSpeed : CharacterActor->MotionMatchingWalkSpeed;
			const FLOAT TargetSpeed = (bMotionMatchingCrouched != FALSE)
				? CharacterActor->MotionMatchingCrouchSpeed : StandingSpeed;
			const PSkeletalMeshComponent* Mesh = CharacterActor->GetSkeletalMeshComponent();
			MotionMatchingDesiredWorldVelocity = ((Mesh)
				? Mesh->GetAnimationForwardVector() : Vector3::Zero())
				* (ForwardInput * TargetSpeed);
			MotionMatchingDesiredYawRate = TurnInput
				* EMath::DegreesToRadians(CharacterActor->MotionMatchingTurnRateDegrees)
				* CharacterActor->MotionMatchingYawSign;
			if (Input.bJumpPressed != FALSE)
			{
				if (const FCharacterVirtual* Character = CharacterActor->GetPhysicsCharacter())
				{
					if (Character->IsSupported())
					{
						bPendingJumpIntent = TRUE;
					}
				}
			}
			// Still process stance/jump transitions; horizontal velocity is owned by root motion.
			HandleInputInternal(Vector3::Zero(), Input.bJump, Input.bCrouchPressed, Input.bRun);
			return;
		}
		MotionMatchingForwardInput = 0.0f;
		MotionMatchingTurnInput = 0.0f;
		bMotionMatchingRunInput = FALSE;
		MotionMatchingDesiredWorldVelocity = Vector3::Zero();
		MotionMatchingDesiredYawRate = 0.0f;
		Vector3 MovementDirection = CharacterActor->GetActorForwardVector() * EMath::Clamp(Input.YInput, -1.f, 1.f) + CharacterActor->GetActorRightVector() * EMath::Clamp(Input.XInput, -1.f, 1.f);
		MovementDirection.Normalize();
		HandleInputInternal(MovementDirection, Input.bJump, Input.bCrouchPressed, Input.bRun);
	}

	void PMovementComponent::HandleInputInternal(Vector3 InMovementDirection, BOOL32 InJump, BOOL32 InSwitchStance, BOOL32 InRun)
	{
		FCharacterVirtual* Character = CharacterActor->GetPhysicsCharacter();
		const Vector3 WorldUp = GetCharacterWorldUp(CharacterActor);
		//character->SetPositionAndRotation(CharacterActor->GetActorLocation(), CharacterActor->GetActorRotation());
		FCharacterBase::EGroundState GroundState = Character->GetGroundState();
		if (GroundState == FCharacterBase::EGroundState::OnSteepGround
			|| GroundState == FCharacterBase::EGroundState::NotSupported)
		{
			Vector3 Normal = Character->GetGroundNormal();
			Normal -= WorldUp * Vector3::Dot(Normal, WorldUp);
			float Dot = Normal.Dot(InMovementDirection);
		if (Dot < 0.0f && Normal.LengthSquare() > PE_SMALL_NUMBER)
				InMovementDirection -= (Dot * Normal) / Normal.LengthSquare();
		}

		// Stance switch
		if (InSwitchStance)
		{
			bMotionMatchingCrouched = ((bMotionMatchingCrouched != FALSE) ? FALSE : TRUE);
			Character->SetShape(Character->GetShape() == CharacterActor->GetStandingShape() ? CharacterActor->GetCrouchingShape() : CharacterActor->GetStandingShape(), 1.5f * 0.02f);
		}
		bMotionMatchingGrounded = ((Character->IsSupported()) ? TRUE : FALSE);
		MotionMatchingVerticalSpeed = Vector3::Dot(Character->GetLinearVelocity(), WorldUp);

		if (CharacterActor->ControlMovementDuringJump || Character->IsSupported())
		{
			// Update velocity
			Vector3 CurrentVelocity = Character->GetLinearVelocity();
			if (CharacterActor->MotionMatchingEnabled != FALSE)
			{
				// MM owns horizontal displacement through root motion; keep only vertical
				// velocity and the jump impulse so Jolt still handles gravity/landing.
				Vector3 VerticalVelocity = WorldUp * Vector3::Dot(CurrentVelocity, WorldUp);
				if (InJump && Character->IsSupported())
				{
					VerticalVelocity += WorldUp * (CharacterActor->JumpSpeed
						- Vector3::Dot(VerticalVelocity, WorldUp));
				}
				Character->SetLinearVelocity(VerticalVelocity);
			}
			else
			{
				Vector3 DesiredVelocity = (InRun ? CharacterActor->CharacterRunSpeed : CharacterActor->CharacterSpeed) * InMovementDirection;
				DesiredVelocity += WorldUp * Vector3::Dot(CurrentVelocity, WorldUp);
				Vector3 NewVelocity = 0.75f * CurrentVelocity + 0.25f * DesiredVelocity;

				// Jump
				if (InJump && Character->IsSupported())
					NewVelocity += WorldUp * (CharacterActor->JumpSpeed - Vector3::Dot(NewVelocity, WorldUp));

				// Update the velocity
				Character->SetLinearVelocity(NewVelocity);
			}
		}

	}

	void PMovementComponent::PumpMotionMatchingInput()
	{
		if (!CharacterActor)
		{
			return;
		}
		PSkeletalMeshComponent* Mesh = CharacterActor->GetSkeletalMeshComponent();
		if (!Mesh)
		{
			return;
		}
		if (CharacterActor->MotionMatchingEnabled == FALSE)
		{
			Mesh->ClearMotionMatchingInput();
			Mesh->ClearMotionMatchingIntent();
			return;
		}
		FMotionMatchingIntent Intent;
		Intent.bCrouched = bMotionMatchingCrouched;
		Intent.GroundState = ((bMotionMatchingGrounded != FALSE)
			? EMotionMatchingGroundState::Grounded : EMotionMatchingGroundState::InAir);
		Intent.bJumpPressed = bPendingJumpIntent;
		Intent.bLanded = bPendingLandIntent;
		Intent.VerticalSpeed = MotionMatchingVerticalSpeed;
		Mesh->SetMotionMatchingIntent(Intent);
		bPendingJumpIntent = FALSE;
		bPendingLandIntent = FALSE;
		const FLOAT StandingSpeed = (bMotionMatchingRunInput != FALSE)
			? CharacterActor->MotionMatchingRunSpeed : CharacterActor->MotionMatchingWalkSpeed;
		const FLOAT TargetSpeed = (bMotionMatchingCrouched != FALSE)
			? CharacterActor->MotionMatchingCrouchSpeed : StandingSpeed;
		// Root motion can rotate the actor between fixed input ticks; derive the desired
		// world velocity from the local intent and the animation rig's facing direction.
		MotionMatchingDesiredWorldVelocity = Mesh->GetAnimationForwardVector()
			* (MotionMatchingForwardInput * TargetSpeed);
		MotionMatchingDesiredYawRate = MotionMatchingTurnInput
			* EMath::DegreesToRadians(CharacterActor->MotionMatchingTurnRateDegrees)
			* CharacterActor->MotionMatchingYawSign;
		(void)Mesh->SetMotionMatchingInputFromWorldVelocity(MotionMatchingDesiredWorldVelocity
			, MotionMatchingDesiredYawRate);
	}

	void PMovementComponent::HandleAnimationTick(FLOAT deltaTime)
	{
		(void)deltaTime;
		if ((!CharacterActor) || (CharacterActor->MotionMatchingEnabled == FALSE))
		{
			return;
		}
		FCharacterVirtual* Character = CharacterActor->GetPhysicsCharacter();
		PSkeletalMeshComponent* Mesh = CharacterActor->GetSkeletalMeshComponent();
		EAnimInstance* AnimInstance = (Mesh ? Mesh->GetAnimInstance() : nullptr);
		if ((!Character) || (!AnimInstance))
		{
			return;
		}
		if (CachedRootMotionAnimInstance != AnimInstance)
		{
			CachedRootMotionAnimInstance = AnimInstance;
			ConsumedRootMotionVersion = 0u;
		}
		FAnimRootMotionDelta Delta;
		if (AnimInstance->ConsumeAppliedRootMotionWorld(Delta, ConsumedRootMotionVersion) == FALSE)
		{
			return;
		}
		const Vector3 WorldUp = GetCharacterWorldUp(CharacterActor);
		Vector3 HorizontalDelta = Delta.DeltaPosition
			- WorldUp * Vector3::Dot(Delta.DeltaPosition, WorldUp);
		const FLOAT MaxDelta = CharacterActor->MotionMatchingMaxRootDelta;
		if ((MaxDelta > 0.0f) && (HorizontalDelta.Length() > MaxDelta))
		{
			HorizontalDelta = Vector3::Normalize(HorizontalDelta) * MaxDelta;
		}
		const Vector3 NewPosition = Character->GetPosition() + HorizontalDelta;
		const Quaternion NewRotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
			Delta.DeltaRotation, Character->GetRotation()));
		Character->SetPositionAndRotation(NewPosition, NewRotation);
	}
}
