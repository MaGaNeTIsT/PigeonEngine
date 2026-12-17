#include "AnimationDemoDirectorComponent.h"

#include "AnimationDemoComponent.h"
#include "AnimationDemoProbeSetup.h"

#include <AnimGraphAsset/AnimGraphAsset.h>
#include <Animation/Runtime/AnimInstance.h>
#include <Animation/Core/AnimationPose.h>
#include <AnimationAsset/AnimationAsset.h>
#include <MeshAsset/MeshAsset.h>
#include <SkeletonAsset/SkeletonAsset.h>
#include <Development/EditorLogManager.h>
#include <Development/Profiler.h>
#include <HID/Input/Input.h>
#include <PigeonBase/Object/Actor.h>
#include <PigeonBase/Object/Component/Primitive/SkeletalMeshComponent.h>
#include <PigeonBase/Object/World/World.h>
#include <Reflection/Property.h>
#include <cstdlib>
#if ENGINE_EDITOR_ONLY
#include <Editor/Manager/EditorWindowRegistry.h>
#endif

namespace PigeonEngine
{
	namespace
	{
		void RegisterClassTypes()
		{
			RegisterClassType<PAnimationDemoDirectorComponent, PActorComponent>();
		}

		PE_REGISTER_CLASS_TYPE(&RegisterClassTypes);
	}

	PAnimationDemoDirectorComponent::PAnimationDemoDirectorComponent()
	{
		POBJ_DEBUGNAME_SET(this, "AnimationDemoDirectorComponent");
		SetIsTickable(TRUE);
	}

	PAnimationDemoDirectorComponent::~PAnimationDemoDirectorComponent()
	{
	}

	void PAnimationDemoDirectorComponent::Init()
	{
		PActorComponent::Init();
		StressAutoCount = 0;
		StressAutoAttempts = 0;
		StressStatsFrames = 0;
		StressAutoMotionMatching = FALSE;
		bStressMotionMatching = FALSE;
		StressMotionMatchingTime = 0.0f;
		StressFrameSeconds = 0.0f;
		StressFrameMaxSeconds = 0.0f;
		StressFrameSamples = 0;
		StressSpawnLocations.Empty();
		StressSpawnRotations.Empty();
		bStressAutoStarted = FALSE;
		bStressAutoFailureLogged = FALSE;
		RequestedDemoMode = -1;
		SetupReport.Reset();
		SetupIssuesLogged.Empty();
#if defined(_WIN32)
		char* DemoModeValue = nullptr;
		size_t DemoModeValueLength = 0u;
		if ((_dupenv_s(&DemoModeValue, &DemoModeValueLength, "PIGEON_ANIM_DEMO_MODE") == 0)
			&& (DemoModeValue != nullptr))
		{
			RequestedDemoMode = EMath::Clamp(static_cast<INT32>(::atoi(DemoModeValue)), 0
				, static_cast<INT32>(EAnimationDemoMode::Count) - 1);
			::free(DemoModeValue);
		}
#endif
#if defined(_WIN32)
		char* StressValue = nullptr;
		size_t StressValueLength = 0u;
		if ((_dupenv_s(&StressValue, &StressValueLength, "PIGEON_ANIM_STRESS") == 0)
			&& (StressValue != nullptr))
		{
			StressAutoCount = EMath::Clamp(static_cast<INT32>(::atoi(StressValue)), 1, 300);
			::free(StressValue);
		}
		char* MotionMatchingStressValue = nullptr;
		size_t MotionMatchingStressValueLength = 0u;
		if ((_dupenv_s(&MotionMatchingStressValue, &MotionMatchingStressValueLength, "PIGEON_ANIM_MM_STRESS") == 0)
			&& (MotionMatchingStressValue != nullptr))
		{
			StressAutoCount = EMath::Clamp(static_cast<INT32>(::atoi(MotionMatchingStressValue)), 1, 100);
			StressAutoMotionMatching = TRUE;
			StressSettings.bMotionMatching = TRUE;
			StressSettings.Count = StressAutoCount;
			StressSettings.Columns = 10;
			StressSettings.bRowLodTiers = FALSE;
			StressSettings.LODDistance = 0.0f;
			StressSettings.UpdateRateHz = 0.0f;
			StressSettings.bCastShadows = FALSE;
			::free(MotionMatchingStressValue);
		}
		char* AcceptanceValue = nullptr;
		size_t AcceptanceValueLength = 0u;
		if ((_dupenv_s(&AcceptanceValue, &AcceptanceValueLength, "PIGEON_ANIM_DEMO_ACCEPTANCE") == 0)
			&& (AcceptanceValue != nullptr))
		{
			bAcceptanceMode = ((AcceptanceValue[0] != '0') ? TRUE : FALSE);
			::free(AcceptanceValue);
		}
#endif
		Refresh();
		if (!bInputRegistered)
		{
			KeyInputHandle = EInput::KeyEvent.Add(TFunction<void(IKeyboard::Event::EType, BYTE)>(
				[this](IKeyboard::Event::EType InType, const BYTE& InKeyCode)
				{
					HandleKey(static_cast<INT32>(InType), InKeyCode);
				}));
			bInputRegistered = TRUE;
		}
		PE_LOG_LOG(EString(PE_TEXT("AnimationDemo: 1-9/0 select, Tab next, Space action, arrows adjust/drive, P pause, R reset.")));
	}

	void PAnimationDemoDirectorComponent::Uninit()
	{
		if (bInputRegistered)
		{
			EInput::KeyEvent.Remove(KeyInputHandle);
			KeyInputHandle = 0u;
			bInputRegistered = FALSE;
		}
		DemoComponents.Empty();
		SetupReport.Reset();
		SetupIssuesLogged.Empty();
		StressActorHandles.Empty();
		StressSpawnLocations.Empty();
		StressSpawnRotations.Empty();
		PActorComponent::Uninit();
	}

	void PAnimationDemoDirectorComponent::Refresh()
	{
		DemoComponents.Empty();
		PActor* OwningActor = GetOwnerActor();
		PWorld* World = (OwningActor ? OwningActor->GetWorld() : nullptr);
		if (!World)
		{
			SetupReport.Reset();
			SelectedIndex = 0;
			return;
		}
		EAnimationDemoProbeSetup::CollectProbes(World, DemoComponents);
		SetupReport.Reset();
		if (DemoComponents.Num() > 0)
		{
			EAnimationDemoProbeSetup::ValidateWorldProbes(World, DemoComponents, SetupReport);
			for (INT32 IssueIndex = 0; IssueIndex < SetupReport.Issues.Num(); IssueIndex++)
			{
				const FAnimationDemoProbeSetupIssue& Issue = SetupReport.Issues[IssueIndex];
				const EString Warning = EString(PE_TEXT("AnimationDemo: probe setup: [")) + Issue.Subject
					+ EString(PE_TEXT("] ")) + Issue.Message;
				BOOL32 bAlreadyLogged = FALSE;
				for (INT32 LoggedIndex = 0; LoggedIndex < SetupIssuesLogged.Num(); LoggedIndex++)
				{
					if (SetupIssuesLogged[LoggedIndex] == Warning)
					{
						bAlreadyLogged = TRUE;
						break;
					}
				}
				if (bAlreadyLogged == FALSE)
				{
					SetupIssuesLogged.Add(Warning);
					PE_LOG_WARN(Warning);
				}
			}
		}
		PruneStressHandles();
		SelectedIndex = ((DemoComponents.Num() > 0) ? EMath::Clamp(SelectedIndex, 0, DemoComponents.Num() - 1) : 0);
		if ((!bSelectionInitialized) && (DemoComponents.Num() > 0))
		{
			bSelectionInitialized = TRUE;
			for (INT32 Index = 0; Index < DemoComponents.Num(); Index++)
			{
				if ((RequestedDemoMode >= 0) && (DemoComponents[Index])
					&& (static_cast<INT32>(DemoComponents[Index]->GetMode()) == RequestedDemoMode))
				{
					SelectedIndex = Index;
					break;
				}
				if ((RequestedDemoMode < 0) && (DemoComponents[Index])
					&& (DemoComponents[Index]->GetMode() == EAnimationDemoMode::MovingGraph))
				{
					SelectedIndex = Index;
					break;
				}
			}
		}
		if (PAnimationDemoComponent* Current = GetSelectedComponent())
		{
			Current->SetInputFocus(IsAnimationDemoMovementMode(Current->GetMode()));
		}
		RefreshCountdown = 30;
	}

	void PAnimationDemoDirectorComponent::Tick(FLOAT InDeltaTime)
	{
		PActorComponent::Tick(InDeltaTime);
		UpdateRetargetPoses();
		if (IsStressModeActive() != FALSE)
		{
			if (StressFrameWarmupFrames > 0)
			{
				StressFrameWarmupFrames -= 1;
			}
			else
			{
				StressFrameSeconds += InDeltaTime;
				StressFrameMaxSeconds = EMath::Max(StressFrameMaxSeconds, InDeltaTime);
				StressFrameSamples += 1;
			}
			if (bStressMotionMatching != FALSE)
			{
				UpdateMotionMatchingStress(InDeltaTime);
			}
		}
#if ENGINE_EDITOR_ONLY
		// The editor registry/settings initialize after the startup level loads, so opening
		// the review panel has to wait for the first tick rather than Init.
		if (!bPanelRequested)
		{
			// Retry until the editor registry has registered the window; the settings load
			// that follows registration may reset visibility once.
			bPanelRequested = EEditorWindowRegistry::SetWindowVisible(
				EString(PE_TEXT("AnimationDemo")), TRUE, FALSE);
		}
#endif
		if (--RefreshCountdown <= 0)
		{
			Refresh();
		}
		static BOOL32 bAutoMotionMatchingChecked = FALSE;
		static BOOL32 bAutoMotionMatchingRequested = FALSE;
		static BOOL32 bAutoMotionMatchingApplied = FALSE;
		if (bAutoMotionMatchingChecked == FALSE)
		{
			bAutoMotionMatchingChecked = TRUE;
			char* Value = nullptr;
			size_t ValueLength = 0u;
			if ((_dupenv_s(&Value, &ValueLength, "PIGEON_ANIM_MOTION_MATCHING") == 0) && (Value != nullptr))
			{
				bAutoMotionMatchingRequested = ((Value[0] != '0') ? TRUE : FALSE);
				free(Value);
			}
		}
		if ((bAutoMotionMatchingRequested != FALSE) && (bAutoMotionMatchingApplied == FALSE))
		{
			PAnimationDemoComponent* Candidate = GetSelectedComponent();
			if ((!Candidate) || (Candidate->HasMotionMatchingGraph() == FALSE))
			{
				for (INT32 ComponentIndex = 0; ComponentIndex < DemoComponents.Num(); ComponentIndex++)
				{
					PAnimationDemoComponent* Probe = DemoComponents[ComponentIndex];
					if ((Probe) && ((Probe->GetMode() == EAnimationDemoMode::MotionMatching)
						|| (Probe->HasMotionMatchingGraph() != FALSE)))
					{
						SelectIndex(ComponentIndex);
						Candidate = Probe;
						break;
					}
				}
			}
			PSkeletalMeshComponent* Mesh = (Candidate ? Candidate->GetSkeletalMeshComponent() : nullptr);
			if ((Candidate) && (Mesh) && (Mesh->GetAnimGraph()) && (Candidate->HasMotionMatchingGraph() != FALSE)
				&& ((Candidate->IsMotionMatchingEnabled() != FALSE)
					|| (Candidate->SetMotionMatchingEnabled(TRUE) != FALSE)))
			{
				bAutoMotionMatchingApplied = TRUE;
			}
		}
		if ((StressAutoCount > 0) && (bStressAutoStarted == FALSE))
		{
			StressAutoAttempts += 1;
			FAnimationDemoStressSettings AutoSettings = StressSettings;
			AutoSettings.Count = StressAutoCount;
			AutoSettings.bMotionMatching = ((StressAutoMotionMatching != FALSE) || (AutoSettings.bMotionMatching != FALSE)) ? TRUE : FALSE;
			if (EnableStressMode(AutoSettings))
			{
				bStressAutoStarted = TRUE;
				StressStatsFrames = ((AutoSettings.bMotionMatching != FALSE) ? 600 : 300);
			}
			else if ((StressAutoAttempts >= 300) && (bStressAutoFailureLogged == FALSE))
			{
				bStressAutoFailureLogged = TRUE;
				PE_LOG_WARN(EString("AnimationDemo auto stress could not start: ") + StressLastError);
			}
		}
		if ((bStressAutoStarted != FALSE) && (StressStatsFrames > 0))
		{
			StressStatsFrames -= 1;
			if (StressStatsFrames == 0)
			{
				LogStressStats();
			}
		}
		if ((bAcceptanceMode != FALSE) && (bAcceptanceChecked == FALSE))
		{
			// A world loading frame can carry a multi-second delta; clamp the timer step so
			// acceptance runs after three seconds of actual review time rather than during
			// the first frames while probes are still binding their assets.
			AcceptanceElapsed += EMath::Min(InDeltaTime, 0.1f);
			if (AcceptanceElapsed >= 3.0f)
			{
				bAcceptanceChecked = TRUE;
				INT32 MmProbeNum = 0;
				INT32 MmReadyNum = 0;
				for (INT32 ComponentIndex = 0; ComponentIndex < DemoComponents.Num(); ComponentIndex++)
				{
					PAnimationDemoComponent* Component = DemoComponents[ComponentIndex];
					if ((!Component) || (Component->HasMotionMatchingGraph() == FALSE))
					{
						continue;
					}
					MmProbeNum++;
					PSkeletalMeshComponent* Mesh = Component->GetSkeletalMeshComponent();
					EAnimInstance* AnimInstance = (Mesh ? Mesh->GetAnimInstance() : nullptr);
					if (AnimInstance)
					{
						FMotionMatchingDebugSnapshot Snapshot;
						if ((AnimInstance->GetMotionMatchingDebugSnapshot(Snapshot) != FALSE)
							&& (Snapshot.bNodePresent != FALSE) && (Snapshot.CurrentClipName.Length() > 0u))
						{
							MmReadyNum++;
						}
					}
				}
				PActor* AcceptanceOwner = GetOwnerActor();
				PWorld* AcceptanceWorld = (AcceptanceOwner ? AcceptanceOwner->GetWorld() : nullptr);
				if (AcceptanceWorld)
				{
					EAnimationDemoProbeSetup::ValidateWorldProbes(AcceptanceWorld, DemoComponents, SetupReport);
				}
				const INT32 ExpectedProbeCount = static_cast<INT32>(EAnimationDemoMode::Count);
				const BOOL32 bProbeCountOk = ((DemoComponents.Num() == ExpectedProbeCount)
					&& (SetupReport.UniqueModeCount == ExpectedProbeCount)
					&& (SetupReport.UniqueIdCount == ExpectedProbeCount)
					&& (SetupReport.RetargetLinkCount >= 1)) ? TRUE : FALSE;
				// At least one probe must configure a Motion Matching graph, and every configured
				// probe must report a live node/current clip. The count comes from the level.
				const BOOL32 bMmReady = ((MmProbeNum >= 1) && (MmReadyNum == MmProbeNum)) ? TRUE : FALSE;
				const BOOL32 bSetupOk = (SetupReport.ErrorCount == 0) ? TRUE : FALSE;
				FLOAT MaxRootMotionDistance = 0.0f;
				FLOAT MinRootMotionDistance = 100000.0f;
				INT32 RootMotionProbeNum = 0;
				BOOL32 bRootMotionChecksOk = TRUE;
				EString RootMotionFailure;
				const Vector3 WorldUp = (AcceptanceWorld ? AcceptanceWorld->GetUpVector() : Vector3::YVector());
				for (INT32 ComponentIndex = 0; ComponentIndex < DemoComponents.Num(); ComponentIndex++)
				{
					PAnimationDemoComponent* Component = DemoComponents[ComponentIndex];
					if ((!Component) || (!AcceptanceWorld))
					{
						continue;
					}
					const EAnimationDemoMode Mode = Component->GetMode();
					if ((Mode != EAnimationDemoMode::RootMotion) && (Mode != EAnimationDemoMode::RootMotionAttack)
						&& (Mode != EAnimationDemoMode::MotionMatching))
					{
						continue;
					}
					PActor* Actor = Component->GetOwnerActor();
					if (!Actor)
					{
						bRootMotionChecksOk = FALSE;
						RootMotionFailure = Component->GetModeName() + EString(PE_TEXT(" has no actor."));
						continue;
					}
					RootMotionProbeNum++;
					const FLOAT Distance = Component->GetRootMotionDistance();
					MaxRootMotionDistance = EMath::Max(MaxRootMotionDistance, Distance);
					MinRootMotionDistance = EMath::Min(MinRootMotionDistance, Distance);
					const Vector3 Up = QuaternionTransformVector(Actor->GetActorWorldRotation(), Vector3::YVector());
					const Vector3 Displacement = Actor->GetActorWorldLocation() - Component->GetStartLocation();
					const FLOAT VerticalDrift = Vector3::Dot(Displacement, WorldUp);
					const BOOL32 bUpright = (Vector3::Dot(Up, WorldUp) >= 0.99f) ? TRUE : FALSE;
					const BOOL32 bGrounded = (EMath::Abs(VerticalDrift) <= 2.0f) ? TRUE : FALSE;
					const BOOL32 bTraveled = (Distance >= 1.0f) ? TRUE : FALSE;
					if ((bUpright == FALSE) || (bGrounded == FALSE) || (bTraveled == FALSE))
					{
						bRootMotionChecksOk = FALSE;
						RootMotionFailure = Component->GetModeName()
							+ EString(PE_TEXT(" failed (travel=")) + EString::FromFloat(Distance)
							+ EString(PE_TEXT(" up=")) + EString::FromFloat(Vector3::Dot(Up, WorldUp))
							+ EString(PE_TEXT(" drift=")) + EString::FromFloat(VerticalDrift) + EString(PE_TEXT(")."));
					}
				}
				if (RootMotionProbeNum <= 0)
				{
					bRootMotionChecksOk = FALSE;
					RootMotionFailure = EString(PE_TEXT("no root-motion probes were checked."));
				}
				if (bRootMotionChecksOk == FALSE)
				{
					PE_LOG_WARN(EString("AnimationDemo acceptance failure: ") + RootMotionFailure);
				}
				PE_LOG_LOG(EString("AnimationDemo acceptance: probes=") + ToString(DemoComponents.Num())
					+ EString(" expectedProbes=") + ToString(ExpectedProbeCount)
					+ EString(" setupErrors=") + ToString(SetupReport.ErrorCount)
					+ EString(" uniqueModes=") + ToString(SetupReport.UniqueModeCount)
					+ EString("/") + ToString(ExpectedProbeCount)
					+ EString(" mmReady=") + ToString(MmReadyNum) + EString("/") + ToString(MmProbeNum)
					+ EString(" rootMotionProbes=") + ToString(RootMotionProbeNum)
					+ EString(" minRootMotion=") + EString::FromFloat(
						((RootMotionProbeNum > 0) ? MinRootMotionDistance : 0.0f))
					+ EString(" maxRootMotion=") + EString::FromFloat(MaxRootMotionDistance)
					+ EString(" result=") + ((bProbeCountOk && bMmReady && (bSetupOk != FALSE)
						&& (bRootMotionChecksOk != FALSE)) ? EString("PASS") : EString("FAIL")));
			}
		}
	}

	void PAnimationDemoDirectorComponent::UpdateRetargetPoses()
	{
		if (DemoComponents.Num() <= 0)
		{
			return;
		}
		const auto WarnOnce = [this](const EString& InMessage) -> void
		{
			for (INT32 WarningIndex = 0; WarningIndex < RetargetWarningsLogged.Num(); WarningIndex++)
			{
				if (RetargetWarningsLogged[WarningIndex] == InMessage)
				{
					return;
				}
			}
			RetargetWarningsLogged.Add(InMessage);
			PE_LOG_WARN(InMessage);
		};

		for (INT32 TargetIndex = 0; TargetIndex < DemoComponents.Num(); TargetIndex++)
		{
			PAnimationDemoComponent* Target = DemoComponents[TargetIndex];
			if ((!Target) || (Target->GetMode() != EAnimationDemoMode::RetargetPose))
			{
				continue;
			}
			const EString& SourceProbeId = Target->GetRetargetSourceProbeId();
			if (SourceProbeId.Length() <= 0u)
			{
				WarnOnce(EString(PE_TEXT("AnimationDemo: RetargetPose probe '"))
					+ Target->GetLabel() + EString(PE_TEXT("' has no RetargetSourceProbeId.")));
				continue;
			}
			PAnimationDemoComponent* Source = nullptr;
			for (INT32 SourceIndex = 0; SourceIndex < DemoComponents.Num(); SourceIndex++)
			{
				PAnimationDemoComponent* Candidate = DemoComponents[SourceIndex];
				if ((Candidate) && (Candidate != Target) && (Candidate->GetProbeId() == SourceProbeId))
				{
					Source = Candidate;
					break;
				}
			}
			PSkeletalMeshComponent* SourceMesh = (Source ? Source->GetSkeletalMeshComponent() : nullptr);
			PSkeletalMeshComponent* TargetMesh = Target->GetSkeletalMeshComponent();
			if ((!SourceMesh) || (!TargetMesh))
			{
				continue;
			}
			// The target graph may still be loading; do not report a source error for that.
			if (!TargetMesh->GetAnimGraph())
			{
				continue;
			}
			const ESkeletonAsset* SourceSkeletonAsset = SourceMesh->GetSkeletonAsset();
			const ESkeleton* SourceSkeleton = (SourceSkeletonAsset
				? SourceSkeletonAsset->GetStoragedResource() : nullptr);
			if (!SourceSkeleton)
			{
				continue;
			}
			const TArray<EBoneTransform>& SourceLocals =
				SourceMesh->GetBoneMemoryPool().GetBoneRelativeTransforms();
			if (SourceLocals.Num() <= 0)
			{
				continue;
			}
			FAnimPose SourcePose;
			SourcePose.LocalTransforms = SourceLocals;
			SourcePose.bValid = TRUE;
			if (TargetMesh->SetRetargetSourcePose(SourceSkeleton, SourcePose) == FALSE)
			{
				WarnOnce(EString(PE_TEXT("AnimationDemo: RetargetPose probe '"))
					+ Target->GetLabel() + EString(PE_TEXT("' rejected the source pose from '"))
					+ SourceProbeId + EString(PE_TEXT("'.")));
			}
		}
	}

	void PAnimationDemoDirectorComponent::SelectIndex(INT32 InIndex)
	{
		if (DemoComponents.Num() <= 0)
		{
			Refresh();
		}
		if (DemoComponents.Num() <= 0)
		{
			return;
		}
		if (PAnimationDemoComponent* Previous = GetSelectedComponent())
		{
			Previous->SetInputFocus(FALSE);
		}
		SelectedIndex = EMath::Clamp(InIndex, 0, DemoComponents.Num() - 1);
		if (PAnimationDemoComponent* Current = GetSelectedComponent())
		{
			Current->SetInputFocus(IsAnimationDemoMovementMode(Current->GetMode()));
		}
		LogSelection();
	}

	PAnimationDemoComponent* PAnimationDemoDirectorComponent::GetSelectedComponent() const
	{
		if ((SelectedIndex < 0) || (SelectedIndex >= DemoComponents.Num()))
		{
			return nullptr;
		}
		return DemoComponents[SelectedIndex];
	}

	void PAnimationDemoDirectorComponent::ResetSelected()
	{
		if (PAnimationDemoComponent* Component = GetSelectedComponent())
		{
			Component->ResetDemo();
		}
	}

	void PAnimationDemoDirectorComponent::TogglePaused()
	{
		if (PAnimationDemoComponent* Component = GetSelectedComponent())
		{
			Component->SetPaused((Component->IsPaused() != FALSE) ? FALSE : TRUE);
		}
	}

	BOOL32 PAnimationDemoDirectorComponent::EnableStressMode(const FAnimationDemoStressSettings& InSettings)
	{
		if (IsStressModeActive())
		{
			StressLastError = EString(PE_TEXT("Stress mode is already active; clear it before enabling again."));
			return FALSE;
		}
		PActor* OwnerActor = GetOwnerActor();
		PWorld* World = (OwnerActor ? OwnerActor->GetWorld() : nullptr);
		PAnimationDemoComponent* Donor = GetSelectedComponent();
		PSkeletalMeshComponent* DonorMesh = (Donor ? Donor->GetSkeletalMeshComponent() : nullptr);
		if ((!OwnerActor) || (!World) || (!DonorMesh))
		{
			StressLastError = EString(PE_TEXT("Stress mode needs a demo director and a selected skeletal probe."));
			return FALSE;
		}
		const ESkinnedMeshAsset* MeshAsset = DonorMesh->GetMeshAsset();
		const ESkeletonAsset* SkeletonAsset = DonorMesh->GetSkeletonAsset();
		if ((!MeshAsset) || (!SkeletonAsset) || (!MeshAsset->GetStoragedResource())
			|| (!SkeletonAsset->GetStoragedResource()))
		{
			StressLastError = EString(PE_TEXT("Stress donor mesh/skeleton is not loaded."));
			return FALSE;
		}
		const EString& DonorSkeletonName = DonorMesh->GetSkeletonAssetName();
		const BOOL32 bMotionMatching = InSettings.bMotionMatching;
		const EAnimGraphAsset* MotionMatchingGraph = nullptr;
		if (bMotionMatching != FALSE)
		{
			EString MotionMatchingGraphName;
			if ((Donor) && (Donor->HasMotionMatchingGraph() != FALSE))
			{
				MotionMatchingGraphName = Donor->GetMotionMatchingGraphName();
			}
			if (MotionMatchingGraphName.Length() <= 0u)
			{
				for (INT32 ComponentIndex = 0; ComponentIndex < DemoComponents.Num(); ComponentIndex++)
				{
					PAnimationDemoComponent* Component = DemoComponents[ComponentIndex];
					PSkeletalMeshComponent* ProbeMesh = (Component ? Component->GetSkeletalMeshComponent() : nullptr);
					if ((Component) && (ProbeMesh) && (Component->HasMotionMatchingGraph() != FALSE)
						&& (ProbeMesh->GetSkeletonAssetName() == DonorSkeletonName))
					{
						MotionMatchingGraphName = Component->GetMotionMatchingGraphName();
						break;
					}
				}
			}
			if ((MotionMatchingGraphName.Length() <= 0u)
				|| (!EAnimGraphManager::GetManagerSingleton()->LoadAnimGraphAsset(
					EBaseSettings::ENGINE_ANIM_GRAPH_PATH, MotionMatchingGraphName, MotionMatchingGraph))
				|| (!MotionMatchingGraph) || (!MotionMatchingGraph->GetStoragedResource()))
			{
				StressLastError = EString(PE_TEXT("Motion Matching stress graph is not available for the donor skeleton."));
				return FALSE;
			}
		}
		const ESkeletonAnimationAsset* AnimationAsset = DonorMesh->GetAnimationAsset();
		if (!AnimationAsset)
		{
			for (INT32 ComponentIndex = 0; (ComponentIndex < DemoComponents.Num()) && (!AnimationAsset); ComponentIndex++)
			{
				PAnimationDemoComponent* Component = DemoComponents[ComponentIndex];
				PSkeletalMeshComponent* Mesh = (Component ? Component->GetSkeletalMeshComponent() : nullptr);
				if ((Mesh) && (Mesh->GetSkeletonAssetName() == DonorSkeletonName))
				{
					AnimationAsset = Mesh->GetAnimationAsset();
				}
			}
		}
		const ESkeletonAnimation* Animation = (AnimationAsset ? AnimationAsset->GetStoragedResource() : nullptr);
		if (!Animation)
		{
			StressLastError = EString(PE_TEXT("Stress donor animation asset is not loaded for the donor skeleton."));
			return FALSE;
		}
		EString ClipName = EString(PE_TEXT("MotionMatching"));
		const ESkeletonAnimationClip* Clip = nullptr;
		if (bMotionMatching == FALSE)
		{
			ClipName = DonorMesh->GetAnimationClipName();
			if ((ClipName.Length() <= 0u) && (Donor))
			{
				ClipName = Donor->GetClipA();
			}
			if (!Animation->GetAnimationClip(ClipName))
			{
				if (const ESkeletonAnimationClip* FirstClip = Animation->GetAnimationClip(0))
				{
					ClipName = FirstClip->ClipName;
				}
				else
				{
					StressLastError = EString(PE_TEXT("Stress donor animation has no clips."));
					return FALSE;
				}
			}
			Clip = Animation->GetAnimationClip(ClipName);
			if (!Clip)
			{
				StressLastError = EString(PE_TEXT("Stress donor clip is missing."));
				return FALSE;
			}
		}

		StressSettings = InSettings;
		StressSettings.Count = EMath::Clamp(StressSettings.Count, 1, 300);
		StressSettings.Columns = EMath::Clamp(StressSettings.Columns, 1, 30);
		if (bMotionMatching != FALSE)
		{
			// MM search cadence follows the animation update rate; keep the stress path at full
			// rate unless the reviewer explicitly changes it after spawn.
			StressSettings.UpdateRateHz = 0.0f;
			StressSettings.LODDistance = 0.0f;
			StressSettings.bRowLodTiers = FALSE;
			StressSettings.bCastShadows = FALSE;
		}
		StressMeshName = DonorMesh->GetMeshAssetName();
		StressSkeletonName = DonorMesh->GetSkeletonAssetName();
		StressAnimationName = AnimationAsset->GetAssetName();
		StressClipName = ClipName;
		bStressMotionMatching = bMotionMatching;
		StressMotionMatchingTime = 0.0f;
		StressFrameSeconds = 0.0f;
		StressFrameMaxSeconds = 0.0f;
		StressFrameSamples = 0;
		StressFrameWarmupFrames = 30;
		StressLastError = EString();
		StressSpawnFailures = 0;
		StressActorHandles.Empty();
		StressSpawnLocations.Empty();
		StressSpawnRotations.Empty();

		const FLOAT DurationSeconds = ((Clip)
			? ((Clip->TicksPerSecond > 1.0e-3f)
				? (Clip->Duration / Clip->TicksPerSecond)
				: (Clip->Duration / EEngineSettings::ENGINE_ANIMATION_DEFAULT_TICKS_PER_SECOND))
			: 0.0f);
		const INT32 Columns = StressSettings.Columns;
		const Vector3 StressWorldOrigin = OwnerActor->GetActorWorldLocation() + StressSettings.Origin;
		const Quaternion SpawnRotation = OwnerActor->GetActorWorldRotation();
		const ETransform MeshLocalTransform = DonorMesh->GetTransform();
		for (INT32 Index = 0; Index < StressSettings.Count; Index++)
		{
			const FLOAT LocalX = static_cast<FLOAT>(Index % Columns) * StressSettings.Spacing.x;
			const FLOAT LocalZ = static_cast<FLOAT>(Index / Columns) * StressSettings.Spacing.z;
			const Vector3 SpawnLocation = StressWorldOrigin + Vector3(LocalX, 0.0f, LocalZ);
			const EString ActorDebugName = EString(PE_TEXT("AnimDemo_Stress_")) + ToString(Index);
			PSkeletalMeshComponent* Mesh = nullptr;
			PActor* Actor = EAnimationDemoProbeSetup::CreateStandardSkeletalActor(World, ActorDebugName
				, SpawnLocation, SpawnRotation, MeshLocalTransform, Mesh);
			if ((!Actor) || (!Mesh))
			{
				StressSpawnFailures++;
				if (StressLastError.Length() <= 0u)
				{
					StressLastError = EString(PE_TEXT("A stress actor could not be created."));
				}
				continue;
			}
			Mesh->SetMeshAsset(MeshAsset);
			Mesh->SetSkeletonAsset(SkeletonAsset);
			Mesh->SetCastShadow(StressSettings.bCastShadows);
			if (!Mesh->SetAnimationAsset(AnimationAsset))
			{
				StressSpawnFailures++;
				if (StressLastError.Length() <= 0u)
				{
					StressLastError = EString(PE_TEXT("A stress actor could not bind the donor animation."));
				}
			}
			else if (bMotionMatching != FALSE)
			{
				if (!Mesh->SetAnimGraph(MotionMatchingGraph->GetStoragedResource()))
				{
					StressSpawnFailures++;
					if (StressLastError.Length() <= 0u)
					{
						StressLastError = EString(PE_TEXT("A stress actor could not bind the Motion Matching graph."));
					}
				}
				Mesh->SetRootMotionEnabled(TRUE);
				Mesh->SetMotionMatchingInputFromWorldVelocity(
					Vector3(StressSettings.MotionMatchingSpeed, 0.0f, 0.0f));
			}
			else if (!Mesh->PlayAnimation(ClipName, TRUE, 1.0f, 0.0f))
			{
				StressSpawnFailures++;
				if (StressLastError.Length() <= 0u)
				{
					StressLastError = EString(PE_TEXT("A stress actor could not play the donor clip."));
				}
			}
			if ((bMotionMatching == FALSE) && (DurationSeconds > 0.0f) && (Mesh->GetAnimationAsset()))
			{
				Mesh->SetAnimationPositionSeconds(DurationSeconds * (static_cast<FLOAT>(Index % 10) / 10.0f));
			}
			StressActorHandles.Add(MakeObjectHandle(Actor));
			StressSpawnLocations.Add(SpawnLocation);
			StressSpawnRotations.Add(SpawnRotation);
		}
		ApplyStressLodSettings(StressSettings);
		PE_LOG_LOG(EString(PE_TEXT("AnimationDemo: stress mode spawned ")) + ToString(StressActorHandles.Num())
			+ EString(PE_TEXT(" actors from ")) + StressMeshName + EString(PE_TEXT(" / ")) + StressClipName
			+ EString(PE_TEXT("; failures=")) + ToString(StressSpawnFailures));
		return (StressActorHandles.Num() > 0) ? TRUE : FALSE;
	}

	void PAnimationDemoDirectorComponent::UpdateMotionMatchingStress(FLOAT InDeltaTime)
	{
		PActor* OwnerActor = GetOwnerActor();
		PWorld* World = (OwnerActor ? OwnerActor->GetWorld() : nullptr);
		if (!World)
		{
			return;
		}
		StressMotionMatchingTime += InDeltaTime;
		const BOOL32 bResetAll = ((StressSettings.MotionMatchingResetSeconds > 0.0f)
			&& (StressMotionMatchingTime >= StressSettings.MotionMatchingResetSeconds)) ? TRUE : FALSE;
		if (bResetAll != FALSE)
		{
			StressMotionMatchingTime = 0.0f;
		}
		for (INT32 Index = 0; Index < StressActorHandles.Num(); Index++)
		{
			PActor* Actor = World->ResolveActor(StressActorHandles[Index]);
			if (!Actor || (Index >= StressSpawnLocations.Num()) || (Index >= StressSpawnRotations.Num()))
			{
				continue;
			}
			PSkeletalMeshComponent* Mesh = Actor->FindComponent<PSkeletalMeshComponent>();
			if (!Mesh)
			{
				continue;
			}
			const BOOL32 bOutside = ((StressSettings.MotionMatchingResetDistance > 0.0f)
				&& (Vector3::Distance(Actor->GetActorWorldLocation(), StressSpawnLocations[Index])
					> StressSettings.MotionMatchingResetDistance)) ? TRUE : FALSE;
			if ((bResetAll != FALSE) || (bOutside != FALSE))
			{
				Actor->SetActorLocation(StressSpawnLocations[Index]);
				Actor->SetActorRotation(StressSpawnRotations[Index]);
			}
			const FLOAT Phase = StressMotionMatchingTime + (static_cast<FLOAT>(Index) * 0.37f);
			const FLOAT Speed = EMath::Max(StressSettings.MotionMatchingSpeed
				* (0.75f + 0.25f * EMath::Sin(Phase * 0.8f)), 10.0f);
			const FLOAT DirectionAngle = (Phase * 0.45f) + (static_cast<FLOAT>(Index) * 0.11f);
			const Vector3 LocalDirection(EMath::Cos(DirectionAngle) * Speed
				, EMath::Sin(DirectionAngle) * Speed, 0.0f);
			const Vector3 WorldVelocity = QuaternionTransformVector(Mesh->GetComponentWorldRotation()
				, LocalDirection);
			Mesh->SetMotionMatchingInputFromWorldVelocity(WorldVelocity);
		}
	}

	void PAnimationDemoDirectorComponent::DisableStressMode()
	{
		const INT32 ClearedActorNum = StressActorHandles.Num();
		PActor* OwnerActor = GetOwnerActor();
		PWorld* World = (OwnerActor ? OwnerActor->GetWorld() : nullptr);
		if (World)
		{
			for (INT32 Index = 0; Index < StressActorHandles.Num(); Index++)
			{
				if (PActor* Actor = World->ResolveActor(StressActorHandles[Index]))
				{
					World->DestroyActor(Actor);
				}
			}
		}
		StressActorHandles.Empty();
		StressSpawnLocations.Empty();
		StressSpawnRotations.Empty();
		bStressMotionMatching = FALSE;
		StressMotionMatchingTime = 0.0f;
		StressFrameSeconds = 0.0f;
		StressFrameMaxSeconds = 0.0f;
		StressFrameSamples = 0;
		StressFrameWarmupFrames = 0;
		StressSpawnFailures = 0;
		if (ClearedActorNum > 0)
		{
			PE_LOG_LOG(EString(PE_TEXT("AnimationDemo: stress mode cleared ")) + ToString(ClearedActorNum)
				+ EString(PE_TEXT(" actors.")));
		}
	}

	void PAnimationDemoDirectorComponent::ApplyStressLodSettings(const FAnimationDemoStressSettings& InSettings)
	{
		StressSettings = InSettings;
		StressSettings.Count = EMath::Clamp(StressSettings.Count, 1, 300);
		StressSettings.Columns = EMath::Clamp(StressSettings.Columns, 1, 30);
		PActor* OwnerActor = GetOwnerActor();
		PWorld* World = (OwnerActor ? OwnerActor->GetWorld() : nullptr);
		if (!World)
		{
			return;
		}
		for (INT32 Index = 0; Index < StressActorHandles.Num(); Index++)
		{
			PActor* Actor = World->ResolveActor(StressActorHandles[Index]);
			if (!Actor)
			{
				continue;
			}
			PSkeletalMeshComponent* Mesh = Actor->FindComponent<PSkeletalMeshComponent>();
			if (!Mesh)
			{
				continue;
			}
			const INT32 Row = Index / StressSettings.Columns;
			FLOAT UpdateRate = StressSettings.UpdateRateHz;
			INT32 BoneDepth = StressSettings.BoneDepth;
			if (StressSettings.bRowLodTiers != FALSE)
			{
				if (Row <= 3)
				{
					UpdateRate = 0.0f;
					BoneDepth = 0;
				}
				else if (Row <= 6)
				{
					UpdateRate = 30.0f;
					BoneDepth = 8;
				}
				else
				{
					UpdateRate = 15.0f;
					BoneDepth = 4;
				}
			}
			Mesh->SetAnimationUpdateRate(UpdateRate);
			Mesh->SetAnimationLODDistance(StressSettings.LODDistance);
			Mesh->SetAnimationLODRate(StressSettings.LODRateHz);
			Mesh->SetAnimationBoneLODDepth(BoneDepth);
			Mesh->SetAnimationBoneLODDistance(StressSettings.BoneLODDistance);
			Mesh->SetAnimationBoneLODFarDepth(StressSettings.FarBoneDepth);
			Mesh->SetAnimationBoneLODHysteresis(StressSettings.BoneLODHysteresis);
			Mesh->SetInterpolateAnimationUpdates(StressSettings.bInterpolate);
			Mesh->SetCastShadow(StressSettings.bCastShadows);
		}
	}

	BOOL32 PAnimationDemoDirectorComponent::IsStressModeActive() const
	{
		return (StressActorHandles.Num() > 0) ? TRUE : FALSE;
	}

	INT32 PAnimationDemoDirectorComponent::GetStressActorCount() const
	{
		return StressActorHandles.Num();
	}

	void PAnimationDemoDirectorComponent::LogStressStats()
	{
		const FAnimationMemoryStats Memory = EAnimationManager::GetManagerSingleton()->GetAnimationMemoryStats();
		EProfileCounterStat AnimatedStat;
		EProfileCounterStat ActiveStat;
		EProfileCounterStat TotalStat;
		EProfileCounterStat RebuildStat;
		EProfileCounterStat CompactStat;
		EProfileCounterStat DenseStat;
		const auto ReadCounter = [](const CHAR* InName, EProfileCounterStat& OutStat) -> UINT32
		{
			return (EProfiler::GetManagerSingleton()->GetCounterStat(EName(InName), OutStat)
				? static_cast<UINT32>(OutStat.LastValue) : 0u);
		};
		const UINT32 AnimatedNum = ReadCounter(PROFILER_COUNTER_ANIMATED_CHARACTER_NUM, AnimatedStat);
		const UINT32 ActiveNum = ReadCounter(PROFILER_COUNTER_ANIM_PALETTE_ACTIVE, ActiveStat);
		const UINT32 TotalNum = ReadCounter(PROFILER_COUNTER_ANIM_PALETTE_TOTAL, TotalStat);
		const UINT32 RebuildNum = ReadCounter(PROFILER_COUNTER_ANIM_PALETTE_REBUILDS, RebuildStat);
		const UINT32 CompactNum = ReadCounter(PROFILER_COUNTER_ANIM_PALETTE_COMPACT_CHARACTERS, CompactStat);
		const UINT32 DenseNum = ReadCounter(PROFILER_COUNTER_ANIM_PALETTE_DENSE_CHARACTERS, DenseStat);
		EProfileScopeStat PoseStat;
		EProfileScopeStat BoneToRootStat;
		EProfileScopeStat CompactBoneStat;
		EProfileScopeStat DenseMaterializeStat;
		EProfileScopeStat SnapshotStat;
		const auto ReadScopeMs = [](const CHAR* InName, EProfileScopeStat& OutStat) -> FLOAT
		{
			return (EProfiler::GetManagerSingleton()->GetScopeStat(EName(InName), OutStat)
				? static_cast<FLOAT>(OutStat.AverageSeconds * 1000.0) : 0.0f);
		};
		const FLOAT PoseMs = ReadScopeMs(PROFILER_SCOPE_ANIM_POSE, PoseStat);
		const FLOAT BoneToRootMs = ReadScopeMs(PROFILER_SCOPE_ANIM_BONE_TO_ROOT, BoneToRootStat);
		const FLOAT CompactBoneMs = ReadScopeMs(PROFILER_SCOPE_ANIM_BONE_TO_ROOT_COMPACT, CompactBoneStat);
		const FLOAT DenseMaterializeMs = ReadScopeMs(PROFILER_SCOPE_ANIM_DENSE_MATERIALIZE, DenseMaterializeStat);
		const FLOAT SnapshotMs = ReadScopeMs(PROFILER_SCOPE_ANIM_SNAPSHOT, SnapshotStat);
		PE_LOG_LOG(EString("[AnimationDemo] stress stats: actors=") + ToString(GetStressActorCount())
			+ EString(" failures=") + ToString(GetStressSpawnFailures())
			+ EString(" animated=") + ToString(AnimatedNum)
			+ EString(" palette=") + ToString(ActiveNum) + EString("/") + ToString(TotalNum)
			+ EString(" rebuilds=") + ToString(RebuildNum)
			+ EString(" compact=") + ToString(CompactNum)
			+ EString(" dense=") + ToString(DenseNum)
			+ EString(" clip=") + GetStressClipName()
			+ EString(" assets=") + ToString(Memory.AssetCount)
			+ EString(" clips=") + ToString(Memory.ClipCount));
		PE_LOG_LOG(EString("[AnimationDemo] stress anim ms: pose=") + EString::FromFloat(PoseMs)
			+ EString(" boneToRoot=") + EString::FromFloat(BoneToRootMs)
			+ EString(" compactBone=") + EString::FromFloat(CompactBoneMs)
			+ EString(" denseMaterialize=") + EString::FromFloat(DenseMaterializeMs)
			+ EString(" snapshot=") + EString::FromFloat(SnapshotMs)
			+ EString(" samples=") + ToString(static_cast<UINT32>(BoneToRootStat.SampleCount))
			+ EString("/") + ToString(static_cast<UINT32>(CompactBoneStat.SampleCount))
			+ EString("/") + ToString(static_cast<UINT32>(DenseMaterializeStat.SampleCount)));

		const FLOAT AverageFrameMs = ((StressFrameSamples > 0)
			? ((StressFrameSeconds / static_cast<FLOAT>(StressFrameSamples)) * 1000.0f) : 0.0f);
		const FLOAT MaxFrameMs = StressFrameMaxSeconds * 1000.0f;
		const FLOAT AverageFps = ((AverageFrameMs > 1.0e-5f) ? (1000.0f / AverageFrameMs) : 0.0f);
		PE_LOG_LOG(EString("[AnimationDemo] stress frame: avgMs=") + EString::FromFloat(AverageFrameMs)
			+ EString(" maxMs=") + EString::FromFloat(MaxFrameMs)
			+ EString(" avgFps=") + EString::FromFloat(AverageFps)
			+ EString(" samples=") + ToString(StressFrameSamples));

		if ((bStressMotionMatching != FALSE) && (StressActorHandles.Num() > 0))
		{
			PActor* OwnerActor = GetOwnerActor();
			PWorld* World = (OwnerActor ? OwnerActor->GetWorld() : nullptr);
			INT32 GraphCount = 0;
			INT32 SearchSerialSum = 0;
			INT32 SeekCount = 0;
			FLOAT SearchMsSum = 0.0f;
			FLOAT SearchMsMax = 0.0f;
			TArray<EString> ClipNames;
			TArray<INT32> ClipActorCounts;
			if (World)
			{
				for (INT32 Index = 0; Index < StressActorHandles.Num(); Index++)
				{
					PActor* Actor = World->ResolveActor(StressActorHandles[Index]);
					PSkeletalMeshComponent* Mesh = (Actor ? Actor->FindComponent<PSkeletalMeshComponent>() : nullptr);
					EAnimInstance* Instance = (Mesh ? Mesh->GetAnimInstance() : nullptr);
					FMotionMatchingDebugSnapshot Snapshot;
					if ((!Instance) || (!(Instance->GetMotionMatchingDebugSnapshot(Snapshot))) || (!Snapshot.bNodePresent))
					{
						continue;
					}
					GraphCount++;
					SearchSerialSum += static_cast<INT32>(Snapshot.SearchSerial);
					SeekCount += Snapshot.SameClipSeekCount;
					SearchMsSum += Snapshot.SearchMilliseconds;
					SearchMsMax = EMath::Max(SearchMsMax, Snapshot.SearchMilliseconds);
					if (Snapshot.CurrentClipName.Length() > 0u)
					{
						INT32 ClipIndex = -1;
						for (INT32 NameIndex = 0; NameIndex < ClipNames.Num(); NameIndex++)
						{
							if (ClipNames[NameIndex] == Snapshot.CurrentClipName)
							{
								ClipIndex = NameIndex;
								break;
							}
						}
						if (ClipIndex < 0)
						{
							ClipNames.Add(Snapshot.CurrentClipName);
							ClipActorCounts.Add(0);
							ClipIndex = ClipNames.Num() - 1;
						}
						ClipActorCounts[ClipIndex] += 1;
					}
				}
			}
			const FLOAT AverageSearchMs = ((GraphCount > 0) ? (SearchMsSum / static_cast<FLOAT>(GraphCount)) : 0.0f);
			EString ClipSummary;
			for (INT32 ClipIndex = 0; (ClipIndex < ClipNames.Num()) && (ClipIndex < 5); ClipIndex++)
			{
				if (ClipSummary.Length() > 0u)
				{
					ClipSummary += EString(PE_TEXT(", "));
				}
				ClipSummary += ClipNames[ClipIndex] + EString(PE_TEXT(":")) + ToString(ClipActorCounts[ClipIndex]);
			}
			PE_LOG_LOG(EString("[AnimationDemo] mm stress stats: actors=") + ToString(GetStressActorCount())
				+ EString(" graphs=") + ToString(GraphCount)
				+ EString(" searches=") + ToString(SearchSerialSum)
				+ EString(" seeks=") + ToString(SeekCount)
				+ EString(" avgSearchMs=") + EString::FromFloat(AverageSearchMs)
				+ EString(" maxSearchMs=") + EString::FromFloat(SearchMsMax)
				+ EString(" clips=") + ((ClipSummary.Length() > 0u) ? ClipSummary : EString(PE_TEXT("(none)"))));
		}

		StressFrameSeconds = 0.0f;
		StressFrameMaxSeconds = 0.0f;
		StressFrameSamples = 0;
	}

	void PAnimationDemoDirectorComponent::PruneStressHandles()
	{
		PActor* OwnerActor = GetOwnerActor();
		PWorld* World = (OwnerActor ? OwnerActor->GetWorld() : nullptr);
		if (!World)
		{
			StressActorHandles.Empty();
			StressSpawnLocations.Empty();
			StressSpawnRotations.Empty();
			return;
		}
		for (INT32 Index = StressActorHandles.Num() - 1; Index >= 0; Index--)
		{
			if (!World->ResolveActor(StressActorHandles[Index]))
			{
				StressActorHandles.RemoveAt(Index);
				if (Index < StressSpawnLocations.Num())
				{
					StressSpawnLocations.RemoveAt(Index);
				}
				if (Index < StressSpawnRotations.Num())
				{
					StressSpawnRotations.RemoveAt(Index);
				}
			}
		}
	}

	void PAnimationDemoDirectorComponent::LogSelection() const
	{
		if (const PAnimationDemoComponent* Component = GetSelectedComponent())
		{
			PE_LOG_LOG(EString(PE_TEXT("AnimationDemo: selected '")) + Component->GetLabel()
				+ EString(PE_TEXT("' (")) + Component->GetModeName() + EString(PE_TEXT(").")));
		}
	}

	void PAnimationDemoDirectorComponent::HandleKey(INT32 InType, BYTE InKeyCode)
	{
		if (static_cast<IKeyboard::Event::EType>(InType) != IKeyboard::Event::EType::Press)
		{
			return;
		}
		if (InKeyCode == static_cast<BYTE>(0x78))
		{
			if (IsStressModeActive())
			{
				DisableStressMode();
			}
			else
			{
				EnableStressMode(StressSettings);
			}
			return;
		}
		if (DemoComponents.Num() <= 0)
		{
			Refresh();
		}
		if (DemoComponents.Num() <= 0)
		{
			return;
		}

		for (BYTE Digit = 0u; Digit < 9u; Digit++)
		{
			if (InKeyCode == static_cast<BYTE>('1' + Digit))
			{
				SelectIndex(Digit);
				return;
			}
		}
		if (InKeyCode == static_cast<BYTE>('0'))
		{
			SelectIndex(9);
			return;
		}
		if (InKeyCode == static_cast<BYTE>(0x09))
		{
			SelectIndex((SelectedIndex + 1) % DemoComponents.Num());
			return;
		}

		PAnimationDemoComponent* Component = GetSelectedComponent();
		if (!Component)
		{
			return;
		}
		if (InKeyCode == static_cast<BYTE>(0x20))
		{
			Component->TriggerAction();
		}
		else if (InKeyCode == static_cast<BYTE>(0x26))
		{
			Component->SetPrimary(Component->GetPrimary() + 0.1f);
		}
		else if (InKeyCode == static_cast<BYTE>(0x28))
		{
			Component->SetPrimary(Component->GetPrimary() - 0.1f);
		}
		else if (InKeyCode == static_cast<BYTE>(0x27))
		{
			Component->SetSecondary(Component->GetSecondary() + 0.1f);
		}
		else if (InKeyCode == static_cast<BYTE>(0x25))
		{
			Component->SetSecondary(Component->GetSecondary() - 0.1f);
		}
		else if (InKeyCode == static_cast<BYTE>(0x21))
		{
			Component->SetAdditiveWeight(Component->GetAdditiveWeight() + 0.1f);
		}
		else if (InKeyCode == static_cast<BYTE>(0x22))
		{
			Component->SetAdditiveWeight(Component->GetAdditiveWeight() - 0.1f);
		}
		else if (InKeyCode == static_cast<BYTE>(0x50))
		{
			Component->SetPaused((Component->IsPaused() != FALSE) ? FALSE : TRUE);
		}
		else if (InKeyCode == static_cast<BYTE>(0x52))
		{
			Component->ResetDemo();
		}
	}
}
