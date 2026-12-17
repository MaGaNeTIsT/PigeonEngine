#pragma once
#include "../Component.h"
#include "../ActorComponent.h"
#include "../../Actor/LevelCharacter.h"
#include "CharacterInputTypes.h"


namespace PigeonEngine 
{
	class EAnimInstance;

	enum class MoveType : UINT8
	{
		Move,
		Stop,
		None
	};

	struct EMoveState
	{
		Vector3 Direction;
		MoveType MoveType;
		int Order;
	};

	class PMovementComponent :public PActorComponent
	{
	public:
		PMovementComponent() :CharacterActor(nullptr) { POBJ_DEBUGNAME_SET(this, "MovementComponent"); }
		PMovementComponent(PCharacter* InCharacter) :CharacterActor(InCharacter) {};
		virtual ~PMovementComponent();

		// Created by PCharacter::InitCharacter; a factory-created one would have no character.
		PE_NODISCARD virtual BOOL32 ShouldSerializeToLevel() const override { return FALSE; }

		virtual void Init() override;
		virtual void Uninit() override;

		void SetCharacter(PCharacter* InCharacter) { CharacterActor = InCharacter; };

		void HandleInput(const ECharacterMoveInput& Input);
		// Feeds the current MM intent to the skeletal mesh before the ANIMATION tick runs.
		void PumpMotionMatchingInput();

	private:
		virtual void BeginAddedToScene(PWorld* World) override;
		virtual void RemovedFromScene() override;
		virtual void HandleInputInternal(Vector3 InMovementDirection, BOOL32 InJump, BOOL32 InSwitchStance, BOOL32 InRun);
		virtual void HandlePostPhysicsTick(FLOAT deltaTime) override;
		virtual void HandleAnimationTick(FLOAT deltaTime) override;

	public:


	private:
		PCharacter* CharacterActor = nullptr;
		BOOL32 bHasSyncedTransform = FALSE;
		Vector3 LastSyncedPosition = Vector3::Zero();
		Quaternion LastSyncedRotation = Quaternion::Identity();
		// Motion Matching intent cached by fixed input and consumed by the variable tick.
		// Local inputs are kept separate from the world velocity because root motion can
		// rotate the actor between input pumps.
		FLOAT MotionMatchingForwardInput = 0.0f;
		FLOAT MotionMatchingTurnInput = 0.0f;
		BOOL32 bMotionMatchingRunInput = FALSE;
		Vector3 MotionMatchingDesiredWorldVelocity = Vector3::Zero();
		FLOAT MotionMatchingDesiredYawRate = 0.0f;
		// Root motion is produced by the mesh's animation tick and consumed once afterwards.
		const EAnimInstance* CachedRootMotionAnimInstance = nullptr;
		UINT64 ConsumedRootMotionVersion = 0u;
		// Motion Matching gameplay intent. Edges are latched until the next input pump.
		BOOL32 bMotionMatchingCrouched = FALSE;
		BOOL32 bMotionMatchingGrounded = FALSE;
		BOOL32 bPendingJumpIntent = FALSE;
		BOOL32 bPendingLandIntent = FALSE;
		FLOAT MotionMatchingVerticalSpeed = 0.0f;
	};
}
