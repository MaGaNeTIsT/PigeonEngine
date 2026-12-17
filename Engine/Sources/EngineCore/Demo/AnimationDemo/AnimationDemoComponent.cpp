#include "AnimationDemoComponent.h"

#include <Animation/Runtime/AnimInstance.h>
#include <AnimGraphAsset/AnimGraphAsset.h>
#include <Animation/Runtime/AnimationMontage.h>
#include <Animation/Graph/AnimationStateMachine.h>
#include <Animation/Core/AnimationTypes.h>
#include <AnimationAsset/AnimationAsset.h>
#include <AnimationMontageAsset/AnimationMontageAsset.h>
#include <Config/EngineConfig.h>
#include <Development/EditorLogManager.h>
#include <HID/Input/Input.h>
#include <IO/FileHelper.h>
#include <PigeonBase/Object/Actor.h>
#include <PigeonBase/Object/Controller/Controller.h>
#include <PigeonBase/Object/World/World.h>
#include <PigeonBase/Object/Component/Primitive/SkeletalMeshComponent.h>
#include <PigeonBase/Object/Component/SceneComponent.h>
#include <Reflection/Property.h>
#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{
	const EString& GetAnimationDemoModeName(EAnimationDemoMode InMode)
	{
		static const EString ClipSwitch(PE_TEXT("Clip Switching"));
		static const EString Locomotion(PE_TEXT("Locomotion"));
		static const EString StateMachine(PE_TEXT("State Machine"));
		static const EString BlendSpace(PE_TEXT("Blend Space"));
		static const EString AnimGraph(PE_TEXT("Anim Graph"));
		static const EString Montage(PE_TEXT("Montage"));
		static const EString Layers(PE_TEXT("Layers + Aim"));
		static const EString IK(PE_TEXT("Two-Bone IK"));
		static const EString Curves(PE_TEXT("Float Curves"));
		static const EString MovingGraph(PE_TEXT("Moving AnimGraph"));
		static const EString RootMotion(PE_TEXT("Root Motion"));
		static const EString RootMotionAttack(PE_TEXT("Root Motion Attack"));
		static const EString LODSweep(PE_TEXT("LOD / Compact Sweep"));
		static const EString Retarget(PE_TEXT("Retarget (Goblin)"));
		static const EString SourceReview(PE_TEXT("Source Review"));
		static const EString RetargetPose(PE_TEXT("Retarget Pose"));
		static const EString MotionMatching(PE_TEXT("Motion Matching"));
		switch (InMode)
		{
		case EAnimationDemoMode::Locomotion:	return Locomotion;
		case EAnimationDemoMode::StateMachine:	return StateMachine;
		case EAnimationDemoMode::BlendSpace:	return BlendSpace;
		case EAnimationDemoMode::AnimGraph:		return AnimGraph;
		case EAnimationDemoMode::Montage:		return Montage;
		case EAnimationDemoMode::Layers:		return Layers;
		case EAnimationDemoMode::IK:			return IK;
		case EAnimationDemoMode::Curves:		return Curves;
		case EAnimationDemoMode::MovingGraph:	return MovingGraph;
		case EAnimationDemoMode::RootMotion:	return RootMotion;
		case EAnimationDemoMode::RootMotionAttack: return RootMotionAttack;
		case EAnimationDemoMode::LODSweep:		return LODSweep;
		case EAnimationDemoMode::Retarget:		return Retarget;
		case EAnimationDemoMode::SourceReview:	return SourceReview;
		case EAnimationDemoMode::RetargetPose:	return RetargetPose;
		case EAnimationDemoMode::MotionMatching: return MotionMatching;
		case EAnimationDemoMode::ClipSwitch:
		default:								return ClipSwitch;
		}
	}

	BOOL32 IsAnimationDemoMovementMode(EAnimationDemoMode InMode)
	{
		return ((InMode == EAnimationDemoMode::MovingGraph)
			|| (InMode == EAnimationDemoMode::MotionMatching)) ? TRUE : FALSE;
	}

	namespace
	{
		void RegisterClassProperties()
		{
			const size_t ClassHash = GetClassHashCode<PAnimationDemoComponent>();
			const UINT32 EditFlags = static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("Label"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetLabel(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetLabel(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("ProbeId"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetProbeId(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetProbeId(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, INT32>(ClassHash, PE_TEXT("Mode"),
				[](const PAnimationDemoComponent* Component) -> INT32 { return Component->GetModeValue(); },
				[](PAnimationDemoComponent* Component, const INT32& Value) -> void { Component->SetMode(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("ClipA"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetClipA(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetClipA(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("ClipB"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetClipB(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetClipB(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("ClipC"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetClipC(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetClipC(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, FLOAT>(ClassHash, PE_TEXT("BlendSeconds"),
				[](const PAnimationDemoComponent* Component) -> FLOAT { return Component->GetBlendSeconds(); },
				[](PAnimationDemoComponent* Component, const FLOAT& Value) -> void { Component->SetBlendSeconds(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("MontageAsset"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetMontageAssetName(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetMontageAssetName(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("MontageSection"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetMontageSection(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetMontageSection(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("MontageSourcePath"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetMontageSourcePath(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetMontageSourcePath(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("CurveName"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetCurveName(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetCurveName(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, FLOAT>(ClassHash, PE_TEXT("CurveAimScale"),
				[](const PAnimationDemoComponent* Component) -> FLOAT { return Component->GetCurveAimScale(); },
				[](PAnimationDemoComponent* Component, const FLOAT& Value) -> void { Component->SetCurveAimScale(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("LayerClip"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetLayerClip(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetLayerClip(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("AdditiveClip"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetAdditiveClip(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetAdditiveClip(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("AdditiveReference"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetAdditiveReference(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetAdditiveReference(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("IKUpperBone"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetIKUpperBone(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetIKUpperBone(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("IKLowerBone"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetIKLowerBone(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetIKLowerBone(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("IKEndBone"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetIKEndBone(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetIKEndBone(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, Vector3>(ClassHash, PE_TEXT("IKTargetOffset"),
				[](const PAnimationDemoComponent* Component) -> Vector3 { return Component->GetIKTargetOffset(); },
				[](PAnimationDemoComponent* Component, const Vector3& Value) -> void { Component->SetIKTargetOffset(Value); },
				EditFlags);
			AddClassBoolPropertyAccessors<PAnimationDemoComponent>(ClassHash, PE_TEXT("AutoDemo"),
				[](const PAnimationDemoComponent* Component) -> BOOL32 { return Component->IsAutoDemo(); },
				[](PAnimationDemoComponent* Component, const BOOL32& Value) -> void { Component->SetAutoDemo(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, FLOAT>(ClassHash, PE_TEXT("AutoSpeed"),
				[](const PAnimationDemoComponent* Component) -> FLOAT { return Component->GetAutoSpeed(); },
				[](PAnimationDemoComponent* Component, const FLOAT& Value) -> void { Component->SetAutoSpeed(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, FLOAT>(ClassHash, PE_TEXT("WalkSpeed"),
				[](const PAnimationDemoComponent* Component) -> FLOAT { return Component->GetWalkSpeed(); },
				[](PAnimationDemoComponent* Component, const FLOAT& Value) -> void { Component->SetWalkSpeed(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, FLOAT>(ClassHash, PE_TEXT("RunSpeed"),
				[](const PAnimationDemoComponent* Component) -> FLOAT { return Component->GetRunSpeed(); },
				[](PAnimationDemoComponent* Component, const FLOAT& Value) -> void { Component->SetRunSpeed(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, FLOAT>(ClassHash, PE_TEXT("SprintSpeed"),
				[](const PAnimationDemoComponent* Component) -> FLOAT { return Component->GetSprintSpeed(); },
				[](PAnimationDemoComponent* Component, const FLOAT& Value) -> void { Component->SetSprintSpeed(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, FLOAT>(ClassHash, PE_TEXT("LadderWalkSpeed"),
				[](const PAnimationDemoComponent* Component) -> FLOAT { return Component->GetLadderWalkSpeed(); },
				[](PAnimationDemoComponent* Component, const FLOAT& Value) -> void { Component->SetLadderWalkSpeed(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, FLOAT>(ClassHash, PE_TEXT("LadderRunSpeed"),
				[](const PAnimationDemoComponent* Component) -> FLOAT { return Component->GetLadderRunSpeed(); },
				[](PAnimationDemoComponent* Component, const FLOAT& Value) -> void { Component->SetLadderRunSpeed(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, FLOAT>(ClassHash, PE_TEXT("TurnRateDegrees"),
				[](const PAnimationDemoComponent* Component) -> FLOAT { return Component->GetTurnRateDegrees(); },
				[](PAnimationDemoComponent* Component, const FLOAT& Value) -> void { Component->SetTurnRateDegrees(Value); },
				EditFlags);
			AddClassBoolPropertyAccessors<PAnimationDemoComponent>(ClassHash, PE_TEXT("FollowCamera"),
				[](const PAnimationDemoComponent* Component) -> BOOL32 { return Component->IsFollowCamera(); },
				[](PAnimationDemoComponent* Component, const BOOL32& Value) -> void { Component->SetFollowCamera(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("MotionMatchingGraph"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetMotionMatchingGraphName(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetMotionMatchingGraphName(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("RetargetSourceProbeId"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetRetargetSourceProbeId(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetRetargetSourceProbeId(Value); },
				EditFlags);
			AddClassBoolPropertyAccessors<PAnimationDemoComponent>(ClassHash, PE_TEXT("StartMotionMatching"),
				[](const PAnimationDemoComponent* Component) -> BOOL32 { return Component->IsStartMotionMatching(); },
				[](PAnimationDemoComponent* Component, const BOOL32& Value) -> void { Component->SetStartMotionMatching(Value); },
				EditFlags);
			AddClassBoolPropertyAccessors<PAnimationDemoComponent>(ClassHash, PE_TEXT("AutoMoveForward"),
				[](const PAnimationDemoComponent* Component) -> BOOL32 { return Component->IsAutoMoveForward(); },
				[](PAnimationDemoComponent* Component, const BOOL32& Value) -> void { Component->SetAutoMoveForward(Value); },
				EditFlags);
			AddClassBoolPropertyAccessors<PAnimationDemoComponent>(ClassHash, PE_TEXT("TurnStopExercise"),
				[](const PAnimationDemoComponent* Component) -> BOOL32 { return Component->IsTurnStopExercise(); },
				[](PAnimationDemoComponent* Component, const BOOL32& Value) -> void { Component->SetTurnStopExercise(Value); },
				EditFlags);
			AddClassBoolPropertyAccessors<PAnimationDemoComponent>(ClassHash, PE_TEXT("DirectTurnWhileMoving"),
				[](const PAnimationDemoComponent* Component) -> BOOL32 { return Component->IsDirectTurnWhileMoving(); },
				[](PAnimationDemoComponent* Component, const BOOL32& Value) -> void { Component->SetDirectTurnWhileMoving(Value); },
				EditFlags);
			AddClassBoolPropertyAccessors<PAnimationDemoComponent>(ClassHash, PE_TEXT("SpeedLadderExercise"),
				[](const PAnimationDemoComponent* Component) -> BOOL32 { return Component->IsSpeedLadderExercise(); },
				[](PAnimationDemoComponent* Component, const BOOL32& Value) -> void { Component->SetSpeedLadderExercise(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, FLOAT>(ClassHash, PE_TEXT("AutoForwardResetDistance"),
				[](const PAnimationDemoComponent* Component) -> FLOAT { return Component->GetAutoForwardResetDistance(); },
				[](PAnimationDemoComponent* Component, const FLOAT& Value) -> void { Component->SetAutoForwardResetDistance(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("RootMotionWalkAsset"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetRootMotionWalkAsset(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetRootMotionWalkAsset(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("RootMotionWalkClip"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetRootMotionWalkClip(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetRootMotionWalkClip(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("RootMotionRunAsset"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetRootMotionRunAsset(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetRootMotionRunAsset(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("RootMotionRunClip"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetRootMotionRunClip(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetRootMotionRunClip(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("RootMotionAttackAsset"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetRootMotionAttackAsset(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetRootMotionAttackAsset(Value); },
				EditFlags);
			AddClassPropertyAccessors<PAnimationDemoComponent, EString>(ClassHash, PE_TEXT("RootMotionAttackClip"),
				[](const PAnimationDemoComponent* Component) -> EString { return Component->GetRootMotionAttackClip(); },
				[](PAnimationDemoComponent* Component, const EString& Value) -> void { Component->SetRootMotionAttackClip(Value); },
				EditFlags);
		}

		void RegisterClassTypes()
		{
			RegisterClassType<PAnimationDemoComponent, PActorComponent>();
			RegisterClassProperties();
		}

		PE_REGISTER_CLASS_TYPE(&RegisterClassTypes);
	}

	PAnimationDemoComponent::PAnimationDemoComponent()
	{
		POBJ_DEBUGNAME_SET(this, "AnimationDemoComponent");
		SetIsTickable(TRUE);
	}

	PAnimationDemoComponent::~PAnimationDemoComponent()
	{
	}

	void PAnimationDemoComponent::ResolveProbeSetup()
	{
		ProbeRoot = nullptr;
		SkeletalMesh = nullptr;
		bProbeSetupValid = FALSE;
		ProbeSetupIssue = EString();
		PActor* OwnerActor = GetOwnerActor();
		if (!OwnerActor)
		{
			ProbeSetupIssue = EString(PE_TEXT("Probe component has no owning actor."));
			return;
		}
		PSceneComponent* Root = OwnerActor->GetRootComponent();
		if (!Root)
		{
			ProbeSetupIssue = EString(PE_TEXT("Probe actor has no root scene component."));
			return;
		}
		ProbeRoot = Root;
		const auto AppendIssue = [this](const EString& InIssue) -> void
		{
			if (ProbeSetupIssue.Length() > 0u)
			{
				ProbeSetupIssue += EString(PE_TEXT(" "));
			}
			ProbeSetupIssue += InIssue;
		};
		const PActor* AttachedParent = OwnerActor->GetAttachedParentActor();
		// Top-level world actors are attached to the world root, which has no actor parent.
		// Any attached parent that itself has a parent is a gameplay actor hierarchy.
		if ((AttachedParent) && (AttachedParent->GetAttachedParentActor() != nullptr))
		{
			AppendIssue(EString(PE_TEXT("Probe actor must not be parented to another gameplay actor.")));
		}
		if (Vector3::Distance(Root->GetComponentLocalScale(), Vector3::One()) > 1.0e-3f)
		{
			AppendIssue(EString(PE_TEXT("Probe actor root scale must be (1,1,1).")));
		}
		const TArray<PSkeletalMeshComponent*> MeshComponents =
			OwnerActor->GetComponents<PSkeletalMeshComponent>();
		if (MeshComponents.Num() != 1)
		{
			AppendIssue(EString(PE_TEXT("Probe actor must own exactly one PSkeletalMeshComponent.")));
			bProbeSetupValid = (ProbeSetupIssue.Length() == 0u) ? TRUE : FALSE;
			return;
		}
		PSkeletalMeshComponent* Mesh = MeshComponents[0];
		if ((!Mesh) || (Mesh->GetParentComponent() != Root))
		{
			AppendIssue(EString(PE_TEXT("Skeletal mesh must be a direct child of the probe root.")));
			bProbeSetupValid = (ProbeSetupIssue.Length() == 0u) ? TRUE : FALSE;
			return;
		}
		if (Vector3::Distance(Mesh->GetComponentLocalLocation(), Vector3::Zero()) > 1.0e-3f)
		{
			AppendIssue(EString(PE_TEXT("Skeletal mesh local location must be zero.")));
		}
		SkeletalMesh = Mesh;
		bProbeSetupValid = (ProbeSetupIssue.Length() == 0u) ? TRUE : FALSE;
	}

	void PAnimationDemoComponent::ResetProbeToStart()
	{
		if ((GetOwnerActor()) && (bStartCaptured))
		{
			GetOwnerActor()->SetActorLocation(StartLocation);
			GetOwnerActor()->SetActorRotation(StartRotation);
			bHasFollowCameraSmoothedLocation = FALSE;
		}
	}

	Vector3 PAnimationDemoComponent::GetProbeWorldLocation() const
	{
		const PActor* OwnerActor = GetOwnerActor();
		return (OwnerActor ? OwnerActor->GetActorWorldLocation() : StartLocation);
	}

	Quaternion PAnimationDemoComponent::GetProbeWorldRotation() const
	{
		const PActor* OwnerActor = GetOwnerActor();
		return (OwnerActor ? OwnerActor->GetActorWorldRotation() : StartRotation);
	}

	void PAnimationDemoComponent::Init()
	{
		PActorComponent::Init();
		ResolveProbeSetup();
		if ((GetOwnerActor()) && (!bStartCaptured))
		{
			StartLocation = GetOwnerActor()->GetActorWorldLocation();
			StartRotation = GetOwnerActor()->GetActorWorldRotation();
			FollowCameraForward = GetOwnerActor()->GetActorForwardVector();
			FollowCameraRight = GetOwnerActor()->GetActorRightVector();
			bStartCaptured = TRUE;
		}
		LastError = EString();
		BindNotifyListener();
		if (!SkeletalMesh)
		{
			LastError = ((ProbeSetupIssue.Length() > 0u) ? ProbeSetupIssue
				: EString(PE_TEXT("No usable PSkeletalMeshComponent on the owning actor.")));
			PE_LOG_WARN(EString(PE_TEXT("AnimationDemo: '")) + (Label.Length() > 0u ? Label : GetModeName())
				+ EString(PE_TEXT("' has no usable skeletal mesh component: ")) + LastError);
		}
		else if (ProbeSetupIssue.Length() > 0u)
		{
			PE_LOG_WARN(EString(PE_TEXT("AnimationDemo: '")) + (Label.Length() > 0u ? Label : GetModeName())
				+ EString(PE_TEXT("' probe setup warning: ")) + ProbeSetupIssue);
		}
	}

	void PAnimationDemoComponent::Uninit()
	{
		if ((SkeletalMesh) && (NotifyListenerHandle != 0u))
		{
			SkeletalMesh->RemoveAnimNotifyListener(NotifyListenerHandle);
			NotifyListenerHandle = 0u;
		}
		ProbeRoot = nullptr;
		SkeletalMesh = nullptr;
		bProbeSetupValid = FALSE;
		ProbeSetupIssue = EString();
		MontageAsset = nullptr;
		PActorComponent::Uninit();
	}

	void PAnimationDemoComponent::SetMode(INT32 InMode)
	{
		const INT32 Clamped = EMath::Clamp(InMode, 0, static_cast<INT32>(EAnimationDemoMode::Count) - 1);
		Mode = static_cast<EAnimationDemoMode>(Clamped);
		bInitialized = FALSE;
		bMotionMatchingStartAttempted = FALSE;
		ActiveClipIndex = -1;
		LastError = EString();
	}

	EAnimationDemoMode PAnimationDemoComponent::GetMode() const
	{
		return Mode;
	}

	EString PAnimationDemoComponent::GetModeName() const
	{
		return GetAnimationDemoModeName(Mode);
	}

	PSkeletalMeshComponent* PAnimationDemoComponent::GetSkeletalMeshComponent() const
	{
		return SkeletalMesh;
	}

	void PAnimationDemoComponent::Tick(FLOAT InDeltaTime)
	{
		PActorComponent::Tick(InDeltaTime);
		if (!SkeletalMesh)
		{
			return;
		}
		if (NotifyListenerHandle == 0u)
		{
			BindNotifyListener();
		}
		if (!bInitialized)
		{
			ApplyInitialState();
		}
		if (!bInitialized)
		{
			// Graph and asset binding can finish asynchronously. Do not drive controls or
			// actions against a half-bound probe; retry ApplyInitialState on the next tick.
			return;
		}

		if ((IsAnimationDemoMovementMode(Mode) != FALSE) && ((bInputFocus != FALSE) || (bAutoMoveForward != FALSE)))
		{
			ProcessMovement(InDeltaTime);
		}
		if ((bAutoDemo) && (IsAnimationDemoMovementMode(Mode) == FALSE) && (bPaused == FALSE))
		{
			AutoTime += InDeltaTime * AutoSpeed;
			AutoActionTimer += InDeltaTime * AutoSpeed;
			const FLOAT PrimaryValue = 0.5f + 0.5f * EMath::Sin(AutoTime * 1.3f);
			const FLOAT SecondaryValue = 0.5f + 0.5f * EMath::Cos(AutoTime * 0.9f);
			switch (Mode)
			{
			case EAnimationDemoMode::ClipSwitch:
				if (AutoActionTimer >= 2.0f)
				{
					AutoActionTimer = 0.0f;
					TriggerAction();
				}
				break;
			case EAnimationDemoMode::SourceReview:
				if (AutoActionTimer >= 2.0f)
				{
					AutoActionTimer = 0.0f;
					AdvanceReviewClip();
				}
				break;
			case EAnimationDemoMode::StateMachine:
				SetPrimary(PrimaryValue);
				if (AutoActionTimer >= 4.0f)
				{
					AutoActionTimer = 0.0f;
					TriggerAction();
				}
				break;
			case EAnimationDemoMode::Montage:
				if (AutoActionTimer >= 3.0f)
				{
					AutoActionTimer = 0.0f;
					AdvanceAutoMontageSection();
				}
				break;
			case EAnimationDemoMode::IK:
				SetIKTargetOffset(Vector3(45.0f, 20.0f + (SecondaryValue * 70.0f)
					, 55.0f + (PrimaryValue * 50.0f)));
				break;
			case EAnimationDemoMode::Layers:
				SetLayerWeight(PrimaryValue);
				SetAdditiveWeight(SecondaryValue * 0.5f);
				break;
			case EAnimationDemoMode::Curves:
				break;
			case EAnimationDemoMode::RootMotion:
				if (AutoActionTimer >= 4.0f)
				{
					AutoActionTimer = 0.0f;
					TriggerAction();
				}
				break;
			case EAnimationDemoMode::RootMotionAttack:
				if (AutoActionTimer >= 5.0f)
				{
					AutoActionTimer = 0.0f;
					TriggerAction();
				}
				break;
			case EAnimationDemoMode::LODSweep:
				break;
			default:
				SetPrimary(PrimaryValue);
				SetSecondary(SecondaryValue);
				break;
			}
		}

		if (Mode == EAnimationDemoMode::Curves)
		{
			UpdateCurveDrivenAim();
		}
		if (Mode == EAnimationDemoMode::RootMotion)
		{
			ProcessRootMotion(InDeltaTime);
		}
		else if (Mode == EAnimationDemoMode::RootMotionAttack)
		{
			ProcessRootMotion(InDeltaTime);
		}
		else if (Mode == EAnimationDemoMode::LODSweep)
		{
			UpdateLODSweep(InDeltaTime);
		}
		if (((Mode == EAnimationDemoMode::SourceReview) || (Mode == EAnimationDemoMode::RetargetPose))
			&& (AutoForwardResetDistance > 0.0f)
			&& (GetRootMotionDistance() > AutoForwardResetDistance) && GetOwnerActor())
		{
			// Root-motion review clips would otherwise walk the whole row off the floor.
			GetOwnerActor()->SetActorLocation(StartLocation);
			GetOwnerActor()->SetActorRotation(StartRotation);
		}
	}

	void PAnimationDemoComponent::ApplyInitialState()
	{
		if (!SkeletalMesh)
		{
			return;
		}
		const ESkeletonAnimationAsset* AnimationAsset = SkeletalMesh->GetAnimationAsset();
		const ESkeletonAnimation* Animation = (AnimationAsset ? AnimationAsset->GetStoragedResource() : nullptr);
		// The state machine, blend space, graph and root-motion modes own their own assets; only
		// the clip-driven modes need the component's animation asset.
		if ((Mode != EAnimationDemoMode::StateMachine) && (Mode != EAnimationDemoMode::BlendSpace)
			&& (Mode != EAnimationDemoMode::AnimGraph) && (Mode != EAnimationDemoMode::RootMotion)
			&& (Mode != EAnimationDemoMode::RootMotionAttack) && (Mode != EAnimationDemoMode::Retarget)
			&& (Mode != EAnimationDemoMode::RetargetPose) && (IsAnimationDemoMovementMode(Mode) == FALSE)
			&& (!Animation))
		{
			return;
		}

		switch (Mode)
		{
		case EAnimationDemoMode::StateMachine:
			if (!SkeletalMesh->GetAnimInstance()->GetGraphStateMachineInstance())
			{
				return;
			}
			SetFloatParam(EString(PE_TEXT("Speed")), 0.0f);
			break;
		case EAnimationDemoMode::BlendSpace:
			if (!SkeletalMesh->GetBlendSpace())
			{
				return;
			}
			SetBlendPosition(0.0f, 0.0f);
			break;
		case EAnimationDemoMode::AnimGraph:
			if (!SkeletalMesh->GetAnimGraph())
			{
				return;
			}
			SetFloatParam(EString(PE_TEXT("HitWeight")), 0.0f);
			SetFloatParam(EString(PE_TEXT("HitX")), 0.0f);
			SetFloatParam(EString(PE_TEXT("HitY")), 1.0f);
			SetFloatParam(EString(PE_TEXT("AimYaw")), 0.0f);
			SetFloatParam(EString(PE_TEXT("AimPitch")), 0.0f);
			break;
		case EAnimationDemoMode::Montage:
			EnsureMontageAsset();
			if (!MontageAsset)
			{
				return;
			}
			if (!Animation->GetAnimationClip(ClipA))
			{
				return;
			}
			if (!PlayClipByName(ClipA, 0.0f))
			{
				return;
			}
			break;
		case EAnimationDemoMode::Layers:
			if (!PlayClipByName(ClipA, 0.0f))
			{
				return;
			}
			if ((LayerClip.Length() > 0u) && (Animation->GetAnimationClip(LayerClip)))
			{
				SkeletalMesh->SetAnimationLayer(LayerClip, TArray<EString>(), LayerWeight);
			}
			if ((AdditiveClip.Length() > 0u) && (Animation->GetAnimationClip(AdditiveClip)))
			{
				SkeletalMesh->SetAdditiveAnimationLayer(AdditiveClip, AdditiveReference
					, TArray<EString>(), AdditiveWeight);
			}
			SkeletalMesh->SetAimOffsetEnabled(TRUE);
			SkeletalMesh->SetAimOffsetAngles(0.0f, 0.0f);
			break;
		case EAnimationDemoMode::IK:
			if (!PlayClipByName(ClipA, 0.0f))
			{
				return;
			}
			SkeletalMesh->SetTwoBoneIKUpperBone(IKUpperBone);
			SkeletalMesh->SetTwoBoneIKLowerBone(IKLowerBone);
			SkeletalMesh->SetTwoBoneIKEndBone(IKEndBone);
			if (GetOwnerActor())
			{
				const Vector3 PoleWorldOffset = QuaternionTransformVector(
					GetOwnerActor()->GetActorWorldRotation(), Vector3(0.0f, 40.0f, 0.0f));
				SkeletalMesh->SetTwoBoneIKPole(GetProbeWorldLocation() + PoleWorldOffset);
			}
			SkeletalMesh->SetTwoBoneIKWeight(1.0f);
			SkeletalMesh->SetTwoBoneIKEnabled(TRUE);
			SetIKTargetOffset(IKTargetOffset);
			break;
		case EAnimationDemoMode::Curves:
			if (!PlayClipByName(ClipA, 0.0f))
			{
				return;
			}
			SkeletalMesh->SetAimOffsetEnabled(TRUE);
			SkeletalMesh->SetAimOffsetAngles(0.0f, 0.0f);
			break;
		case EAnimationDemoMode::RootMotion:
			if (GetOwnerActor())
			{
				GetOwnerActor()->SetActorLocation(StartLocation);
				GetOwnerActor()->SetActorRotation(StartRotation);
			}
			if (!ApplyRootMotionClip(bRootMotionRun))
			{
				return;
			}
			break;
		case EAnimationDemoMode::RootMotionAttack:
			if (GetOwnerActor())
			{
				GetOwnerActor()->SetActorLocation(StartLocation);
				GetOwnerActor()->SetActorRotation(StartRotation);
			}
			if (!ApplyRootMotionAsset(RootMotionAttackAsset, RootMotionAttackClip, FALSE))
			{
				return;
			}
			break;
		case EAnimationDemoMode::LODSweep:
			if (!PlayClipByName(ClipA, 0.0f))
			{
				return;
			}
			LODSweepTime = 0.0f;
			LODSweepIndex = 0;
			SkeletalMesh->SetAnimationUpdateRate(0.0f);
			SkeletalMesh->SetAnimationBoneLODLevel(0);
			SkeletalMesh->SetInterpolateAnimationUpdates(TRUE);
			break;
		case EAnimationDemoMode::Retarget:
			if (!SkeletalMesh->GetAnimGraph())
			{
				return;
			}
			break;
		case EAnimationDemoMode::SourceReview:
			{
				ReviewClipIndex = 0;
				if (Animation)
				{
					for (INT32 ClipIndex = 0; ClipIndex < Animation->GetAnimationClipNum(); ClipIndex++)
					{
						const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(ClipIndex);
						if ((Clip) && (Clip->ClipName == ClipA))
						{
							ReviewClipIndex = ClipIndex;
							break;
						}
					}
				}
				if (!PlayClipByName(ClipA, 0.0f))
				{
					const ESkeletonAnimationClip* FirstClip = (Animation
						? Animation->GetAnimationClip(0) : nullptr);
					if ((!FirstClip) || (!PlayClipByName(FirstClip->ClipName, 0.0f)))
					{
						return;
					}
					ReviewClipIndex = 0;
				}
				// RetargetPose consumers need one full source-skeleton pose every frame.
				SkeletalMesh->SetAnimationBoneLODLevel(0);
				SkeletalMesh->SetAnimationBoneLODDistance(0.0f);
				SkeletalMesh->SetAnimationUpdateRate(0.0f);
				break;
			}
		case EAnimationDemoMode::RetargetPose:
			if (!SkeletalMesh->GetAnimGraph())
			{
				return;
			}
			break;
		case EAnimationDemoMode::MovingGraph:
		case EAnimationDemoMode::MotionMatching:
			if (bStartMotionMatching != FALSE)
			{
				// The level's AnimGraphAsset binds asynchronously. Wait for that bind instead
				// of recording a failed MM attempt before the graph is ready.
				if ((!SkeletalMesh->GetAnimGraph())
					&& (SkeletalMesh->GetAnimGraphAssetName() == MotionMatchingGraph))
				{
					bMotionMatchingStartAttempted = FALSE;
					return;
				}
				// A missing graph asset is a configuration error; report it once instead of
				// retrying the load and warning on every frame.
				if (bMotionMatchingStartAttempted != FALSE)
				{
					return;
				}
				bMotionMatchingStartAttempted = TRUE;
				if (!SetMotionMatchingEnabled(TRUE))
				{
					return;
				}
			}
			else
			{
				if (!SkeletalMesh->GetAnimGraph())
				{
					return;
				}
				if (HasParameter(EString(PE_TEXT("Moving"))))
				{
					SetFloatParam(EString(PE_TEXT("Moving")), 0.0f);
					SetFloatParam(EString(PE_TEXT("Right")), 0.0f);
					SetFloatParam(EString(PE_TEXT("Forward")), 1.0f);
				}
			}
			MovementSpeed = 0.0f;
			GraphMovingWeight = 0.0f;
			break;
		case EAnimationDemoMode::ClipSwitch:
		case EAnimationDemoMode::Locomotion:
		default:
			if (!PlayClipByName(ClipA, 0.0f))
			{
				return;
			}
			ActiveClipIndex = 0;
			if (Mode == EAnimationDemoMode::Locomotion)
			{
				UpdateLocomotionClip();
			}
			break;
		}
		bInitialized = TRUE;
		PE_LOG_LOG(EString(PE_TEXT("AnimationDemo: ")) + (Label.Length() > 0u ? Label : GetModeName())
			+ EString(PE_TEXT(" ready (")) + GetModeName() + EString(PE_TEXT(").")));
	}

	void PAnimationDemoComponent::UpdateCurveDrivenAim()
	{
		if (!SkeletalMesh)
		{
			return;
		}
		CurveValue = GetDemoCurveValue();
		const FLOAT Yaw = (CurveValue - 0.5f) * 2.0f * CurveAimScale;
		const FLOAT Pitch = (CurveValue - 0.5f) * 2.0f * (CurveAimScale * 0.35f);
		SkeletalMesh->SetAimOffsetEnabled(TRUE);
		SkeletalMesh->SetAimOffsetAngles(Yaw, Pitch);
	}

	BOOL32 PAnimationDemoComponent::HasClip(const EString& InClipName) const
	{
		if ((!SkeletalMesh) || (InClipName.Length() <= 0u))
		{
			return FALSE;
		}
		const ESkeletonAnimationAsset* AnimationAsset = SkeletalMesh->GetAnimationAsset();
		const ESkeletonAnimation* Animation = (AnimationAsset ? AnimationAsset->GetStoragedResource() : nullptr);
		return ((Animation) && (Animation->GetAnimationClip(InClipName) != nullptr)) ? TRUE : FALSE;
	}

	BOOL32 PAnimationDemoComponent::PlayClipByName(const EString& InClipName, FLOAT InFadeSeconds)
	{
		if ((!SkeletalMesh) || (InClipName.Length() <= 0u))
		{
			LastError = EString(PE_TEXT("No clip name or no skeletal mesh."));
			return FALSE;
		}
		const FLOAT Fade = ((InFadeSeconds < 0.0f) ? BlendSeconds : InFadeSeconds);
		if (!SkeletalMesh->PlayAnimation(InClipName, TRUE, 1.0f, Fade))
		{
			LastError = EString(PE_TEXT("Clip is not in the bound animation asset: ")) + InClipName;
			return FALSE;
		}
		const BOOL32 bClipChanged = (ActiveClipName != InClipName) ? TRUE : FALSE;
		ActiveClipName = InClipName;
		LastError = EString();
		bPaused = FALSE;
		if (bClipChanged)
		{
			PE_LOG_LOG(EString(PE_TEXT("AnimationDemo: ")) + (Label.Length() > 0u ? Label : GetModeName())
				+ EString(PE_TEXT(" -> clip ")) + InClipName);
		}
		return TRUE;
	}

	void PAnimationDemoComponent::SelectClip(INT32 InIndex)
	{
		if (!bInitialized)
		{
			return;
		}
		const EString& Clip = GetClipForIndex(InIndex);
		if (Clip.Length() <= 0u)
		{
			return;
		}
		if (Mode == EAnimationDemoMode::Locomotion)
		{
			LocomotionSpeed = ((InIndex <= 0) ? 0.0f : ((InIndex == 1) ? 1.0f : 2.5f));
		}
		if (PlayClipByName(Clip))
		{
			ActiveClipIndex = InIndex;
		}
	}

	const EString& PAnimationDemoComponent::GetClipForIndex(INT32 InIndex) const
	{
		switch (InIndex)
		{
		case 1: return ClipB;
		case 2: return ClipC;
		case 0:
		default: return ClipA;
		}
	}

	void PAnimationDemoComponent::SetPrimary(FLOAT InValue)
	{
		if (!bInitialized)
		{
			return;
		}
		Primary = EMath::Clamp(InValue, 0.0f, 1.0f);
		switch (Mode)
		{
		case EAnimationDemoMode::Locomotion:
			LocomotionSpeed = Primary * 3.0f;
			UpdateLocomotionClip();
			break;
		case EAnimationDemoMode::StateMachine:
			if (HasParameter(EString(PE_TEXT("Speed"))))
			{
				SetFloatParam(EString(PE_TEXT("Speed")), Primary * 2.0f);
			}
			break;
		case EAnimationDemoMode::BlendSpace:
			SetBlendPosition((Primary * 2.0f - 1.0f) * 10.0f, (Secondary * 2.0f - 1.0f) * 10.0f);
			break;
		case EAnimationDemoMode::AnimGraph:
			if (HasParameter(EString(PE_TEXT("HitWeight"))))
			{
				SetFloatParam(EString(PE_TEXT("HitWeight")), Primary);
			}
			break;
		case EAnimationDemoMode::Layers:
			SetLayerWeight(Primary);
			break;
		case EAnimationDemoMode::MovingGraph:
		case EAnimationDemoMode::MotionMatching:
			break;
		default:
			break;
		}
	}

	void PAnimationDemoComponent::SetSecondary(FLOAT InValue)
	{
		if (!bInitialized)
		{
			return;
		}
		Secondary = EMath::Clamp(InValue, 0.0f, 1.0f);
		switch (Mode)
		{
		case EAnimationDemoMode::BlendSpace:
			SetBlendPosition((Primary * 2.0f - 1.0f) * 10.0f, (Secondary * 2.0f - 1.0f) * 10.0f);
			break;
		case EAnimationDemoMode::AnimGraph:
			if (HasParameter(EString(PE_TEXT("HitX"))))
			{
				SetFloatParam(EString(PE_TEXT("HitX")), (Secondary - 0.5f) * 2.0f);
				SetFloatParam(EString(PE_TEXT("HitY")), Primary);
			}
			break;
		case EAnimationDemoMode::IK:
			SetIKTargetOffset(Vector3(IKTargetOffset.x, Secondary * 80.0f, IKTargetOffset.z));
			break;
		case EAnimationDemoMode::MovingGraph:
		case EAnimationDemoMode::MotionMatching:
			break;
		default:
			break;
		}
	}

	void PAnimationDemoComponent::TriggerAction()
	{
		if (!bInitialized)
		{
			return;
		}
		switch (Mode)
		{
		case EAnimationDemoMode::ClipSwitch:
			SelectClip((ActiveClipIndex == 0) ? 1 : 0);
			break;
		case EAnimationDemoMode::Locomotion:
			LocomotionSpeed = ((LocomotionSpeed > 0.5f) ? 0.0f : 2.5f);
			UpdateLocomotionClip();
			break;
		case EAnimationDemoMode::StateMachine:
			if (HasParameter(EString(PE_TEXT("Hit"))))
			{
				TriggerParam(EString(PE_TEXT("Hit")));
			}
			break;
		case EAnimationDemoMode::BlendSpace:
			SetBlendPosition(0.0f, 0.0f);
			break;
		case EAnimationDemoMode::AnimGraph:
			if (HasParameter(EString(PE_TEXT("HitWeight"))))
			{
				SetFloatParam(EString(PE_TEXT("HitWeight")), (Primary > 0.5f) ? 0.0f : 1.0f);
			}
			break;
		case EAnimationDemoMode::Montage:
			PlayMontageSection(MontageSection);
			break;
		case EAnimationDemoMode::Layers:
			SetLayerWeight((LayerWeight > 0.5f) ? 0.0f : 1.0f);
			break;
		case EAnimationDemoMode::IK:
			if (SkeletalMesh)
			{
				SkeletalMesh->SetTwoBoneIKEnabled((SkeletalMesh->IsTwoBoneIKEnabled() != FALSE) ? FALSE : TRUE);
			}
			break;
		case EAnimationDemoMode::Curves:
			SetPaused((bPaused != FALSE) ? FALSE : TRUE);
			break;
		case EAnimationDemoMode::SourceReview:
			AdvanceReviewClip();
			break;
		case EAnimationDemoMode::RetargetPose:
			break;
		case EAnimationDemoMode::MovingGraph:
		case EAnimationDemoMode::MotionMatching:
			SetRunToggled((bRunToggle != FALSE) ? FALSE : TRUE);
			break;
		case EAnimationDemoMode::RootMotion:
			if (GetOwnerActor())
			{
				GetOwnerActor()->SetActorLocation(StartLocation);
				GetOwnerActor()->SetActorRotation(StartRotation);
			}
			bRootMotionRun = ((bRootMotionRun != FALSE) ? FALSE : TRUE);
			ApplyRootMotionClip(bRootMotionRun);
			break;
		case EAnimationDemoMode::RootMotionAttack:
			if (GetOwnerActor())
			{
				GetOwnerActor()->SetActorLocation(StartLocation);
				GetOwnerActor()->SetActorRotation(StartRotation);
			}
			ApplyRootMotionAsset(RootMotionAttackAsset, RootMotionAttackClip, FALSE);
			break;
		case EAnimationDemoMode::LODSweep:
			LODSweepTime = 0.0f;
			LODSweepIndex = ((LODSweepIndex + 1) % 5);
			if (SkeletalMesh)
			{
				const INT32 Depths[5] = { 0, 3, 6, 9, 12 };
				SkeletalMesh->SetAnimationBoneLODLevel(Depths[LODSweepIndex]);
			}
			break;
		case EAnimationDemoMode::Retarget:
			break;
		default:
			break;
		}
	}

	void PAnimationDemoComponent::ResetDemo()
	{
		Primary = 0.0f;
		Secondary = 0.0f;
		LayerWeight = 0.5f;
		AdditiveWeight = 0.0f;
		LocomotionSpeed = 0.0f;
		MovementSpeed = 0.0f;
		GraphMovingWeight = 0.0f;
		bRunToggle = FALSE;
		ActiveClipIndex = -1;
		ReviewClipIndex = -1;
		LastError = EString();
		LastNotifyName = EString();
		LastNotifyTime = 0.0f;
		LastNotifyPhase = 0;
		if ((GetOwnerActor()) && (bStartCaptured))
		{
			ResetProbeToStart();
			if ((bInitialized != FALSE) && (IsAnimationDemoMovementMode(Mode) != FALSE)
				&& (bMotionMatchingEnabled == FALSE) && HasParameter(EString(PE_TEXT("Moving"))))
			{
				SetFloatParam(EString(PE_TEXT("Moving")), 0.0f);
				SetFloatParam(EString(PE_TEXT("Right")), 0.0f);
				SetFloatParam(EString(PE_TEXT("Forward")), 1.0f);
			}
		}
		if (SkeletalMesh)
		{
			SkeletalMesh->StopMontage();
			SkeletalMesh->SetAnimationLayerWeight(LayerWeight);
			SkeletalMesh->SetAdditiveAnimationLayerWeight(AdditiveWeight);
			SkeletalMesh->SetTwoBoneIKWeight(1.0f);
			if (Mode == EAnimationDemoMode::RootMotion)
			{
				bRootMotionRun = FALSE;
				ApplyRootMotionClip(FALSE);
			}
			else if (Mode == EAnimationDemoMode::RootMotionAttack)
			{
				ApplyRootMotionAsset(RootMotionAttackAsset, RootMotionAttackClip, FALSE);
			}
			else if (Mode == EAnimationDemoMode::LODSweep)
			{
				LODSweepTime = 0.0f;
				LODSweepIndex = 0;
				SkeletalMesh->SetAnimationBoneLODLevel(0);
			}
		}
		bInitialized = FALSE;
		bPaused = FALSE;
	}

	void PAnimationDemoComponent::SetPaused(BOOL32 bInPaused)
	{
		bPaused = (bInPaused != FALSE);
		if (!SkeletalMesh)
		{
			return;
		}
		if (bPaused)
		{
			SkeletalMesh->PauseAnimation();
			SkeletalMesh->PauseMontage();
		}
		else
		{
			SkeletalMesh->ResumeAnimation();
			SkeletalMesh->ResumeMontage();
		}
	}

	BOOL32 PAnimationDemoComponent::HasParameter(const EString& InName) const
	{
		if (!SkeletalMesh)
		{
			return FALSE;
		}
		const EAnimInstance* Instance = SkeletalMesh->GetAnimInstance();
		return ((Instance) && (Instance->HasAnimationParameter(InName) != FALSE)) ? TRUE : FALSE;
	}

	BOOL32 PAnimationDemoComponent::SetFloatParam(const EString& InName, FLOAT InValue)
	{
		if (!SkeletalMesh)
		{
			return FALSE;
		}
		const BOOL32 bSet = SkeletalMesh->SetAnimationFloat(InName, InValue);
		if (!bSet)
		{
			LastError = EString(PE_TEXT("Parameter not available: ")) + InName;
		}
		else
		{
			LastError = EString();
		}
		return bSet;
	}

	BOOL32 PAnimationDemoComponent::TriggerParam(const EString& InName)
	{
		if (!SkeletalMesh)
		{
			return FALSE;
		}
		const BOOL32 bSet = SkeletalMesh->SetAnimationTrigger(InName);
		if (!bSet)
		{
			LastError = EString(PE_TEXT("Trigger not available: ")) + InName;
		}
		else
		{
			LastError = EString();
		}
		return bSet;
	}

	void PAnimationDemoComponent::EnsureMontageAsset()
	{
		if ((MontageAsset) || (MontageAssetName.Length() <= 0u))
		{
			return;
		}
		const EAnimMontageAsset* LoadedAsset = nullptr;
		BOOL32 bLoaded = EAnimMontageManager::GetManagerSingleton()->LoadMontageAsset(
			EBaseSettings::ENGINE_MONTAGE_PATH, MontageAssetName, LoadedAsset);
#if ENGINE_EDITOR_ONLY
		if (bLoaded && LoadedAsset && LoadedAsset->GetStoragedResource() && (MontageSourcePath.Length() > 0u))
		{
			const EString JsonPath = EString(EBaseSettings::ENGINE_ASSET_DIRECTORY) + MontageSourcePath;
			EString CurrentJson;
			if ((EFileHelper::IsFileExists(JsonPath))
				&& EFileHelper::ReadFileAsString(JsonPath, CurrentJson)
				&& (CurrentJson != LoadedAsset->GetStoragedResource()->SourceJson))
			{
				if (EAnimMontageManager::GetManagerSingleton()->ImportMontage(
					MontageAssetName, JsonPath, EBaseSettings::ENGINE_MONTAGE_PATH))
				{
					EString ReloadError;
					const EAnimMontageAsset* Reloaded = nullptr;
					if (EAnimMontageManager::GetManagerSingleton()->ReloadMontageAsset(
						EBaseSettings::ENGINE_MONTAGE_PATH, MontageAssetName, Reloaded, ReloadError))
					{
						LoadedAsset = Reloaded;
					}
				}
			}
		}
		if (!bLoaded)
		{
			// JSON-only montage content is imported on demand. The level supplies the source
			// path so the demo does not depend on a project-specific folder.
			if (MontageSourcePath.Length() <= 0u)
			{
				PE_LOG_WARN(EString(PE_TEXT("AnimationDemo: montage source path is empty: ")) + MontageAssetName);
				return;
			}
			const EString JsonPath = EString(EBaseSettings::ENGINE_ASSET_DIRECTORY) + MontageSourcePath;
			if ((EFileHelper::IsFileExists(JsonPath))
				&& (EAnimMontageManager::GetManagerSingleton()->ImportMontage(
					MontageAssetName, JsonPath, EBaseSettings::ENGINE_MONTAGE_PATH)))
			{
				bLoaded = EAnimMontageManager::GetManagerSingleton()->LoadMontageAsset(
					EBaseSettings::ENGINE_MONTAGE_PATH, MontageAssetName, LoadedAsset);
			}
		}
#endif
		if ((bLoaded) && (LoadedAsset))
		{
			MontageAsset = LoadedAsset;
			return;
		}
		if (!bMontageMissingLogged)
		{
			PE_LOG_WARN(EString(PE_TEXT("AnimationDemo: montage asset missing: ")) + MontageAssetName);
			bMontageMissingLogged = TRUE;
		}
	}

	BOOL32 PAnimationDemoComponent::PlayMontageSection(const EString& InSectionName)
	{
		EnsureMontageAsset();
		if ((!SkeletalMesh) || (!MontageAsset) || (!MontageAsset->GetStoragedResource()))
		{
			LastError = EString(PE_TEXT("Montage asset is not available."));
			return FALSE;
		}
		if (!SkeletalMesh->PlayMontage(MontageAsset->GetStoragedResource(), InSectionName, 1.0f))
		{
			LastError = EString(PE_TEXT("Montage section failed: ")) + InSectionName;
			return FALSE;
		}
		LastError = EString();
		return TRUE;
	}

	void PAnimationDemoComponent::StopMontage()
	{
		if (SkeletalMesh)
		{
			SkeletalMesh->StopMontage();
		}
	}

	void PAnimationDemoComponent::GetMontageSectionNames(TArray<EString>& OutSections)
	{
		OutSections.Empty();
		EnsureMontageAsset();
		if ((!MontageAsset) || (!MontageAsset->GetStoragedResource()))
		{
			return;
		}
		const EAnimMontage* Montage = MontageAsset->GetStoragedResource();
		for (INT32 SectionIndex = 0; SectionIndex < Montage->Sections.Num(); SectionIndex++)
		{
			OutSections.Add(Montage->Sections[SectionIndex].Name);
		}
	}

	void PAnimationDemoComponent::AdvanceAutoMontageSection()
	{
		TArray<EString> Sections;
		GetMontageSectionNames(Sections);
		if (Sections.Num() <= 0)
		{
			return;
		}
		const INT32 SectionIndex = AutoMontageIndex % Sections.Num();
		AutoMontageIndex += 1;
		PlayMontageSection(Sections[SectionIndex]);
	}

	void PAnimationDemoComponent::SetBlendPosition(FLOAT InX, FLOAT InY)
	{
		if (SkeletalMesh)
		{
			SkeletalMesh->SetBlendSpacePosition(InX, InY);
		}
	}

	void PAnimationDemoComponent::SetAimAngles(FLOAT InYaw, FLOAT InPitch)
	{
		if (SkeletalMesh)
		{
			SkeletalMesh->SetAimOffsetAngles(InYaw, InPitch);
		}
	}

	void PAnimationDemoComponent::SetIKTargetOffset(const Vector3& InOffset)
	{
		IKTargetOffset = InOffset;
		if ((!SkeletalMesh) || (!GetOwnerActor()))
		{
			return;
		}
		const Quaternion ActorRotation = ((GetOwnerActor())
			? GetOwnerActor()->GetActorWorldRotation() : Quaternion::Identity());
		SkeletalMesh->SetTwoBoneIKTarget(GetProbeWorldLocation()
			+ QuaternionTransformVector(ActorRotation, InOffset));
	}

	void PAnimationDemoComponent::SetLayerWeight(FLOAT InWeight)
	{
		LayerWeight = EMath::Clamp(InWeight, 0.0f, 1.0f);
		if (SkeletalMesh)
		{
			SkeletalMesh->SetAnimationLayerWeight(LayerWeight);
		}
	}

	void PAnimationDemoComponent::SetAdditiveWeight(FLOAT InWeight)
	{
		AdditiveWeight = EMath::Clamp(InWeight, 0.0f, 1.0f);
		if (SkeletalMesh)
		{
			SkeletalMesh->SetAdditiveAnimationLayerWeight(AdditiveWeight);
		}
	}

	BOOL32 PAnimationDemoComponent::SetMotionMatchingEnabled(BOOL32 InIsEnabled)
	{
		if (!SkeletalMesh)
		{
			return FALSE;
		}
		if (InIsEnabled == bMotionMatchingEnabled)
		{
			return TRUE;
		}
		if (InIsEnabled == FALSE)
		{
			SkeletalMesh->ClearMotionMatchingInput();
			SkeletalMesh->SetRootMotionEnabled(bPreviousRootMotionEnabled);
			if (PreviousAnimGraph)
			{
				SkeletalMesh->SetAnimGraph(PreviousAnimGraph);
			}
			else
			{
				SkeletalMesh->ClearAnimGraph();
			}
			PreviousAnimGraph = nullptr;
			bMotionMatchingEnabled = FALSE;
			LastMotionMatchingClipName = EString();
			bInitialized = FALSE;
			PE_LOG_LOG(EString(PE_TEXT("AnimationDemo: Motion Matching disabled.")));
			return TRUE;
		}

		if (MotionMatchingGraph.Length() <= 0u)
		{
			PE_LOG_WARN(EString(PE_TEXT("AnimationDemo: MotionMatchingGraph is not configured for this probe.")));
			return FALSE;
		}
		const EAnimGraphAsset* GraphAsset = nullptr;
		if ((!EAnimGraphManager::GetManagerSingleton()->LoadAnimGraphAsset(
				EBaseSettings::ENGINE_ANIM_GRAPH_PATH, MotionMatchingGraph, GraphAsset))
			|| (!GraphAsset) || (!GraphAsset->GetStoragedResource()))
		{
			PE_LOG_WARN(EString(PE_TEXT("AnimationDemo: Motion Matching graph is not available: "))
				+ MotionMatchingGraph);
			return FALSE;
		}
		PreviousAnimGraph = SkeletalMesh->GetAnimGraph();
		bPreviousRootMotionEnabled = SkeletalMesh->IsRootMotionEnabled();
		if (!SkeletalMesh->SetAnimGraph(GraphAsset->GetStoragedResource()))
		{
			PE_LOG_WARN(EString(PE_TEXT("AnimationDemo: Motion Matching graph did not bind: "))
				+ MotionMatchingGraph);
			PreviousAnimGraph = nullptr;
			return FALSE;
		}
		if (PreviousAnimGraph == GraphAsset->GetStoragedResource())
		{
			// The probe already starts on the MM graph, so there is no pre-MM locomotion graph to
			// restore. Clearing the fallback lets the base animation asset resume when MM is off.
			PreviousAnimGraph = nullptr;
		}
		SkeletalMesh->SetRootMotionEnabled(TRUE);
			SkeletalMesh->SetMotionMatchingInput(Vector3::Zero());
			bMotionMatchingEnabled = TRUE;
			LastMotionMatchingClipName = EString();
			bInitialized = FALSE;
		PE_LOG_LOG(EString(PE_TEXT("AnimationDemo: Motion Matching enabled (")) + MotionMatchingGraph
			+ EString(PE_TEXT(").")));
		return TRUE;
	}

	void PAnimationDemoComponent::AdvanceReviewClip()
	{
		if (!SkeletalMesh)
		{
			return;
		}
		const ESkeletonAnimationAsset* AnimationAsset = SkeletalMesh->GetAnimationAsset();
		const ESkeletonAnimation* Animation = (AnimationAsset ? AnimationAsset->GetStoragedResource() : nullptr);
		const INT32 ClipNum = (Animation ? Animation->GetAnimationClipNum() : 0);
		if (ClipNum <= 0)
		{
			return;
		}
		ReviewClipIndex = ((ReviewClipIndex < 0) ? 0 : ((ReviewClipIndex + 1) % ClipNum));
		const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(ReviewClipIndex);
		if (Clip)
		{
			PlayClipByName(Clip->ClipName, 0.0f);
		}
	}

	void PAnimationDemoComponent::UpdateLocomotionClip()
	{
		if ((!bInitialized) && (Mode == EAnimationDemoMode::Locomotion) && (ActiveClipIndex < 0))
		{
			// ApplyInitialState calls this after the base clip starts; avoid recursion before it.
		}
		INT32 TargetIndex = 0;
		if (LocomotionSpeed > 1.5f)
		{
			TargetIndex = 2;
		}
		else if (LocomotionSpeed > 0.1f)
		{
			TargetIndex = 1;
		}
		const EString& TargetClip = GetClipForIndex(TargetIndex);
		if (HasClip(TargetClip))
		{
			if (TargetIndex != ActiveClipIndex)
			{
				if (PlayClipByName(TargetClip))
				{
					ActiveClipIndex = TargetIndex;
				}
			}
			if (SkeletalMesh)
			{
				const FLOAT Rate = ((LocomotionSpeed <= 0.1f) ? 1.0f : EMath::Clamp(LocomotionSpeed, 0.5f, 2.5f));
				SkeletalMesh->SetAnimationPlayRate(Rate);
			}
		}
		else if (ActiveClipIndex < 0)
		{
			LastError = EString(PE_TEXT("Locomotion clip missing in animation asset: ")) + TargetClip;
		}
	}

	void PAnimationDemoComponent::BindNotifyListener()
	{
		if ((NotifyListenerHandle != 0u) || (!SkeletalMesh) || (!SkeletalMesh->GetAnimInstance()))
		{
			return;
		}
		NotifyListenerHandle = SkeletalMesh->AddAnimNotifyListener(
			TFunction<void(const FAnimNotifyEvent&, EAnimNotifyPhase)>(
				[this](const FAnimNotifyEvent& InEvent, EAnimNotifyPhase InPhase) -> void
				{
					LastNotifyName = InEvent.NotifyName;
					LastNotifyTime = InEvent.Time;
					LastNotifyPhase = static_cast<INT32>(InPhase);
					PE_LOG_LOG(EString(PE_TEXT("AnimationDemo: event '")) + InEvent.NotifyName
						+ EString(PE_TEXT("' phase ")) + ToString(LastNotifyPhase)
						+ EString(PE_TEXT(" at ")) + ToString(InEvent.Time) + EString(PE_TEXT("s.")));
				}));
	}

	void PAnimationDemoComponent::ProcessMovement(FLOAT InDeltaTime)
	{
		PActor* Actor = GetOwnerActor();
		PWorld* World = (Actor ? Actor->GetWorld() : nullptr);
		if ((!Actor) || (!World) || (!SkeletalMesh) || (!SkeletalMesh->GetAnimGraph()))
		{
			return;
		}
		static BOOL32 bAutoMoveChecked = FALSE;
		static BOOL32 bAutoMoveRequested = FALSE;
		if (bAutoMoveChecked == FALSE)
		{
			bAutoMoveChecked = TRUE;
			char* Value = nullptr;
			size_t ValueLength = 0u;
			if ((_dupenv_s(&Value, &ValueLength, "PIGEON_ANIM_MM_FORWARD") == 0) && (Value != nullptr))
			{
				bAutoMoveRequested = ((Value[0] != '0') ? TRUE : FALSE);
				free(Value);
			}
		}
		static BOOL32 bSpeedLadderChecked = FALSE;
		static BOOL32 bSpeedLadderRequested = FALSE;
		if (bSpeedLadderChecked == FALSE)
		{
			bSpeedLadderChecked = TRUE;
			char* Value = nullptr;
			size_t ValueLength = 0u;
			if ((_dupenv_s(&Value, &ValueLength, "PIGEON_ANIM_MM_SPEED_LADDER") == 0) && (Value != nullptr))
			{
				bSpeedLadderRequested = ((Value[0] != '0') ? TRUE : FALSE);
				free(Value);
			}
		}
		const BOOL32 bForward = ((bAutoMoveForward != FALSE) || (bAutoMoveRequested != FALSE)
			|| (EInput::Controller.IsKeyPressed(static_cast<BYTE>(0x26)) != FALSE)) ? TRUE : FALSE;
		const BOOL32 bBackward = EInput::Controller.IsKeyPressed(static_cast<BYTE>(0x28));
		const BOOL32 bTurnLeft = EInput::Controller.IsKeyPressed(static_cast<BYTE>(0x25));
		const BOOL32 bTurnRight = EInput::Controller.IsKeyPressed(static_cast<BYTE>(0x27));
		const BOOL32 bRun = ((bRunToggle != FALSE)
			|| (EInput::Controller.IsKeyPressed(static_cast<BYTE>(0x10)) != FALSE)
			|| (EInput::Controller.IsKeyPressed(static_cast<BYTE>(0xA0)) != FALSE)
			|| (EInput::Controller.IsKeyPressed(static_cast<BYTE>(0xA1)) != FALSE)) ? TRUE : FALSE;
		FLOAT MoveInput = (bForward ? 1.0f : 0.0f) - (bBackward ? 1.0f : 0.0f);
		FLOAT RequestedTurn = (bTurnRight ? 1.0f : 0.0f) - (bTurnLeft ? 1.0f : 0.0f);
		FLOAT SpeedOverride = -1.0f;
		const BOOL32 bSpeedLadder = ((bSpeedLadderExercise != FALSE) || (bSpeedLadderRequested != FALSE)) ? TRUE : FALSE;
		if ((bSpeedLadder != FALSE) && (bMotionMatchingEnabled != FALSE))
		{
			// Idle -> walk -> run -> sprint -> run -> walk -> stop. The reverse phases exercise
			// Sprint->Run and Run->Walk transitions as well as the acceleration path.
			const FLOAT PhaseDurations[7] = { 2.0f, 3.0f, 3.0f, 3.0f, 3.5f, 3.5f, 2.0f };
			const FLOAT CycleSeconds = 20.0f;
			SpeedLadderTime += InDeltaTime;
			const FLOAT CycleTime = EMath::FMod(SpeedLadderTime, CycleSeconds);
			INT32 Phase = 0;
			FLOAT PhaseTime = 0.0f;
			for (INT32 PhaseIndex = 0; PhaseIndex < 7; PhaseIndex++)
			{
				if (CycleTime < (PhaseTime + PhaseDurations[PhaseIndex]))
				{
					Phase = PhaseIndex;
					break;
				}
				PhaseTime += PhaseDurations[PhaseIndex];
			}
			RequestedTurn = 0.0f;
			MoveInput = ((Phase == 0) || (Phase == 6)) ? 0.0f : 1.0f;
			switch (Phase)
			{
			case 1:
			case 5: SpeedOverride = ((LadderWalkSpeed > 0.0f) ? LadderWalkSpeed : WalkSpeed); break;
			case 2:
			case 4: SpeedOverride = ((LadderRunSpeed > 0.0f) ? LadderRunSpeed : RunSpeed); break;
			case 3: SpeedOverride = ((SprintSpeed > 0.0f) ? SprintSpeed : RunSpeed); break;
			default: SpeedOverride = 0.0f; break;
			}
			if (Phase != SpeedLadderPhase)
			{
				if ((Phase == 0) && (SpeedLadderPhase != -1))
				{
					// The ladder covers more distance than the normal auto-forward loop. Return to
					// the start during the idle phase instead of resetting mid-stride.
					Actor->SetActorLocation(StartLocation);
					Actor->SetActorRotation(StartRotation);
					MovementSpeed = 0.0f;
				}
				SpeedLadderPhase = Phase;
				const CHAR* PhaseName = ((Phase == 0) ? "idle"
					: ((Phase == 1) ? "walk" : ((Phase == 2) ? "run" : ((Phase == 3) ? "sprint"
						: ((Phase == 4) ? "run down" : ((Phase == 5) ? "walk down" : "stop"))))));
				PE_LOG_LOG(EString(PE_TEXT("AnimationDemo: speed ladder -> ")) + EString(PhaseName)
					+ EString(PE_TEXT(" (target ")) + ToString(SpeedOverride) + EString(PE_TEXT(").")));
			}
		}
		else if (bTurnStopExercise != FALSE)
		{
			// Acceptance cycle: forward, turn in place one way, stop, then repeat turning the
			// other way. Forward/stop are long enough for the committed Start/Stop clips to finish.
			const FLOAT ForwardPhaseEnd = 5.0f;
			const FLOAT TurnPhaseEnd = 8.0f;
			const FLOAT CycleSeconds = 13.0f;
			TurnStopExerciseTime += InDeltaTime;
			const FLOAT CycleTime = EMath::FMod(TurnStopExerciseTime, CycleSeconds);
			const INT32 CycleIndex = static_cast<INT32>(TurnStopExerciseTime / CycleSeconds);
			INT32 ExercisePhase = 0;
			if (CycleTime < ForwardPhaseEnd)
			{
				MoveInput = 1.0f;
				RequestedTurn = 0.0f;
			}
			else if (CycleTime < TurnPhaseEnd)
			{
				// The CC0 database authors its turn clips in place (pelvis yaw, no translation),
				// so the turn phase requests rotation without forward velocity.
				MoveInput = 0.0f;
				RequestedTurn = ((CycleIndex % 2) == 0) ? 1.0f : -1.0f;
				ExercisePhase = ((RequestedTurn > 0.0f) ? 1 : 3);
			}
			else
			{
				MoveInput = 0.0f;
				RequestedTurn = 0.0f;
				ExercisePhase = 2;
			}
			if (ExercisePhase != TurnStopExercisePhase)
			{
				if ((ExercisePhase == 0) && (TurnStopExercisePhase != -1))
				{
					Actor->SetActorLocation(StartLocation);
					Actor->SetActorRotation(StartRotation);
					MovementSpeed = 0.0f;
				}
				TurnStopExercisePhase = ExercisePhase;
				const CHAR* PhaseName = ((ExercisePhase == 0) ? "forward"
					: ((ExercisePhase == 1) ? "turn right" : ((ExercisePhase == 2) ? "stop" : "turn left")));
				PE_LOG_LOG(EString(PE_TEXT("AnimationDemo: turn/stop exercise -> ")) + EString(PhaseName)
					+ EString(PE_TEXT(" (speed ")) + ToString(MovementSpeed) + EString(PE_TEXT(").")));
			}
		}
		const BOOL32 bMoving = ((MoveInput != 0.0f) || (RequestedTurn != 0.0f)) ? TRUE : FALSE;

		// Resolve the engine's positive-yaw direction once per frame: pressing Right must turn
		// toward the actor's right vector regardless of the coordinate handedness.
		FLOAT TurnSign = 1.0f;
		{
			const Vector3 CurrentForward = Actor->GetActorForwardVector();
			const Vector3 CurrentRight = Actor->GetActorRightVector();
			const Quaternion TestTurn = MakeQuaternion(World->GetUpVector(), 0.01f);
			const Vector3 TestForward = QuaternionTransformVector(TestTurn, CurrentForward);
			TurnSign = ((Vector3::Dot(TestForward, CurrentRight) >= 0.0f) ? 1.0f : -1.0f);
		}
		const FLOAT TurnInput = RequestedTurn * TurnSign;

		// With MM on, turning is handed to the turn-rate search (both in place and while moving)
		// and the selected clip's root rotation owns the heading. A target rig whose turn lives
		// on a body bone (not the motion root) can opt into direct yaw while moving.
		const BOOL32 bDirectTurnInPlace = (bMotionMatchingEnabled == FALSE) ? TRUE : FALSE;
		const BOOL32 bDirectTurn = ((TurnInput != 0.0f)
			&& ((bDirectTurnInPlace != FALSE) || (bDirectTurnWhileMoving != FALSE))) ? TRUE : FALSE;
		if (bDirectTurn != FALSE)
		{
			const FLOAT TurnRadians = EMath::DegreesToRadians(TurnRateDegrees * TurnInput * InDeltaTime);
			const Quaternion Turn = MakeQuaternion(World->GetUpVector(), TurnRadians);
			Actor->SetActorRotation(Quaternion::MultiplyQuaternion(Turn, Actor->GetActorWorldRotation()));
		}

		const FLOAT TargetSpeed = ((SpeedOverride >= 0.0f)
			? SpeedOverride
			: ((MoveInput != 0.0f) ? ((bRun != FALSE) ? RunSpeed : WalkSpeed) : 0.0f));
		const FLOAT Blend = EMath::Clamp(InDeltaTime * 8.0f, 0.0f, 1.0f);
		MovementSpeed = MovementSpeed + ((TargetSpeed - MovementSpeed) * Blend);
		if (bMotionMatchingEnabled != FALSE)
		{
			// Desired velocity follows the skeletal rig's authored facing; the mesh component
			// converts it into animation local space (including calibration scale).
			const Vector3 WorldVelocity = SkeletalMesh->GetAnimationForwardVector()
				* (TargetSpeed * MoveInput);
			const FLOAT DesiredYawRate = ((bDirectTurnInPlace != FALSE)
				? 0.0f : (EMath::DegreesToRadians(TurnRateDegrees) * TurnInput));
			SkeletalMesh->SetMotionMatchingInputFromWorldVelocity(WorldVelocity, DesiredYawRate);
			if (EAnimInstance* Instance = SkeletalMesh->GetAnimInstance())
			{
				FMotionMatchingDebugSnapshot Snapshot;
				if ((Instance->GetMotionMatchingDebugSnapshot(Snapshot) != FALSE) && (Snapshot.bValid != FALSE)
					&& (Snapshot.CurrentClipName.Length() > 0u)
					&& (Snapshot.CurrentClipName != LastMotionMatchingClipName))
				{
					LastMotionMatchingClipName = Snapshot.CurrentClipName;
					PE_LOG_LOG(EString(PE_TEXT("AnimationDemo: ")) + Label
						+ EString(PE_TEXT(" MM clip ")) + LastMotionMatchingClipName);
				}
			}
		}
		else if ((MoveInput != 0.0f) && (MovementSpeed > 0.01f))
		{
			const Vector3 Forward = SkeletalMesh->GetAnimationForwardVector();
			Actor->SetActorLocation(Actor->GetActorWorldLocation() + (Forward * (MovementSpeed * MoveInput * InDeltaTime)));
		}
		const FLOAT TargetMoving = (bMoving != FALSE) ? 1.0f : 0.0f;
		const FLOAT MovingBlend = EMath::Clamp(InDeltaTime * 10.0f, 0.0f, 1.0f);
		GraphMovingWeight = GraphMovingWeight + ((TargetMoving - GraphMovingWeight) * MovingBlend);
		// Turning in place uses the side-step clips directly; while moving, the turn is blended
		// in at half strength so the walk/run cycle keeps its forward lead.
		const FLOAT GraphRight = RequestedTurn * ((MoveInput != 0.0f) ? 0.5f : 1.0f);
		const FLOAT GraphForward = ((MoveInput > 0.0f)
			? ((bRun != FALSE) ? 2.0f : 1.0f) : ((MoveInput < 0.0f) ? -1.0f : 0.0f));
			if (bMotionMatchingEnabled == FALSE)
			{
				if (HasParameter(EString(PE_TEXT("Moving"))))
				{
					SetFloatParam(EString(PE_TEXT("Moving")), GraphMovingWeight);
					SetFloatParam(EString(PE_TEXT("Right")), GraphRight);
					SetFloatParam(EString(PE_TEXT("Forward")), GraphForward);
				}
			}
		const BOOL32 bNowMoving = (MovementSpeed > 1.0f) ? TRUE : FALSE;
		if (bNowMoving != bMovementLogActive)
		{
			bMovementLogActive = bNowMoving;
			PE_LOG_LOG(EString(PE_TEXT("AnimationDemo: moving graph "))
				+ (bNowMoving != FALSE ? EString(PE_TEXT("started")) : EString(PE_TEXT("stopped")))
				+ EString(PE_TEXT(" (speed ")) + ToString(MovementSpeed) + EString(PE_TEXT(").")));
		}
		if ((bFollowCamera != FALSE) && (bInputFocus != FALSE) && (bMoving != FALSE))
		{
			FollowCamera(InDeltaTime);
		}
		if ((bSpeedLadder == FALSE) && (bTurnStopExercise == FALSE)
			&& (bAutoMoveForward != FALSE) && (AutoForwardResetDistance > 0.0f)
			&& (GetRootMotionDistance() > AutoForwardResetDistance))
		{
			// The probe keeps walking for as long as the level runs; return it to the captured
			// start instead of letting it leave the review floor.
			Actor->SetActorLocation(StartLocation);
			Actor->SetActorRotation(StartRotation);
			MovementSpeed = 0.0f;
			GraphMovingWeight = 0.0f;
			if (bMotionMatchingEnabled != FALSE)
			{
				SkeletalMesh->SetMotionMatchingInput(Vector3::Zero());
			}
			PE_LOG_LOG(EString(PE_TEXT("AnimationDemo: auto-forward probe looped back to its start.")));
		}
	}

	void PAnimationDemoComponent::ProcessRootMotion(FLOAT InDeltaTime)
	{
		(void)InDeltaTime;
		if ((!bInitialized) || (bPaused != FALSE))
		{
			return;
		}
		if ((bFollowCamera != FALSE) && (bInputFocus != FALSE))
		{
			FollowCamera(InDeltaTime);
		}
		// The RM clips keep traveling in their authored direction. Loop the review probe back
		// to its start once it has crossed the visible floor area.
		if ((AutoForwardResetDistance > 0.0f) && (GetRootMotionDistance() > AutoForwardResetDistance))
		{
			if (PActor* Actor = GetOwnerActor())
			{
				Actor->SetActorLocation(StartLocation);
				Actor->SetActorRotation(StartRotation);
			}
			PE_LOG_LOG(EString(PE_TEXT("AnimationDemo: root motion probe looped back to its start.")));
			if (Mode == EAnimationDemoMode::RootMotionAttack)
			{
				ApplyRootMotionAsset(RootMotionAttackAsset, RootMotionAttackClip, FALSE);
			}
			else
			{
				ApplyRootMotionClip(bRootMotionRun);
			}
		}
	}

	BOOL32 PAnimationDemoComponent::ApplyRootMotionClip(BOOL32 bRun)
	{
		const EString& AssetName = ((bRun != FALSE) ? RootMotionRunAsset : RootMotionWalkAsset);
		const EString& ClipName = ((bRun != FALSE) ? RootMotionRunClip : RootMotionWalkClip);
		if (!ApplyRootMotionAsset(AssetName, ClipName, FALSE))
		{
			return FALSE;
		}
		bRootMotionRun = ((bRun != FALSE) ? TRUE : FALSE);
		return TRUE;
	}

	BOOL32 PAnimationDemoComponent::ApplyRootMotionAsset(const EString& InAssetName
		, const EString& InClipName, BOOL32 bLoop)
	{
		if (!SkeletalMesh)
		{
			return FALSE;
		}
		const ESkeletonAnimationAsset* LoadedAsset = nullptr;
		if ((!EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
			EBaseSettings::ENGINE_ANIMATION_PATH, InAssetName, LoadedAsset, TRUE)) || (!LoadedAsset))
		{
			LastError = EString(PE_TEXT("Root motion asset missing: ")) + InAssetName;
			PE_LOG_WARN(EString(PE_TEXT("AnimationDemo: ")) + LastError);
			return FALSE;
		}
		// The level's skeleton asset can still be resolving on the first ticks. Retry quietly
		// instead of reporting a persistent bind failure in the review panel.
		const ESkeletonAsset* SkeletonAsset = SkeletalMesh->GetSkeletonAsset();
		if ((!SkeletonAsset) || (!SkeletonAsset->GetStoragedResource()))
		{
			return FALSE;
		}
		if (!SkeletalMesh->SetAnimationAsset(LoadedAsset))
		{
			LastError = EString(PE_TEXT("Root motion asset did not bind: ")) + InAssetName;
			return FALSE;
		}
		const ESkeletonAnimation* Animation = (LoadedAsset ? LoadedAsset->GetStoragedResource() : nullptr);
		if (!Animation)
		{
			LastError = EString(PE_TEXT("Root motion asset is invalid: ")) + InAssetName;
			return FALSE;
		}
		INT32 ClipIndex = 0;
		if (InClipName.Length() > 0u)
		{
			ClipIndex = -1;
			for (INT32 Index = 0; Index < Animation->GetAnimationClipNum(); Index++)
			{
				const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(Index);
				if ((Clip) && (Clip->ClipName == InClipName))
				{
					ClipIndex = Index;
					break;
				}
			}
			if (ClipIndex < 0)
			{
				LastError = EString(PE_TEXT("Root motion clip missing: ")) + InAssetName
					+ EString(PE_TEXT("/")) + InClipName;
				PE_LOG_WARN(EString(PE_TEXT("AnimationDemo: ")) + LastError);
				return FALSE;
			}
		}
		SkeletalMesh->SetRootMotionEnabled(TRUE);
		if (!SkeletalMesh->PlayAnimation(ClipIndex, (bLoop != FALSE), 1.0f, 0.0f))
		{
			LastError = EString(PE_TEXT("Root motion clip did not play: ")) + InAssetName
				+ EString(PE_TEXT("/")) + InClipName;
			return FALSE;
		}
		// Switching the asset creates a fresh player; keep the probe paused if it was paused
		// before the action.
		if (bPaused != FALSE)
		{
			SkeletalMesh->PauseAnimation();
		}
		LastError = EString();
		PE_LOG_LOG(EString(PE_TEXT("AnimationDemo: root motion -> ")) + InAssetName
			+ EString(PE_TEXT("/")) + InClipName + EString(PE_TEXT(".")));
		return TRUE;
	}

	void PAnimationDemoComponent::UpdateLODSweep(FLOAT InDeltaTime)
	{
		if ((!SkeletalMesh) || (bAutoDemo == FALSE) || (bPaused != FALSE))
		{
			return;
		}
		LODSweepTime += InDeltaTime;
		if (LODSweepTime < 2.0f)
		{
			return;
		}
		LODSweepTime = 0.0f;
		const INT32 Depths[5] = { 0, 3, 6, 9, 12 };
		LODSweepIndex = (LODSweepIndex + 1) % 5;
		SkeletalMesh->SetAnimationBoneLODLevel(Depths[LODSweepIndex]);
		PE_LOG_LOG(EString(PE_TEXT("AnimationDemo: LOD level=")) + ToString(Depths[LODSweepIndex])
			+ EString(PE_TEXT(" threshold=")) + ToString(SkeletalMesh->GetEffectiveAnimationBoneLODDepth())
			+ EString(PE_TEXT(" active=")) + ToString(SkeletalMesh->GetActiveAnimationBoneCount())
			+ EString(PE_TEXT("/")) + ToString(SkeletalMesh->GetAnimationBoneCount())
			+ EString(PE_TEXT(" maxDepth=")) + ToString(SkeletalMesh->GetMaxAnimationBoneDepth()));
	}

	FLOAT PAnimationDemoComponent::GetRootMotionDistance() const
	{
		if (!GetOwnerActor())
		{
			return 0.0f;
		}
		return Vector3::Distance(GetOwnerActor()->GetActorWorldLocation(), StartLocation);
	}

	void PAnimationDemoComponent::FollowCamera(FLOAT InDeltaTime)
	{
		PActor* Actor = GetOwnerActor();
		PWorld* World = (Actor ? Actor->GetWorld() : nullptr);
		PController* Controller = (World ? World->GetController() : nullptr);
		if ((!Actor) || (!World) || (!Controller))
		{
			return;
		}
		const Vector3 Up = World->GetUpVector();
		// The review camera keeps the level's initial heading instead of orbiting with the actor,
		// so turning in place stays readable; it only follows the actor's position. The lateral
		// target offset keeps the actor in the part of the viewport not covered by the demo panel.
		const Vector3 Forward = FollowCameraForward;
		const Vector3 Right = FollowCameraRight;
		const Vector3 ActorLocation = Actor->GetActorWorldLocation();
		// Root-motion clip switches transfer the clip start reference offset to the actor root
		// in one frame (several centimetres). Following the raw root would turn that internal
		// correction into a visible camera snap, while the posed character itself stays in
		// place; ease the follow point so reference transfers stay imperceptible. Deferred
		// probe resets and mode resets teleport far enough to bypass the easing.
		if ((bHasFollowCameraSmoothedLocation == FALSE)
			|| (Vector3::Distance(FollowCameraSmoothedLocation, ActorLocation) > 200.0f))
		{
			FollowCameraSmoothedLocation = ActorLocation;
			bHasFollowCameraSmoothedLocation = TRUE;
		}
		else if (InDeltaTime > 0.0f)
		{
			const FLOAT Blend = EMath::Clamp(1.0f - ::expf(-InDeltaTime * 24.0f), 0.0f, 1.0f);
			FollowCameraSmoothedLocation = Vector3::Lerp(FollowCameraSmoothedLocation, ActorLocation, Blend);
		}
		const Vector3 CameraPosition = FollowCameraSmoothedLocation - (Forward * 480.0f) + (Up * 240.0f);
		const Vector3 LookTarget = FollowCameraSmoothedLocation + (Up * 100.0f) - (Right * 160.0f);
		Controller->SetActorLocation(CameraPosition);
		Controller->SetActorRotation(LookAtTargetQuaternionRotation(LookTarget, CameraPosition, Up));
	}

	FLOAT PAnimationDemoComponent::GetDemoCurveValue() const
	{
		if (!SkeletalMesh)
		{
			return 0.0f;
		}
		return SkeletalMesh->GetAnimationCurveValue(CurveName);
	}

	EString PAnimationDemoComponent::GetStatusText() const
	{
		EString Status = GetModeName();
		if (SkeletalMesh)
		{
			const EString ClipName = SkeletalMesh->GetAnimationClipName();
			if (ClipName.Length() > 0u)
			{
				Status += EString(PE_TEXT(" | clip ")) + ClipName;
			}
			if (const EAnimInstance* Instance = SkeletalMesh->GetAnimInstance())
			{
				Status += EString(PE_TEXT(" @ ")) + ToString(Instance->GetPositionSeconds()) + EString(PE_TEXT("s"));
			}
			if (const EAnimStateMachineInstance* Machine = SkeletalMesh->GetAnimInstance()->GetGraphStateMachineInstance())
			{
				Status += EString(PE_TEXT(" | state ")) + ToString(Machine->GetCurrentStateIndex());
			}
			if (Mode == EAnimationDemoMode::Curves)
			{
				Status += EString(PE_TEXT(" | curve ")) + ToString(GetDemoCurveValue());
			}
			if (IsAnimationDemoMovementMode(Mode) != FALSE)
			{
				Status += EString(PE_TEXT(" | speed ")) + ToString(MovementSpeed)
					+ ((bRunToggle != FALSE) ? EString(PE_TEXT(" | run")) : EString(PE_TEXT(" | walk")))
					+ ((bInputFocus != FALSE) ? EString(PE_TEXT(" | arrows active")) : EString(PE_TEXT(" | select 0")));
				if (bMotionMatchingEnabled != FALSE)
				{
					Status += EString(PE_TEXT(" | MM ")) + MotionMatchingGraph;
				}
				if (bAutoMoveForward != FALSE)
				{
					Status += EString(PE_TEXT(" | auto-forward"));
				}
			}
			if (Mode == EAnimationDemoMode::RootMotion)
			{
				Status += EString(PE_TEXT(" | root motion "))
					+ ((bRootMotionRun != FALSE) ? EString(PE_TEXT("run")) : EString(PE_TEXT("walk")))
					+ EString(PE_TEXT(" | traveled ")) + ToString(GetRootMotionDistance());
			}
			if (Mode == EAnimationDemoMode::RootMotionAttack)
			{
				Status += EString(PE_TEXT(" | attack ")) + RootMotionAttackAsset
					+ EString(PE_TEXT(" | traveled ")) + ToString(GetRootMotionDistance());
			}
			if (Mode == EAnimationDemoMode::LODSweep)
			{
				Status += EString(PE_TEXT(" | LOD ")) + ToString(SkeletalMesh->GetAnimationBoneLODLevel())
					+ EString(PE_TEXT(" | active ")) + ToString(SkeletalMesh->GetActiveAnimationBoneCount())
					+ EString(PE_TEXT("/")) + ToString(SkeletalMesh->GetAnimationBoneCount());
			}
			if (Mode == EAnimationDemoMode::Retarget)
			{
				Status += EString(PE_TEXT(" | graph ")) + SkeletalMesh->GetAnimGraphAssetName();
			}
			if (Mode == EAnimationDemoMode::RetargetPose)
			{
				Status += EString(PE_TEXT(" | source ")) + RetargetSourceProbeId
					+ EString(PE_TEXT(" | graph ")) + SkeletalMesh->GetAnimGraphAssetName();
			}
			if (SkeletalMesh->IsMontagePlaying())
			{
				Status += EString(PE_TEXT(" | montage playing"));
			}
		}
		return Status;
	}
}
