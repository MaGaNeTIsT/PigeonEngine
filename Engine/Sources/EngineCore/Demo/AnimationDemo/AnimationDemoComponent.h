#pragma once

#include <CoreMinimal.h>
#include <Base/Delegate/Delegate.h>
#include <PigeonBase/Object/Component/ActorComponent.h>

namespace PigeonEngine
{
	class PSkeletalMeshComponent;
	class PSceneComponent;
	class EAnimMontageAsset;
	class EAnimGraph;

	/*
	* One reviewable animation feature. The mode selects what the panel and the director do;
	* every actor owns one skeletal mesh component and one of these data objects. Clip names
	* are reflected properties so new FBX/imported animations can be swapped in the editor
	* without touching this code.
	*/
	enum class EAnimationDemoMode : INT32
	{
		ClipSwitch = 0,
		Locomotion,
		StateMachine,
		BlendSpace,
		AnimGraph,
		Montage,
		Layers,
		IK,
		Curves,
		MovingGraph,
		RootMotion,
		RootMotionAttack,
		LODSweep,
		Retarget,
		SourceReview,
		RetargetPose,
		MotionMatching,
		Count
	};

	PE_NODISCARD const EString& GetAnimationDemoModeName(EAnimationDemoMode InMode);
	PE_NODISCARD BOOL32 IsAnimationDemoMovementMode(EAnimationDemoMode InMode);

	class PAnimationDemoComponent : public PActorComponent
	{
		CLASS_VIRTUAL_NOCOPY_BODY(PAnimationDemoComponent)
	public:
		virtual void Init() override;
		virtual void Tick(FLOAT InDeltaTime) override;
		virtual void Uninit() override;

		PE_NODISCARD PSkeletalMeshComponent* GetSkeletalMeshComponent() const;
		PE_NODISCARD PSceneComponent* GetProbeRootComponent() const { return ProbeRoot; }
		PE_NODISCARD BOOL32 IsProbeSetupValid() const { return bProbeSetupValid; }
		PE_NODISCARD const EString& GetProbeSetupIssue() const { return ProbeSetupIssue; }
		PE_NODISCARD const EString& GetProbeId() const { return ProbeId; }
		void SetProbeId(const EString& InId) { ProbeId = InId; }
		PE_NODISCARD EAnimationDemoMode GetMode() const;
		PE_NODISCARD EString GetModeName() const;
		PE_NODISCARD const EString& GetLabel() const { return Label; }
		void SetLabel(const EString& InLabel) { Label = InLabel; }
		PE_NODISCARD const EString& GetDescription() const { return Description; }

		// Reflected configuration.
		void SetMode(INT32 InMode);
		PE_NODISCARD INT32 GetModeValue() const { return static_cast<INT32>(Mode); }
		PE_NODISCARD const EString& GetClipA() const { return ClipA; }
		void SetClipA(const EString& InClip) { ClipA = InClip; }
		PE_NODISCARD const EString& GetClipB() const { return ClipB; }
		void SetClipB(const EString& InClip) { ClipB = InClip; }
		PE_NODISCARD const EString& GetClipC() const { return ClipC; }
		void SetClipC(const EString& InClip) { ClipC = InClip; }
		PE_NODISCARD FLOAT GetBlendSeconds() const { return BlendSeconds; }
		void SetBlendSeconds(FLOAT InSeconds) { BlendSeconds = EMath::Max(InSeconds, 0.0f); }
		PE_NODISCARD const EString& GetMontageAssetName() const { return MontageAssetName; }
		void SetMontageAssetName(const EString& InName) { MontageAssetName = InName; }
		PE_NODISCARD const EString& GetMontageSection() const { return MontageSection; }
		void SetMontageSection(const EString& InSection) { MontageSection = InSection; }
		// Source JSON path relative to the asset directory. Empty keeps the demo from guessing
		// a project-specific folder.
		PE_NODISCARD const EString& GetMontageSourcePath() const { return MontageSourcePath; }
		void SetMontageSourcePath(const EString& InPath) { MontageSourcePath = InPath; }
		PE_NODISCARD const EString& GetCurveName() const { return CurveName; }
		void SetCurveName(const EString& InName) { CurveName = InName; }
		PE_NODISCARD FLOAT GetCurveAimScale() const { return CurveAimScale; }
		void SetCurveAimScale(FLOAT InScale) { CurveAimScale = InScale; }
		PE_NODISCARD FLOAT GetAutoSpeed() const { return AutoSpeed; }
		void SetAutoSpeed(FLOAT InSpeed) { AutoSpeed = EMath::Max(InSpeed, 0.0f); }
		PE_NODISCARD BOOL32 IsAutoDemo() const { return bAutoDemo; }
		void SetAutoDemo(BOOL32 bInAuto) { bAutoDemo = (bInAuto != FALSE); }
		PE_NODISCARD FLOAT GetWalkSpeed() const { return WalkSpeed; }
		void SetWalkSpeed(FLOAT InSpeed) { WalkSpeed = EMath::Max(InSpeed, 0.0f); }
		PE_NODISCARD FLOAT GetRunSpeed() const { return RunSpeed; }
		void SetRunSpeed(FLOAT InSpeed) { RunSpeed = EMath::Max(InSpeed, 0.0f); }
		PE_NODISCARD FLOAT GetSprintSpeed() const { return SprintSpeed; }
		void SetSprintSpeed(FLOAT InSpeed) { SprintSpeed = EMath::Max(InSpeed, 0.0f); }
		PE_NODISCARD FLOAT GetLadderWalkSpeed() const { return LadderWalkSpeed; }
		void SetLadderWalkSpeed(FLOAT InSpeed) { LadderWalkSpeed = EMath::Max(InSpeed, 0.0f); }
		PE_NODISCARD FLOAT GetLadderRunSpeed() const { return LadderRunSpeed; }
		void SetLadderRunSpeed(FLOAT InSpeed) { LadderRunSpeed = EMath::Max(InSpeed, 0.0f); }
		PE_NODISCARD FLOAT GetTurnRateDegrees() const { return TurnRateDegrees; }
		void SetTurnRateDegrees(FLOAT InRate) { TurnRateDegrees = InRate; }
		PE_NODISCARD BOOL32 IsFollowCamera() const { return bFollowCamera; }
		void SetFollowCamera(BOOL32 bInFollow) { bFollowCamera = (bInFollow != FALSE); }
		PE_NODISCARD FLOAT GetMovementSpeed() const { return MovementSpeed; }
		PE_NODISCARD BOOL32 IsRunToggled() const { return bRunToggle; }
		void SetRunToggled(BOOL32 bInRun) { bRunToggle = (bInRun != FALSE); }
		// Swaps the MovingGraph probe between the BlendSpace graph and the Motion Matching
		// graph. The demo drives the trajectory input and lets root motion move the actor.
		BOOL32 SetMotionMatchingEnabled(BOOL32 InIsEnabled);
		PE_NODISCARD BOOL32 IsMotionMatchingEnabled() const { return bMotionMatchingEnabled; }
		// Empty disables the feature for this probe; the sample level JSON supplies the asset name
		// so the demo path does not hardcode a database-specific graph.
		PE_NODISCARD const EString& GetMotionMatchingGraphName() const { return MotionMatchingGraph; }
		void SetMotionMatchingGraphName(const EString& InName) { MotionMatchingGraph = InName; }
		PE_NODISCARD BOOL32 HasMotionMatchingGraph() const { return (MotionMatchingGraph.Length() > 0u) ? TRUE : FALSE; }
		// Stable ProbeId of the probe that owns the source skeleton pose for RetargetPose modes.
		PE_NODISCARD const EString& GetRetargetSourceProbeId() const { return RetargetSourceProbeId; }
		void SetRetargetSourceProbeId(const EString& InProbeId) { RetargetSourceProbeId = InProbeId; }
		PE_NODISCARD BOOL32 IsStartMotionMatching() const { return bStartMotionMatching; }
		void SetStartMotionMatching(BOOL32 bInStart) { bStartMotionMatching = (bInStart != FALSE); }
		PE_NODISCARD BOOL32 IsAutoMoveForward() const { return bAutoMoveForward; }
		void SetAutoMoveForward(BOOL32 bInAuto) { bAutoMoveForward = (bInAuto != FALSE); }
		// Drives the MM probe through a fixed forward / turn / stop cycle so the turn-rate
		// query can be reviewed without holding keys. Only the demo uses this switch.
		PE_NODISCARD BOOL32 IsTurnStopExercise() const { return bTurnStopExercise; }
		void SetTurnStopExercise(BOOL32 bInExercise)
		{
			bTurnStopExercise = (bInExercise != FALSE);
			if (bTurnStopExercise == FALSE)
			{
				TurnStopExerciseTime = 0.0f;
				TurnStopExercisePhase = -1;
			}
		}
		// Some target rigs keep the turn on the body bone instead of the motion root; their probe
		// can request direct actor yaw while still sending the desired yaw rate to MM.
		PE_NODISCARD BOOL32 IsDirectTurnWhileMoving() const { return bDirectTurnWhileMoving; }
		void SetDirectTurnWhileMoving(BOOL32 bInDirect) { bDirectTurnWhileMoving = (bInDirect != FALSE); }
		// Cycles idle/walk/run/sprint/stop to exercise start, gait transition and stop clips.
		PE_NODISCARD BOOL32 IsSpeedLadderExercise() const { return bSpeedLadderExercise; }
		void SetSpeedLadderExercise(BOOL32 bInExercise)
		{
			bSpeedLadderExercise = (bInExercise != FALSE);
			if (bSpeedLadderExercise == FALSE)
			{
				SpeedLadderTime = 0.0f;
				SpeedLadderPhase = -1;
			}
		}
		PE_NODISCARD FLOAT GetAutoForwardResetDistance() const { return AutoForwardResetDistance; }
		void SetAutoForwardResetDistance(FLOAT InDistance) { AutoForwardResetDistance = EMath::Max(InDistance, 0.0f); }
		PE_NODISCARD const EString& GetRootMotionWalkAsset() const { return RootMotionWalkAsset; }
		void SetRootMotionWalkAsset(const EString& InName) { RootMotionWalkAsset = InName; }
		PE_NODISCARD const EString& GetRootMotionWalkClip() const { return RootMotionWalkClip; }
		void SetRootMotionWalkClip(const EString& InName) { RootMotionWalkClip = InName; }
		PE_NODISCARD const EString& GetRootMotionRunAsset() const { return RootMotionRunAsset; }
		void SetRootMotionRunAsset(const EString& InName) { RootMotionRunAsset = InName; }
		PE_NODISCARD const EString& GetRootMotionRunClip() const { return RootMotionRunClip; }
		void SetRootMotionRunClip(const EString& InName) { RootMotionRunClip = InName; }
		PE_NODISCARD const EString& GetRootMotionAttackAsset() const { return RootMotionAttackAsset; }
		void SetRootMotionAttackAsset(const EString& InName) { RootMotionAttackAsset = InName; }
		PE_NODISCARD const EString& GetRootMotionAttackClip() const { return RootMotionAttackClip; }
		void SetRootMotionAttackClip(const EString& InName) { RootMotionAttackClip = InName; }
		PE_NODISCARD BOOL32 IsRootMotionRun() const { return bRootMotionRun; }
		PE_NODISCARD FLOAT GetRootMotionDistance() const;
		PE_NODISCARD const Vector3& GetStartLocation() const { return StartLocation; }
		PE_NODISCARD const Quaternion& GetStartRotation() const { return StartRotation; }
		// Arrow-key movement only runs while the director/panel has this probe selected.
		void SetInputFocus(BOOL32 bInFocus) { bInputFocus = (bInFocus != FALSE); }
		PE_NODISCARD BOOL32 IsInputFocused() const { return bInputFocus; }

		// Generic controls used by the panel and the keyboard director.
		void SelectClip(INT32 InIndex);
		void SetPrimary(FLOAT InValue);
		void SetSecondary(FLOAT InValue);
		void TriggerAction();
		void ResetDemo();
		void SetPaused(BOOL32 bInPaused);
		PE_NODISCARD BOOL32 IsPaused() const { return bPaused; }

		BOOL32 PlayClipByName(const EString& InClipName, FLOAT InFadeSeconds = -1.0f);
		PE_NODISCARD BOOL32 HasParameter(const EString& InName) const;
		BOOL32 SetFloatParam(const EString& InName, FLOAT InValue);
		BOOL32 TriggerParam(const EString& InName);
		BOOL32 PlayMontageSection(const EString& InSectionName);
		void GetMontageSectionNames(TArray<EString>& OutSections);
		void StopMontage();
		void SetBlendPosition(FLOAT InX, FLOAT InY);
		void SetAimAngles(FLOAT InYaw, FLOAT InPitch);
		void SetIKTargetOffset(const Vector3& InOffset);
		void SetLayerWeight(FLOAT InWeight);
		void SetAdditiveWeight(FLOAT InWeight);

		PE_NODISCARD FLOAT GetPrimary() const { return Primary; }
		PE_NODISCARD FLOAT GetSecondary() const { return Secondary; }
		PE_NODISCARD FLOAT GetLayerWeight() const { return LayerWeight; }
		PE_NODISCARD FLOAT GetAdditiveWeight() const { return AdditiveWeight; }
		PE_NODISCARD FLOAT GetDemoCurveValue() const;
		PE_NODISCARD EString GetStatusText() const;
		PE_NODISCARD const EString& GetLastError() const { return LastError; }
		PE_NODISCARD const EString& GetLastNotifyName() const { return LastNotifyName; }
		PE_NODISCARD FLOAT GetLastNotifyTime() const { return LastNotifyTime; }
		PE_NODISCARD INT32 GetLastNotifyPhase() const { return LastNotifyPhase; }

		// Reflected per-mode data the panel needs to read back.
		PE_NODISCARD const EString& GetLayerClip() const { return LayerClip; }
		void SetLayerClip(const EString& InClip) { LayerClip = InClip; }
		PE_NODISCARD const EString& GetAdditiveClip() const { return AdditiveClip; }
		void SetAdditiveClip(const EString& InClip) { AdditiveClip = InClip; }
		PE_NODISCARD const EString& GetAdditiveReference() const { return AdditiveReference; }
		void SetAdditiveReference(const EString& InClip) { AdditiveReference = InClip; }
		PE_NODISCARD const EString& GetIKUpperBone() const { return IKUpperBone; }
		void SetIKUpperBone(const EString& InBone) { IKUpperBone = InBone; }
		PE_NODISCARD const EString& GetIKLowerBone() const { return IKLowerBone; }
		void SetIKLowerBone(const EString& InBone) { IKLowerBone = InBone; }
		PE_NODISCARD const EString& GetIKEndBone() const { return IKEndBone; }
		void SetIKEndBone(const EString& InBone) { IKEndBone = InBone; }
		PE_NODISCARD const Vector3& GetIKTargetOffset() const { return IKTargetOffset; }

	private:
		void ApplyInitialState();
		void EnsureMontageAsset();
		void BindNotifyListener();
		void ProcessMovement(FLOAT InDeltaTime);
		void ProcessRootMotion(FLOAT InDeltaTime);
		BOOL32 ApplyRootMotionClip(BOOL32 bRun);
		BOOL32 ApplyRootMotionAsset(const EString& InAssetName, const EString& InClipName, BOOL32 bLoop);
		void UpdateLODSweep(FLOAT InDeltaTime);
		void FollowCamera(FLOAT InDeltaTime);
		void UpdateLocomotionClip();
		void AdvanceReviewClip();
		void UpdateCurveDrivenAim();
		void ResolveProbeSetup();
		void ResetProbeToStart();
		PE_NODISCARD Vector3 GetProbeWorldLocation() const;
		PE_NODISCARD Quaternion GetProbeWorldRotation() const;
		void AdvanceAutoMontageSection();
		PE_NODISCARD FLOAT GetLocomotionSpeed() const;
		PE_NODISCARD const EString& GetClipForIndex(INT32 InIndex) const;
		PE_NODISCARD BOOL32 HasClip(const EString& InClipName) const;

	private:
		EString			Label;
		EString			ProbeId;
		EString			Description;
		EAnimationDemoMode Mode = EAnimationDemoMode::ClipSwitch;
		EString			ClipA;
		EString			ClipB;
		EString			ClipC;
		FLOAT			BlendSeconds = 0.25f;
		EString			MontageAssetName;
		EString			MontageSection;
		EString			MontageSourcePath;
		EString			CurveName;
		FLOAT			CurveAimScale = 30.0f;
		EString			LayerClip;
		EString			AdditiveClip;
		EString			AdditiveReference;
		EString			IKUpperBone;
		EString			IKLowerBone;
		EString			IKEndBone;
		Vector3			IKTargetOffset = Vector3(45.0f, 20.0f, 55.0f);
		BOOL32			bAutoDemo = FALSE;
		FLOAT			AutoSpeed = 1.0f;
		FLOAT			WalkSpeed = 90.0f;
		FLOAT			RunSpeed = 260.0f;
		FLOAT			SprintSpeed = 0.0f;
		FLOAT			LadderWalkSpeed = 0.0f;
		FLOAT			LadderRunSpeed = 0.0f;
		FLOAT			TurnRateDegrees = 90.0f;
		// Keeps an auto-forward probe on the review floor; 0 disables the reset.
		FLOAT			AutoForwardResetDistance = 700.0f;
		BOOL32			bFollowCamera = TRUE;
		EString			RootMotionWalkAsset;
		EString			RootMotionWalkClip;
		EString			RootMotionRunAsset;
		EString			RootMotionRunClip;
		EString			RootMotionAttackAsset;
		EString			RootMotionAttackClip;
		EString			MotionMatchingGraph;
		EString			RetargetSourceProbeId;

		PSceneComponent* ProbeRoot = nullptr;
		PSkeletalMeshComponent* SkeletalMesh = nullptr;
		BOOL32			bProbeSetupValid = FALSE;
		EString			ProbeSetupIssue;
		const EAnimMontageAsset* MontageAsset = nullptr;
		FLOAT	Primary = 0.0f;
		FLOAT	Secondary = 0.0f;
		FLOAT	LayerWeight = 0.5f;
		FLOAT	AdditiveWeight = 0.0f;
		FLOAT	CurveValue = 0.0f;
		FLOAT	AutoTime = 0.0f;
		FLOAT	AutoActionTimer = 0.0f;
		FLOAT	LODSweepTime = 0.0f;
		INT32	LODSweepIndex = 0;
		FLOAT	LocomotionSpeed = 0.0f;
		FLOAT	MovementSpeed = 0.0f;
		FLOAT	GraphMovingWeight = 0.0f;
		INT32	ActiveClipIndex = -1;
		INT32	AutoMontageIndex = 0;
		INT32	ReviewClipIndex = -1;
		BOOL32	bPaused = FALSE;
		BOOL32	bInitialized = FALSE;
		BOOL32	bInputFocus = FALSE;
		BOOL32	bStartCaptured = FALSE;
		BOOL32	bMovementLogActive = FALSE;
		BOOL32	bRunToggle = FALSE;
		BOOL32	bMotionMatchingEnabled = FALSE;
		BOOL32	bStartMotionMatching = FALSE;
		BOOL32	bMotionMatchingStartAttempted = FALSE;
		BOOL32	bAutoMoveForward = FALSE;
		BOOL32	bTurnStopExercise = FALSE;
		BOOL32	bDirectTurnWhileMoving = FALSE;
		BOOL32	bSpeedLadderExercise = FALSE;
		FLOAT	SpeedLadderTime = 0.0f;
		INT32	SpeedLadderPhase = -1;
		FLOAT	TurnStopExerciseTime = 0.0f;
		INT32	TurnStopExercisePhase = -1;
		const EAnimGraph*	PreviousAnimGraph = nullptr;
		BOOL32	bPreviousRootMotionEnabled = FALSE;
		BOOL32	bRootMotionRun = FALSE;
		FDelegateHandle NotifyListenerHandle = 0u;
		EString	LastNotifyName;
		FLOAT	LastNotifyTime = 0.0f;
		INT32	LastNotifyPhase = 0;
		Vector3	StartLocation = Vector3::Zero();
		Quaternion StartRotation = Quaternion::Identity();
		Vector3	FollowCameraForward = Vector3::ZVector();
		Vector3	FollowCameraRight = Vector3::XVector();
		Vector3	FollowCameraSmoothedLocation = Vector3::Zero();
		BOOL32	bHasFollowCameraSmoothedLocation = FALSE;
		BOOL32	bMontageMissingLogged = FALSE;
		EString	ActiveClipName;
		EString	LastMotionMatchingClipName;
		EString	LastError;
	};
}
