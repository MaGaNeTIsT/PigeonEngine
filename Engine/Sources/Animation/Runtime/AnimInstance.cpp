#include <Animation/Runtime/AnimInstance.h>

#include <Animation/Core/AnimationBoneMask.h>
#include <Animation/Runtime/AnimationMontage.h>
#include <Animation/Runtime/AnimationNotify.h>
#include <Animation/Core/AnimationPoseMath.h>
#include <Animation/Graph/AnimationStateMachine.h>

#include <AnimationAsset/AnimationAsset.h>
#include <Development/EditorLogManager.h>
#include <Development/Profiler.h>
#include <PigeonBase/Object/Actor.h>
#include <PigeonBase/Object/World/World.h>
#include <PigeonBase/Object/Component/Primitive/SkeletalMeshComponent.h>
#include <SkeletonAsset/SkeletonAsset.h>
#include "../../../EngineThirdParty/JoltPhysics/Headers/PhysicsManager.h"

namespace PigeonEngine
{

	namespace
	{
		struct FQueuedNotifyDispatch
		{
			FAnimNotifyEvent	Event;
			EAnimNotifyPhase	Phase = EAnimNotifyPhase::Instant;
		};

		INT32 FindMontageIndex(const FAnimNode_Slot& InSlotNode, const EAnimMontageInstance* InMontage)
		{
			for (INT32 Index = 0; Index < InSlotNode.GetMontageNum(); Index++)
			{
				if (InSlotNode.GetMontageAt(Index) == InMontage)
				{
					return Index;
				}
			}
			return -1;
		}

		/*
		* Fires every instant event in InNotifies whose authored time lies in the interval the
		* player just crossed. Clip notifies and montage section notifies share this path, so the
		* timing policy (including forward and reverse REPEAT wraps) is identical for both.
		*/
		void DispatchNotifyEventList(EAnimInstance& InInstance, const TArray<FAnimNotifyEvent>& InNotifies
			, FLOAT InPreviousTime, FLOAT InCurrentTime, FLOAT InDurationSeconds, BOOL32 bInLooped
			, BOOL32 bInReverse)
		{
			TArray<FAnimNotifyEvent> EventsToFire;
			for (INT32 NotifyIndex = 0; NotifyIndex < InNotifies.Num(); NotifyIndex++)
			{
				const FAnimNotifyEvent& Notify = InNotifies[NotifyIndex];
				if (Notify.bIsState)
				{
					continue;
				}
				const FLOAT NotifyTime = EMath::Clamp(Notify.Time, 0.0f, InDurationSeconds);
				BOOL32 bFire = FALSE;
				if (bInLooped)
				{
					if (bInReverse)
					{
						// Reverse REPEAT crossed 0: first segment is [0, PreviousTime), second is
						// [CurrentTime, Duration].
						bFire = (((NotifyTime < InPreviousTime) && (NotifyTime >= 0.0f))
							|| ((NotifyTime <= InDurationSeconds) && (NotifyTime >= InCurrentTime))) ? TRUE : FALSE;
					}
					else
					{
						// Forward REPEAT crossed the end: first segment is (PreviousTime, Duration],
						// second is [0, CurrentTime]. Including 0 fires an event at 0 once per loop.
						bFire = (((NotifyTime > InPreviousTime) && (NotifyTime <= InDurationSeconds))
							|| ((NotifyTime >= 0.0f) && (NotifyTime <= InCurrentTime))) ? TRUE : FALSE;
					}
				}
				else if (InCurrentTime >= InPreviousTime)
				{
					bFire = ((NotifyTime > InPreviousTime) && (NotifyTime <= InCurrentTime)) ? TRUE : FALSE;
				}
				else
				{
					bFire = ((NotifyTime < InPreviousTime) && (NotifyTime >= InCurrentTime)) ? TRUE : FALSE;
				}

				if (bFire)
				{
					EventsToFire.Add(Notify);
				}
			}

			for (INT32 FireIndex = 0; FireIndex < EventsToFire.Num(); FireIndex++)
			{
				const FAnimNotifyEvent& Notify = EventsToFire[FireIndex];
				if (Notify.CachedNotify)
				{
					Notify.CachedNotify->Notify(InInstance, Notify);
				}
				InInstance.OnAnimNotify.Broadcast(Notify, EAnimNotifyPhase::Instant);
			}
		}
	}

	EAnimInstance::EAnimInstance()
	{
		// Fixed graph: current sequence, previous sequence, crossfade, blend space, layer blend,
		// additive layer, aim offset, montage slot, two-bone IK, output. The nodes reference the
		// players, the binding and the slot stack owned below, so a clip or skeleton change does
		// not rebuild the graph.
		CurrentClipNode.Initialize(ClipPlayer, Proxy.Binding);
		PreviousClipNode.Initialize(PreviousClipPlayer, Proxy.Binding);
		LayerClipNode.Initialize(LayerClipPlayer, Proxy.Binding);
		AdditiveSequenceNode.Initialize(AdditiveClipPlayer, AdditiveReferenceClipPlayer, Proxy.Binding);
		CurrentPoseIndex = Proxy.Graph.AllocatePose();
		PreviousPoseIndex = Proxy.Graph.AllocatePose();
		BlendPoseIndex = Proxy.Graph.AllocatePose();
		InertializedBasePoseIndex = Proxy.Graph.AllocatePose();
		BlendSpacePoseIndex = Proxy.Graph.AllocatePose();
		LayerClipPoseIndex = Proxy.Graph.AllocatePose();
		LayeredPoseIndex = Proxy.Graph.AllocatePose();
		AdditivePoseIndex = Proxy.Graph.AllocatePose();
		AdditiveAppliedPoseIndex = Proxy.Graph.AllocatePose();
		AimPoseIndex = Proxy.Graph.AllocatePose();
		ExternalPoseIndex = Proxy.Graph.AllocatePose();
		MontageSlotPoseIndex = Proxy.Graph.AllocatePose();
		IKPoseIndex = Proxy.Graph.AllocatePose();
		OutputPoseIndex = Proxy.Graph.AllocatePose();
		CurrentClipNode.SetPoseIndex(CurrentPoseIndex);
		PreviousClipNode.SetPoseIndex(PreviousPoseIndex);
		CrossFadeNode.SetPoseIndex(BlendPoseIndex);
		CrossFadeNode.SetInputPoseIndices(PreviousPoseIndex, CurrentPoseIndex);
		InertializedBaseNode.SetPoseIndex(InertializedBasePoseIndex);
		InertializedBaseNode.SetInputPoseIndex(CurrentPoseIndex);
		InertializedBaseNode.SetInertialization(&BaseClipInertia);
		InertializedBaseNode.SetEnabled(FALSE);
		BlendSpaceNode.SetPoseIndex(BlendSpacePoseIndex);
		LayerClipNode.SetPoseIndex(LayerClipPoseIndex);
		LayeredBlendNode.SetPoseIndex(LayeredPoseIndex);
		LayeredBlendNode.SetInputPoseIndices(CurrentPoseIndex, LayerClipPoseIndex);
		AdditiveSequenceNode.SetPoseIndex(AdditivePoseIndex);
		AdditiveApplyNode.SetPoseIndex(AdditiveAppliedPoseIndex);
		AdditiveApplyNode.SetInputPoseIndices(CurrentPoseIndex, AdditivePoseIndex);
		AimOffsetNode.SetPoseIndex(AimPoseIndex);
		AimOffsetNode.SetInputPoseIndex(CurrentPoseIndex);
		ExternalPoseNode.SetPoseIndex(ExternalPoseIndex);
		GraphExternalContext.MontageStack = &MontageStack;
		GraphExternalContext.RetargetSourcePose.LocalTransforms = &GraphRetargetSourcePose.LocalTransforms;
		GraphExternalContext.RetargetSourcePose.Curves = &GraphRetargetSourcePose.Curves;
		MontageSlotNode.SetStack(&MontageStack);
		MontageSlotNode.SetAdvanceStack(FALSE);
		MontageSlotNode.SetPoseIndex(MontageSlotPoseIndex);
		MontageSlotNode.SetInputPoseIndex(CurrentPoseIndex);
		TwoBoneIKNode.SetPoseIndex(IKPoseIndex);
		TwoBoneIKNode.SetInputPoseIndex(CurrentPoseIndex);
		OutputNode.SetPoseIndex(OutputPoseIndex);
		OutputNode.SetInputPoseIndex(CurrentPoseIndex);
		Proxy.Graph.AddNode(&CurrentClipNode);
		Proxy.Graph.AddNode(&PreviousClipNode);
		Proxy.Graph.AddNode(&CrossFadeNode);
		Proxy.Graph.AddNode(&InertializedBaseNode);
		Proxy.Graph.AddNode(&BlendSpaceNode);
		Proxy.Graph.AddNode(&LayerClipNode);
		Proxy.Graph.AddNode(&LayeredBlendNode);
		Proxy.Graph.AddNode(&AdditiveSequenceNode);
		Proxy.Graph.AddNode(&AdditiveApplyNode);
		Proxy.Graph.AddNode(&AimOffsetNode);
		Proxy.Graph.AddNode(&ExternalPoseNode);
		Proxy.Graph.AddNode(&MontageSlotNode);
		Proxy.Graph.AddNode(&TwoBoneIKNode);
		Proxy.Graph.AddNode(&OutputNode);
		Proxy.Graph.SetOutputPoseIndex(OutputPoseIndex);
	}

	EAnimInstance::~EAnimInstance()
	{
		if (EAnimationManager* Manager = EAnimationManager::GetManagerSingleton())
		{
			for (INT32 Index = 0; Index < HeldAnimationResources.Num(); Index++)
			{
				Manager->RemoveAnimationAssetHolder(HeldAnimationResources[Index]);
			}
		}
		HeldAnimationResources.Empty();
	}

	void EAnimInstance::SetSkeletalMeshComponent(PSkeletalMeshComponent* InComponent)
	{
		EndNotifyStates(ActiveBaseNotifyStates);
		EndNotifyStates(PreviousBaseNotifyStates);
		ClearGraphNotifyStates();
		ClearAllMontages();
		ResetRootMotionState();
		Component = InComponent;
		Proxy.Binding.Unbind();
		Proxy.BoneContainer.Reset();
		Proxy.Graph.SetBoneNum(0);
		TwoBoneIKNode.SetEnabled(FALSE);
		TwoBoneIKUpperBoneIndex = -1;
		TwoBoneIKLowerBoneIndex = -1;
		TwoBoneIKEndBoneIndex = -1;
		ClipPlayer.Reset();
		AnimationAssetFullPath = EString();
		AnimationAssetPublishSerial = 0u;
		LastAnimationCatalogVersion = 0u;
		CancelCrossFade();
		ClearBlendSpace();
		ClearAnimGraph();
		ExternalPoseNode.SetExternalPose(nullptr);
		ClearAnimationLayer();
		ClearAdditiveAnimationLayer();
		bAimOffsetEnabled = FALSE;
		AimOffsetWeight = 1.0f;
		AimOffsetYaw = 0.0f;
		AimOffsetPitch = 0.0f;
		AimOffsetBoneName = EString();
		AimOffsetChainLength = 2;
		AimOffsetChain.Empty();
		AimOffsetChainWeights.Empty();
		AimOffsetNode.SetSettings(FAimOffsetSettings(), 1.0f);
		CurrentClipIndex = -1;
		bPoseDirty = ((AnimationAsset != nullptr) ? TRUE : FALSE);
	}

	PSkeletalMeshComponent* EAnimInstance::GetSkeletalMeshComponent() const
	{
		return Component;
	}

	BOOL32 EAnimInstance::SetAnimationAsset(const ESkeletonAnimationAsset* InAnimationAsset)
	{
		EndNotifyStates(ActiveBaseNotifyStates);
		EndNotifyStates(PreviousBaseNotifyStates);
		ClearGraphNotifyStates();
		ClearAllMontages();
		ResetRootMotionState();
		AnimationAsset = InAnimationAsset;
		AnimationAssetFullPath = EString();
		AnimationAssetPublishSerial = 0u;
		LastAnimationCatalogVersion = 0u;
		CurrentClipIndex = -1;
		ClipPlayer.Reset();
		CancelCrossFade();
		const BOOL32 bBound = BindAnimation();
		if (bBound)
		{
			if (!BindAnimationLayer())
			{
				PE_LOG_WARN(EString(PE_TEXT("Animation: layer did not survive an animation asset change: "))
					+ LayerClipName);
				ClearAnimationLayer();
			}
			if (!BindAdditiveAnimationLayer())
			{
				PE_LOG_WARN(EString(PE_TEXT("Animation: additive layer did not survive an animation asset change: "))
					+ AdditiveClipName);
				ClearAdditiveAnimationLayer();
			}
			ResolveAimOffsetChain();
		}
		else
		{
			// Without a binding the stored clip names cannot resolve, so the layers cannot keep
			// their players. Their configuration is cleared with them.
			if (LayerClipName.Length() > 0u)
			{
				ClearAnimationLayer();
			}
			if (AdditiveClipName.Length() > 0u)
			{
				ClearAdditiveAnimationLayer();
			}
			ResolveAimOffsetChain();
		}
		if (AnimGraph)
		{
			if (!BindAnimGraph())
			{
				PE_LOG_WARN(EString(PE_TEXT("Animation: AnimGraph did not survive an animation asset change: "))
					+ AnimGraph->Name);
				ClearAnimGraph();
			}
		}
		if ((bBound != FALSE) && (InAnimationAsset))
		{
			const EString FullPath = InAnimationAsset->GetAssetFullPathName();
			if (EAnimationManager::GetManagerSingleton()->FindSkeletonAnimationAsset(FullPath) == InAnimationAsset)
			{
				AnimationAssetFullPath = FullPath;
				AnimationAssetPublishSerial = InAnimationAsset->GetPublishSerial();
				LastAnimationCatalogVersion = EAnimationManager::GetManagerSingleton()->GetCatalogVersion();
			}
		}
		bPoseDirty = TRUE;
		RefreshAnimationAssetHolders();
		return bBound;
	}

	BOOL32 EAnimInstance::RefreshAnimationAssetBinding()
	{
		if ((!AnimationAsset) || (AnimationAssetFullPath.Length() <= 0u))
		{
			return FALSE;
		}
		// Keep graph/blend-space/montage-owned state intact until they release the base pose.
		if ((AnimGraph) || (BlendSpace) || (MontageSlotNode.GetMontageNum() > 0))
		{
			return FALSE;
		}
		EAnimationManager* Manager = EAnimationManager::GetManagerSingleton();
		const UINT32 CatalogVersion = Manager->GetCatalogVersion();
		if (CatalogVersion == LastAnimationCatalogVersion)
		{
			return FALSE;
		}
		LastAnimationCatalogVersion = CatalogVersion;
		const ESkeletonAnimationAsset* FreshAsset = Manager->FindSkeletonAnimationAsset(AnimationAssetFullPath);
		if ((!FreshAsset) || (FreshAsset == AnimationAsset)
			|| (FreshAsset->GetPublishSerial() == AnimationAssetPublishSerial)
			|| (!FreshAsset->GetStoragedResource()))
		{
			return FALSE;
		}

		const ESkeletonAnimationClip* OldClip = ClipPlayer.GetClip();
		const UINT64 OldClipId = (OldClip ? OldClip->ClipId : 0u);
		const EString OldClipName = (OldClip ? OldClip->ClipName : EString());
		const INT32 OldClipIndex = CurrentClipIndex;
		const FLOAT OldPosition = ClipPlayer.GetPositionSeconds();
		const FLOAT OldPlayRate = ClipPlayer.GetPlayRate();
		const EAnimationLoopMode OldLoopMode = ClipPlayer.GetLoopMode();
		const INT32 OldDirection = ClipPlayer.GetPlayDirection();
		const BOOL32 bWasPlaying = ClipPlayer.IsPlaying();
		const ESkeletonAnimationAsset* OldAsset = AnimationAsset;

		if (SetAnimationAsset(FreshAsset) == FALSE)
		{
			// Keep the previous valid binding rather than leaving the instance on a failed asset.
			SetAnimationAsset(OldAsset);
			return FALSE;
		}

		const ESkeletonAnimation* NewResource = FreshAsset->GetStoragedResource();
		const ESkeletonAnimationClip* NewClip = nullptr;
		if ((NewResource) && (OldClip))
		{
			if (OldClipId != 0u)
			{
				for (INT32 ClipIndex = 0; ClipIndex < NewResource->GetAnimationClipNum(); ClipIndex++)
				{
					const ESkeletonAnimationClip* Candidate = NewResource->GetAnimationClip(ClipIndex);
					if ((Candidate) && (Candidate->ClipId == OldClipId))
					{
						NewClip = Candidate;
						break;
					}
				}
			}
			if ((!NewClip) && (OldClipName.Length() > 0u))
			{
				NewClip = NewResource->GetAnimationClip(OldClipName);
			}
			if ((!NewClip) && (OldClipIndex >= 0))
			{
				NewClip = NewResource->GetAnimationClip(OldClipIndex);
			}
		}
		if (NewClip)
		{
			INT32 NewClipIndex = -1;
			NewResource->GetAnimationClipMapping().FindValue(NewClip->ClipName, NewClipIndex);
			CurrentClipIndex = NewClipIndex;
			ClipPlayer.SetClip(NewClip, NewClipIndex);
			ClipPlayer.SetLoopMode(OldLoopMode);
			ClipPlayer.SetPlayRate(OldPlayRate);
			ClipPlayer.SetPositionSeconds(OldPosition);
			ClipPlayer.SetPlayDirection(OldDirection);
			if (bWasPlaying != FALSE)
			{
				ClipPlayer.Play();
			}
			else
			{
				ClipPlayer.Pause();
			}
		}
		else
		{
			// The replacement removed the playing clip: keep the new asset but stop the base.
			CurrentClipIndex = -1;
			ClipPlayer.Reset();
		}
		bPoseDirty = TRUE;
		return TRUE;
	}

	const ESkeletonAnimationAsset* EAnimInstance::GetAnimationAsset() const
	{
		return AnimationAsset;
	}

	BOOL32 EAnimInstance::Play(const EString& InClipName, BOOL32 bInLoop, FLOAT InPlayRate, FLOAT InFadeSeconds)
	{
		const ESkeletonAnimation* Animation = (Proxy.Binding.IsValid() ? Proxy.Binding.GetAnimation() : nullptr);
		if (!Animation)
		{
			return FALSE;
		}

		INT32 ClipIndex = -1;
		if (!(Animation->GetAnimationClipMapping().FindValue(InClipName, ClipIndex)))
		{
			return FALSE;
		}
		return Play(ClipIndex, bInLoop, InPlayRate, InFadeSeconds);
	}

	BOOL32 EAnimInstance::Play(INT32 InClipIndex, BOOL32 bInLoop, FLOAT InPlayRate, FLOAT InFadeSeconds)
	{
		return PlayInternal(InClipIndex, (bInLoop ? ANIMATION_LOOP_REPEAT : ANIMATION_LOOP_ONCE), InPlayRate, InFadeSeconds);
	}

	BOOL32 EAnimInstance::Play(const EString& InClipName, EAnimationLoopMode InLoopMode, FLOAT InPlayRate, FLOAT InFadeSeconds)
	{
		const ESkeletonAnimation* Animation = (Proxy.Binding.IsValid() ? Proxy.Binding.GetAnimation() : nullptr);
		if (!Animation)
		{
			return FALSE;
		}

		INT32 ClipIndex = -1;
		if (!(Animation->GetAnimationClipMapping().FindValue(InClipName, ClipIndex)))
		{
			return FALSE;
		}
		return PlayInternal(ClipIndex, InLoopMode, InPlayRate, InFadeSeconds);
	}

	BOOL32 EAnimInstance::PlayInternal(INT32 InClipIndex, EAnimationLoopMode InLoopMode, FLOAT InPlayRate, FLOAT InFadeSeconds)
	{
		const ESkeletonAnimation* Animation = (Proxy.Binding.IsValid() ? Proxy.Binding.GetAnimation() : nullptr);
		if (!Animation)
		{
			return FALSE;
		}

		const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(InClipIndex);
		if (!Clip)
		{
			return FALSE;
		}

		// A single clip, a blend space and a graph all own the base pose; the newest request
		// wins. Playing a clip takes the base back from both.
		if (AnimGraph)
		{
			PE_LOG_LOG(EString(PE_TEXT("Animation: AnimGraph cleared because a clip was played.")));
			ClearAnimGraph();
		}
		ClearBlendSpace();

		// The outgoing clip's state windows end before its data stops being the active
		// timeline. This also covers restarting the same clip. An inertial transition keeps
		// them in a separate list so its frozen player can finish open state windows.
		const BOOL32 bWillInertialize = ((InFadeSeconds > 0.0f) && (ClipPlayer.GetClip() != nullptr)
			&& (CurrentClipIndex != InClipIndex) && (bBaseClipInertializationEnabled != FALSE)) ? TRUE : FALSE;
		if (bWillInertialize != FALSE)
		{
			EndNotifyStates(PreviousBaseNotifyStates);
			PreviousBaseNotifyStates = ActiveBaseNotifyStates;
			ActiveBaseNotifyStates.Empty();
		}
		else
		{
			EndNotifyStates(ActiveBaseNotifyStates);
			EndNotifyStates(PreviousBaseNotifyStates);
		}
		ResetRootMotionState();

		// Hand the outgoing clip to the previous player before the new one takes over. A
		// same-clip restart has nothing to blend, so it switches immediately.
		BaseClipInertia.Reset();
		bBaseClipInertiaPending = FALSE;
		BaseClipInertiaSourcePose.Reset(0);
		BaseClipInertiaTargetPose.Reset(0);
		if ((InFadeSeconds > 0.0f) && (ClipPlayer.GetClip() != nullptr) && (CurrentClipIndex != InClipIndex))
		{
			PreviousClipPlayer = ClipPlayer;
			PreviousClipAdvanceDelta = CurrentClipAdvanceDelta;
			CrossFadeDuration = InFadeSeconds;
			CrossFadeRemaining = InFadeSeconds;
			bBaseClipInertiaPending = bBaseClipInertializationEnabled;
		}
		else
		{
			CancelCrossFade();
		}

		CurrentClipIndex = InClipIndex;
		ClipPlayer.SetClip(Clip, InClipIndex);
		ClipPlayer.SetLoopMode(InLoopMode);
		ClipPlayer.SetPlayRate(InPlayRate);
		ClipPlayer.Play();
		bPoseDirty = TRUE;
		return TRUE;
	}

	void EAnimInstance::Pause()
	{
		if (BlendSpace)
		{
			BlendSpaceNode.Pause();
		}
		ClipPlayer.Pause();
		LayerClipPlayer.Pause();
		AdditiveClipPlayer.Pause();
		AnimGraphRuntime.Pause();
		if (CrossFadeRemaining > 0.0f)
		{
			PreviousClipPlayer.Pause();
		}
	}

	void EAnimInstance::Resume()
	{
		if (BlendSpace)
		{
			BlendSpaceNode.Resume();
			bPoseDirty = TRUE;
		}
		if (ClipPlayer.GetClip())
		{
			ClipPlayer.Play();
			if (CrossFadeRemaining > 0.0f)
			{
				PreviousClipPlayer.Play();
			}
			bPoseDirty = TRUE;
		}
		if (LayerClipPlayer.GetClip())
		{
			LayerClipPlayer.Play();
			bPoseDirty = TRUE;
		}
		if (AdditiveClipPlayer.GetClip())
		{
			AdditiveClipPlayer.Play();
			bPoseDirty = TRUE;
		}
		if (AnimGraph)
		{
			AnimGraphRuntime.Resume();
			bPoseDirty = TRUE;
		}
	}

	void EAnimInstance::Stop()
	{
		EndNotifyStates(ActiveBaseNotifyStates);
		EndNotifyStates(PreviousBaseNotifyStates);
		ClearGraphNotifyStates();
		ClearAllMontages();
		ResetRootMotionState();
		if (BlendSpace)
		{
			BlendSpaceNode.Stop();
		}
		LayerClipPlayer.Pause();
		LayerClipPlayer.SetPositionSeconds(0.0f);
		AdditiveClipPlayer.Pause();
		AdditiveClipPlayer.SetPositionSeconds(0.0f);
		AnimGraphRuntime.Stop();
		ClipPlayer.Reset();
		CancelCrossFade();
		CurrentClipIndex = -1;
		bPoseDirty = TRUE;
	}

	void EAnimInstance::SetPlayRate(FLOAT InPlayRate)
	{
		if (BlendSpace)
		{
			BlendSpaceNode.SetPlayRate(InPlayRate);
		}
		ClipPlayer.SetPlayRate(InPlayRate);
		LayerPlayRate = InPlayRate;
		AdditivePlayRate = InPlayRate;
		LayerClipPlayer.SetPlayRate(InPlayRate);
		AdditiveClipPlayer.SetPlayRate(InPlayRate);
		AnimGraphRuntime.SetPlayRate(InPlayRate);
	}

	FLOAT EAnimInstance::GetPlayRate() const
	{
		return (BlendSpace ? BlendSpaceNode.GetPlayRate() : ClipPlayer.GetPlayRate());
	}

	void EAnimInstance::SetLoop(BOOL32 bInLoop)
	{
		SetLoopMode(bInLoop ? ANIMATION_LOOP_REPEAT : ANIMATION_LOOP_ONCE);
	}

	void EAnimInstance::SetLoopMode(EAnimationLoopMode InLoopMode)
	{
		if (BlendSpace)
		{
			BlendSpaceNode.SetLoopMode(InLoopMode);
		}
		ClipPlayer.SetLoopMode(InLoopMode);
		LayerLoopMode = InLoopMode;
		LayerClipPlayer.SetLoopMode(InLoopMode);
	}

	EAnimationLoopMode EAnimInstance::GetLoopMode() const
	{
		return (BlendSpace ? BlendSpaceNode.GetLoopMode() : ClipPlayer.GetLoopMode());
	}

	BOOL32 EAnimInstance::IsLooping() const
	{
		const EAnimationLoopMode LoopMode = GetLoopMode();
		return (((LoopMode == ANIMATION_LOOP_REPEAT) || (LoopMode == ANIMATION_LOOP_PINGPONG)) ? TRUE : FALSE);
	}

	void EAnimInstance::SetPositionSeconds(FLOAT InPositionSeconds)
	{
		// A seek is an explicit jump; blending a jumped pose with the old clip would look
		// wrong, so the crossfade is dropped. Active windows are closed and can reopen if
		// the new position is inside them.
		CancelCrossFade();
		EndNotifyStates(ActiveBaseNotifyStates);
		ClearGraphNotifyStates();
		ResetRootMotionState();
		BlendSpaceNode.SetPositionSeconds(InPositionSeconds);
		ClipPlayer.SetPositionSeconds(InPositionSeconds);
		LayerClipPlayer.SetPositionSeconds(InPositionSeconds);
		AdditiveClipPlayer.SetPositionSeconds(InPositionSeconds);
		AnimGraphRuntime.SetPositionSeconds(InPositionSeconds);
		bPoseDirty = TRUE;
	}

	FLOAT EAnimInstance::GetPositionSeconds() const
	{
		return (BlendSpace ? BlendSpaceNode.GetPositionSeconds() : ClipPlayer.GetPositionSeconds());
	}

	BOOL32 EAnimInstance::IsPlaying() const
	{
		if ((AnimGraph) && (AnimGraphRuntime.IsPlaying()))
		{
			return TRUE;
		}
		if ((BlendSpace) && (BlendSpaceNode.IsPlaying()))
		{
			return TRUE;
		}
		if (ClipPlayer.IsPlaying())
		{
			return TRUE;
		}
		return (((LayerClipPlayer.IsPlaying()) || (AdditiveClipPlayer.IsPlaying())) ? TRUE : FALSE);
	}

	const ESkeletonAnimationClip* EAnimInstance::GetCurrentClip() const
	{
		if (BlendSpace)
		{
			return BlendSpaceNode.GetDominantClip();
		}
		return ClipPlayer.GetClip();
	}

	INT32 EAnimInstance::GetCurrentClipIndex() const
	{
		if (BlendSpace)
		{
			return -1;
		}
		return CurrentClipIndex;
	}

	FLOAT EAnimInstance::GetCurveValue(const EString& InName) const
	{
		const FAnimPose& OutputPose = Proxy.Graph.GetPose(OutputPoseIndex);
		return EAnimCurveMath::FindValue(OutputPose.Curves, InName);
	}

	void EAnimInstance::SetBaseClipInertializationEnabled(BOOL32 bInEnabled)
	{
		bBaseClipInertializationEnabled = bInEnabled;
		if ((bBaseClipInertializationEnabled == FALSE)
			&& ((bBaseClipInertiaPending != FALSE) || (BaseClipInertia.IsActive())))
		{
			// Turning the feature off mid-transition finishes on the current clip instead of
			// reviving a frozen linear crossfade.
			CancelCrossFade();
		}
	}

	BOOL32 EAnimInstance::IsBaseClipInertializationEnabled() const
	{
		return bBaseClipInertializationEnabled;
	}

	BOOL32 EAnimInstance::IsBaseClipInertializing() const
	{
		return BaseClipInertia.IsActive();
	}

	FLOAT EAnimInstance::GetBaseClipInertializationAlpha() const
	{
		return BaseClipInertia.GetAlpha();
	}

	BOOL32 EAnimInstance::SetBlendSpace(const EAnimBlendSpace* InBlendSpace)
	{
		if (!InBlendSpace)
		{
			ClearBlendSpace();
			return TRUE;
		}
		if (!Component)
		{
			return FALSE;
		}
		if (AnimGraph)
		{
			PE_LOG_LOG(EString(PE_TEXT("Animation: AnimGraph cleared because a blend space was bound.")));
			ClearAnimGraph();
		}
		// The blend space becomes the whole base pose; a single clip or a crossfade would
		// otherwise keep sampling underneath it.
		EndNotifyStates(ActiveBaseNotifyStates);
		ResetRootMotionState();
		ClipPlayer.Reset();
		CancelCrossFade();
		CurrentClipIndex = -1;

		BlendSpace = InBlendSpace;
		if (!BindBlendSpace())
		{
			BlendSpace = nullptr;
			BlendSpaceNode.Clear();
			BlendSpaceAnimationAssets.Empty();
			RefreshAnimationAssetHolders();
			return FALSE;
		}
		bPoseDirty = TRUE;
		RefreshAnimationAssetHolders();
		return TRUE;
	}

	void EAnimInstance::ClearBlendSpace()
	{
		BlendSpaceNode.Clear();
		BlendSpace = nullptr;
		BlendSpaceAnimationAssets.Empty();
		bPoseDirty = TRUE;
		RefreshAnimationAssetHolders();
	}

	const EAnimBlendSpace* EAnimInstance::GetBlendSpace() const
	{
		return BlendSpace;
	}

	BOOL32 EAnimInstance::HasBlendSpace() const
	{
		return ((BlendSpace != nullptr) ? TRUE : FALSE);
	}

	void EAnimInstance::SetBlendSpacePosition(FLOAT InX, FLOAT InY)
	{
		BlendSpaceNode.SetSamplePosition(InX, InY);
		if (BlendSpace)
		{
			bPoseDirty = TRUE;
		}
	}

	FLOAT EAnimInstance::GetBlendSpacePositionX() const
	{
		return BlendSpaceNode.GetSamplePositionX();
	}

	FLOAT EAnimInstance::GetBlendSpacePositionY() const
	{
		return BlendSpaceNode.GetSamplePositionY();
	}

	void EAnimInstance::SetBlendSpaceSyncPhases(BOOL32 bInEnabled)
	{
		BlendSpaceNode.SetSyncPhasesEnabled(bInEnabled);
		if (BlendSpace)
		{
			bPoseDirty = TRUE;
		}
	}

	BOOL32 EAnimInstance::IsBlendSpaceSyncPhasesEnabled() const
	{
		return BlendSpaceNode.IsSyncPhasesEnabled();
	}

	BOOL32 EAnimInstance::BindBlendSpace()
	{
		BlendSpaceNode.Clear();
		BlendSpaceAnimationAssets.Empty();
		if ((!BlendSpace) || (!Component))
		{
			return FALSE;
		}

		const ESkeletonAsset* SkeletonAsset = Component->GetSkeletonAsset();
		const ESkeleton* Skeleton = (SkeletonAsset ? SkeletonAsset->GetStoragedResource() : nullptr);
		if (!Skeleton)
		{
			return FALSE;
		}
		if (!BlendSpace->IsValid())
		{
			PE_LOG_WARN(EString(PE_TEXT("Animation: invalid blend space: ")) + BlendSpace->Name);
			return FALSE;
		}

		TArray<const ESkeletonAnimation*> SampleAnimations;
		SampleAnimations.SetNum(BlendSpace->Samples.Num());
		for (INT32 SampleIndex = 0; SampleIndex < BlendSpace->Samples.Num(); SampleIndex++)
		{
			const EString& AssetName = BlendSpace->GetSampleAnimationAssetName(SampleIndex);
			const ESkeletonAnimationAsset* LoadedAnimationAsset = nullptr;
			for (INT32 LoadedIndex = 0; LoadedIndex < BlendSpaceAnimationAssets.Num(); LoadedIndex++)
			{
				if (BlendSpaceAnimationAssets[LoadedIndex]
					&& (BlendSpaceAnimationAssets[LoadedIndex]->GetAssetName() == AssetName))
				{
					LoadedAnimationAsset = BlendSpaceAnimationAssets[LoadedIndex];
					break;
				}
			}
			if (!LoadedAnimationAsset)
			{
				if (!(EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
					EBaseSettings::ENGINE_ANIMATION_PATH, AssetName, LoadedAnimationAsset))
					|| (!LoadedAnimationAsset))
				{
					PE_LOG_WARN(EString(PE_TEXT("Animation: blend space sample asset missing: ")) + AssetName
						+ EString(PE_TEXT(" (blend space '")) + BlendSpace->Name + EString(PE_TEXT("')")));
					return FALSE;
				}
				BlendSpaceAnimationAssets.Add(LoadedAnimationAsset);
			}
			SampleAnimations[SampleIndex] = LoadedAnimationAsset->GetStoragedResource();
		}

		BlendSpaceNode.SetBoneContainer(Proxy.BoneContainer.IsValid() ? &Proxy.BoneContainer : nullptr);
		if (!BlendSpaceNode.SetBlendSpace(BlendSpace, Skeleton, SampleAnimations))
		{
			PE_LOG_WARN(EString(PE_TEXT("Animation: blend space samples did not bind: ")) + BlendSpace->Name);
			return FALSE;
		}
		return TRUE;
	}

	BOOL32 EAnimInstance::SetAnimationLayer(const EString& InClipName, const TArray<EString>& InBoneNames
		, FLOAT InWeight, EAnimationLoopMode InLoopMode)
	{
		if (InClipName.Length() <= 0u)
		{
			ClearAnimationLayer();
			return TRUE;
		}
		if (AnimGraph)
		{
			PE_LOG_LOG(EString(PE_TEXT("Animation: AnimGraph cleared because a layer was set.")));
			ClearAnimGraph();
		}
		LayerClipName = InClipName;
		LayerBoneNames = InBoneNames;
		LayerWeight = EMath::Clamp(InWeight, 0.0f, 1.0f);
		LayerLoopMode = InLoopMode;
		if (!BindAnimationLayer())
		{
			PE_LOG_WARN(EString(PE_TEXT("Animation: layer clip or bone mask did not bind: ")) + InClipName);
			ClearAnimationLayer();
			return FALSE;
		}
		bPoseDirty = TRUE;
		return TRUE;
	}

	void EAnimInstance::ClearAnimationLayer()
	{
		LayerClipName = EString();
		LayerBoneNames.Empty();
		LayerBoneWeights.Empty();
		LayerWeight = 1.0f;
		LayerPlayRate = 1.0f;
		LayerLoopMode = ANIMATION_LOOP_REPEAT;
		LayerClipPlayer.Reset();
		LayeredBlendNode.SetBoneWeights(LayerBoneWeights);
		LayeredBlendNode.SetLayerWeight(1.0f);
		bPoseDirty = TRUE;
	}

	void EAnimInstance::SetAnimationLayerWeight(FLOAT InWeight)
	{
		LayerWeight = EMath::Clamp(InWeight, 0.0f, 1.0f);
		bPoseDirty = TRUE;
	}

	BOOL32 EAnimInstance::HasAnimationLayer() const
	{
		return (((LayerClipPlayer.GetClip() != nullptr) && (LayerBoneWeights.Num() > 0)) ? TRUE : FALSE);
	}

	FLOAT EAnimInstance::GetAnimationLayerWeight() const
	{
		return LayerWeight;
	}

	BOOL32 EAnimInstance::BindAnimationLayer()
	{
		LayerClipPlayer.Reset();
		LayerBoneWeights.Empty();
		LayeredBlendNode.SetBoneWeights(LayerBoneWeights);
		if (LayerClipName.Length() <= 0u)
		{
			return TRUE;
		}
		if ((!Proxy.Binding.IsValid()) || (!Proxy.Binding.GetSkeleton()))
		{
			return FALSE;
		}
		const ESkeletonAnimation* Animation = Proxy.Binding.GetAnimation();
		if (!Animation)
		{
			return FALSE;
		}
		INT32 ClipIndex = -1;
		if (!Animation->GetAnimationClipMapping().FindValue(LayerClipName, ClipIndex))
		{
			return FALSE;
		}
		const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(ClipIndex);
		if (!Clip)
		{
			return FALSE;
		}

		FAnimBoneMask Mask;
		Mask.Name = LayerClipName;
		Mask.BoneNames = LayerBoneNames;
		Mask.Weight = 1.0f;
		const BOOL32 bMaskCompiled = (Proxy.BoneContainer.IsValid()
			? Mask.Compile(*Proxy.Binding.GetSkeleton(), Proxy.BoneContainer, LayerBoneWeights)
			: Mask.Compile(*Proxy.Binding.GetSkeleton(), LayerBoneWeights));
		if (!bMaskCompiled)
		{
			LayerBoneWeights.Empty();
			LayeredBlendNode.SetBoneWeights(LayerBoneWeights);
			return FALSE;
		}

		LayeredBlendNode.SetBoneWeights(LayerBoneWeights);
		LayerClipPlayer.SetClip(Clip, ClipIndex);
		LayerClipPlayer.SetLoopMode(LayerLoopMode);
		LayerClipPlayer.SetPlayRate(LayerPlayRate);
		LayerClipPlayer.Play();
		return TRUE;
	}

	BOOL32 EAnimInstance::SetAdditiveAnimationLayer(const EString& InClipName, const EString& InReferenceClipName
		, const TArray<EString>& InBoneNames, FLOAT InWeight)
	{
		if (InClipName.Length() <= 0u)
		{
			ClearAdditiveAnimationLayer();
			return TRUE;
		}
		if (AnimGraph)
		{
			PE_LOG_LOG(EString(PE_TEXT("Animation: AnimGraph cleared because an additive layer was set.")));
			ClearAnimGraph();
		}
		AdditiveClipName = InClipName;
		AdditiveReferenceClipName = InReferenceClipName;
		AdditiveBoneNames = InBoneNames;
		AdditiveWeight = EMath::Clamp(InWeight, 0.0f, 1.0f);
		if (!BindAdditiveAnimationLayer())
		{
			PE_LOG_WARN(EString(PE_TEXT("Animation: additive clip, reference or bone mask did not bind: "))
				+ InClipName);
			ClearAdditiveAnimationLayer();
			return FALSE;
		}
		bPoseDirty = TRUE;
		return TRUE;
	}

	void EAnimInstance::ClearAdditiveAnimationLayer()
	{
		AdditiveClipName = EString();
		AdditiveReferenceClipName = EString();
		AdditiveBoneNames.Empty();
		AdditiveBoneWeights.Empty();
		AdditiveWeight = 1.0f;
		AdditivePlayRate = 1.0f;
		AdditiveClipPlayer.Reset();
		AdditiveReferenceClipPlayer.Reset();
		AdditiveApplyNode.SetBoneWeights(AdditiveBoneWeights);
		AdditiveApplyNode.SetWeight(1.0f);
		bPoseDirty = TRUE;
	}

	void EAnimInstance::SetAdditiveAnimationLayerWeight(FLOAT InWeight)
	{
		AdditiveWeight = EMath::Clamp(InWeight, 0.0f, 1.0f);
		bPoseDirty = TRUE;
	}

	BOOL32 EAnimInstance::HasAdditiveAnimationLayer() const
	{
		return (((AdditiveClipPlayer.GetClip() != nullptr) && (AdditiveBoneWeights.Num() > 0)) ? TRUE : FALSE);
	}

	FLOAT EAnimInstance::GetAdditiveAnimationLayerWeight() const
	{
		return AdditiveWeight;
	}

	BOOL32 EAnimInstance::BindAdditiveAnimationLayer()
	{
		AdditiveClipPlayer.Reset();
		AdditiveReferenceClipPlayer.Reset();
		AdditiveBoneWeights.Empty();
		AdditiveApplyNode.SetBoneWeights(AdditiveBoneWeights);
		if (AdditiveClipName.Length() <= 0u)
		{
			return TRUE;
		}
		if ((!Proxy.Binding.IsValid()) || (!Proxy.Binding.GetSkeleton()))
		{
			return FALSE;
		}
		const ESkeletonAnimation* Animation = Proxy.Binding.GetAnimation();
		if (!Animation)
		{
			return FALSE;
		}

		INT32 ClipIndex = -1;
		if (!Animation->GetAnimationClipMapping().FindValue(AdditiveClipName, ClipIndex))
		{
			return FALSE;
		}
		const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(ClipIndex);
		if (!Clip)
		{
			return FALSE;
		}

		const ESkeletonAnimationClip* ReferenceClip = nullptr;
		INT32 ReferenceClipIndex = -1;
		if (AdditiveReferenceClipName.Length() > 0u)
		{
			if (!Animation->GetAnimationClipMapping().FindValue(AdditiveReferenceClipName, ReferenceClipIndex))
			{
				return FALSE;
			}
			ReferenceClip = Animation->GetAnimationClip(ReferenceClipIndex);
			if (!ReferenceClip)
			{
				return FALSE;
			}
		}

		FAnimBoneMask Mask;
		Mask.Name = AdditiveClipName;
		Mask.BoneNames = AdditiveBoneNames;
		Mask.Weight = 1.0f;
		const BOOL32 bMaskCompiled = (Proxy.BoneContainer.IsValid()
			? Mask.Compile(*Proxy.Binding.GetSkeleton(), Proxy.BoneContainer, AdditiveBoneWeights)
			: Mask.Compile(*Proxy.Binding.GetSkeleton(), AdditiveBoneWeights));
		if (!bMaskCompiled)
		{
			AdditiveBoneWeights.Empty();
			AdditiveApplyNode.SetBoneWeights(AdditiveBoneWeights);
			return FALSE;
		}
		AdditiveApplyNode.SetBoneWeights(AdditiveBoneWeights);

		AdditiveClipPlayer.SetClip(Clip, ClipIndex);
		AdditiveClipPlayer.SetLoopMode(ANIMATION_LOOP_REPEAT);
		AdditiveClipPlayer.SetPlayRate(AdditivePlayRate);
		AdditiveClipPlayer.Play();
		if (ReferenceClip)
		{
			// The reference is a pose, not a timeline: sample it at zero and leave it paused.
			AdditiveReferenceClipPlayer.SetClip(ReferenceClip, ReferenceClipIndex);
			AdditiveReferenceClipPlayer.SetLoopMode(ANIMATION_LOOP_ONCE);
			AdditiveReferenceClipPlayer.SetPositionSeconds(0.0f);
			AdditiveReferenceClipPlayer.Pause();
		}
		return TRUE;
	}

	BOOL32 EAnimInstance::IsAnimationLayerActive() const
	{
		return ((HasAnimationLayer()) && (LayerWeight > 1.0e-5f)) ? TRUE : FALSE;
	}

	BOOL32 EAnimInstance::IsAdditiveAnimationLayerActive() const
	{
		return ((HasAdditiveAnimationLayer()) && (AdditiveWeight > 1.0e-5f)) ? TRUE : FALSE;
	}

	void EAnimInstance::SetAimOffsetEnabled(BOOL32 bInEnabled)
	{
		if ((bInEnabled != FALSE) && (AnimGraph))
		{
			PE_LOG_LOG(EString(PE_TEXT("Animation: AnimGraph cleared because the fixed aim offset was enabled.")));
			ClearAnimGraph();
		}
		bAimOffsetEnabled = ((bInEnabled != FALSE) ? TRUE : FALSE);
		bPoseDirty = TRUE;
	}

	BOOL32 EAnimInstance::IsAimOffsetEnabled() const
	{
		return bAimOffsetEnabled;
	}

	void EAnimInstance::SetAimOffsetWeight(FLOAT InWeight)
	{
		AimOffsetWeight = EMath::Clamp(InWeight, 0.0f, 1.0f);
		AimOffsetNode.SetWeight(AimOffsetWeight);
		bPoseDirty = TRUE;
	}

	FLOAT EAnimInstance::GetAimOffsetWeight() const
	{
		return AimOffsetWeight;
	}

	void EAnimInstance::SetAimOffsetAngles(FLOAT InYawDegrees, FLOAT InPitchDegrees)
	{
		AimOffsetYaw = InYawDegrees;
		AimOffsetPitch = InPitchDegrees;
		AimOffsetNode.SetAngles(AimOffsetYaw, AimOffsetPitch);
		bPoseDirty = TRUE;
	}

	FLOAT EAnimInstance::GetAimOffsetYaw() const
	{
		return AimOffsetYaw;
	}

	FLOAT EAnimInstance::GetAimOffsetPitch() const
	{
		return AimOffsetPitch;
	}

	void EAnimInstance::SetAimOffsetBone(const EString& InBoneName)
	{
		AimOffsetBoneName = InBoneName;
		ResolveAimOffsetChain();
		bPoseDirty = TRUE;
	}

	EString EAnimInstance::GetAimOffsetBone() const
	{
		return AimOffsetBoneName;
	}

	void EAnimInstance::SetAimOffsetChainLength(INT32 InLength)
	{
		AimOffsetChainLength = EMath::Clamp(InLength, 1, 16);
		ResolveAimOffsetChain();
		bPoseDirty = TRUE;
	}

	INT32 EAnimInstance::GetAimOffsetChainLength() const
	{
		return AimOffsetChainLength;
	}

	void EAnimInstance::ResolveAimOffsetChain()
	{
		AimOffsetChain.Empty();
		AimOffsetChainWeights.Empty();
		FAimOffsetSettings Settings;
		Settings.YawDegrees = AimOffsetYaw;
		Settings.PitchDegrees = AimOffsetPitch;
		const ESkeleton* SkeletonPtr = (Proxy.Binding.IsValid() ? Proxy.Binding.GetSkeleton() : nullptr);
		if ((!SkeletonPtr) && (Component))
		{
			const ESkeletonAsset* SkeletonAsset = Component->GetSkeletonAsset();
			SkeletonPtr = (SkeletonAsset ? SkeletonAsset->GetStoragedResource() : nullptr);
		}
		if ((!SkeletonPtr) || (AimOffsetBoneName.Length() <= 0u))
		{
			AimOffsetNode.SetSettings(Settings, AimOffsetWeight);
			return;
		}

		const ESkeleton& Skeleton = *SkeletonPtr;
		const ESkeleton::EBonePart& Bones = Skeleton.GetBonePart();
		USHORT TargetBoneIndex = 0u;
		if (!Skeleton.GetBoneMapping().FindValue(AimOffsetBoneName, TargetBoneIndex)
			|| (static_cast<INT32>(TargetBoneIndex) >= Bones.Num()))
		{
			AimOffsetNode.SetSettings(Settings, AimOffsetWeight);
			return;
		}

		TArray<INT32> ReverseChain;
		INT32 CurrentBoneIndex = static_cast<INT32>(TargetBoneIndex);
		while ((CurrentBoneIndex >= 0) && (CurrentBoneIndex < Bones.Num())
			&& (ReverseChain.Num() < AimOffsetChainLength))
		{
			ReverseChain.Add(CurrentBoneIndex);
			const SHORT ParentIndex = Bones[CurrentBoneIndex].Parent;
			CurrentBoneIndex = static_cast<INT32>(ParentIndex);
		}
		if (ReverseChain.Num() <= 0)
		{
			AimOffsetNode.SetSettings(Settings, AimOffsetWeight);
			return;
		}

		// The node applies root first; the settings weights distribute the total angle evenly.
		const FLOAT BoneWeight = 1.0f / static_cast<FLOAT>(ReverseChain.Num());
		for (INT32 ChainIndex = ReverseChain.Num() - 1; ChainIndex >= 0; ChainIndex--)
		{
			AimOffsetChain.Add(ReverseChain[ChainIndex]);
			AimOffsetChainWeights.Add(BoneWeight);
		}
		Settings.BoneIndices = AimOffsetChain;
		Settings.BoneWeights = AimOffsetChainWeights;
		AimOffsetNode.SetSettings(Settings, AimOffsetWeight);
	}

	void EAnimInstance::UpdateAimOffsetSettings()
	{
		AimOffsetNode.SetAngles(AimOffsetYaw, AimOffsetPitch);
		AimOffsetNode.SetWeight(AimOffsetWeight);
	}

	BOOL32 EAnimInstance::IsAimOffsetActive() const
	{
		return (((bAimOffsetEnabled) && (AimOffsetWeight > 1.0e-5f))
			&& (AimOffsetChain.Num() > 0)
			&& ((EMath::Abs(AimOffsetYaw) > 1.0e-4f) || (EMath::Abs(AimOffsetPitch) > 1.0e-4f))) ? TRUE : FALSE;
	}

	BOOL32 EAnimInstance::SetAnimGraph(const EAnimGraph* InAnimGraph)
	{
		if (!InAnimGraph)
		{
			ClearAnimGraph();
			return TRUE;
		}
		if ((!Component) || (!InAnimGraph->IsValid()))
		{
			return FALSE;
		}

		// The graph owns the base/layer/additive/aim stages; the fixed controllers cannot
		// drive the same pose at the same time.
		ClearBlendSpace();
		ClearAnimationLayer();
		ClearAdditiveAnimationLayer();
		bAimOffsetEnabled = FALSE;
		AimOffsetChain.Empty();
		AimOffsetChainWeights.Empty();
		AimOffsetNode.SetSettings(FAimOffsetSettings(), 1.0f);

		Proxy.Parameters.Initialize(InAnimGraph->Parameters);
		AnimGraph = InAnimGraph;
		if (!BindAnimGraph())
		{
			AnimGraph = nullptr;
			AnimGraphRuntime.Clear();
			ExternalPoseNode.SetExternalPose(nullptr);
			Proxy.Parameters.Reset();
			return FALSE;
		}
		bPoseDirty = TRUE;
		return TRUE;
	}

	void EAnimInstance::ClearAnimGraph()
	{
		AnimGraphGeneration += 1u;
		ClearGraphNotifyStates();
		AnimGraphRuntime.Clear();
		ExternalPoseNode.SetExternalPose(nullptr);
		AnimGraph = nullptr;
		Proxy.Parameters.Reset();
		bPoseDirty = TRUE;
	}

	const EAnimGraph* EAnimInstance::GetAnimGraph() const
	{
		return AnimGraph;
	}

	BOOL32 EAnimInstance::HasAnimGraph() const
	{
		return ((AnimGraph != nullptr) ? TRUE : FALSE);
	}

	EAnimStateMachineInstance* EAnimInstance::GetGraphStateMachineInstance() const
	{
		return AnimGraphRuntime.GetFirstStateMachineInstance();
	}

	void EAnimInstance::SetRetargetSourcePose(const ESkeleton* InSkeleton, const FAnimPose& InPose)
	{
		GraphRetargetSourceSkeleton = InSkeleton;
		GraphRetargetSourcePose = InPose;
		GraphRetargetSourcePoseVersion += 1u;
		GraphExternalContext.RetargetSourcePose.Skeleton = GraphRetargetSourceSkeleton;
		GraphExternalContext.RetargetSourcePose.Version = GraphRetargetSourcePoseVersion;
	}

	void EAnimInstance::ClearRetargetSourcePose()
	{
		GraphRetargetSourceSkeleton = nullptr;
		GraphRetargetSourcePose = FAnimPose();
		GraphRetargetSourcePoseVersion += 1u;
		GraphExternalContext.RetargetSourcePose.Skeleton = nullptr;
		GraphExternalContext.RetargetSourcePose.Version = GraphRetargetSourcePoseVersion;
	}

	BOOL32 EAnimInstance::HasRetargetSourcePose() const
	{
		return ((GraphRetargetSourceSkeleton) && (GraphRetargetSourcePose.GetBoneNum() > 0)) ? TRUE : FALSE;
	}

#if ENGINE_EDITOR_ONLY
	void EAnimInstance::SetPreviewSkeletonOverride(const EString& InSkeletonName, const ESkeleton* InSkeleton)
	{
		AnimGraphRuntime.SetSkeletonOverride(InSkeletonName, InSkeleton);
	}

	void EAnimInstance::SetPreviewRetargetOverride(const EString& InAssetName, const EAnimRetarget* InRetarget)
	{
		AnimGraphRuntime.SetRetargetAssetOverride(InAssetName, InRetarget);
	}

	void EAnimInstance::SetPreviewAnimationOverride(const EString& InAssetName, const ESkeletonAnimation* InAnimation)
	{
		AnimGraphRuntime.SetAnimationAssetOverride(InAssetName, InAnimation);
	}

	void EAnimInstance::ClearPreviewGraphOverrides()
	{
		AnimGraphRuntime.ClearOverrides();
	}
#endif

	void EAnimInstance::SetMotionMatchingInput(const Vector3& InDesiredVelocityLocal
		, FLOAT InDesiredYawRate)
	{
		BuildDesiredTrajectory(InDesiredVelocityLocal, MotionMatchingTrajectory, InDesiredYawRate);
		bMotionMatchingInputValid = TRUE;
		GraphExternalContext.MotionMatchingTrajectory = &MotionMatchingTrajectory;
	}

	void EAnimInstance::ClearMotionMatchingInput()
	{
		MotionMatchingTrajectory.Samples.Empty();
		MotionMatchingTrajectory.Version += 1u;
		bMotionMatchingInputValid = FALSE;
		GraphExternalContext.MotionMatchingTrajectory = nullptr;
	}

	void EAnimInstance::SetMotionMatchingIntent(const FMotionMatchingIntent& InIntent)
	{
		GraphExternalContext.MotionMatchingIntent = InIntent;
		GraphExternalContext.bMotionMatchingIntentValid = TRUE;
	}

	void EAnimInstance::ClearMotionMatchingIntent()
	{
		GraphExternalContext.MotionMatchingIntent = FMotionMatchingIntent();
		GraphExternalContext.bMotionMatchingIntentValid = FALSE;
	}

	BOOL32 EAnimInstance::HasMotionMatchingIntent() const
	{
		return GraphExternalContext.bMotionMatchingIntentValid;
	}

	BOOL32 EAnimInstance::HasMotionMatchingInput() const
	{
		return ((bMotionMatchingInputValid != FALSE) && (MotionMatchingTrajectory.Samples.Num() > 0)) ? TRUE : FALSE;
	}

	const FAnimTrajectory& EAnimInstance::GetMotionMatchingTrajectory() const
	{
		return MotionMatchingTrajectory;
	}

	void EAnimInstance::SetMotionMatchingWeightOverride(const FMotionDatabaseFeatureWeights& InWeights)
	{
		MotionMatchingWeightOverride = InWeights;
		bMotionMatchingWeightOverrideValid = TRUE;
		GraphExternalContext.MotionMatchingWeightOverride = &MotionMatchingWeightOverride;
	}

	void EAnimInstance::ClearMotionMatchingWeightOverride()
	{
		bMotionMatchingWeightOverrideValid = FALSE;
		MotionMatchingWeightOverride = FMotionDatabaseFeatureWeights();
		GraphExternalContext.MotionMatchingWeightOverride = nullptr;
	}

	BOOL32 EAnimInstance::HasMotionMatchingWeightOverride() const
	{
		return bMotionMatchingWeightOverrideValid;
	}

	void EAnimInstance::SetMotionMatchingFootLockWeight(FLOAT InWeight)
	{
		GraphExternalContext.MotionMatchingFootLockWeightOverride = EMath::Clamp(InWeight, 0.0f, 1.0f);
	}

	void EAnimInstance::ClearMotionMatchingFootLockWeight()
	{
		GraphExternalContext.MotionMatchingFootLockWeightOverride = -1.0f;
	}

	BOOL32 EAnimInstance::HasMotionMatchingFootLockOverride() const
	{
		return (GraphExternalContext.MotionMatchingFootLockWeightOverride >= 0.0f) ? TRUE : FALSE;
	}

	BOOL32 EAnimInstance::GetMotionMatchingDebugSnapshot(FMotionMatchingDebugSnapshot& OutSnapshot) const
	{
		const FAnimNode_GraphMotionMatching* Node = AnimGraphRuntime.GetFirstMotionMatchingNode();
		return (Node ? Node->GetDebugSnapshot(OutSnapshot) : FALSE);
	}

	BOOL32 EAnimInstance::BindAnimGraph()
	{
		AnimGraphGeneration += 1u;
		ClearGraphNotifyStates();
		AnimGraphRuntime.Clear();
		ExternalPoseNode.SetExternalPose(nullptr);
		if ((!AnimGraph) || (!Component))
		{
			return FALSE;
		}
		const ESkeletonAsset* SkeletonAsset = Component->GetSkeletonAsset();
		const ESkeleton* Skeleton = (SkeletonAsset ? SkeletonAsset->GetStoragedResource() : nullptr);
		if (!Skeleton)
		{
			return FALSE;
		}

		EString Error;
		if (!AnimGraphRuntime.Build(AnimGraph, Skeleton, Proxy.Binding, Proxy.Parameters, Error
			, &Proxy.BoneContainer, nullptr, nullptr, &GraphExternalContext))
		{
			PE_LOG_WARN(EString(PE_TEXT("Animation: AnimGraph did not compile: ")) + AnimGraph->Name
				+ EString(PE_TEXT(" (")) + Error + EString(PE_TEXT(")")));
			AnimGraphRuntime.Clear();
			return FALSE;
		}
		return TRUE;
	}

	void EAnimInstance::SetAnimationBoneLODDepth(INT32 InDepth)
	{
		const INT32 ClampedDepth = EMath::Max(InDepth, 0);
		if ((AnimationBoneLODDepth == ClampedDepth)
			&& (Proxy.Binding.GetBoneLODDepth() == ClampedDepth))
		{
			return;
		}
		AnimationBoneLODDepth = ClampedDepth;
		Proxy.Binding.SetBoneLODDepth(AnimationBoneLODDepth);
		BlendSpaceNode.SetBoneLODDepth(AnimationBoneLODDepth);
		AnimGraphRuntime.SetBoneLODDepth(AnimationBoneLODDepth);
		if (Proxy.Binding.IsValid())
		{
			RebuildBoneContainer();
			// The root bone is depth 0 and remains active at every valid LOD level. Rebuilding the
			// container must not throw away root-motion history and create a one-frame hitch.
		}
		bPoseDirty = TRUE;
	}

	INT32 EAnimInstance::GetAnimationBoneLODDepth() const
	{
		return AnimationBoneLODDepth;
	}

	BOOL32 EAnimInstance::SetFloat(const EString& InName, FLOAT InValue)
	{
		const BOOL32 bHasOwner = ((AnimGraph != nullptr) ? TRUE : FALSE);
		const BOOL32 bSet = ((bHasOwner && Proxy.Parameters.SetFloat(InName, InValue)) ? TRUE : FALSE);
		if ((bSet) && (AnimGraph))
		{
			// A graph has no transition to wake it up; a parameter write itself must request the
			// next pose even on a paused/zero-delta frame.
			bPoseDirty = TRUE;
		}
		return bSet;
	}

	BOOL32 EAnimInstance::SetBool(const EString& InName, BOOL32 InValue)
	{
		const BOOL32 bHasOwner = ((AnimGraph != nullptr) ? TRUE : FALSE);
		const BOOL32 bSet = ((bHasOwner && Proxy.Parameters.SetBool(InName, InValue)) ? TRUE : FALSE);
		if ((bSet) && (AnimGraph))
		{
			bPoseDirty = TRUE;
		}
		return bSet;
	}

	BOOL32 EAnimInstance::SetTrigger(const EString& InName)
	{
		const BOOL32 bHasOwner = ((AnimGraph != nullptr) ? TRUE : FALSE);
		const BOOL32 bSet = ((bHasOwner && Proxy.Parameters.SetTrigger(InName)) ? TRUE : FALSE);
		if ((bSet) && (AnimGraph))
		{
			bPoseDirty = TRUE;
		}
		return bSet;
	}

	BOOL32 EAnimInstance::SetVector(const EString& InName, const Vector3& InValue)
	{
		const BOOL32 bHasOwner = ((AnimGraph != nullptr) ? TRUE : FALSE);
		const BOOL32 bSet = ((bHasOwner && Proxy.Parameters.SetVector(InName, InValue)) ? TRUE : FALSE);
		if ((bSet) && (AnimGraph))
		{
			bPoseDirty = TRUE;
		}
		return bSet;
	}

	BOOL32 EAnimInstance::SetEnum(const EString& InName, INT32 InValue)
	{
		const BOOL32 bHasOwner = ((AnimGraph != nullptr) ? TRUE : FALSE);
		const BOOL32 bSet = ((bHasOwner && Proxy.Parameters.SetEnum(InName, InValue)) ? TRUE : FALSE);
		if ((bSet) && (AnimGraph))
		{
			bPoseDirty = TRUE;
		}
		return bSet;
	}

	FLOAT EAnimInstance::GetFloat(const EString& InName) const
	{
		if (!AnimGraph)
		{
			return 0.0f;
		}
		return Proxy.Parameters.GetFloat(Proxy.Parameters.FindIndex(InName));
	}

	BOOL32 EAnimInstance::GetBool(const EString& InName) const
	{
		if (!AnimGraph)
		{
			return FALSE;
		}
		return Proxy.Parameters.GetBool(Proxy.Parameters.FindIndex(InName));
	}

	Vector3 EAnimInstance::GetVector(const EString& InName) const
	{
		if (!AnimGraph)
		{
			return Vector3::Zero();
		}
		return Proxy.Parameters.GetVector(Proxy.Parameters.FindIndex(InName));
	}

	INT32 EAnimInstance::GetEnum(const EString& InName) const
	{
		if (!AnimGraph)
		{
			return 0;
		}
		return Proxy.Parameters.GetEnum(Proxy.Parameters.FindIndex(InName));
	}

	BOOL32 EAnimInstance::HasAnimationParameters() const
	{
		return (((AnimGraph != nullptr) && (!Proxy.Parameters.IsEmpty())) ? TRUE : FALSE);
	}

	FAnimInstanceProxy& EAnimInstance::GetProxy()
	{
		return Proxy;
	}

	const FAnimInstanceProxy& EAnimInstance::GetProxy() const
	{
		return Proxy;
	}

	void EAnimInstance::SetTwoBoneIKEnabled(BOOL32 bInEnabled)
	{
		bTwoBoneIKEnabled = ((bInEnabled != FALSE) ? TRUE : FALSE);
		if (!bTwoBoneIKEnabled)
		{
			TwoBoneIKNode.SetEnabled(FALSE);
		}
	}

	BOOL32 EAnimInstance::IsTwoBoneIKEnabled() const
	{
		return bTwoBoneIKEnabled;
	}

	void EAnimInstance::SetTwoBoneIKWeight(FLOAT InWeight)
	{
		TwoBoneIKWeight = EMath::Clamp(InWeight, 0.0f, 1.0f);
	}

	FLOAT EAnimInstance::GetTwoBoneIKWeight() const
	{
		return TwoBoneIKWeight;
	}

	void EAnimInstance::SetTwoBoneIKUpperBone(const EString& InBoneName)
	{
		TwoBoneIKUpperBoneName = InBoneName;
		ResolveTwoBoneIKBones();
	}

	void EAnimInstance::SetTwoBoneIKLowerBone(const EString& InBoneName)
	{
		TwoBoneIKLowerBoneName = InBoneName;
		ResolveTwoBoneIKBones();
	}

	void EAnimInstance::SetTwoBoneIKEndBone(const EString& InBoneName)
	{
		TwoBoneIKEndBoneName = InBoneName;
		ResolveTwoBoneIKBones();
	}

	EString EAnimInstance::GetTwoBoneIKUpperBone() const
	{
		return TwoBoneIKUpperBoneName;
	}

	EString EAnimInstance::GetTwoBoneIKLowerBone() const
	{
		return TwoBoneIKLowerBoneName;
	}

	EString EAnimInstance::GetTwoBoneIKEndBone() const
	{
		return TwoBoneIKEndBoneName;
	}

	void EAnimInstance::SetTwoBoneIKTarget(const Vector3& InWorldLocation)
	{
		TwoBoneIKTargetWorld = InWorldLocation;
	}

	void EAnimInstance::SetTwoBoneIKPole(const Vector3& InWorldLocation)
	{
		TwoBoneIKPoleWorld = InWorldLocation;
	}

	Vector3 EAnimInstance::GetTwoBoneIKTarget() const
	{
		return TwoBoneIKTargetWorld;
	}

	Vector3 EAnimInstance::GetTwoBoneIKPole() const
	{
		return TwoBoneIKPoleWorld;
	}

	void EAnimInstance::ResolveTwoBoneIKBones()
	{
		TwoBoneIKUpperBoneIndex = -1;
		TwoBoneIKLowerBoneIndex = -1;
		TwoBoneIKEndBoneIndex = -1;
		if (!Proxy.Binding.IsValid())
		{
			return;
		}
		const ESkeleton* Skeleton = Proxy.Binding.GetSkeleton();
		if (!Skeleton)
		{
			return;
		}
		const TMap<EString, USHORT>& BoneMapping = Skeleton->GetBoneMapping();
		auto ResolveBone = [&BoneMapping](const EString& InName) -> INT32
		{
			USHORT BoneIndex = 0u;
			if ((InName.Length() > 0u) && (BoneMapping.FindValue(InName, BoneIndex)))
			{
				return static_cast<INT32>(BoneIndex);
			}
			return -1;
		};
		TwoBoneIKUpperBoneIndex = ResolveBone(TwoBoneIKUpperBoneName);
		TwoBoneIKLowerBoneIndex = ResolveBone(TwoBoneIKLowerBoneName);
		TwoBoneIKEndBoneIndex = ResolveBone(TwoBoneIKEndBoneName);
	}

	void EAnimInstance::UpdateTwoBoneIKSettings()
	{
		TwoBoneIKNode.SetEnabled(FALSE);
		GraphExternalContext.bTwoBoneIKValid = FALSE;
		if ((!bTwoBoneIKEnabled) || (TwoBoneIKWeight <= 1.0e-4f) || (!Component) || (!Proxy.Binding.IsValid()))
		{
			return;
		}
		if ((TwoBoneIKUpperBoneIndex < 0) || (TwoBoneIKLowerBoneIndex < 0) || (TwoBoneIKEndBoneIndex < 0))
		{
			return;
		}

		// Gameplay targets are world-space; the pose graph works in component-local space.
		const Matrix4x4 WorldToLocal = Component->GetWorldTransform().ToMatrix().Inverse();
		FTwoBoneIKSettings Settings;
		Settings.UpperBoneIndex = TwoBoneIKUpperBoneIndex;
		Settings.LowerBoneIndex = TwoBoneIKLowerBoneIndex;
		Settings.EndBoneIndex = TwoBoneIKEndBoneIndex;
		Settings.TargetLocation = Matrix4x4TransformPosition(WorldToLocal, TwoBoneIKTargetWorld);
		Settings.PoleLocation = Matrix4x4TransformPosition(WorldToLocal, TwoBoneIKPoleWorld);
		TwoBoneIKNode.SetSettings(Settings, TwoBoneIKWeight);
		TwoBoneIKNode.SetEnabled(TRUE);
		GraphExternalContext.TwoBoneIKSettings = Settings;
		GraphExternalContext.TwoBoneIKWeight = TwoBoneIKWeight;
		GraphExternalContext.bTwoBoneIKValid = TRUE;
	}

	void EAnimInstance::UpdateFootGroundSamples()
	{
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			GraphExternalContext.FootGround[FootIndex] = FAnimFootGroundSample();
		}
		FAnimNode_GraphMotionMatching* Node = AnimGraphRuntime.GetFirstMotionMatchingNode();
		if ((!Node) || (!Node->WantsFootGroundSamples()) || (!Component) || (!Proxy.Binding.IsValid()))
		{
			return;
		}
		const ESkeletonBoneMemoryPool& Pool = Component->GetBoneMemoryPool();
		const Matrix4x4 WorldMatrix = Component->GetWorldTransform().ToMatrix();
		const Matrix4x4 WorldToLocal = WorldMatrix.Inverse();
		PWorld* World = Component->GetWorld();
		const Vector3 WorldUp = (World ? World->GetUpVector() : Vector3::YVector());
		const FLOAT TraceDistance = EMath::Max(Node->GetFootGroundTraceDistance(), 1.0f);
		const TArray<Matrix4x4>& CompactMatrices = Pool.GetCompactBoneToRootTransforms();
		const BOOL32 bUseCompact = ((Proxy.BoneContainer.IsValid())
			&& (CompactMatrices.Num() > 0)
			&& (Pool.HasValidCompactPose(Proxy.BoneContainer.GetVersion(), Proxy.BoneContainer.GetBoneNum())))
			? TRUE : FALSE;

		FPhysicsBroadPhaseLayerFilter BroadPhaseFilter(BroadPhaseLayers::NON_MOVING);
		FPhysicsQueryLayerFilter LayerFilter(Layers::NON_MOVING);
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			const INT32 FootBone = Node->GetFootBoneIndex(FootIndex);
			if (FootBone < 0)
			{
				continue;
			}
			Matrix4x4 BoneMatrix = Matrix4x4::Identity();
			BOOL32 bHasBone = FALSE;
			if (bUseCompact != FALSE)
			{
				const INT32 CompactIndex = Proxy.BoneContainer.GetCompactBoneIndex(FootBone);
				if ((CompactIndex >= 0) && (CompactIndex < CompactMatrices.Num()))
				{
					BoneMatrix = CompactMatrices[CompactIndex];
					bHasBone = TRUE;
				}
			}
			else
			{
				const TArray<Matrix4x4>& DenseMatrices = Pool.GetBoneToRootTransforms();
				if ((FootBone >= 0) && (FootBone < DenseMatrices.Num()))
				{
					BoneMatrix = DenseMatrices[FootBone];
					bHasBone = TRUE;
				}
			}
			if (bHasBone == FALSE)
			{
				continue;
			}
			const Matrix4x4 Bone = BoneMatrix.Transpose();
			const Vector3 LocalFoot(Bone._41, Bone._42, Bone._43);
			const Vector3 WorldFoot = Matrix4x4TransformPosition(WorldMatrix, LocalFoot);
			const Vector3 RayOrigin = WorldFoot + WorldUp * (TraceDistance * 0.5f);
			FRayCastHit Hit;
			if (!FPhysicsManager::RaycastSingle(RayOrigin, -WorldUp, TraceDistance, Hit
				, BroadPhaseFilter, LayerFilter))
			{
				continue;
			}
			const Vector3 LocalHit = Matrix4x4TransformPosition(WorldToLocal, Hit.HitPosition);
			const Vector4 LocalNormal4 = Matrix4x4TransformVector(WorldToLocal
				, Vector4(Hit.HitNormal.x, Hit.HitNormal.y, Hit.HitNormal.z, 0.0f));
			const Vector3 LocalNormal = Vector3::Normalize(Vector3(LocalNormal4.x, LocalNormal4.y, LocalNormal4.z));
			if (LocalNormal.Length() <= 1.0e-4f)
			{
				continue;
			}
			GraphExternalContext.FootGround[FootIndex].bValid = TRUE;
			GraphExternalContext.FootGround[FootIndex].Position = LocalHit;
			GraphExternalContext.FootGround[FootIndex].Normal = LocalNormal;
		}
	}

	BOOL32 EAnimInstance::PlayMontage(const EAnimMontage* InMontage, const EString& InSectionName, FLOAT InPlayRate)
	{
		if ((!Component) || (!Proxy.Binding.IsValid()) || (!InMontage) || (!InMontage->IsValid()))
		{
			return FALSE;
		}
		if ((AnimationAsset) && (InMontage->AnimationAssetName.Length() > 0u)
			&& (InMontage->AnimationAssetName != AnimationAsset->GetAssetName()))
		{
			PE_LOG_WARN(EString("Montage '") + InMontage->Name + EString("' expects animation asset '")
				+ InMontage->AnimationAssetName + EString("' but the component has '")
				+ AnimationAsset->GetAssetName() + EString("'."));
			return FALSE;
		}

		const INT32 TargetSectionIndex = ((InSectionName.Length() > 0u)
			? InMontage->FindSection(InSectionName) : 0);
		if ((TargetSectionIndex < 0) || (TargetSectionIndex >= InMontage->Sections.Num()))
		{
			return FALSE;
		}
		const EAnimMontageSection& TargetSection = InMontage->Sections[TargetSectionIndex];

		// Playing another section of the same montage on the same slot is a section
		// transition, not a replacement: keep the old instance and crossfade its pose.
		for (INT32 Index = MontageSlotNode.GetMontageNum() - 1; Index >= 0; Index--)
		{
			EAnimMontageInstance* Existing = MontageSlotNode.GetMontageAt(Index);
			const EAnimMontageSection* ExistingSection = (Existing ? Existing->GetCurrentSection() : nullptr);
			if ((Existing) && (Existing->GetMontage() == InMontage) && (ExistingSection)
				&& (ExistingSection->SlotName == TargetSection.SlotName) && (!Existing->IsStopping()))
			{
				EndNotifyStates(Existing->GetActiveNotifyStates());
				const BOOL32 bTransitioned = Existing->TransitionToSection(TargetSection.Name
					, TargetSection.BlendInSeconds);
				if (bTransitioned != FALSE)
				{
					// The new section's first pose must not be differenced against the old one.
					Existing->SetPlayRate(InPlayRate);
					bPoseDirty = TRUE;
					ResetRootMotionState();
				}
				RefreshAnimationAssetHolders();
				return bTransitioned;
			}
		}

		TUniquePtr<EAnimMontageInstance> NewInstance = EMemory::MakeUnique<EAnimMontageInstance>();
		if (!NewInstance)
		{
			return FALSE;
		}
		if (!NewInstance->SetMontage(InMontage, InSectionName, Proxy.Binding.GetSkeleton(), Proxy.Binding.GetAnimation(), InPlayRate))
		{
			return FALSE;
		}
		const EAnimMontageSection* NewSection = NewInstance->GetCurrentSection();
		if (!NewSection)
		{
			return FALSE;
		}

		// A slot can only host one montage. Replace the layer with the same current slot;
		// other slots remain stacked.
		for (INT32 Index = MontageSlotNode.GetMontageNum() - 1; Index >= 0; Index--)
		{
			EAnimMontageInstance* Existing = MontageSlotNode.GetMontageAt(Index);
			const EAnimMontageSection* ExistingSection = (Existing ? Existing->GetCurrentSection() : nullptr);
			if ((ExistingSection) && (ExistingSection->SlotName == NewSection->SlotName))
			{
				EndNotifyStates(Existing->GetActiveNotifyStates());
				MontageSlotNode.RemoveAt(Index);
			}
		}

		MontageSlotNode.AddMontage(static_cast<TUniquePtr<EAnimMontageInstance>&&>(NewInstance));
		SortMontagesByLayerPriority();
		bPoseDirty = TRUE;
		// Start extraction from the first montage pose instead of the previous base pose.
		ResetRootMotionState();
		RefreshAnimationAssetHolders();
		return TRUE;
	}

	void EAnimInstance::StopMontage(FLOAT InBlendOutSeconds)
	{
		for (INT32 Index = 0; Index < MontageSlotNode.GetMontageNum(); Index++)
		{
			EAnimMontageInstance* Montage = MontageSlotNode.GetMontageAt(Index);
			if (Montage)
			{
				// A stop closes the windows immediately; the pose can still blend out.
				EndNotifyStates(Montage->GetActiveNotifyStates());
				Montage->Stop(InBlendOutSeconds);
				ResetRootMotionState();
			}
		}
	}

	void EAnimInstance::StopMontage(const EString& InSlotName, FLOAT InBlendOutSeconds)
	{
		for (INT32 Index = 0; Index < MontageSlotNode.GetMontageNum(); Index++)
		{
			EAnimMontageInstance* Montage = MontageSlotNode.GetMontageAt(Index);
			const EAnimMontageSection* Section = (Montage ? Montage->GetCurrentSection() : nullptr);
			if ((Section) && (Section->SlotName == InSlotName))
			{
				EndNotifyStates(Montage->GetActiveNotifyStates());
				Montage->Stop(InBlendOutSeconds);
				ResetRootMotionState();
			}
		}
	}

	void EAnimInstance::PauseMontage()
	{
		for (INT32 Index = 0; Index < MontageSlotNode.GetMontageNum(); Index++)
		{
			if (MontageSlotNode.GetMontageAt(Index))
			{
				MontageSlotNode.GetMontageAt(Index)->Pause();
			}
		}
	}

	void EAnimInstance::PauseMontage(const EString& InSlotName)
	{
		for (INT32 Index = 0; Index < MontageSlotNode.GetMontageNum(); Index++)
		{
			EAnimMontageInstance* Montage = MontageSlotNode.GetMontageAt(Index);
			const EAnimMontageSection* Section = (Montage ? Montage->GetCurrentSection() : nullptr);
			if ((Section) && (Section->SlotName == InSlotName))
			{
				Montage->Pause();
			}
		}
	}

	void EAnimInstance::ResumeMontage()
	{
		for (INT32 Index = 0; Index < MontageSlotNode.GetMontageNum(); Index++)
		{
			if (MontageSlotNode.GetMontageAt(Index))
			{
				MontageSlotNode.GetMontageAt(Index)->Resume();
			}
		}
	}

	void EAnimInstance::ResumeMontage(const EString& InSlotName)
	{
		for (INT32 Index = 0; Index < MontageSlotNode.GetMontageNum(); Index++)
		{
			EAnimMontageInstance* Montage = MontageSlotNode.GetMontageAt(Index);
			const EAnimMontageSection* Section = (Montage ? Montage->GetCurrentSection() : nullptr);
			if ((Section) && (Section->SlotName == InSlotName))
			{
				Montage->Resume();
			}
		}
	}

	void EAnimInstance::SetMontagePositionSeconds(FLOAT InPositionSeconds)
	{
		for (INT32 Index = 0; Index < MontageSlotNode.GetMontageNum(); Index++)
		{
			EAnimMontageInstance* Montage = MontageSlotNode.GetMontageAt(Index);
			if (Montage)
			{
				EndNotifyStates(Montage->GetActiveNotifyStates());
				Montage->SetPositionSeconds(InPositionSeconds);
				ResetRootMotionState();
			}
		}
		bPoseDirty = TRUE;
	}

	void EAnimInstance::SetMontagePlayRate(FLOAT InPlayRate)
	{
		for (INT32 Index = 0; Index < MontageSlotNode.GetMontageNum(); Index++)
		{
			if (MontageSlotNode.GetMontageAt(Index))
			{
				MontageSlotNode.GetMontageAt(Index)->SetPlayRate(InPlayRate);
			}
		}
	}

	void EAnimInstance::SetMontageLoopMode(EAnimationLoopMode InLoopMode)
	{
		for (INT32 Index = 0; Index < MontageSlotNode.GetMontageNum(); Index++)
		{
			if (MontageSlotNode.GetMontageAt(Index))
			{
				MontageSlotNode.GetMontageAt(Index)->SetLoopMode(InLoopMode);
			}
		}
	}

	BOOL32 EAnimInstance::IsMontagePlaying() const
	{
		for (INT32 Index = 0; Index < MontageSlotNode.GetMontageNum(); Index++)
		{
			if ((MontageSlotNode.GetMontageAt(Index)) && (MontageSlotNode.GetMontageAt(Index)->IsPlaying()))
			{
				return TRUE;
			}
		}
		return FALSE;
	}

	BOOL32 EAnimInstance::IsMontagePlaying(const EString& InSlotName) const
	{
		for (INT32 Index = 0; Index < MontageSlotNode.GetMontageNum(); Index++)
		{
			EAnimMontageInstance* Montage = MontageSlotNode.GetMontageAt(Index);
			const EAnimMontageSection* Section = (Montage ? Montage->GetCurrentSection() : nullptr);
			if ((Section) && (Section->SlotName == InSlotName) && (Montage->IsPlaying()))
			{
				return TRUE;
			}
		}
		return FALSE;
	}

	EAnimMontageInstance* EAnimInstance::GetMontageInstance() const
	{
		for (INT32 Index = 0; Index < MontageSlotNode.GetMontageNum(); Index++)
		{
			if (MontageSlotNode.GetMontageAt(Index))
			{
				return MontageSlotNode.GetMontageAt(Index);
			}
		}
		return nullptr;
	}

	EAnimMontageInstance* EAnimInstance::GetMontageInstanceBySlot(const EString& InSlotName) const
	{
		for (INT32 Index = 0; Index < MontageSlotNode.GetMontageNum(); Index++)
		{
			EAnimMontageInstance* Montage = MontageSlotNode.GetMontageAt(Index);
			const EAnimMontageSection* Section = (Montage ? Montage->GetCurrentSection() : nullptr);
			if ((Section) && (Section->SlotName == InSlotName))
			{
				return Montage;
			}
		}
		return nullptr;
	}

	INT32 EAnimInstance::GetMontageInstanceCount() const
	{
		return MontageSlotNode.GetMontageNum();
	}

	EAnimMontageInstance* EAnimInstance::GetMontageInstanceAt(INT32 InIndex) const
	{
		if ((InIndex < 0) || (InIndex >= MontageSlotNode.GetMontageNum()))
		{
			return nullptr;
		}
		return MontageSlotNode.GetMontageAt(InIndex);
	}

	void EAnimInstance::SetRootMotionEnabled(BOOL32 bInEnabled)
	{
		bRootMotionEnabled = (bInEnabled ? TRUE : FALSE);
		ResetRootMotionState();
	}

	BOOL32 EAnimInstance::IsRootMotionEnabled() const
	{
		return bRootMotionEnabled;
	}

	void EAnimInstance::SetRootMotionBoneIndex(INT32 InBoneIndex)
	{
		RootMotionBoneIndex = EMath::Max(InBoneIndex, 0);
		ResetRootMotionState();
	}

	INT32 EAnimInstance::GetRootMotionBoneIndex() const
	{
		return RootMotionBoneIndex;
	}

	void EAnimInstance::OnSkeletonChanged()
	{
		EndNotifyStates(ActiveBaseNotifyStates);
		EndNotifyStates(PreviousBaseNotifyStates);
		ClearGraphNotifyStates();
		ClearAllMontages();
		ResetRootMotionState();
		const BOOL32 bHadBlendSpace = ((BlendSpace != nullptr) ? TRUE : FALSE);
		const FLOAT PreviousBlendX = BlendSpaceNode.GetSamplePositionX();
		const FLOAT PreviousBlendY = BlendSpaceNode.GetSamplePositionY();
		const FLOAT PreviousBlendPosition = BlendSpaceNode.GetPositionSeconds();
		const BOOL32 bBlendSpaceWasPlaying = BlendSpaceNode.IsPlaying();
		const FLOAT PreviousLayerPosition = LayerClipPlayer.GetPositionSeconds();
		const BOOL32 bLayerWasPlaying = LayerClipPlayer.IsPlaying();
		const FLOAT PreviousAdditivePosition = AdditiveClipPlayer.GetPositionSeconds();
		const BOOL32 bAdditiveWasPlaying = AdditiveClipPlayer.IsPlaying();
		const BOOL32 bWasPlaying = ClipPlayer.IsPlaying();
		const INT32 PreviousClipIndex = CurrentClipIndex;
		const FLOAT PreviousPositionSeconds = ClipPlayer.GetPositionSeconds();
		const FLOAT PreviousPlayRate = ClipPlayer.GetPlayRate();
		const EAnimationLoopMode PreviousLoopMode = ClipPlayer.GetLoopMode();

		Proxy.Binding.Unbind();
		Proxy.BoneContainer.Reset();
		Proxy.Graph.SetBoneNum(0);
		TwoBoneIKNode.SetEnabled(FALSE);
		TwoBoneIKUpperBoneIndex = -1;
		TwoBoneIKLowerBoneIndex = -1;
		TwoBoneIKEndBoneIndex = -1;
		ClipPlayer.Reset();
		CancelCrossFade();
		BlendSpaceNode.Clear();
		BlendSpaceAnimationAssets.Empty();
		CurrentClipIndex = -1;
		// A component that has no animation asset yet must not touch the bone pool: the
		// editor preview writes its own pose into that pool, and an unconditional reset here
		// would erase it before the component sends its render state.
		bPoseDirty = (((AnimationAsset != nullptr) || (BlendSpace != nullptr)
			|| (AnimGraph != nullptr)) ? TRUE : FALSE);

		const BOOL32 bBound = ((AnimationAsset) ? BindAnimation() : FALSE);
		if ((bBound) && (!bHadBlendSpace))
		{
			// Keep the character doing what it was doing when the skeleton swap is compatible.
			// A clip that no longer exists leaves the player stopped, which is the safe answer.
			if ((PreviousClipIndex >= 0) && (PreviousClipIndex < GetAnimationClipNum()))
			{
				if (PlayInternal(PreviousClipIndex, PreviousLoopMode, PreviousPlayRate, 0.0f))
				{
					ClipPlayer.SetPositionSeconds(PreviousPositionSeconds);
					if (!bWasPlaying)
					{
						ClipPlayer.Pause();
					}
				}
			}
		}

		// The layers resolve their clips against the component's animation asset, so they need
		// the base binding even when a blend space owns the base pose.
		if (bBound)
		{
			if (!BindAnimationLayer())
			{
				PE_LOG_WARN(EString(PE_TEXT("Animation: layer did not rebind after a skeleton change: "))
					+ LayerClipName);
				ClearAnimationLayer();
			}
			else if (LayerClipPlayer.GetClip())
			{
				LayerClipPlayer.SetPositionSeconds(PreviousLayerPosition);
				if (!bLayerWasPlaying)
				{
					LayerClipPlayer.Pause();
				}
			}
			if (!BindAdditiveAnimationLayer())
			{
				PE_LOG_WARN(EString(PE_TEXT("Animation: additive layer did not rebind after a skeleton change: "))
					+ AdditiveClipName);
				ClearAdditiveAnimationLayer();
			}
			else if (AdditiveClipPlayer.GetClip())
			{
				AdditiveClipPlayer.SetPositionSeconds(PreviousAdditivePosition);
				if (!bAdditiveWasPlaying)
				{
					AdditiveClipPlayer.Pause();
				}
			}
			ResolveAimOffsetChain();
		}
		else
		{
			if (LayerClipName.Length() > 0u)
			{
				ClearAnimationLayer();
			}
			if (AdditiveClipName.Length() > 0u)
			{
				ClearAdditiveAnimationLayer();
			}
			// The procedural aim only needs the skeleton, not the animation asset.
			ResolveAimOffsetChain();
		}
		if (AnimGraph)
		{
			// A pure graph instance has no base animation asset, but BindAnimGraph only needs
			// the component skeleton; never destroy the graph just because bBound is false.
			if (!BindAnimGraph())
			{
				PE_LOG_WARN(EString(PE_TEXT("Animation: AnimGraph did not rebind after a skeleton change: "))
					+ AnimGraph->Name);
				ClearAnimGraph();
			}
		}

		// A blend space owns its sample bindings, so it is rebound against the new skeleton
		// independently of the component's single animation asset.
		if (bHadBlendSpace)
		{
			if (BindBlendSpace())
			{
				BlendSpaceNode.SetSamplePosition(PreviousBlendX, PreviousBlendY);
				BlendSpaceNode.SetPositionSeconds(PreviousBlendPosition);
				if (!bBlendSpaceWasPlaying)
				{
					BlendSpaceNode.Pause();
				}
			}
			else
			{
				PE_LOG_WARN(EString(PE_TEXT("Animation: blend space did not rebind after a skeleton change: "))
					+ (BlendSpace ? BlendSpace->Name : EString()));
				BlendSpace = nullptr;
				BlendSpaceNode.Clear();
				BlendSpaceAnimationAssets.Empty();
			}
			bPoseDirty = TRUE;
		}
		RefreshAnimationAssetHolders();
	}

	BOOL32 EAnimInstance::Update(FLOAT InDeltaSeconds)
	{
		PE_PROFILE_SCOPE(PROFILER_SCOPE_ANIM);

		// A COW/reload replacement is picked up before this frame's advance so the whole update
		// observes one consistent asset. Graph/blend-space/montage owners keep their old asset.
		RefreshAnimationAssetBinding();

		FAnimAdvanceResult AdvanceResult;
		if (!Advance(InDeltaSeconds, AdvanceResult))
		{
			return FALSE;
		}

		// The skeleton that owns the bones this instance writes. A valid binding already
		// resolved it; the fallback path reads it from the component's asset.
		const ESkeleton* Skeleton = nullptr;
		if (Proxy.Binding.IsValid())
		{
			Skeleton = Proxy.Binding.GetSkeleton();
		}
		else if (Component)
		{
			const ESkeletonAsset* SkeletonAsset = Component->GetSkeletonAsset();
			Skeleton = (SkeletonAsset ? SkeletonAsset->GetStoragedResource() : nullptr);
		}

		if (!EvaluatePose(AdvanceResult, Skeleton, Component->GetBoneMemoryPool()))
		{
			return FALSE;
		}
		CommitSideEffects(AdvanceResult, PendingRootMotion);
		return TRUE;
	}

	BOOL32 EAnimInstance::Advance(FLOAT InDeltaSeconds, FAnimAdvanceResult& OutAdvance)
	{
		PE_PROFILE_SCOPE(PROFILER_SCOPE_ANIM_ADVANCE);

		OutAdvance = FAnimAdvanceResult();
		OutAdvance.DeltaSeconds = InDeltaSeconds;

		if (!Component)
		{
			return FALSE;
		}

		const BOOL32 bBlendSpaceActive = ((BlendSpaceNode.HasBlendSpace())
			&& (BlendSpaceNode.HasUsableSamples())) ? TRUE : FALSE;
		const BOOL32 bAnimGraphActive = (((AnimGraph) && (AnimGraphRuntime.IsBuilt())) ? TRUE : FALSE);
		if ((!Proxy.Binding.IsValid()) && (!bBlendSpaceActive) && (!bAnimGraphActive))
		{
			// The asset and the skeleton could not be bound. A caller that asked for a pose
			// change (stop, asset swap, skeleton swap) still gets the skeleton's default pose
			// instead of keeping a pose from an animation that is no longer bound.
			OutAdvance.bDefaultPoseOnly = TRUE;
			OutAdvance.bShouldEvaluate = bPoseDirty;
			return (OutAdvance.bShouldEvaluate != FALSE);
		}

		// IK targets are game-world inputs; convert them once per frame before evaluation.
		// The activity gate below uses the request flags, so the expensive world-to-local
		// conversion and foot raycasts only run on frames that actually evaluate.
		const BOOL32 bCrossFading = ((CrossFadeRemaining > 0.0f) && (PreviousClipPlayer.GetClip() != nullptr)) ? TRUE : FALSE;
		// Snapshot both clips before either player advances: the outgoing pose is the last
		// evaluated one and the incoming pose is still at its start time.
		if ((bCrossFading) && (bBaseClipInertiaPending))
		{
			bBaseClipInertiaPending = FALSE;
			BeginBaseClipInertialization(InDeltaSeconds);
		}
		const BOOL32 bBaseClipInertializing = BaseClipInertia.IsActive();
		const BOOL32 bAdvancing = ((ClipPlayer.IsPlaying()) && (ClipPlayer.GetClip() != nullptr)) ? TRUE : FALSE;
		const BOOL32 bPreviousAdvancing = ((bCrossFading) && (PreviousClipPlayer.IsPlaying())
			&& (!bBaseClipInertializing)) ? TRUE : FALSE;
		const BOOL32 bBlendSpaceAdvancing = ((bBlendSpaceActive) && (BlendSpaceNode.IsPlaying())) ? TRUE : FALSE;
		const BOOL32 bLayerActive = IsAnimationLayerActive();
		const BOOL32 bLayerAdvancing = ((bLayerActive) && (LayerClipPlayer.IsPlaying())) ? TRUE : FALSE;
		const BOOL32 bAdditiveActive = IsAdditiveAnimationLayerActive();
		const BOOL32 bAdditiveAdvancing = ((bAdditiveActive) && (AdditiveClipPlayer.IsPlaying())) ? TRUE : FALSE;
		const BOOL32 bAimActive = IsAimOffsetActive();
		const BOOL32 bMontageActive = MontageSlotNode.HasMontages();
		// Cheap request predicate: the target conversion runs after the gate, so this must not
		// depend on the settings the update produces.
		const BOOL32 bIKActive = ((bTwoBoneIKEnabled != FALSE) && (TwoBoneIKWeight > 1.0e-4f)
			&& (TwoBoneIKUpperBoneIndex >= 0) && (TwoBoneIKLowerBoneIndex >= 0)
			&& (TwoBoneIKEndBoneIndex >= 0)) ? TRUE : FALSE;
		const BOOL32 bMontageTransitionPending = MontageSlotNode.HasPendingSectionTransition();
		if ((!bAdvancing) && (!bPreviousAdvancing) && (!bBaseClipInertializing)
			&& (!bBlendSpaceAdvancing) && (!bAnimGraphActive)
			&& (!bLayerAdvancing) && (!bAdditiveAdvancing) && (!bAimActive)
			&& (!bMontageActive) && (!bIKActive) && (!bPoseDirty))
		{
			return FALSE;
		}
		// A zero delta cannot move a playing clip. Skip the resample unless something else
		// already asked for a new pose (the first frame after Play, a seek, an asset swap).
		// A queued montage section transition or an active IK target also has to run even on
		// a zero-delta frame.
		if ((!bPoseDirty) && (InDeltaSeconds == 0.0f) && (!bMontageTransitionPending) && (!bIKActive))
		{
			return FALSE;
		}

		UpdateTwoBoneIKSettings();
		UpdateFootGroundSamples();
		UpdateAimOffsetSettings();
		if (bAnimGraphActive)
		{
			AnimGraphRuntime.Update(InDeltaSeconds);
		}

			if (bAdvancing)
			{
				ClipPlayer.Advance(InDeltaSeconds);
				CurrentClipAdvanceDelta = InDeltaSeconds;
			}
			if (bPreviousAdvancing)
			{
				PreviousClipPlayer.Advance(InDeltaSeconds);
				PreviousClipAdvanceDelta = InDeltaSeconds;
			}
		if (bLayerAdvancing)
		{
			LayerClipPlayer.Advance(InDeltaSeconds);
		}
		if (bAdditiveAdvancing)
		{
			// The reference player is a static pose at zero and is deliberately not advanced.
			AdditiveClipPlayer.Advance(InDeltaSeconds);
		}

		// The crossfade clock belongs to Advance. EvaluatePose only consumes the weight, so the
		// graph's blend node never has to mutate instance state while building a pose.
		BOOL32 bCrossFadingThisFrame = bCrossFading;
		BOOL32 bBaseClipInertializingThisFrame = bBaseClipInertializing;
		if (bBaseClipInertializing)
		{
			// The inertial helper owns the duration; the linear clock is frozen because the
			// outgoing player is no longer advancing.
			BaseClipInertia.Advance(InDeltaSeconds);
			if (BaseClipInertia.IsActive() == FALSE)
			{
				bBaseClipInertializingThisFrame = FALSE;
				bCrossFadingThisFrame = FALSE;
				OutAdvance.CrossFadeWeight = 1.0f;
				CancelCrossFade();
			}
		}
		else if (bCrossFading)
		{
			CrossFadeRemaining = EMath::Max(CrossFadeRemaining - InDeltaSeconds, 0.0f);
			OutAdvance.CrossFadeWeight = ((CrossFadeDuration > 0.0f)
				? EMath::Clamp(1.0f - (CrossFadeRemaining / CrossFadeDuration), 0.0f, 1.0f)
				: 1.0f);
			if (CrossFadeRemaining <= 0.0f)
			{
				// The blend reached the current clip. Weight 1 makes the previous pose
				// irrelevant this frame, so the player can be retired before sampling.
				bCrossFadingThisFrame = FALSE;
				OutAdvance.CrossFadeWeight = 1.0f;
				CancelCrossFade();
			}
		}
		OutAdvance.bBaseClipInertializing = bBaseClipInertializingThisFrame;

		// Node clocks (montage layers today) advance on the game thread before the pose stage.
		// EvaluatePose only evaluates, which keeps its worker-safe contract.
		FAnimUpdateContext UpdateContext;
		UpdateContext.DeltaSeconds = InDeltaSeconds;
		UpdateContext.CrossFadeWeight = OutAdvance.CrossFadeWeight;
		UpdateContext.bCrossFading = bCrossFadingThisFrame;
		// The slot must update even on the frame a montage was just installed; EvaluatePose
		// later decides whether its output is consumed. The blend space samples in Update so
		// Evaluate only combines cached poses.
		MontageSlotNode.SetEnabled(TRUE);
		BlendSpaceNode.SetEnabled(bBlendSpaceActive);
		// Montage clocks are global to the instance, not to the fixed Slot node: graph Slot
		// nodes and inactive graph states still need them advanced exactly once per frame.
		MontageStack.Update(InDeltaSeconds);
		Proxy.Graph.Update(UpdateContext);

		OutAdvance.bShouldEvaluate = TRUE;
		OutAdvance.bAdvancing = bAdvancing;
		OutAdvance.bPreviousAdvancing = bPreviousAdvancing;
		OutAdvance.bCrossFading = bCrossFadingThisFrame;
		OutAdvance.bBlendSpaceActive = bBlendSpaceActive;
		OutAdvance.bAnimGraphActive = bAnimGraphActive;
		OutAdvance.bAnimationLayerActive = bLayerActive;
		OutAdvance.bAdditiveLayerActive = bAdditiveActive;
		OutAdvance.bAimOffsetActive = bAimActive;
		OutAdvance.bMontageActive = bMontageActive;
		OutAdvance.bMontageTransitionPending = bMontageTransitionPending;
		return TRUE;
	}

	BOOL32 EAnimInstance::EvaluatePose(const FAnimAdvanceResult& InAdvance, const ESkeleton* InSkeleton, ESkeletonBoneMemoryPool& InOutBonePool)
	{
		PE_PROFILE_SCOPE(PROFILER_SCOPE_ANIM_POSE);

		if (!InAdvance.bShouldEvaluate)
		{
			return FALSE;
		}

		if (InAdvance.bDefaultPoseOnly)
		{
			if (InOutBonePool.IsValid())
			{
				InOutBonePool.InvalidateCompactPose();
				ApplyDefaultPose(InSkeleton, InOutBonePool.GetBoneRelativeTransforms());
				InOutBonePool.RecursionToRootTransforms();
			}
			return TRUE;
		}

		// A data-driven graph evaluates into its own pose pool; the bridge copies that pose
		// into the fixed graph so Slot/IK/root motion keep their existing path.
		const BOOL32 bGraphBase = InAdvance.bAnimGraphActive;
		if (bGraphBase)
		{
			const FAnimPose* GraphPose = AnimGraphRuntime.Evaluate(&Proxy.BoneContainer);
			ExternalPoseNode.SetExternalPose(GraphPose);
		}
		else
		{
			ExternalPoseNode.SetExternalPose(nullptr);
		}
		ExternalPoseNode.SetEnabled(bGraphBase);

		// The graph produces the base pose. Sequence players reset their buffer to the bind
		// pose, so bones without a curve keep their default transform instead of whatever the
		// previous clip left there.
		const BOOL32 bBlendSpaceBase = ((InAdvance.bBlendSpaceActive) && (!bGraphBase)) ? TRUE : FALSE;
		const BOOL32 bBaseInertializing = ((InAdvance.bBaseClipInertializing)
			&& (!bBlendSpaceBase) && (!bGraphBase)) ? TRUE : FALSE;
		CurrentClipNode.SetEnabled((!bBlendSpaceBase) && (!bGraphBase));
		PreviousClipNode.SetEnabled((!bBlendSpaceBase) && (!bGraphBase)
			&& (InAdvance.bCrossFading) && (!bBaseInertializing));
		CrossFadeNode.SetEnabled((!bBlendSpaceBase) && (!bGraphBase)
			&& (InAdvance.bCrossFading) && (!bBaseInertializing));
		CrossFadeNode.SetWeight(InAdvance.CrossFadeWeight);
		InertializedBaseNode.SetEnabled(bBaseInertializing);
		BlendSpaceNode.SetEnabled(bBlendSpaceBase);
		const INT32 BasePoseIndex = (bGraphBase
			? ExternalPoseIndex
			: (bBlendSpaceBase
				? BlendSpacePoseIndex
				: (bBaseInertializing
					? InertializedBasePoseIndex
					: (InAdvance.bCrossFading ? BlendPoseIndex : CurrentPoseIndex))));

		// Base -> absolute layer -> additive layer -> procedural aim -> montage slot. Each
		// disabled stage passes its input index through, so the graph only evaluates active
		// nodes and the downstream input never points at a stale pose slot. The data-driven
		// graph owns all four stages, so they are bypassed while it is bound.
		INT32 PreSlotPoseIndex = BasePoseIndex;
		const BOOL32 bLayer = ((InAdvance.bAnimationLayerActive) && (!bGraphBase)) ? TRUE : FALSE;
		LayerClipNode.SetEnabled(bLayer);
		LayeredBlendNode.SetEnabled(bLayer);
		if (bLayer)
		{
			LayeredBlendNode.SetInputPoseIndices(BasePoseIndex, LayerClipPoseIndex);
			LayeredBlendNode.SetLayerWeight(LayerWeight);
			PreSlotPoseIndex = LayeredPoseIndex;
		}
		const BOOL32 bAdditive = ((InAdvance.bAdditiveLayerActive) && (!bGraphBase)) ? TRUE : FALSE;
		AdditiveSequenceNode.SetEnabled(bAdditive);
		AdditiveApplyNode.SetEnabled(bAdditive);
		if (bAdditive)
		{
			AdditiveApplyNode.SetInputPoseIndices(PreSlotPoseIndex, AdditivePoseIndex);
			AdditiveApplyNode.SetWeight(AdditiveWeight);
			PreSlotPoseIndex = AdditiveAppliedPoseIndex;
		}
		const BOOL32 bAim = ((InAdvance.bAimOffsetActive) && (!bGraphBase)) ? TRUE : FALSE;
		AimOffsetNode.SetEnabled(bAim);
		if (bAim)
		{
			AimOffsetNode.SetInputPoseIndex(PreSlotPoseIndex);
			PreSlotPoseIndex = AimPoseIndex;
		}

		const BOOL32 bGraphSlot = ((bGraphBase) && (AnimGraphRuntime.UsesSlotNode())) ? TRUE : FALSE;
		const BOOL32 bGraphIK = ((bGraphBase) && (AnimGraphRuntime.UsesIKNode())) ? TRUE : FALSE;
		const BOOL32 bHasMontages = ((bGraphSlot == FALSE) && (MontageSlotNode.HasMontages())) ? TRUE : FALSE;
		MontageSlotNode.SetEnabled(bHasMontages);
		MontageSlotNode.SetInputPoseIndex(PreSlotPoseIndex);
		const INT32 PreIKPoseIndex = (bHasMontages ? MontageSlotPoseIndex : PreSlotPoseIndex);
		const BOOL32 bTwoBoneIK = ((bGraphIK == FALSE) && (TwoBoneIKNode.IsEnabled())
			&& (TwoBoneIKNode.HasValidSettings())) ? TRUE : FALSE;
		TwoBoneIKNode.SetInputPoseIndex(PreIKPoseIndex);
		OutputNode.SetInputPoseIndex(bTwoBoneIK ? IKPoseIndex : PreIKPoseIndex);

		FAnimPose* GraphPose = nullptr;
		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_ANIM_GRAPH);
			FAnimEvaluateContext EvaluateContext;
			EvaluateContext.Skeleton = InSkeleton;
			EvaluateContext.Binding = &Proxy.Binding;
			EvaluateContext.BoneContainer = (Proxy.BoneContainer.IsValid() ? &Proxy.BoneContainer : nullptr);
			GraphPose = &Proxy.Graph.Evaluate(EvaluateContext);
		}
		if (!GraphPose)
		{
			return FALSE;
		}
		if ((!GraphPose->bValid) || (GraphPose->GetBoneNum() <= 0))
		{
			// The graph has no usable output (no binding, an empty skeleton). Fall back to the
			// bind pose rather than leaving the pool with stale transforms.
			if (InSkeleton)
			{
				if (Proxy.BoneContainer.IsValid())
				{
					GraphPose->ResetToDefault(*InSkeleton, Proxy.BoneContainer);
				}
				else
				{
					GraphPose->ResetToDefault(*InSkeleton);
				}
			}
			else
			{
				GraphPose->Reset(0);
			}
		}
		TArray<EBoneTransform>& PoseTransforms = GraphPose->LocalTransforms;
		// Root motion consumes the root bone delta before the pose-to-root matrices are
		// rebuilt, so the mesh renders at the bind root while the actor carries the motion.
		PendingRootMotion = FAnimRootMotionDelta();
		ComputeRootMotion(*GraphPose, InAdvance.DeltaSeconds, PendingRootMotion);

		// The compact pose only contains active bones. Build its bone-to-root matrices
		// directly so the render snapshot does not force a skeleton-wide dense recursion.
		// The dense pool stays a lazy fallback for editor/test/default-pose consumers.
		BOOL32 bCompactPoseBuilt = FALSE;
		if ((Proxy.BoneContainer.IsValid()) && (InSkeleton)
			&& (Proxy.BoneContainer.GetBoneNum() < InSkeleton->GetBoneCount())
			&& (PoseTransforms.Num() == Proxy.BoneContainer.GetBoneNum()))
		{
			bCompactPoseBuilt = InOutBonePool.BuildCompactPose(PoseTransforms
				, Proxy.BoneContainer.GetCompactParentIndices()
				, Proxy.BoneContainer.GetCompactToSkeletonIndices()
				, Proxy.BoneContainer.GetVersion());
		}
		if (bCompactPoseBuilt == FALSE)
		{
			InOutBonePool.InvalidateCompactPose();
			TArray<EBoneTransform>& OutputBonePose = InOutBonePool.GetBoneRelativeTransforms();
			if (Proxy.BoneContainer.IsValid() && InSkeleton)
			{
				const ESkeleton::EBonePart& Bones = InSkeleton->GetBonePart();
				OutputBonePose.SetNum(Bones.Num());
				for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
				{
					const EBoneData& Bone = Bones[BoneIndex];
					OutputBonePose[BoneIndex] = EBoneTransform(Bone.DefaultPosition, Bone.DefaultRotation, Bone.DefaultScaling);
				}
				for (INT32 CompactIndex = 0; CompactIndex < PoseTransforms.Num(); CompactIndex++)
				{
					const INT32 SkeletonIndex = Proxy.BoneContainer.GetSkeletonBoneIndex(CompactIndex);
					if ((SkeletonIndex >= 0) && (SkeletonIndex < OutputBonePose.Num()))
					{
						OutputBonePose[SkeletonIndex] = PoseTransforms[CompactIndex];
					}
				}
			}
			else
			{
				OutputBonePose.SetNum(PoseTransforms.Num());
				for (INT32 BoneIndex = 0; BoneIndex < PoseTransforms.Num(); BoneIndex++)
				{
					OutputBonePose[BoneIndex] = PoseTransforms[BoneIndex];
				}
			}
			InOutBonePool.RecursionToRootTransforms();
		}
		return TRUE;
	}

	void EAnimInstance::CommitSideEffects(const FAnimAdvanceResult& InAdvance, const FAnimRootMotionDelta& InRootMotionDelta)
	{
		PE_PROFILE_SCOPE(PROFILER_SCOPE_ANIM_NOTIFY);

		ApplyRootMotionDelta(InRootMotionDelta);

		if (InAdvance.bDefaultPoseOnly)
		{
			bPoseDirty = FALSE;
			return;
		}

		if (InAdvance.bAdvancing)
		{
			// Notify states and instant events run after the pose and bone-to-root matrices
			// are current, so a notify that reads a socket sees this frame's pose.
			if (const ESkeletonAnimationClip* BaseClip = ClipPlayer.GetClip())
			{
				UpdateNotifyStates(ActiveBaseNotifyStates, BaseClip->Notifies, ClipPlayer, TRUE, InAdvance.DeltaSeconds);
			}
			DispatchNotifies(ClipPlayer);
		}
		if (InAdvance.bBaseClipInertializing != FALSE)
		{
			if (const ESkeletonAnimationClip* PreviousClip = PreviousClipPlayer.GetClip())
			{
				// Frozen timeline: only the already-open state windows tick; no new window is
				// opened and no instant event is replayed for a span the outgoing clip did not
				// advance through.
				UpdateNotifyStates(PreviousBaseNotifyStates, PreviousClip->Notifies
					, PreviousClipPlayer, TRUE, InAdvance.DeltaSeconds, FALSE);
			}
		}
		else if (PreviousBaseNotifyStates.Num() > 0)
		{
			EndNotifyStates(PreviousBaseNotifyStates);
		}
		if ((InAdvance.bAnimGraphActive) && (InAdvance.DeltaSeconds > 0.0f))
		{
			DispatchGraphNotifies(InAdvance.DeltaSeconds);
		}
		BOOL32 bMontageOrderDirty = FALSE;
		BOOL32 bMontagesRemoved = FALSE;
		TArray<EAnimMontageInstance*> PassMontages;
		TArray<BOOL32> PassAliveFlags;
		{
			const TArray<BOOL32>& MontageAliveFlags = MontageSlotNode.GetAliveFlags();
			const INT32 PassCount = EMath::Min(MontageAliveFlags.Num(), MontageSlotNode.GetMontageNum());
			PassMontages.Reserve(PassCount);
			PassAliveFlags.Reserve(PassCount);
			for (INT32 Index = 0; Index < PassCount; Index++)
			{
				PassMontages.Add(MontageSlotNode.GetMontageAt(Index));
				PassAliveFlags.Add(MontageAliveFlags[Index]);
			}
		}
		for (INT32 Index = 0; Index < PassMontages.Num(); Index++)
		{
			EAnimMontageInstance* Montage = PassMontages[Index];
			if ((!Montage) || (FindMontageIndex(MontageSlotNode, Montage) < 0))
			{
				continue;
			}
			const BOOL32 bAlive = PassAliveFlags[Index];
			const BOOL32 bAdvanced = Montage->HasClipAdvancedThisFrame();
			if (bAdvanced)
			{
				const EAnimMontageSection* MontageSection = Montage->GetCurrentSection();
				if (MontageSection)
				{
					UpdateNotifyStates(Montage->GetActiveNotifyStates(), MontageSection->Notifies
						, Montage->GetClipPlayer(), TRUE, InAdvance.DeltaSeconds);
				}
				if (FindMontageIndex(MontageSlotNode, Montage) < 0)
				{
					continue;
				}
				DispatchNotifies(Montage->GetClipPlayer());
				if (FindMontageIndex(MontageSlotNode, Montage) < 0)
				{
					continue;
				}
				DispatchMontageSectionNotifies(*Montage);
				if (FindMontageIndex(MontageSlotNode, Montage) < 0)
				{
					continue;
				}
			}
			if ((!bAlive) || (Montage->IsStopping()))
			{
				EndNotifyStates(Montage->GetActiveNotifyStates());
				if (FindMontageIndex(MontageSlotNode, Montage) < 0)
				{
					continue;
				}
				if (Montage->HasBroadcastBlendingOut() == FALSE)
				{
					Montage->MarkBlendingOutBroadcast();
					const EAnimMontage* EndedMontage = Montage->GetMontage();
					const BOOL32 bInterrupted = (Montage->WasNaturalFinish() == FALSE) ? TRUE : FALSE;
					if (EndedMontage)
					{
						OnMontageBlendingOut.Broadcast(EndedMontage, bInterrupted);
					}
					if (FindMontageIndex(MontageSlotNode, Montage) < 0)
					{
						continue;
					}
				}
			}
			// The section's final notify window is consumed above; only now is it safe to
			// reset the clip time for the chained section.
			if (Montage->HasPendingSectionTransition())
			{
				// The chained section has its own timeline; close the old windows first.
				EndNotifyStates(Montage->GetActiveNotifyStates());
				if (FindMontageIndex(MontageSlotNode, Montage) < 0)
				{
					continue;
				}
				Montage->ApplyPendingSectionTransition();
				// The chained section restarts its timeline; do not difference across the cut.
				ResetRootMotionState();
				const EAnimMontageSection* AppliedSection = Montage->GetCurrentSection();
				if (AppliedSection)
				{
					// A slot hosts one layer. A chained section that moved to another slot must
					// clear any layer that already occupied it.
					for (INT32 OtherIndex = MontageSlotNode.GetMontageNum() - 1; OtherIndex >= 0; OtherIndex--)
					{
						EAnimMontageInstance* Other = MontageSlotNode.GetMontageAt(OtherIndex);
						const EAnimMontageSection* OtherSection = (Other ? Other->GetCurrentSection() : nullptr);
						if ((Other) && (Other != Montage) && (OtherSection)
							&& (OtherSection->SlotName == AppliedSection->SlotName))
						{
							EndNotifyStates(Other->GetActiveNotifyStates());
							const EAnimMontage* ReplacedAsset = Other->GetMontage();
							MontageSlotNode.RemoveAt(OtherIndex);
							if (ReplacedAsset)
							{
								OnMontageBlendingOut.Broadcast(ReplacedAsset, TRUE);
								OnMontageEnded.Broadcast(ReplacedAsset, TRUE);
							}
						}
					}
				}
				RefreshAnimationAssetHolders();
				bMontageOrderDirty = TRUE;
			}
		}
		// Remove finished layers after every callback has seen this frame. Resolve by pointer
		// because a notify callback may have inserted, reordered or removed montages.
		for (INT32 Index = PassMontages.Num() - 1; Index >= 0; Index--)
		{
			if (PassAliveFlags[Index])
			{
				continue;
			}
			const INT32 CurrentIndex = FindMontageIndex(MontageSlotNode, PassMontages[Index]);
			if (CurrentIndex < 0)
			{
				continue;
			}
			const EAnimMontage* EndedAsset = nullptr;
			BOOL32 bInterrupted = TRUE;
			if (EAnimMontageInstance* Montage = MontageSlotNode.GetMontageAt(CurrentIndex))
			{
				EndNotifyStates(Montage->GetActiveNotifyStates());
				EndedAsset = Montage->GetMontage();
				bInterrupted = (Montage->WasNaturalFinish() == FALSE) ? TRUE : FALSE;
			}
			const INT32 RemoveIndex = FindMontageIndex(MontageSlotNode, PassMontages[Index]);
			if (RemoveIndex >= 0)
			{
				MontageSlotNode.RemoveAt(RemoveIndex);
				bMontagesRemoved = TRUE;
			}
			if (EndedAsset)
			{
				OnMontageEnded.Broadcast(EndedAsset, bInterrupted);
			}
		}
		if (bMontagesRemoved)
		{
			RefreshAnimationAssetHolders();
		}
		if (bMontageOrderDirty)
		{
			SortMontagesByLayerPriority();
		}
		bPoseDirty = FALSE;
	}

	void EAnimInstance::DispatchNotifies(const EAnimationClipPlayer& InPlayer)
	{
		const ESkeletonAnimationClip* Clip = InPlayer.GetClip();
		if (!Clip)
		{
			return;
		}
		const BOOL32 bReverse = ((InPlayer.GetPlayRate() < 0.0f) ? TRUE : FALSE);
		DispatchNotifyEventList(*this, Clip->Notifies
			, InPlayer.GetPreviousPositionSeconds(), InPlayer.GetPositionSeconds()
			, InPlayer.GetClipDurationSeconds(), InPlayer.HasLoopedLastAdvance(), bReverse);
	}

	void EAnimInstance::DispatchMontageSectionNotifies(EAnimMontageInstance& InInstance)
	{
		const EAnimMontageSection* Section = InInstance.GetCurrentSection();
		if ((!Section) || (Section->Notifies.Num() <= 0))
		{
			return;
		}
		const EAnimationClipPlayer& Player = InInstance.GetClipPlayer();
		const BOOL32 bReverse = ((Player.GetPlayRate() < 0.0f) ? TRUE : FALSE);
		DispatchNotifyEventList(*this, Section->Notifies
			, Player.GetPreviousPositionSeconds(), Player.GetPositionSeconds()
			, Player.GetClipDurationSeconds(), Player.HasLoopedLastAdvance(), bReverse);
	}

	void EAnimInstance::DispatchGraphNotifies(FLOAT InDeltaSeconds)
	{
		const UINT32 InitialGeneration = AnimGraphGeneration;
		TArray<FAnimNotifyPlayerRef> Refs;
		AnimGraphRuntime.GetNotifyPlayerRefs(Refs, 1.0f);
		TArray<const EAnimationClipPlayer*> Players;
		for (INT32 RefIndex = 0; RefIndex < Refs.Num(); RefIndex++)
		{
			const FAnimNotifyPlayerRef& Ref = Refs[RefIndex];
			if ((Ref.Player) && (Ref.Weight > 0.01f) && (!Players.Contains(Ref.Player)))
			{
				Players.Add(Ref.Player);
			}
		}

		// A rebuilt graph retires its old players. End their state windows instead of leaving
		// them in the map forever; Remove is safe for a key that is already gone.
		TArray<const EAnimationClipPlayer*> CachedPlayers;
		GraphNotifyStates.GenerateKeyArray(CachedPlayers);
		for (INT32 PlayerIndex = 0; PlayerIndex < CachedPlayers.Num(); PlayerIndex++)
		{
			const EAnimationClipPlayer* Player = CachedPlayers[PlayerIndex];
			if (Players.Contains(Player))
			{
				continue;
			}
			TArray<FActiveAnimNotifyState> RemovedStates;
			if (TArray<FActiveAnimNotifyState>* States = GraphNotifyStates.FindValueAsPtr(Player))
			{
				RemovedStates = static_cast<TArray<FActiveAnimNotifyState>&&>(*States);
			}
			GraphNotifyStates.Remove(Player);
			if (RemovedStates.Num() > 0)
			{
				EndNotifyStates(RemovedStates);
				if (AnimGraphGeneration != InitialGeneration)
				{
					return;
				}
			}
		}

		for (INT32 PlayerIndex = 0; PlayerIndex < Players.Num(); PlayerIndex++)
		{
			if (AnimGraphGeneration != InitialGeneration)
			{
				return;
			}
			const EAnimationClipPlayer* Player = Players[PlayerIndex];
			const ESkeletonAnimationClip* Clip = (Player ? Player->GetClip() : nullptr);
			if (!Clip)
			{
				continue;
			}
			TArray<FActiveAnimNotifyState>* States = GraphNotifyStates.FindValueAsPtr(Player);
			if (!States)
			{
				TArray<FActiveAnimNotifyState> NewStates;
				GraphNotifyStates.Add(Player, NewStates);
				States = GraphNotifyStates.FindValueAsPtr(Player);
			}
			if (!States)
			{
				continue;
			}
			UpdateNotifyStates(*States, Clip->Notifies, *Player, TRUE, InDeltaSeconds);
			if (AnimGraphGeneration != InitialGeneration)
			{
				return;
			}
			DispatchNotifies(*Player);
		}
	}

	void EAnimInstance::ClearGraphNotifyStates()
	{
		TArray<const EAnimationClipPlayer*> Players;
		GraphNotifyStates.GenerateKeyArray(Players);
		TArray<FActiveAnimNotifyState> EndingStates;
		for (INT32 PlayerIndex = 0; PlayerIndex < Players.Num(); PlayerIndex++)
		{
			if (TArray<FActiveAnimNotifyState>* States = GraphNotifyStates.FindValueAsPtr(Players[PlayerIndex]))
			{
				for (INT32 StateIndex = 0; StateIndex < States->Num(); StateIndex++)
				{
					EndingStates.Add((*States)[StateIndex]);
				}
			}
		}
		GraphNotifyStates.Empty();
		EndNotifyStates(EndingStates);
	}

	void EAnimInstance::ClearAllMontages()
	{
		for (INT32 Index = 0; Index < MontageSlotNode.GetMontageNum(); Index++)
		{
			if (EAnimMontageInstance* Montage = MontageSlotNode.GetMontageAt(Index))
			{
				EndNotifyStates(Montage->GetActiveNotifyStates());
			}
		}
		MontageSlotNode.Clear();
		ResetRootMotionState();
		RefreshAnimationAssetHolders();
	}

	void EAnimInstance::RefreshAnimationAssetHolders()
	{
		TArray<const ESkeletonAnimation*> NewResources;
		auto AddResource = [&NewResources](const ESkeletonAnimation* InResource) -> void
		{
			if ((InResource) && (NewResources.Find(InResource) == static_cast<UINT32>(-1)))
			{
				NewResources.Add(InResource);
			}
		};
		if (AnimationAsset)
		{
			AddResource(AnimationAsset->GetStoragedResource());
		}
		for (INT32 AssetIndex = 0; AssetIndex < BlendSpaceAnimationAssets.Num(); AssetIndex++)
		{
			if (BlendSpaceAnimationAssets[AssetIndex])
			{
				AddResource(BlendSpaceAnimationAssets[AssetIndex]->GetStoragedResource());
			}
		}
		for (INT32 MontageIndex = 0; MontageIndex < MontageSlotNode.GetMontageNum(); MontageIndex++)
		{
			if (const EAnimMontageInstance* Montage = MontageSlotNode.GetMontageAt(MontageIndex))
			{
				AddResource(Montage->GetBoundAnimation());
				AddResource(Montage->GetOutgoingBoundAnimation());
			}
		}
		EAnimationManager* Manager = EAnimationManager::GetManagerSingleton();
		for (INT32 OldIndex = 0; OldIndex < HeldAnimationResources.Num(); OldIndex++)
		{
			const ESkeletonAnimation* OldResource = HeldAnimationResources[OldIndex];
			if ((OldResource) && (NewResources.Find(OldResource) == static_cast<UINT32>(-1)))
			{
				Manager->RemoveAnimationAssetHolder(OldResource);
			}
		}
		for (INT32 NewIndex = 0; NewIndex < NewResources.Num(); NewIndex++)
		{
			if (HeldAnimationResources.Find(NewResources[NewIndex]) == static_cast<UINT32>(-1))
			{
				Manager->AddAnimationAssetHolder(NewResources[NewIndex]);
			}
		}
		HeldAnimationResources = NewResources;
	}

	void EAnimInstance::SortMontagesByLayerPriority()
	{
		MontageSlotNode.SortByLayerPriority();
	}

	void EAnimInstance::UpdateNotifyStates(TArray<FActiveAnimNotifyState>& InOutActive
		, const TArray<FAnimNotifyEvent>& InNotifies, const EAnimationClipPlayer& InPlayer
		, BOOL32 bInAdvanced, FLOAT InDeltaSeconds, BOOL32 bInAllowOpenNew)
	{
		if (!bInAdvanced)
		{
			return;
		}

		const FLOAT PreviousTime = InPlayer.GetPreviousPositionSeconds();
		const FLOAT CurrentTime = InPlayer.GetPositionSeconds();
		const FLOAT DurationSeconds = InPlayer.GetClipDurationSeconds();
		const BOOL32 bLooped = InPlayer.HasLoopedLastAdvance();
		const BOOL32 bReverse = ((InPlayer.GetPlayRate() < 0.0f) ? TRUE : FALSE);

		// Mutate InOutActive completely before invoking any gameplay callback so re-entrant
		// Play/Stop/Montage changes cannot recurse, double-end or invalidate InOutActive.
		TArray<FQueuedNotifyDispatch> QueuedDispatches;

		// Open windows the playhead entered this frame. Checking the swept interval, not
		// only the current position, keeps a short window from disappearing when a long
		// frame (or the first frame after an import stall) jumps over it. A window that was
		// both entered and left in this frame still receives Begin, Tick and End.
		if (bInAllowOpenNew)
		{
			for (INT32 NotifyIndex = 0; NotifyIndex < InNotifies.Num(); NotifyIndex++)
			{
				const FAnimNotifyEvent& Event = InNotifies[NotifyIndex];
				if (!Event.bIsState)
				{
					continue;
				}
				BOOL32 bAlreadyActive = FALSE;
				for (INT32 ActiveIndex = 0; ActiveIndex < InOutActive.Num(); ActiveIndex++)
				{
					// Identity only: the source pointer may already be dangling after an asset edit.
					if (InOutActive[ActiveIndex].SourceEvent == &Event)
					{
						bAlreadyActive = TRUE;
						break;
					}
				}
				if (bAlreadyActive)
				{
					continue;
				}

				const FLOAT StateEndTime = Event.Time + EMath::Max(Event.StateDuration, 0.001f);
				const BOOL32 bInside = ((CurrentTime >= Event.Time) && (CurrentTime < StateEndTime)) ? TRUE : FALSE;
				BOOL32 bEntered = FALSE;
				if (bLooped)
				{
					if (bReverse)
					{
						// Reverse REPEAT crossed 0: covered [0, PreviousTime] and [CurrentTime, Duration].
						const BOOL32 bOverlapsHead = (((StateEndTime > CurrentTime) && (Event.Time <= DurationSeconds)) ? TRUE : FALSE);
						const BOOL32 bOverlapsTail = (((StateEndTime > 0.0f) && (Event.Time <= PreviousTime)) ? TRUE : FALSE);
						bEntered = ((bOverlapsHead || bOverlapsTail) ? TRUE : FALSE);
					}
					else
					{
						// Forward REPEAT crossed the end: covered [PreviousTime, Duration] and [0, CurrentTime].
						const BOOL32 bOverlapsTail = (((StateEndTime > PreviousTime) && (Event.Time <= DurationSeconds)) ? TRUE : FALSE);
						const BOOL32 bOverlapsHead = (((StateEndTime > 0.0f) && (Event.Time <= CurrentTime)) ? TRUE : FALSE);
						bEntered = ((bOverlapsTail || bOverlapsHead) ? TRUE : FALSE);
					}
				}
				else
				{
					const FLOAT SweptMin = EMath::Min(PreviousTime, CurrentTime);
					const FLOAT SweptMax = EMath::Max(PreviousTime, CurrentTime);
					bEntered = (((SweptMax >= Event.Time) && (SweptMin < StateEndTime)) ? TRUE : FALSE);
				}
				if ((!bInside) && (!bEntered))
				{
					continue;
				}

				FQueuedNotifyDispatch& BeginDispatch = QueuedDispatches.AddDefaultGetRef();
				BeginDispatch.Event = Event;
				BeginDispatch.Phase = EAnimNotifyPhase::StateBegin;
				if (bInside)
				{
					// The active loop below queues the first Tick, so Begin and Tick still
					// happen on the same frame without ticking twice.
					FActiveAnimNotifyState& ActiveState = InOutActive.AddDefaultGetRef();
					ActiveState.SourceEvent = &Event;
					ActiveState.Event = Event;
				}
				else
				{
					// The playhead crossed the whole window in one frame.
					FQueuedNotifyDispatch& TickDispatch = QueuedDispatches.AddDefaultGetRef();
					TickDispatch.Event = Event;
					TickDispatch.Phase = EAnimNotifyPhase::StateTick;
					FQueuedNotifyDispatch& EndDispatch = QueuedDispatches.AddDefaultGetRef();
					EndDispatch.Event = Event;
					EndDispatch.Phase = EAnimNotifyPhase::StateEnd;
				}
			}
		}

		// Tick the windows still open, and close the ones the playhead has left. Iterating
		// backwards makes removal safe.
		for (INT32 ActiveIndex = InOutActive.Num() - 1; ActiveIndex >= 0; ActiveIndex--)
		{
			const FAnimNotifyEvent Event = InOutActive[ActiveIndex].Event;
			const FLOAT StateEndTime = Event.Time + EMath::Max(Event.StateDuration, 0.001f);
			const BOOL32 bInside = ((CurrentTime >= Event.Time) && (CurrentTime < StateEndTime)) ? TRUE : FALSE;
			if (!bInside)
			{
				InOutActive.RemoveAt(ActiveIndex);
				FQueuedNotifyDispatch& EndDispatch = QueuedDispatches.AddDefaultGetRef();
				EndDispatch.Event = Event;
				EndDispatch.Phase = EAnimNotifyPhase::StateEnd;
			}
			else
			{
				FQueuedNotifyDispatch& TickDispatch = QueuedDispatches.AddDefaultGetRef();
				TickDispatch.Event = Event;
				TickDispatch.Phase = EAnimNotifyPhase::StateTick;
			}
		}

		// A one-shot clip that reached its end must not leave a hit window open forever.
		if (InPlayer.HasFinished())
		{
			for (INT32 ActiveIndex = 0; ActiveIndex < InOutActive.Num(); ActiveIndex++)
			{
				FQueuedNotifyDispatch& EndDispatch = QueuedDispatches.AddDefaultGetRef();
				EndDispatch.Event = InOutActive[ActiveIndex].Event;
				EndDispatch.Phase = EAnimNotifyPhase::StateEnd;
			}
			InOutActive.Empty();
		}

		for (INT32 DispatchIndex = 0; DispatchIndex < QueuedDispatches.Num(); DispatchIndex++)
		{
			const FQueuedNotifyDispatch& Dispatch = QueuedDispatches[DispatchIndex];
			if (Dispatch.Event.CachedNotify)
			{
				switch (Dispatch.Phase)
				{
				case EAnimNotifyPhase::StateBegin:
					Dispatch.Event.CachedNotify->NotifyBegin(*this, Dispatch.Event);
					break;
				case EAnimNotifyPhase::StateTick:
					Dispatch.Event.CachedNotify->NotifyTick(*this, Dispatch.Event, InDeltaSeconds);
					break;
				case EAnimNotifyPhase::StateEnd:
					Dispatch.Event.CachedNotify->NotifyEnd(*this, Dispatch.Event);
					break;
				case EAnimNotifyPhase::Instant:
				default:
					Dispatch.Event.CachedNotify->Notify(*this, Dispatch.Event);
					break;
				}
			}
			OnAnimNotify.Broadcast(Dispatch.Event, Dispatch.Phase);
		}
	}

	void EAnimInstance::EndNotifyStates(TArray<FActiveAnimNotifyState>& InOutActive)
	{
		if (InOutActive.Num() <= 0)
		{
			return;
		}
		// Move out and empty before firing callbacks so a re-entrant Stop/Play cannot recurse
		// on the same active list.
		TArray<FActiveAnimNotifyState> EndingStates = static_cast<TArray<FActiveAnimNotifyState>&&>(InOutActive);
		InOutActive.Empty();
		for (INT32 ActiveIndex = 0; ActiveIndex < EndingStates.Num(); ActiveIndex++)
		{
			FAnimNotifyEvent& Event = EndingStates[ActiveIndex].Event;
			if (Event.CachedNotify)
			{
				Event.CachedNotify->NotifyEnd(*this, Event);
			}
			OnAnimNotify.Broadcast(Event, EAnimNotifyPhase::StateEnd);
		}
	}

	void EAnimInstance::ResetRootMotionState()
	{
		RootMotionExtractor.Reset();
		LastAppliedRootMotionWorld = FAnimRootMotionDelta();
		AppliedRootMotionVersion += 1u;
	}

	BOOL32 EAnimInstance::HasFullBodyMontage() const
	{
		return ((FindFullBodyMontage() != nullptr) ? TRUE : FALSE);
	}

	EAnimMontageInstance* EAnimInstance::FindFullBodyMontage() const
	{
		for (INT32 Index = 0; Index < MontageSlotNode.GetMontageNum(); Index++)
		{
			EAnimMontageInstance* Montage = MontageSlotNode.GetMontageAt(Index);
			if ((Montage) && (Montage->IsFullBody() != FALSE) && (Montage->IsAdditive() == FALSE)
				&& (Montage->GetLayerWeight() > 1.0e-4f))
			{
				return Montage;
			}
		}
		return nullptr;
	}

	BOOL32 EAnimInstance::ConsumeAppliedRootMotionWorld(FAnimRootMotionDelta& OutDelta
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

	void EAnimInstance::ComputeRootMotion(FAnimPose& InOutPose, FLOAT InDeltaSeconds, FAnimRootMotionDelta& OutDelta)
	{
		OutDelta = FAnimRootMotionDelta();
		if ((!bRootMotionEnabled) || (InDeltaSeconds <= 0.0f))
		{
			return;
		}

		// A full-body montage owns the rendered pose, so it also owns root motion. The graph
		// delta must not pre-empt it; the final pose is differenced below instead.
		const BOOL32 bFullBodyMontage = HasFullBodyMontage();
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
		// pose. Legacy clip/blend-space instances have no AnimGraph and use pose differencing.
		if ((bFullBodyMontage == FALSE) && (AnimGraph != nullptr))
		{
			RootMotionExtractor.Reset();
			return;
		}

		const ESkeleton* Skeleton = (Proxy.Binding.IsValid()
			? Proxy.Binding.GetSkeleton() : nullptr);
		if ((!Skeleton) && (Component) && (Component->GetSkeletonAsset()))
		{
			Skeleton = Component->GetSkeletonAsset()->GetStoragedResource();
		}
		if ((!Skeleton) || (RootMotionBoneIndex < 0) || (RootMotionBoneIndex >= Skeleton->GetBoneCount()))
		{
			return;
		}
		const BOOL32 bCompact = ((Proxy.BoneContainer.IsValid()) ? TRUE : FALSE);
		const INT32 PoseRootIndex = (bCompact
			? Proxy.BoneContainer.GetCompactBoneIndex(RootMotionBoneIndex) : RootMotionBoneIndex);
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
				Proxy.BoneContainer, InOutPose.LocalTransforms, PoseRootIndex);
			CurrentComponentRotation = EAnimPoseMath::GetBoneComponentRotation(
				Proxy.BoneContainer, InOutPose.LocalTransforms, PoseRootIndex);
		}
		else
		{
			CurrentComponentPosition = EAnimPoseMath::GetBoneComponentPosition(
				*Skeleton, InOutPose.LocalTransforms, PoseRootIndex);
			CurrentComponentRotation = EAnimPoseMath::GetBoneComponentRotation(
				*Skeleton, InOutPose.LocalTransforms, PoseRootIndex);
		}

		const EAnimMontageInstance* FullBodyMontage = (bFullBodyMontage != FALSE
			? FindFullBodyMontage() : nullptr);
		const EAnimationClipPlayer* LoopPlayer = ((FullBodyMontage)
			? &FullBodyMontage->GetClipPlayer() : &ClipPlayer);
		const ESkeletonBinding* LoopBinding = ((FullBodyMontage)
			? ((FullBodyMontage->GetActiveBindingOverride())
				? FullBodyMontage->GetActiveBindingOverride() : &Proxy.Binding) : &Proxy.Binding);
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
					SamplePose.ResetToDefault(*Skeleton, Proxy.BoneContainer);
					bSampled = InPlayer.Evaluate(*LoopBinding, Proxy.BoneContainer, SamplePose);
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
						Proxy.BoneContainer, SamplePose.LocalTransforms, PoseRootIndex);
					OutRotation = EAnimPoseMath::GetBoneComponentRotation(
						Proxy.BoneContainer, SamplePose.LocalTransforms, PoseRootIndex);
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

	void EAnimInstance::ApplyRootMotionDelta(const FAnimRootMotionDelta& InDelta)
	{
		if ((!InDelta.bHasDelta) || (!Component))
		{
			return;
		}
		// Root motion is authored in the skeleton/component space. The mesh can be rotated
		// relative to its owner (axis conversion, facing offsets) and scaled relative to the
		// world (metre-authored sources placed in a centimetre world), so apply the component
		// scale before the world rotation.
		const Quaternion ComponentWorldRotation = Component->GetComponentWorldRotation();
		const Vector3 ComponentWorldScale = Component->GetComponentWorldScale();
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
		if (PActor* OwnerActor = Component->GetOwnerActor())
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
			const ETransform& CurrentTransform = Component->GetTransform();
			if (PSceneComponent* Parent = Component->GetParentComponent())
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
				Component->SetComponentTransform(NewTransform);
			}
			else
			{
				ETransform NewTransform(CurrentTransform.GetLocation_Local() + WorldDeltaPosition
					, Quaternion::MultiplyQuaternion(CurrentTransform.GetRotation_Local(), WorldDeltaRotation)
					, CurrentTransform.GetScaling_Local());
				Component->SetComponentTransform(NewTransform);
			}
		}
	}

	BOOL32 EAnimInstance::BindAnimation()
	{
		Proxy.Binding.Unbind();
		Proxy.BoneContainer.Reset();
		Proxy.Graph.SetBoneNum(0);
		if ((!Component) || (!AnimationAsset))
		{
			return FALSE;
		}

		const ESkeletonAsset* SkeletonAsset = Component->GetSkeletonAsset();
		if (!SkeletonAsset)
		{
			return FALSE;
		}

		const ESkeleton* Skeleton = SkeletonAsset->GetStoragedResource();
		const ESkeletonAnimation* Animation = AnimationAsset->GetStoragedResource();
		const BOOL32 bBound = Proxy.Binding.Bind(Skeleton, Animation);
		if (bBound)
		{
			Proxy.Binding.SetBoneLODDepth(AnimationBoneLODDepth);
			RebuildBoneContainer();
			ResolveTwoBoneIKBones();
		}
		return bBound;
	}

	void EAnimInstance::RebuildBoneContainer()
	{
		const ESkeleton* Skeleton = Proxy.Binding.GetSkeleton();
		if ((!Skeleton) || (!Proxy.Binding.IsValid()))
		{
			Proxy.BoneContainer.Reset();
		}
		else
		{
			Proxy.BoneContainer.Initialize(Skeleton, Proxy.Binding.GetBoneActiveMask());
		}

		// The inertial helper stores pose-sized buffers; a container/LOD change invalidates
		// them and the transition falls back to the linear crossfade still in place.
		BaseClipInertia.Reset();
		bBaseClipInertiaPending = FALSE;
		const INT32 BoneNum = (Proxy.BoneContainer.IsValid() ? Proxy.BoneContainer.GetBoneNum() : 0);
		const FBoneContainer* PoseContainer = (Proxy.BoneContainer.IsValid() ? &Proxy.BoneContainer : nullptr);
		Proxy.Graph.SetBoneNum(BoneNum);
		AnimGraphRuntime.SetBoneContainer(PoseContainer);
		BlendSpaceNode.SetBoneContainer(PoseContainer);
		RecompileFixedBoneMasks();
		bPoseDirty = TRUE;
	}

	void EAnimInstance::RecompileFixedBoneMasks()
	{
		const ESkeleton* Skeleton = Proxy.Binding.GetSkeleton();
		if (!Skeleton)
		{
			return;
		}
		if (LayerClipName.Length() > 0u)
		{
			FAnimBoneMask Mask;
			Mask.Name = LayerClipName;
			Mask.BoneNames = LayerBoneNames;
			Mask.Weight = 1.0f;
			const BOOL32 bCompiled = (Proxy.BoneContainer.IsValid()
				? Mask.Compile(*Skeleton, Proxy.BoneContainer, LayerBoneWeights)
				: Mask.Compile(*Skeleton, LayerBoneWeights));
			if (!bCompiled)
			{
				LayerBoneWeights.Empty();
			}
			LayeredBlendNode.SetBoneWeights(LayerBoneWeights);
		}
		if (AdditiveClipName.Length() > 0u)
		{
			FAnimBoneMask Mask;
			Mask.Name = AdditiveClipName;
			Mask.BoneNames = AdditiveBoneNames;
			Mask.Weight = 1.0f;
			const BOOL32 bCompiled = (Proxy.BoneContainer.IsValid()
				? Mask.Compile(*Skeleton, Proxy.BoneContainer, AdditiveBoneWeights)
				: Mask.Compile(*Skeleton, AdditiveBoneWeights));
			if (!bCompiled)
			{
				AdditiveBoneWeights.Empty();
			}
			AdditiveApplyNode.SetBoneWeights(AdditiveBoneWeights);
		}
	}

	BOOL32 EAnimInstance::BeginBaseClipInertialization(FLOAT InDeltaSeconds)
	{
		if ((!Proxy.Binding.IsValid()) || (CrossFadeDuration <= 1.0e-5f))
		{
			return FALSE;
		}
		SampleBaseClipPose(PreviousClipPlayer, BaseClipInertiaSourcePose);
		SampleBaseClipPose(ClipPlayer, BaseClipInertiaTargetPose);
		TArray<EBoneTransform> Velocity;
		TArray<Vector3> AngularVelocity;
		const FLOAT PreviousDelta = ((PreviousClipAdvanceDelta > 1.0e-5f)
			? PreviousClipAdvanceDelta : InDeltaSeconds);
		if (PreviousDelta > 1.0e-5f)
		{
			FAnimPose PreviousSourcePose;
			SampleBaseClipPoseAtTime(PreviousClipPlayer, PreviousClipPlayer.GetPreviousPositionSeconds()
				, PreviousSourcePose);
			EAnimPoseMath::ComputePoseVelocity(PreviousSourcePose.LocalTransforms
				, BaseClipInertiaSourcePose.LocalTransforms, PreviousDelta, Velocity, AngularVelocity);
		}
		TArray<INT32> ExcludedBones;
		if (bRootMotionEnabled != FALSE)
		{
			INT32 RootPoseIndex = RootMotionBoneIndex;
			if (Proxy.BoneContainer.IsValid())
			{
				RootPoseIndex = Proxy.BoneContainer.GetCompactBoneIndex(RootMotionBoneIndex);
			}
			if (RootPoseIndex >= 0)
			{
				ExcludedBones.Add(RootPoseIndex);
			}
		}
		BaseClipInertia.Begin(BaseClipInertiaSourcePose, BaseClipInertiaTargetPose
			, Velocity, CrossFadeDuration
			, ((ExcludedBones.Num() > 0) ? &ExcludedBones : nullptr)
			, ((AngularVelocity.Num() > 0) ? &AngularVelocity : nullptr));
		return BaseClipInertia.IsActive();
	}

	void EAnimInstance::SampleBaseClipPoseAtTime(const EAnimationClipPlayer& InPlayer
		, FLOAT InTimeSeconds, FAnimPose& OutPose)
	{
		EAnimationClipPlayer SampledPlayer = InPlayer;
		SampledPlayer.SetPositionSeconds(InTimeSeconds);
		SampleBaseClipPose(SampledPlayer, OutPose);
	}

	void EAnimInstance::SampleBaseClipPose(const EAnimationClipPlayer& InPlayer, FAnimPose& OutPose)
	{
		const ESkeleton* Skeleton = (Proxy.Binding.IsValid() ? Proxy.Binding.GetSkeleton() : nullptr);
		if (!Skeleton)
		{
			OutPose.Reset(0);
			return;
		}
		if (Proxy.BoneContainer.IsValid())
		{
			OutPose.ResetToDefault(*Skeleton, Proxy.BoneContainer);
			if (InPlayer.GetClip())
			{
				InPlayer.Evaluate(Proxy.Binding, Proxy.BoneContainer, OutPose);
			}
		}
		else
		{
			OutPose.ResetToDefault(*Skeleton);
			if (InPlayer.GetClip())
			{
				InPlayer.Evaluate(Proxy.Binding, OutPose);
			}
		}
		OutPose.bValid = TRUE;
	}

	void EAnimInstance::CancelCrossFade()
	{
		PreviousClipPlayer.Reset();
		CrossFadeDuration = 0.0f;
		CrossFadeRemaining = 0.0f;
		PreviousClipAdvanceDelta = 0.0f;
		BaseClipInertia.Reset();
		bBaseClipInertiaPending = FALSE;
		EndNotifyStates(PreviousBaseNotifyStates);
	}

	void EAnimInstance::ApplyDefaultPose(const ESkeleton* InSkeleton, TArray<EBoneTransform>& InOutPose)
	{
		if ((!InSkeleton) || (InOutPose.Num() <= 0))
		{
			return;
		}

		const ESkeleton::EBonePart& Bones = InSkeleton->GetBonePart();
		const INT32 BoneNum = EMath::Min(Bones.Num(), InOutPose.Num());
		for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
		{
			InOutPose[BoneIndex].Position = Bones[BoneIndex].DefaultPosition;
			InOutPose[BoneIndex].Rotation = Bones[BoneIndex].DefaultRotation;
			InOutPose[BoneIndex].Scaling = Bones[BoneIndex].DefaultScaling;
		}
	}

	INT32 EAnimInstance::GetAnimationClipNum() const
	{
		const ESkeletonAnimation* Animation = (AnimationAsset ? AnimationAsset->GetStoragedResource() : nullptr);
		return (Animation ? Animation->GetAnimationClipNum() : 0);
	}

}
