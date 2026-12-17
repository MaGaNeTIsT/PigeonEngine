#pragma once

#include <CoreMinimal.h>
#include <Base/DataStructure/ObjectBase.h>
#include <PigeonBase/Object/Component/ActorComponent.h>
#include "AnimationDemoProbeSetup.h"

namespace PigeonEngine
{
	class PAnimationDemoComponent;
	class PSkeletalMeshComponent;

	// Runtime-only stress-test controls. Deliberately not reflected: the crowd is transient
	// and must never be written into the demo level.
	struct FAnimationDemoStressSettings
	{
	public:
		INT32	Count = 150;
		INT32	Columns = 15;
		Vector3	Origin = Vector3(-700.0f, 0.0f, 420.0f);
		Vector3	Spacing = Vector3(100.0f, 0.0f, 55.0f);
		FLOAT	UpdateRateHz = 0.0f;
		FLOAT	LODDistance = 1000.0f;
		FLOAT	LODRateHz = 15.0f;
		INT32	BoneDepth = 0;
		FLOAT	BoneLODDistance = 1300.0f;
		INT32	FarBoneDepth = 8;
		FLOAT	BoneLODHysteresis = 50.0f;
		BOOL32	bInterpolate = TRUE;
		BOOL32	bRowLodTiers = TRUE;
		// Shadows double the descriptor pressure of a 150-mesh crowd and are not part of the
		// animation LOD acceptance; opt in from the panel when specifically testing them.
		BOOL32	bCastShadows = FALSE;
		// Motion Matching stress: graph-driven crowd instead of one donor clip. The actor keeps
		// full update rate by default so search/root motion are visible; reset keeps the crowd
		// inside the review floor.
		BOOL32	bMotionMatching = FALSE;
		FLOAT	MotionMatchingSpeed = 120.0f;
		FLOAT	MotionMatchingResetDistance = 450.0f;
		FLOAT	MotionMatchingResetSeconds = 6.0f;
	};

	/*
	* Keyboard selector for the animation demo level. Number keys pick a feature, Tab cycles,
	* Space runs its action, arrows adjust the primary/secondary values, P pauses and R resets.
	* The editor panel uses the same selection/state, so both review paths stay in sync.
	*/
	class PAnimationDemoDirectorComponent : public PActorComponent
	{
		CLASS_VIRTUAL_NOCOPY_BODY(PAnimationDemoDirectorComponent)
	public:
		virtual void Init() override;
		virtual void Tick(FLOAT InDeltaTime) override;
		virtual void Uninit() override;

		void SelectIndex(INT32 InIndex);
		PE_NODISCARD INT32 GetSelectedIndex() const { return SelectedIndex; }
		PE_NODISCARD PAnimationDemoComponent* GetSelectedComponent() const;
		PE_NODISCARD const TArray<PAnimationDemoComponent*>& GetDemoComponents() const { return DemoComponents; }
		PE_NODISCARD const FAnimationDemoProbeSetupReport& GetSetupReport() const { return SetupReport; }
		PE_NODISCARD INT32 GetSetupErrorCount() const { return SetupReport.ErrorCount; }
		void Refresh();

		// Review helpers used by the panel's global buttons.
		void ResetSelected();
		void TogglePaused();

		// Transient 150-character crowd. It is owned by the director, not by the probe list.
		BOOL32 EnableStressMode(const FAnimationDemoStressSettings& InSettings);
		void DisableStressMode();
		void ApplyStressLodSettings(const FAnimationDemoStressSettings& InSettings);
		PE_NODISCARD BOOL32 IsStressModeActive() const;
		PE_NODISCARD INT32 GetStressActorCount() const;
		PE_NODISCARD FAnimationDemoStressSettings& GetStressSettings() { return StressSettings; }
		PE_NODISCARD const EString& GetStressLastError() const { return StressLastError; }
		PE_NODISCARD INT32 GetStressSpawnFailures() const { return StressSpawnFailures; }
		PE_NODISCARD const EString& GetStressMeshName() const { return StressMeshName; }
		PE_NODISCARD const EString& GetStressSkeletonName() const { return StressSkeletonName; }
		PE_NODISCARD const EString& GetStressAnimationName() const { return StressAnimationName; }
		PE_NODISCARD const EString& GetStressClipName() const { return StressClipName; }
		PE_NODISCARD BOOL32 IsMotionMatchingStressActive() const { return bStressMotionMatching; }
		// Logs one acceptance line with stress counts and animation/palette counters.
		void LogStressStats();

	private:
		void HandleKey(INT32 InType, BYTE InKeyCode);
		void LogSelection() const;
		void PruneStressHandles();
		void UpdateMotionMatchingStress(FLOAT InDeltaTime);
		void UpdateRetargetPoses();

	private:
		TArray<PAnimationDemoComponent*> DemoComponents;
		INT32 SelectedIndex = 0;
		FDelegateHandle KeyInputHandle = 0u;
		BOOL32 bInputRegistered = FALSE;
		INT32 RefreshCountdown = 0;
		INT32 RequestedDemoMode = -1;
		BOOL32 bPanelRequested = FALSE;
		BOOL32 bSelectionInitialized = FALSE;
		FAnimationDemoProbeSetupReport SetupReport;
		TArray<EString> SetupIssuesLogged;
		FAnimationDemoStressSettings StressSettings;
		TArray<FObjectHandle> StressActorHandles;
		TArray<Vector3> StressSpawnLocations;
		TArray<Quaternion> StressSpawnRotations;
		BOOL32 bStressMotionMatching = FALSE;
		FLOAT StressMotionMatchingTime = 0.0f;
		FLOAT StressFrameSeconds = 0.0f;
		FLOAT StressFrameMaxSeconds = 0.0f;
		INT32 StressFrameSamples = 0;
		INT32 StressFrameWarmupFrames = 0;
		EString StressMeshName;
		EString StressSkeletonName;
		EString StressAnimationName;
		EString StressClipName;
		EString StressLastError;
		INT32 StressSpawnFailures = 0;
		INT32 StressAutoCount = 0;
		INT32 StressAutoAttempts = 0;
		INT32 StressStatsFrames = 0;
		BOOL32 StressAutoMotionMatching = FALSE;
		BOOL32 bStressAutoStarted = FALSE;
		BOOL32 bStressAutoFailureLogged = FALSE;
		BOOL32 bAcceptanceMode = FALSE;
		BOOL32 bAcceptanceChecked = FALSE;
		FLOAT AcceptanceElapsed = 0.0f;
		TArray<EString> RetargetWarningsLogged;
	};
}
