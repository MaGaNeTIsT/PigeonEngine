#include <Animation/Graph/AnimationGraphStateMachine.h>
#include <Animation/Core/AnimationRootMotion.h>
#include <Animation/Graph/AnimationGraphCompileService.h>
#include <Animation/Core/AnimationPoseMath.h>

#include <AnimationAsset/AnimationAsset.h>
#include <AnimGraphAsset/AnimGraphAsset.h>
#include <Asset/AssetSourceRegistry.h>
#include <Config/EngineConfig.h>
#include <Development/EditorLogManager.h>
#include <IO/FileHelper.h>
#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{

	namespace
	{
		FLOAT GetCrossFadeWeight(FLOAT InDuration, FLOAT InRemaining)
		{
			return ((InDuration > 0.0f)
				? EMath::Clamp(1.0f - (InRemaining / InDuration), 0.0f, 1.0f)
				: 1.0f);
		}
	}

	void FAnimNode_StateMachine::SetPlayback(IAnimStateMachinePlayback* InPlayback)
	{
		Playback = InPlayback;
	}

	void FAnimNode_StateMachine::SetContext(const ESkeleton* InSkeleton, const ESkeletonBinding* InBinding
		, const ESkeletonAnimation* InAnimation, const FBoneContainer* InBoneContainer)
	{
		Skeleton = InSkeleton;
		Binding = InBinding;
		Animation = InAnimation;
		BoneContainer = InBoneContainer;

		// A rebind invalidates every cached clip and graph runtime even when the pointers are
		// unchanged (Unbind/Bind on the same objects reloads the mapping).
		ClearStateRuntimes();
		CrossFadeDuration = 0.0f;
		CrossFadeRemaining = 0.0f;
		CrossFadeWeight = 1.0f;
		PreviousStateIndex = -1;
		bPreviousPoseValid = FALSE;
		bCurrentPoseValid = FALSE;
		bRestartPending = ((CurrentStateIndex >= 0) ? TRUE : FALSE);
		RebuildInertializationExcludedBones();
		ResetInertialization();
		ResetRootMotionAlignment();
	}

	void FAnimNode_StateMachine::SetGraphOverride(const EString& InName, const EAnimGraph* InGraph)
	{
		if ((InName.Length() <= 0u) || (!InGraph))
		{
			return;
		}
		GraphOverrides.Add(InName, InGraph);
	}

	void FAnimNode_StateMachine::SetOwnerGraph(const EAnimGraph* InGraph)
	{
		OwnerGraph = InGraph;
	}

	void FAnimNode_StateMachine::SetExternalContext(const FAnimGraphExternalContext* InContext)
	{
		ExternalContext = InContext;
	}

	BOOL32 FAnimNode_StateMachine::UsesSlotNode() const
	{
		for (INT32 StateIndex = 0; StateIndex < StateRuntimes.Num(); StateIndex++)
		{
			if ((StateRuntimes[StateIndex]) && (StateRuntimes[StateIndex]->GraphRuntime)
				&& (StateRuntimes[StateIndex]->GraphRuntime->UsesSlotNode()))
			{
				return TRUE;
			}
		}
		return FALSE;
	}

	BOOL32 FAnimNode_StateMachine::UsesIKNode() const
	{
		for (INT32 StateIndex = 0; StateIndex < StateRuntimes.Num(); StateIndex++)
		{
			if ((StateRuntimes[StateIndex]) && (StateRuntimes[StateIndex]->GraphRuntime)
				&& (StateRuntimes[StateIndex]->GraphRuntime->UsesIKNode()))
			{
				return TRUE;
			}
		}
		return FALSE;
	}

	BOOL32 FAnimNode_StateMachine::SetMachine(const EAnimStateMachine* InMachine, FAnimParameterBlock& InOutParameters
		, BOOL32 bInInitializeParameters, const TMap<EString, EString>* InParameterNameMap)
	{
		Clear();
		if ((!InMachine) || (!InMachine->IsValid()))
		{
			return FALSE;
		}

		ParameterNameMap.Empty();
		if (InParameterNameMap)
		{
			ParameterNameMap = *InParameterNameMap;
		}
		bUsesPerStateSources = bForcePerStateSources;
		StateGraphAssets.SetNum(InMachine->States.Num());
		StateGraphAssetLeases.SetNum(InMachine->States.Num());
		for (INT32 StateIndex = 0; StateIndex < StateGraphAssets.Num(); StateIndex++)
		{
			StateGraphAssets[StateIndex] = nullptr;
			StateGraphAssetLeases[StateIndex].reset();
		}
		for (INT32 StateIndex = 0; StateIndex < InMachine->States.Num(); StateIndex++)
		{
			if (InMachine->States[StateIndex].AnimationAssetName.Length() > 0u)
			{
				// A per-state clip asset also needs the pose-owning path so two states can
				// hold clips from different assets and crossfade.
				bUsesPerStateSources = TRUE;
			}
			const EString& GraphName = InMachine->States[StateIndex].AnimGraphName;
			if (GraphName.Length() <= 0u)
			{
				continue;
			}
			bUsesPerStateSources = TRUE;
			EString Error;
			StateGraphAssets[StateIndex] = ResolveGraphAsset(GraphName, Error);
			if (StateGraphAssets[StateIndex])
			{
				TUniquePtr<TAssetLease<EAnimGraphAsset, EAnimGraphManager>> Lease;
				if (EAnimGraphManager::GetManagerSingleton()->AcquireAnimGraphLeaseByResource(
					StateGraphAssets[StateIndex], Lease))
				{
					StateGraphAssetLeases[StateIndex] = static_cast<TUniquePtr<TAssetLease<EAnimGraphAsset, EAnimGraphManager>>&&>(Lease);
				}
				EAnimGraphCompileService::Get().Request(StateGraphAssets[StateIndex]);
			}
			if ((!StateGraphAssets[StateIndex]) && (Error.Length() > 0u))
			{
				PE_LOG_WARN(EString("State machine '") + InMachine->Name + EString("': state '")
					+ InMachine->States[StateIndex].Name + EString("' graph '") + GraphName
					+ EString("' could not be loaded: ") + Error);
			}
		}

		TArray<FAnimParameterInit> GraphParameters;
		CollectGraphParameters(InMachine, GraphParameters);

		Instance = EMemory::MakeUnique<EAnimStateMachineInstance>();
		if ((!Instance) || (!Instance->SetMachine(InMachine, InOutParameters, &GraphParameters
			, bInInitializeParameters, InParameterNameMap)))
		{
			Clear();
			return FALSE;
		}

		StateRuntimes.SetNum(InMachine->States.Num());
		for (INT32 StateIndex = 0; StateIndex < StateRuntimes.Num(); StateIndex++)
		{
			StateRuntimes[StateIndex] = EMemory::MakeUnique<FStateRuntime>();
		}
		// Precompile every graph state while the machine is binding. Level load / asset bind
		// pays the cost once instead of the first transition into each state.
		if ((Skeleton) && (Binding) && (Binding->IsValid()))
		{
			for (INT32 StateIndex = 0; StateIndex < InMachine->States.Num(); StateIndex++)
			{
				if ((StateIndex < StateGraphAssets.Num()) && (StateGraphAssets[StateIndex]) && (StateRuntimes[StateIndex]))
				{
					EnsureGraphRuntime(StateIndex, *StateRuntimes[StateIndex]);
				}
			}
		}
		bInertializationEnabled = InMachine->bInertializationEnabled;
		if (bInertializationEnabled != FALSE)
		{
			PE_LOG_LOG(EString("State machine '") + InMachine->Name
				+ EString("' uses inertialization for pose transitions."));
		}
		RebuildInertializationExcludedBones();
		ResetInertialization();
		return TRUE;
	}

	void FAnimNode_StateMachine::Clear()
	{
		Instance.reset();
		bUsesPerStateSources = FALSE;
		ClearStateRuntimes();
		StateGraphAssetLeases.Empty();
		StateGraphAssets.Empty();
		StateRuntimes.Empty();
		ParameterNameMap.Empty();
		CurrentStateIndex = -1;
		PreviousStateIndex = -1;
		CrossFadeDuration = 0.0f;
		CrossFadeRemaining = 0.0f;
		CrossFadeWeight = 1.0f;
		bPaused = FALSE;
		bStopped = FALSE;
		bRestartPending = FALSE;
		CurrentPose.Reset(0);
		PreviousPose.Reset(0);
		bCurrentPoseValid = FALSE;
		bPreviousPoseValid = FALSE;
		bInertializationEnabled = FALSE;
		ResetInertialization();
		ResetRootMotionAlignment();
	}

	BOOL32 FAnimNode_StateMachine::Update(FLOAT InDeltaSeconds)
	{
		if (!Instance)
		{
			return FALSE;
		}
		const BOOL32 bActive = ((bPaused == FALSE) && (bStopped == FALSE)) ? TRUE : FALSE;
		if ((!bUsesPerStateSources) && (Playback))
		{
			if (bActive == FALSE)
			{
				return FALSE;
			}
			return Instance->Update(*Playback, InDeltaSeconds);
		}

		UpdateSequence++;
		LastAdvanceDeltaSeconds = (bActive != FALSE) ? InDeltaSeconds : 0.0f;
		const BOOL32 bRestarted = ((bActive != FALSE) && (bRestartPending != FALSE)) ? RestartCurrentState() : FALSE;
		bRestartPending = FALSE;
		InertializationSourceScratch = FAnimPose();
		InertializationVelocityScratch.Empty();
		InertializationAngularVelocityScratch.Empty();
		if ((bInertializationEnabled != FALSE) && (bCurrentPoseValid != FALSE))
		{
			InertializationSourceScratch.CopyFrom(CurrentPose);
			InertializationVelocityScratch = CurrentPoseVelocity;
			InertializationAngularVelocityScratch = CurrentPoseAngularVelocity;
		}
		const BOOL32 bTransitioned = ((bActive != FALSE)
			? Instance->Update(*this, InDeltaSeconds) : FALSE);
		bTransitionedThisAdvance = bTransitioned;
		bRestartedThisAdvance = bRestarted;

		if (bActive != FALSE)
		{
			AdvanceStateSource(CurrentStateIndex, InDeltaSeconds);
			if ((PreviousStateIndex >= 0) && (PreviousStateIndex != CurrentStateIndex)
				&& (CrossFadeRemaining > 0.0f))
			{
				AdvanceStateSource(PreviousStateIndex, InDeltaSeconds);
			}
			if (CrossFadeRemaining > 0.0f)
			{
				CrossFadeRemaining = EMath::Max(CrossFadeRemaining - InDeltaSeconds, 0.0f);
				CrossFadeWeight = GetCrossFadeWeight(CrossFadeDuration, CrossFadeRemaining);
				if (CrossFadeRemaining <= 0.0f)
				{
					PreviousStateIndex = -1;
					CrossFadeWeight = 1.0f;
				}
			}
		}

		if (bStopped)
		{
			bCurrentPoseValid = FALSE;
			bPreviousPoseValid = FALSE;
			ResetInertialization();
		}
		return ((bTransitioned) || (bRestarted)) ? TRUE : FALSE;
	}

	BOOL32 FAnimNode_StateMachine::RestartCurrentState()
	{
		if (!Instance)
		{
			return FALSE;
		}
		const EAnimStateMachine* Machine = Instance->GetMachine();
		if (!Machine)
		{
			return FALSE;
		}
		const INT32 StateIndex = Instance->GetCurrentStateIndex();
		if ((StateIndex < 0) || (StateIndex >= Machine->States.Num()) || (StateIndex >= StateRuntimes.Num()))
		{
			return FALSE;
		}

		const EAnimStateMachineState& State = Machine->States[StateIndex];
		BOOL32 bRestarted = FALSE;
		if (bUsesPerStateSources)
		{
			FStateRuntime* Runtime = GetRuntime(StateIndex);
			bRestarted = ((Runtime) ? StartStateSource(StateIndex, State, *Runtime) : FALSE);
		}
		else if (Playback)
		{
			bRestarted = Playback->PlayState(State, 0.0f);
		}
		if (!bRestarted)
		{
			PE_LOG_WARN(EString("State machine '") + Machine->Name + EString("' could not restart state '")
				+ State.Name + EString("'."));
			return FALSE;
		}

		PreviousStateIndex = -1;
		CrossFadeDuration = 0.0f;
		CrossFadeRemaining = 0.0f;
		CrossFadeWeight = 1.0f;
		bPreviousPoseValid = FALSE;
		bRestartPending = FALSE;
		ResetRootMotionAlignment();
		return TRUE;
	}

	FLOAT FAnimNode_StateMachine::GetStateClipDurationSeconds() const
	{
		if ((!bUsesPerStateSources) && (Playback))
		{
			return Playback->GetStateClipDurationSeconds();
		}
		const FStateRuntime* Runtime = GetRuntime(CurrentStateIndex);
		if ((!Runtime) || (!Runtime->Clip))
		{
			return 0.0f;
		}
		const FLOAT Duration = Runtime->Player.GetClipDurationSeconds();
		const FLOAT Rate = EMath::Abs(Runtime->Player.GetPlayRate());
		return ((Duration > 0.0f) ? (Duration / ((Rate > 1.0e-4f) ? Rate : 1.0f)) : 0.0f);
	}

	void FAnimNode_StateMachine::SetBoneContainer(const FBoneContainer* InBoneContainer)
	{
		BoneContainer = InBoneContainer;
		RebuildInertializationExcludedBones();
		ResetInertialization();
		for (INT32 StateIndex = 0; StateIndex < StateRuntimes.Num(); StateIndex++)
		{
			if ((StateRuntimes[StateIndex]) && (StateRuntimes[StateIndex]->GraphRuntime))
			{
				StateRuntimes[StateIndex]->GraphRuntime->SetBoneContainer(InBoneContainer);
			}
		}
	}

	void FAnimNode_StateMachine::SetForcePerStateSources(BOOL32 bInForce)
	{
		bForcePerStateSources = ((bInForce != FALSE) ? TRUE : FALSE);
	}

	void FAnimNode_StateMachine::SetBoneLODDepth(INT32 InDepth)
	{
		for (INT32 StateIndex = 0; StateIndex < StateRuntimes.Num(); StateIndex++)
		{
			FStateRuntime* Runtime = GetRuntime(StateIndex);
			if (Runtime)
			{
				if (Runtime->OwnedBinding)
				{
					Runtime->OwnedBinding->SetBoneLODDepth(InDepth);
				}
				if (Runtime->GraphRuntime)
				{
					Runtime->GraphRuntime->SetBoneLODDepth(InDepth);
				}
			}
		}
	}

	EAnimStateMachineInstance* FAnimNode_StateMachine::GetInstance() const
	{
		return Instance.get();
	}

	BOOL32 FAnimNode_StateMachine::HasMachine() const
	{
		return ((Instance && Instance->GetMachine()) ? TRUE : FALSE);
	}

	BOOL32 FAnimNode_StateMachine::UsesPerStateSources() const
	{
		return bUsesPerStateSources;
	}

	void FAnimNode_StateMachine::Pause()
	{
		bPaused = TRUE;
		for (INT32 StateIndex = 0; StateIndex < StateRuntimes.Num(); StateIndex++)
		{
			FStateRuntime* Runtime = GetRuntime(StateIndex);
			if (!Runtime)
			{
				continue;
			}
			Runtime->Player.Pause();
			if (Runtime->GraphRuntime)
			{
				Runtime->GraphRuntime->Pause();
			}
		}
	}

	void FAnimNode_StateMachine::Resume()
	{
		bPaused = FALSE;
		if (bStopped)
		{
			bStopped = FALSE;
			if (CurrentStateIndex >= 0)
			{
				const EAnimStateMachine* Machine = (Instance ? Instance->GetMachine() : nullptr);
				FStateRuntime* Runtime = GetRuntime(CurrentStateIndex);
				if ((Machine) && (CurrentStateIndex < Machine->States.Num()) && (Runtime))
				{
					StartStateSource(CurrentStateIndex, Machine->States[CurrentStateIndex], *Runtime);
				}
			}
			return;
		}
		for (INT32 StateIndex = 0; StateIndex < StateRuntimes.Num(); StateIndex++)
		{
			FStateRuntime* Runtime = GetRuntime(StateIndex);
			if (!Runtime)
			{
				continue;
			}
			if (Runtime->Player.GetClip())
			{
				Runtime->Player.Play();
			}
			if (Runtime->GraphRuntime)
			{
				Runtime->GraphRuntime->Resume();
			}
		}
	}

	void FAnimNode_StateMachine::Stop()
	{
		bStopped = TRUE;
		PreviousStateIndex = -1;
		CrossFadeDuration = 0.0f;
		CrossFadeRemaining = 0.0f;
		CrossFadeWeight = 1.0f;
		bPreviousPoseValid = FALSE;
		ResetInertialization();
		ResetRootMotionAlignment();
		for (INT32 StateIndex = 0; StateIndex < StateRuntimes.Num(); StateIndex++)
		{
			FStateRuntime* Runtime = GetRuntime(StateIndex);
			if (!Runtime)
			{
				continue;
			}
			Runtime->Player.Pause();
			Runtime->Player.SetPositionSeconds(0.0f);
			if (Runtime->GraphRuntime)
			{
				Runtime->GraphRuntime->Stop();
			}
		}
	}

	void FAnimNode_StateMachine::SetPlayRate(FLOAT InPlayRate)
	{
		for (INT32 StateIndex = 0; StateIndex < StateRuntimes.Num(); StateIndex++)
		{
			FStateRuntime* Runtime = GetRuntime(StateIndex);
			if (!Runtime)
			{
				continue;
			}
			Runtime->Player.SetPlayRate(InPlayRate);
			if (Runtime->GraphRuntime)
			{
				Runtime->GraphRuntime->SetPlayRate(InPlayRate);
			}
		}
	}

	void FAnimNode_StateMachine::SetPositionSeconds(FLOAT InPositionSeconds)
	{
		PreviousStateIndex = -1;
		CrossFadeDuration = 0.0f;
		CrossFadeRemaining = 0.0f;
		CrossFadeWeight = 1.0f;
		bPreviousPoseValid = FALSE;
		ResetInertialization();
		ResetRootMotionAlignment();
		for (INT32 StateIndex = 0; StateIndex < StateRuntimes.Num(); StateIndex++)
		{
			FStateRuntime* Runtime = GetRuntime(StateIndex);
			if (!Runtime)
			{
				continue;
			}
			if (Runtime->Player.GetClip())
			{
				Runtime->Player.SetPositionSeconds(InPositionSeconds);
			}
			if (Runtime->GraphRuntime)
			{
				Runtime->GraphRuntime->SetPositionSeconds(InPositionSeconds);
			}
		}
	}

	void FAnimNode_StateMachine::SetLoopMode(EAnimationLoopMode InLoopMode)
	{
		for (INT32 StateIndex = 0; StateIndex < StateRuntimes.Num(); StateIndex++)
		{
			FStateRuntime* Runtime = GetRuntime(StateIndex);
			if ((Runtime) && (Runtime->Player.GetClip()))
			{
				Runtime->Player.SetLoopMode(InLoopMode);
			}
		}
	}

	FLOAT FAnimNode_StateMachine::GetPositionSeconds() const
	{
		const FStateRuntime* Runtime = GetRuntime(CurrentStateIndex);
		return ((Runtime) ? Runtime->Player.GetPositionSeconds() : 0.0f);
	}

	BOOL32 FAnimNode_StateMachine::IsPlaying() const
	{
		const FStateRuntime* Runtime = GetRuntime(CurrentStateIndex);
		if (!Runtime)
		{
			return FALSE;
		}
		if ((Runtime->GraphRuntime) && (Runtime->GraphRuntime->IsPlaying()))
		{
			return TRUE;
		}
		return Runtime->Player.IsPlaying();
	}

	const ESkeletonAnimationClip* FAnimNode_StateMachine::GetCurrentClip() const
	{
		const FStateRuntime* Runtime = GetRuntime(CurrentStateIndex);
		return ((Runtime) ? Runtime->Clip : nullptr);
	}

	INT32 FAnimNode_StateMachine::GetCurrentClipIndex() const
	{
		const FStateRuntime* Runtime = GetRuntime(CurrentStateIndex);
		return ((Runtime) ? Runtime->ClipIndex : -1);
	}

	void FAnimNode_StateMachine::GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const
	{
		const INT32 StateIndices[2] = { CurrentStateIndex, PreviousStateIndex };
		for (INT32 SideIndex = 0; SideIndex < 2; SideIndex++)
		{
			const INT32 StateIndex = StateIndices[SideIndex];
			if ((StateIndex < 0) || ((SideIndex == 1) && (CrossFadeRemaining <= 0.0f)))
			{
				continue;
			}
			const FStateRuntime* Runtime = GetRuntime(StateIndex);
			if (!Runtime)
			{
				continue;
			}
			if (Runtime->GraphRuntime)
			{
				Runtime->GraphRuntime->GetNotifyPlayers(OutPlayers);
			}
			else if ((Runtime->Player.GetClip()) && (Runtime->Player.IsPlaying()))
			{
				OutPlayers.Add(&Runtime->Player);
			}
		}
	}

	void FAnimNode_StateMachine::GetNotifyPlayerRefs(TArray<FAnimNotifyPlayerRef>& OutPlayers
		, FLOAT InBaseWeight) const
	{
		const INT32 StateIndices[2] = { CurrentStateIndex, PreviousStateIndex };
		for (INT32 SideIndex = 0; SideIndex < 2; SideIndex++)
		{
			const INT32 StateIndex = StateIndices[SideIndex];
			if ((StateIndex < 0) || ((SideIndex == 1) && (CrossFadeRemaining <= 0.0f)))
			{
				continue;
			}
			// Split the layer weight between the two live states; the current side is not
			// full-weight while fading in, otherwise notify weights sum above one.
			const FLOAT FadeWeight = ((CrossFadeRemaining > 0.0f)
				? EMath::Clamp(CrossFadeWeight, 0.0f, 1.0f) : 1.0f);
			const FLOAT SideWeight = ((SideIndex == 0)
				? (InBaseWeight * FadeWeight) : (InBaseWeight * (1.0f - FadeWeight)));
			const FStateRuntime* Runtime = GetRuntime(StateIndex);
			if ((!Runtime) || (SideWeight <= 1.0e-4f))
			{
				continue;
			}
			if (Runtime->GraphRuntime)
			{
				Runtime->GraphRuntime->GetNotifyPlayerRefs(OutPlayers, SideWeight);
			}
			else if ((Runtime->Player.GetClip()) && (Runtime->Player.IsPlaying()))
			{
				FAnimNotifyPlayerRef Ref;
				Ref.Player = &Runtime->Player;
				Ref.Weight = SideWeight;
				OutPlayers.Add(Ref);
			}
		}
	}

	void FAnimNode_StateMachine::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		bLastRootMotionEnabled = ((InContext.bRootMotionEnabled != FALSE) ? TRUE : FALSE);
		if (!bUsesPerStateSources)
		{
			// Controller mode; the pose comes from the sequence/blend nodes the machine drives.
			return;
		}
		if (bStopped)
		{
			if (InContext.Skeleton)
			{
				if (InContext.BoneContainer)
				{
					OutPose.ResetToDefault(*InContext.Skeleton, *InContext.BoneContainer);
				}
				else
				{
					OutPose.ResetToDefault(*InContext.Skeleton);
				}
			}
			else
			{
				OutPose.Reset(0);
			}
			return;
		}

		SampleStateSource(CurrentStateIndex, CurrentPose, InContext.bRootMotionEnabled);
		bCurrentPoseValid = ((CurrentPose.bValid) ? TRUE : FALSE);
		const BOOL32 bFirstEvaluate = (LastEvaluatedUpdateSequence != UpdateSequence) ? TRUE : FALSE;
		if (bFirstEvaluate != FALSE)
		{
			LastEvaluatedUpdateSequence = UpdateSequence;
			if ((bInertializationEnabled != FALSE) && (bCurrentPoseValid != FALSE)
				&& ((bTransitionedThisAdvance != FALSE) || (bRestartedThisAdvance != FALSE))
				&& (InertializationSourceScratch.bValid != FALSE) && (CrossFadeDuration > 1.0e-5f))
			{
				const TArray<INT32>* ExcludedBones = &InertializationExcludedBones;
				TArray<INT32> FilteredExclusions;
				if ((bHasTransitionAlignment != FALSE) && (Skeleton))
				{
					FilteredExclusions = InertializationExcludedBones;
					EAnimRootMotion::RemoveSkeletonRootBoneIndices(*Skeleton, BoneContainer
						, FilteredExclusions);
					ExcludedBones = ((FilteredExclusions.Num() > 0) ? &FilteredExclusions : nullptr);
				}
				Inertialization.Begin(InertializationSourceScratch, CurrentPose, InertializationVelocityScratch
					, CrossFadeDuration, ExcludedBones
					, &InertializationAngularVelocityScratch);
				if (Inertialization.IsActive() != FALSE)
				{
					// The snapshot now owns the outgoing pose; stop the live previous state and its
					// notify weight so only the targeted state continues.
					PreviousStateIndex = -1;
					CrossFadeRemaining = 0.0f;
					CrossFadeWeight = 1.0f;
					bPreviousPoseValid = FALSE;
					bHasLastCurrentPose = FALSE;
				}
			}
			bTransitionedThisAdvance = FALSE;
			bRestartedThisAdvance = FALSE;
		}
		if (Inertialization.IsActive() != FALSE)
		{
			Inertialization.Apply(CurrentPose, InertializedPoseScratch);
			CurrentPose.CopyFrom(InertializedPoseScratch);
		}
		if ((PreviousStateIndex >= 0) && (CrossFadeRemaining > 0.0f))
		{
			SampleStateSource(PreviousStateIndex, PreviousPose, InContext.bRootMotionEnabled);
			bPreviousPoseValid = ((PreviousPose.bValid) ? TRUE : FALSE);
			if ((bPreviousPoseValid != FALSE) && (bHasTransitionAlignment != FALSE)
				&& (InContext.bRootMotionEnabled != FALSE) && (Skeleton))
			{
				EAnimRootMotion::ApplyPoseComponentTransform(*Skeleton, BoneContainer
					, PreviousPose, TransitionPreviousPoseRebaseTransform);
			}
		}
		else
		{
			bPreviousPoseValid = FALSE;
		}
		if ((bFirstEvaluate != FALSE) && (bInertializationEnabled != FALSE))
		{
			if ((bHasLastCurrentPose != FALSE) && (LastAdvanceDeltaSeconds > 1.0e-5f)
				&& (LastCurrentPose.Num() == CurrentPose.LocalTransforms.Num()))
			{
				EAnimPoseMath::ComputePoseVelocity(LastCurrentPose, CurrentPose.LocalTransforms
					, LastAdvanceDeltaSeconds, CurrentPoseVelocity, CurrentPoseAngularVelocity);
			}
			else
			{
				CurrentPoseVelocity.SetNum(0);
				CurrentPoseAngularVelocity.SetNum(0);
			}
			LastCurrentPose.SetNum(CurrentPose.LocalTransforms.Num());
			for (INT32 BoneIndex = 0; BoneIndex < CurrentPose.LocalTransforms.Num(); BoneIndex++)
			{
				LastCurrentPose[BoneIndex] = CurrentPose.LocalTransforms[BoneIndex];
			}
			bHasLastCurrentPose = TRUE;
			if ((bPaused == FALSE) && (bStopped == FALSE))
			{
				Inertialization.Advance(LastAdvanceDeltaSeconds);
			}
		}
		if (!bCurrentPoseValid)
		{
			if (InContext.Skeleton)
			{
				if (InContext.BoneContainer)
				{
					OutPose.ResetToDefault(*InContext.Skeleton, *InContext.BoneContainer);
				}
				else
				{
					OutPose.ResetToDefault(*InContext.Skeleton);
				}
			}
			else
			{
				OutPose.Reset(0);
			}
			return;
		}

		if ((CrossFadeRemaining > 0.0f) && (bPreviousPoseValid) && (CrossFadeWeight < 1.0f))
		{
			BlendPose(PreviousPose, CurrentPose, CrossFadeWeight, OutPose);
		}
		else
		{
			OutPose.CopyFrom(CurrentPose);
		}
		if ((InContext.bRootMotionEnabled != FALSE) && (bHasTransitionAlignment != FALSE)
			&& (TransitionAlignmentUpdateSequence == UpdateSequence))
		{
			OutPose.RootMotion = EAnimRootMotion::ComposeDeltas(
				TransitionAlignmentDelta, OutPose.RootMotion);
		}
	}

	BOOL32 FAnimNode_StateMachine::IsPlaybackReady() const
	{
		if (bUsesPerStateSources)
		{
			return (((Skeleton != nullptr) && (Binding != nullptr) && (Binding->IsValid())) ? TRUE : FALSE);
		}
		return ((Playback != nullptr) ? Playback->IsPlaybackReady() : FALSE);
	}

	BOOL32 FAnimNode_StateMachine::PlayState(const EAnimStateMachineState& InState, FLOAT InBlendSeconds)
	{
		if ((!bUsesPerStateSources) && (Playback))
		{
			return Playback->PlayState(InState, InBlendSeconds);
		}
		if (!Instance)
		{
			return FALSE;
		}

		INT32 NewStateIndex = -1;
		const EAnimStateMachine* Machine = Instance->GetMachine();
		if (!Machine)
		{
			return FALSE;
		}
		for (INT32 StateIndex = 0; StateIndex < Machine->States.Num(); StateIndex++)
		{
			if (&Machine->States[StateIndex] == &InState)
			{
				NewStateIndex = StateIndex;
				break;
			}
		}
		if (NewStateIndex < 0)
		{
			return FALSE;
		}
		FStateRuntime* NewRuntime = GetRuntime(NewStateIndex);
		if ((!NewRuntime) || (!StartStateSource(NewStateIndex, InState, *NewRuntime)))
		{
			return FALSE;
		}

		const INT32 OutgoingStateIndex = CurrentStateIndex;
		ResetRootMotionAlignment();
		if ((bLastRootMotionEnabled != FALSE) && (Skeleton) && (OutgoingStateIndex >= 0)
			&& (OutgoingStateIndex != NewStateIndex))
		{
			const FStateRuntime* OutgoingRuntime = GetRuntime(OutgoingStateIndex);
			const ESkeletonAnimationClip* OutgoingClip = ((OutgoingRuntime)
				? ((OutgoingRuntime->Clip) ? OutgoingRuntime->Clip
					: ((OutgoingRuntime->GraphRuntime)
						? OutgoingRuntime->GraphRuntime->GetRootMotionClip() : nullptr))
				: nullptr);
			const ESkeletonAnimationClip* IncomingClip = ((NewRuntime->Clip)
				? NewRuntime->Clip
				: ((NewRuntime->GraphRuntime)
					? NewRuntime->GraphRuntime->GetRootMotionClip() : nullptr));
			if ((OutgoingClip) && (IncomingClip))
			{
				FAnimPose OutgoingPose;
				FAnimPose IncomingPose;
				SampleStateSource(OutgoingStateIndex, OutgoingPose, TRUE);
				SampleStateSource(NewStateIndex, IncomingPose, TRUE);
				FAnimRootMotionDelta AlignmentDelta;
				Matrix4x4 RebaseTransform = Matrix4x4::Identity();
				if (EAnimRootMotion::ComputeClipSwitchRootAlignmentForClips(*Skeleton
					, BoneContainer, OutgoingClip, IncomingClip, OutgoingPose, IncomingPose
					, AlignmentDelta, RebaseTransform, TRUE))
				{
					TransitionAlignmentDelta = AlignmentDelta;
					TransitionPreviousPoseRebaseTransform = RebaseTransform;
					TransitionAlignmentUpdateSequence = UpdateSequence;
					bHasTransitionAlignment = TRUE;
					if ((InertializationSourceScratch.bValid != FALSE)
						&& (InertializationSourceScratch.LocalTransforms.Num() > 0))
					{
						EAnimRootMotion::ApplyPoseComponentTransform(*Skeleton, BoneContainer
							, InertializationSourceScratch, RebaseTransform);
					}
				}
			}
		}
		CurrentStateIndex = NewStateIndex;
		PreviousStateIndex = -1;
		CrossFadeDuration = 0.0f;
		CrossFadeRemaining = 0.0f;
		CrossFadeWeight = 1.0f;
		bPreviousPoseValid = FALSE;
		// A self re-entry restarts the same source; blending it with itself would only
		// double-advance the state runtime. Two clip states that share one clip switch
		// immediately, which is what the base ClipPlayer path did before per-state players.
		const FStateRuntime* OutgoingRuntime = GetRuntime(OutgoingStateIndex);
		const BOOL32 bSameClip = (((OutgoingRuntime) && (!OutgoingRuntime->GraphRuntime)
			&& (!NewRuntime->GraphRuntime) && (OutgoingRuntime->Clip != nullptr)
			&& (OutgoingRuntime->Clip == NewRuntime->Clip)) ? TRUE : FALSE);
		if ((OutgoingStateIndex >= 0) && (OutgoingStateIndex != NewStateIndex)
			&& (InBlendSeconds > 0.0f) && (!bSameClip))
		{
			PreviousStateIndex = OutgoingStateIndex;
			CrossFadeDuration = InBlendSeconds;
			CrossFadeRemaining = InBlendSeconds;
			// The first evaluated frame must show the outgoing pose, not jump to the target.
			CrossFadeWeight = 0.0f;
		}
		bStopped = FALSE;
		return TRUE;
	}

	FAnimNode_StateMachine::FStateRuntime* FAnimNode_StateMachine::GetRuntime(INT32 InStateIndex) const
	{
		if ((InStateIndex < 0) || (InStateIndex >= StateRuntimes.Num()))
		{
			return nullptr;
		}
		return StateRuntimes[InStateIndex].get();
	}

	const EAnimGraph* FAnimNode_StateMachine::ResolveGraphAsset(const EString& InGraphName, EString& OutError)
	{
		OutError = EString();
		if (InGraphName.Length() <= 0u)
		{
			return nullptr;
		}
		if (const EAnimGraph* const* Override = GraphOverrides.FindValueAsPtr(InGraphName))
		{
			return *Override;
		}
		if (OwnerGraph)
		{
			if (const EAnimGraph* LocalGraph = OwnerGraph->FindSubGraph(InGraphName))
			{
				return LocalGraph;
			}
		}

		const EAnimGraphAsset* LoadedAsset = nullptr;
		BOOL32 bLoaded = EAnimGraphManager::GetManagerSingleton()->LoadAnimGraphAsset(
			EBaseSettings::ENGINE_ANIM_GRAPH_PATH, InGraphName, LoadedAsset);
#if ENGINE_EDITOR_ONLY
		if (!bLoaded)
		{
			const EString AssetPath = EString(EBaseSettings::ENGINE_ANIM_GRAPH_PATH)
				+ InGraphName + EString(PE_TEXT(".PAsset"));
			if (!EFileHelper::IsFileExists(AssetPath))
			{
				FAssetImportSource ImportSource;
				if (EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::ANIM_GRAPH, InGraphName, ImportSource))
				{
					const EString JsonPath = ImportSource.ImportPath + ImportSource.ImportName
						+ EString(PE_TEXT(".")) + ImportSource.ImportFileType;
					if (EAnimGraphManager::GetManagerSingleton()->ImportAnimGraph(
						InGraphName, JsonPath, EBaseSettings::ENGINE_ANIM_GRAPH_PATH))
					{
						bLoaded = EAnimGraphManager::GetManagerSingleton()->LoadAnimGraphAsset(
							EBaseSettings::ENGINE_ANIM_GRAPH_PATH, InGraphName, LoadedAsset);
					}
				}
			}
		}
#endif
		if ((!bLoaded) || (!LoadedAsset))
		{
			OutError = EString("asset is not on disk or did not load");
			return nullptr;
		}
		const EAnimGraph* GraphAsset = LoadedAsset->GetStoragedResource();
		if (!GraphAsset)
		{
			OutError = EString("asset has no graph resource");
		}
		return GraphAsset;
	}

	void FAnimNode_StateMachine::CollectGraphParameters(const EAnimStateMachine* InMachine
		, TArray<FAnimParameterInit>& OutParameters)
	{
		OutParameters.Empty();
		if (!InMachine)
		{
			return;
		}

		// The machine's own parameters win; graph parameters only fill the gaps. A name that
		// exists with a different type is a content error: the graph would not compile, so
		// report it here instead of failing on the first state entry.
		TMap<EString, EAnimParameterValueType> Seen;
		for (INT32 ParameterIndex = 0; ParameterIndex < InMachine->Parameters.Num(); ParameterIndex++)
		{
			const EAnimStateMachineParameter& Parameter = InMachine->Parameters[ParameterIndex];
			const EAnimParameterValueType Type = ((Parameter.Type == ANIM_PARAM_FLOAT)
				? EAnimParameterValueType::Float
				: ((Parameter.Type == ANIM_PARAM_BOOL) ? EAnimParameterValueType::Bool
					: EAnimParameterValueType::Trigger));
			if (Parameter.Name.Length() > 0u)
			{
				Seen.Add(Parameter.Name, Type);
			}
		}

		for (INT32 StateIndex = 0; (StateIndex < StateGraphAssets.Num())
			&& (StateIndex < InMachine->States.Num()); StateIndex++)
		{
			const EAnimGraph* Graph = StateGraphAssets[StateIndex];
			if (!Graph)
			{
				continue;
			}
			for (INT32 ParameterIndex = 0; ParameterIndex < Graph->Parameters.Num(); ParameterIndex++)
			{
				const FAnimParameterInit& Parameter = Graph->Parameters[ParameterIndex];
				if (Parameter.Name.Length() <= 0u)
				{
					continue;
				}
				// Conditions only read float/bool/trigger, but the graph's own parameter block
				// still needs Vector/Enum entries for subgraph IK targets and enums.
				if (const EAnimParameterValueType* Existing = Seen.FindValueAsPtr(Parameter.Name))
				{
					if (*Existing != Parameter.Type)
					{
						PE_LOG_WARN(EString("State machine '") + InMachine->Name + EString("': state '")
							+ InMachine->States[StateIndex].Name + EString("' graph '")
							+ InMachine->States[StateIndex].AnimGraphName + EString("' parameter '")
							+ Parameter.Name + EString("' has a different type than the machine's."));
					}
					continue;
				}
				Seen.Add(Parameter.Name, Parameter.Type);
				OutParameters.Add(Parameter);
			}
		}
	}

	BOOL32 FAnimNode_StateMachine::EnsureGraphRuntime(INT32 InStateIndex, FStateRuntime& InOutRuntime)
	{
		if (InOutRuntime.GraphRuntime)
		{
			return TRUE;
		}
		if (InOutRuntime.bGraphBuildAttempted)
		{
			return (InOutRuntime.bGraphBuildFailed ? FALSE : TRUE);
		}
		InOutRuntime.bGraphBuildAttempted = TRUE;

		const EAnimStateMachine* Machine = (Instance ? Instance->GetMachine() : nullptr);
		if ((!Machine) || (InStateIndex < 0) || (InStateIndex >= Machine->States.Num()))
		{
			InOutRuntime.bGraphBuildFailed = TRUE;
			return FALSE;
		}
		const EString& GraphName = Machine->States[InStateIndex].AnimGraphName;
		if (GraphName.Length() <= 0u)
		{
			return FALSE;
		}

		const EAnimGraph* GraphAsset = nullptr;
		if (InStateIndex < StateGraphAssets.Num())
		{
			// SetMachine resolved every state graph once; a null here is a missing asset and
			// retrying in the asset manager would only repeat the same answer.
			GraphAsset = StateGraphAssets[InStateIndex];
		}
		else
		{
			EString ResolveError;
			GraphAsset = ResolveGraphAsset(GraphName, ResolveError);
		}

		if ((!GraphAsset) || (!Skeleton) || (!Binding) || (!Binding->IsValid()))
		{
			InOutRuntime.bGraphBuildFailed = TRUE;
			PE_LOG_WARN(EString("State machine '") + Machine->Name + EString("': graph '") + GraphName
				+ EString("' is not available for state '") + Machine->States[InStateIndex].Name
				+ EString("'."));
			return FALSE;
		}
		if ((!Instance->GetParameters()) || (!GraphAsset->IsValid()))
		{
			InOutRuntime.bGraphBuildFailed = TRUE;
			PE_LOG_WARN(EString("State machine '") + Machine->Name + EString("': graph '") + GraphName
				+ EString("' is not valid or the state machine has no parameter block."));
			return FALSE;
		}

		TUniquePtr<FAnimGraphRuntime> NewRuntime = EMemory::MakeUnique<FAnimGraphRuntime>();
		EString Error;
		if ((!NewRuntime) || (!NewRuntime->Build(GraphAsset, Skeleton, *Binding
			, *Instance->GetParameters(), Error, BoneContainer
			, ((ParameterNameMap.Num() <= 0) ? nullptr : &ParameterNameMap), OwnerGraph, ExternalContext)))
		{
			InOutRuntime.bGraphBuildFailed = TRUE;
			PE_LOG_WARN(EString("State machine '") + Machine->Name + EString("': graph '") + GraphName
				+ EString("' did not compile: ") + Error);
			return FALSE;
		}
		InOutRuntime.GraphRuntime = static_cast<TUniquePtr<FAnimGraphRuntime>&&>(NewRuntime);
		InOutRuntime.bGraphBuildFailed = FALSE;
		return TRUE;
	}

	BOOL32 FAnimNode_StateMachine::StartStateSource(INT32 InStateIndex, const EAnimStateMachineState& InState
		, FStateRuntime& InOutRuntime)
	{
		InOutRuntime.Clip = nullptr;
		InOutRuntime.ClipIndex = -1;

		// Resolve the state's own clip asset. Empty keeps the machine/component binding; a
		// named asset gets its own binding so two states can sample different FBX clips.
		const ESkeletonAnimation* ClipAnimation = Animation;
		const ESkeletonBinding* ClipBinding = Binding;
		if (InState.AnimationAssetName.Length() > 0u)
		{
			if ((!InOutRuntime.OwnedBinding) && (!InOutRuntime.bStateAssetLoadAttempted))
			{
				InOutRuntime.bStateAssetLoadAttempted = TRUE;
				const ESkeletonAnimationAsset* StateAsset = nullptr;
				InOutRuntime.StateAnimationLease.reset();
				if (EAnimationManager::GetManagerSingleton()->AcquireSkeletonAnimationAsset(
					EBaseSettings::ENGINE_ANIMATION_PATH, InState.AnimationAssetName, StateAsset
					, InOutRuntime.StateAnimationLease, TRUE)
					&& StateAsset && StateAsset->GetStoragedResource())
				{
					InOutRuntime.OwnedBinding = EMemory::MakeUnique<ESkeletonBinding>();
					if ((InOutRuntime.OwnedBinding) && (Skeleton)
						&& (InOutRuntime.OwnedBinding->Bind(Skeleton, StateAsset->GetStoragedResource())))
					{
						InOutRuntime.OwnedBinding->SetBoneLODDepth(Binding ? Binding->GetBoneLODDepth() : 0);
						InOutRuntime.StateAnimation = StateAsset->GetStoragedResource();
					}
					else
					{
						InOutRuntime.OwnedBinding.reset();
						InOutRuntime.StateAnimationLease.reset();
						InOutRuntime.bStateAssetLoadFailed = TRUE;
					}
				}
				else
				{
					InOutRuntime.StateAnimationLease.reset();
					InOutRuntime.bStateAssetLoadFailed = TRUE;
				}
				if (InOutRuntime.bStateAssetLoadFailed != FALSE)
				{
					PE_LOG_WARN(EString("State machine state '") + InState.Name
						+ EString("' could not bind animation asset '") + InState.AnimationAssetName
						+ EString("'; falling back to the machine animation asset."));
				}
			}
			if ((InOutRuntime.OwnedBinding) && (InOutRuntime.StateAnimation))
			{
				ClipAnimation = InOutRuntime.StateAnimation;
				ClipBinding = InOutRuntime.OwnedBinding.get();
			}
		}
		else
		{
			InOutRuntime.OwnedBinding.reset();
			InOutRuntime.StateAnimation = nullptr;
			InOutRuntime.StateAnimationLease.reset();
			InOutRuntime.bStateAssetLoadAttempted = FALSE;
			InOutRuntime.bStateAssetLoadFailed = FALSE;
		}

		BOOL32 bStarted = FALSE;
		if (InState.AnimGraphName.Length() > 0u)
		{
			if (EnsureGraphRuntime(InStateIndex, InOutRuntime))
			{
				InOutRuntime.GraphRuntime->SetPlayRate(InState.PlayRate);
				InOutRuntime.GraphRuntime->SetPositionSeconds(0.0f);
				if (bPaused)
				{
					InOutRuntime.GraphRuntime->Pause();
				}
				else
				{
					InOutRuntime.GraphRuntime->Resume();
				}
				bStarted = TRUE;
			}
			else if (InState.ClipName.Length() > 0u)
			{
				if (!InOutRuntime.bGraphFallbackLogged)
				{
					const EAnimStateMachine* Machine = (Instance ? Instance->GetMachine() : nullptr);
					PE_LOG_WARN((Machine ? (EString("State machine '") + Machine->Name + EString("'"))
						: EString("State machine")) + EString(": state '") + InState.Name
						+ EString("' falls back to clip '") + InState.ClipName + EString("'."));
					InOutRuntime.bGraphFallbackLogged = TRUE;
				}
			}
		}

		if (!bStarted)
		{
			InOutRuntime.Player.Reset();
			if ((InState.ClipName.Length() > 0u) && (ClipAnimation) && (ClipBinding) && (ClipBinding->IsValid()))
			{
				INT32 ClipIndex = -1;
				if (ClipAnimation->GetAnimationClipMapping().FindValue(InState.ClipName, ClipIndex))
				{
					const ESkeletonAnimationClip* Clip = ClipAnimation->GetAnimationClip(ClipIndex);
					if (Clip)
					{
						InOutRuntime.Player.SetClip(Clip, ClipIndex);
						InOutRuntime.Player.SetLoopMode(InState.LoopMode);
						InOutRuntime.Player.SetPlayRate(InState.PlayRate);
						InOutRuntime.Player.SetPositionSeconds(0.0f);
						if (bPaused)
						{
							InOutRuntime.Player.Pause();
						}
						else
						{
							InOutRuntime.Player.Play();
						}
						InOutRuntime.Clip = Clip;
						InOutRuntime.ClipIndex = ClipIndex;
						bStarted = TRUE;
					}
				}
			}
		}
		return bStarted;
	}

	void FAnimNode_StateMachine::ClearStateRuntimes()
	{
		for (INT32 StateIndex = 0; StateIndex < StateRuntimes.Num(); StateIndex++)
		{
			FStateRuntime* Runtime = GetRuntime(StateIndex);
			if (!Runtime)
			{
				continue;
			}
			Runtime->Player.Reset();
			if (Runtime->GraphRuntime)
			{
				Runtime->GraphRuntime->Clear();
				Runtime->GraphRuntime.reset();
			}
			Runtime->Clip = nullptr;
			Runtime->ClipIndex = -1;
			Runtime->bGraphBuildAttempted = FALSE;
			Runtime->bGraphBuildFailed = FALSE;
			Runtime->bGraphFallbackLogged = FALSE;
			Runtime->OwnedBinding.reset();
			Runtime->StateAnimation = nullptr;
			Runtime->StateAnimationLease.reset();
			Runtime->bStateAssetLoadAttempted = FALSE;
			Runtime->bStateAssetLoadFailed = FALSE;
		}
	}

	void FAnimNode_StateMachine::AdvanceStateSource(INT32 InStateIndex, FLOAT InDeltaSeconds)
	{
		FStateRuntime* Runtime = GetRuntime(InStateIndex);
		if ((!Runtime) || (InDeltaSeconds <= 0.0f))
		{
			return;
		}
		if (Runtime->GraphRuntime)
		{
			Runtime->GraphRuntime->Update(InDeltaSeconds, bLastRootMotionEnabled);
		}
		else if ((Runtime->Player.GetClip()) && (Runtime->Player.IsPlaying()))
		{
			Runtime->Player.Advance(InDeltaSeconds);
		}
	}

	void FAnimNode_StateMachine::SampleStateSource(INT32 InStateIndex, FAnimPose& OutPose, BOOL32 bInApplyRootMotion) const
	{
		OutPose.Reset(0);
		const FStateRuntime* Runtime = GetRuntime(InStateIndex);
		if (!Runtime)
		{
			return;
		}
		if (Runtime->GraphRuntime)
		{
			const FAnimPose* GraphPose = Runtime->GraphRuntime->Evaluate(BoneContainer, bInApplyRootMotion);
			if ((GraphPose) && (GraphPose->bValid))
			{
				OutPose.CopyFrom(*GraphPose);
			}
			return;
		}
		const ESkeletonBinding* StateBinding = ((Runtime->OwnedBinding)
			? Runtime->OwnedBinding.get() : Binding);
		if ((!Runtime->Player.GetClip()) || (!Skeleton) || (!StateBinding) || (!StateBinding->IsValid()))
		{
			return;
		}
		if ((BoneContainer) && (BoneContainer->IsValid()))
		{
			OutPose.ResetToDefault(*Skeleton, *BoneContainer);
			if (Runtime->Player.Evaluate(*StateBinding, *BoneContainer, OutPose, bInApplyRootMotion))
			{
				OutPose.bValid = TRUE;
			}
		}
		else
		{
			OutPose.ResetToDefault(*Skeleton);
			if (Runtime->Player.Evaluate(*StateBinding, OutPose, bInApplyRootMotion))
			{
				OutPose.bValid = TRUE;
			}
		}
	}

	void FAnimNode_StateMachine::BlendPose(const FAnimPose& InFrom, const FAnimPose& InTo
		, FLOAT InWeight, FAnimPose& OutPose) const
	{
		const INT32 BoneNum = EMath::Min(InFrom.LocalTransforms.Num(), InTo.LocalTransforms.Num());
		OutPose.LocalTransforms.SetNum(BoneNum);
		for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
		{
			const EBoneTransform& FromTransform = InFrom.LocalTransforms[BoneIndex];
			const EBoneTransform& ToTransform = InTo.LocalTransforms[BoneIndex];
			EBoneTransform& OutTransform = OutPose.LocalTransforms[BoneIndex];
			OutTransform.Position = Vector3::Lerp(FromTransform.Position, ToTransform.Position, InWeight);
			OutTransform.Rotation = Quaternion::SLerp(FromTransform.Rotation, ToTransform.Rotation, InWeight);
			OutTransform.Scaling = Vector3::Lerp(FromTransform.Scaling, ToTransform.Scaling, InWeight);
		}
		EAnimCurveMath::Blend(InFrom.Curves, InTo.Curves, InWeight, OutPose.Curves);
		EAnimRootMotion::BlendPoseRootMotion(InFrom.RootMotion, InTo.RootMotion, InWeight, OutPose.RootMotion);
		OutPose.bValid = ((BoneNum > 0) ? TRUE : FALSE);
	}

	void FAnimNode_StateMachine::ResetInertialization()
	{
		Inertialization.Reset();
		LastCurrentPose.SetNum(0);
		CurrentPoseVelocity.SetNum(0);
		CurrentPoseAngularVelocity.SetNum(0);
		bHasLastCurrentPose = FALSE;
	}

	void FAnimNode_StateMachine::ResetRootMotionAlignment()
	{
		TransitionAlignmentDelta = FAnimRootMotionDelta();
		TransitionPreviousPoseRebaseTransform = Matrix4x4::Identity();
		TransitionAlignmentUpdateSequence = 0xFFFFFFFFu;
		bHasTransitionAlignment = FALSE;
	}

	void FAnimNode_StateMachine::AppendRootMotionExcludedBones(const ESkeleton* InSkeleton
		, const FBoneContainer* InBoneContainer, TArray<INT32>& InOutPoseIndices) const
	{
		const ESkeleton* UsedSkeleton = (InSkeleton ? InSkeleton : Skeleton);
		const FBoneContainer* UsedContainer = (InBoneContainer ? InBoneContainer : BoneContainer);
		if (!UsedSkeleton)
		{
			return;
		}
		EAnimRootMotion::AppendSkeletonRootBoneIndices(UsedSkeleton, UsedContainer, InOutPoseIndices);
	}

	void FAnimNode_StateMachine::RebuildInertializationExcludedBones()
	{
		InertializationExcludedBones.Empty();
		if (!Skeleton)
		{
			return;
		}
		const ESkeleton::EBonePart& Bones = Skeleton->GetBonePart();
		for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
		{
			if (Bones[BoneIndex].Parent >= 0)
			{
				continue;
			}
			INT32 CompactIndex = BoneIndex;
			if ((BoneContainer) && (BoneContainer->IsValid()))
			{
				CompactIndex = BoneContainer->GetCompactBoneIndex(BoneIndex);
			}
			if (CompactIndex >= 0)
			{
				InertializationExcludedBones.Add(CompactIndex);
			}
		}
		AppendRootMotionExcludedBones(Skeleton, BoneContainer, InertializationExcludedBones);
	}

	BOOL32 FAnimNode_StateMachine::ConfigureGraphNode(const EAnimStateMachine* InMachine
		, const ESkeleton* InSkeleton, const ESkeletonBinding* InBinding
		, const ESkeletonAnimation* InAnimation, FAnimParameterBlock& InParameters
		, const FBoneContainer* InBoneContainer
		, const TMap<EString, EString>* InParameterNameMap
		, const EAnimGraph* InOwnerGraph, const FAnimGraphExternalContext* InExternalContext)
	{
		if ((!InMachine) || (!InSkeleton) || (!InBinding) || (!InBinding->IsValid()))
		{
			return FALSE;
		}
		SetOwnerGraph(InOwnerGraph);
		SetExternalContext(InExternalContext);
		SetForcePerStateSources(TRUE);
		SetContext(InSkeleton, InBinding, InAnimation, InBoneContainer);
		// The root graph schema already exists; the machine only maps/extends it. LOD depth is
		// applied after SetMachine, which creates the per-state runtimes it forwards to.
		const BOOL32 bBuilt = SetMachine(InMachine, InParameters, FALSE, InParameterNameMap);
		if (bBuilt != FALSE)
		{
			SetBoneLODDepth(InBinding->GetBoneLODDepth());
		}
		return bBuilt;
	}

	void FAnimNode_StateMachine::Update(const FAnimUpdateContext& InContext)
	{
		Update(InContext.DeltaSeconds);
	}

	void FAnimNode_StateMachine::CollectNotifyPlayers(FLOAT InWeight
		, TArray<FAnimNotifyPlayerRef>& OutPlayers) const
	{
		GetNotifyPlayerRefs(OutPlayers, InWeight);
	}

	EAnimStateMachineInstance* FAnimNode_StateMachine::GetStateMachineInstance() const
	{
		return GetInstance();
	}

}
