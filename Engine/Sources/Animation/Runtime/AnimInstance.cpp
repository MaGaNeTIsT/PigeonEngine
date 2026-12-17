#include <Animation/Runtime/AnimInstance.h>

#include <Animation/Core/AnimationBoneMask.h>
#include <Animation/Core/AnimationRootMotion.h>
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
#include <Animation/Runtime/AnimWorldQuery.h>
#include <Animation/Runtime/AnimationEvaluationScheduler.h>

namespace PigeonEngine
{

	EAnimInstance::EAnimInstance()
	{
		// Fixed graph: current sequence, previous sequence, crossfade, blend space, layer blend,
		// additive layer, aim offset, montage slot, two-bone IK, output. The nodes reference the
		// players, the binding and the slot stack owned below, so a clip or skeleton change does
		// not rebuild the graph.
		Proxy.CurrentClipNode.Initialize(Proxy.ClipPlayer, Proxy.Binding);
		Proxy.PreviousClipNode.Initialize(Proxy.PreviousClipPlayer, Proxy.Binding);
		Proxy.LayerClipNode.Initialize(Proxy.LayerClipPlayer, Proxy.Binding);
		Proxy.AdditiveSequenceNode.Initialize(Proxy.AdditiveClipPlayer, Proxy.AdditiveReferenceClipPlayer, Proxy.Binding);
		Proxy.CurrentPoseIndex = Proxy.Graph.AllocatePose();
		Proxy.PreviousPoseIndex = Proxy.Graph.AllocatePose();
		Proxy.BlendPoseIndex = Proxy.Graph.AllocatePose();
		Proxy.InertializedBasePoseIndex = Proxy.Graph.AllocatePose();
		Proxy.BlendSpacePoseIndex = Proxy.Graph.AllocatePose();
		Proxy.LayerClipPoseIndex = Proxy.Graph.AllocatePose();
		Proxy.LayeredPoseIndex = Proxy.Graph.AllocatePose();
		Proxy.AdditivePoseIndex = Proxy.Graph.AllocatePose();
		Proxy.AdditiveAppliedPoseIndex = Proxy.Graph.AllocatePose();
		Proxy.AimPoseIndex = Proxy.Graph.AllocatePose();
		Proxy.ExternalPoseIndex = Proxy.Graph.AllocatePose();
		Proxy.MontageSlotPoseIndex = Proxy.Graph.AllocatePose();
		Proxy.IKPoseIndex = Proxy.Graph.AllocatePose();
		Proxy.OutputPoseIndex = Proxy.Graph.AllocatePose();
		Proxy.CurrentClipNode.SetPoseIndex(Proxy.CurrentPoseIndex);
		Proxy.PreviousClipNode.SetPoseIndex(Proxy.PreviousPoseIndex);
		Proxy.CrossFadeNode.SetPoseIndex(Proxy.BlendPoseIndex);
		Proxy.CrossFadeNode.SetInputPoseIndices(Proxy.PreviousPoseIndex, Proxy.CurrentPoseIndex);
		Proxy.InertializedBaseNode.SetPoseIndex(Proxy.InertializedBasePoseIndex);
		Proxy.InertializedBaseNode.SetInputPoseIndex(Proxy.CurrentPoseIndex);
		Proxy.InertializedBaseNode.SetInertialization(&Proxy.BaseClipInertia);
		Proxy.InertializedBaseNode.SetEnabled(FALSE);
		Proxy.BlendSpaceNode.SetPoseIndex(Proxy.BlendSpacePoseIndex);
		Proxy.LayerClipNode.SetPoseIndex(Proxy.LayerClipPoseIndex);
		Proxy.LayeredBlendNode.SetPoseIndex(Proxy.LayeredPoseIndex);
		Proxy.LayeredBlendNode.SetInputPoseIndices(Proxy.CurrentPoseIndex, Proxy.LayerClipPoseIndex);
		Proxy.AdditiveSequenceNode.SetPoseIndex(Proxy.AdditivePoseIndex);
		Proxy.AdditiveApplyNode.SetPoseIndex(Proxy.AdditiveAppliedPoseIndex);
		Proxy.AdditiveApplyNode.SetInputPoseIndices(Proxy.CurrentPoseIndex, Proxy.AdditivePoseIndex);
		Proxy.AimOffsetNode.SetPoseIndex(Proxy.AimPoseIndex);
		Proxy.AimOffsetNode.SetInputPoseIndex(Proxy.CurrentPoseIndex);
		Proxy.ExternalPoseNode.SetPoseIndex(Proxy.ExternalPoseIndex);
		Proxy.GraphExternalContext.MontageStack = &Proxy.MontageController.Stack;
		Proxy.GraphExternalContext.RetargetSourcePose.LocalTransforms = &Proxy.GraphRetargetSourcePose.LocalTransforms;
		Proxy.GraphExternalContext.RetargetSourcePose.Curves = &Proxy.GraphRetargetSourcePose.Curves;
		Proxy.MontageSlotNode.SetStack(&Proxy.MontageController.Stack);
		Proxy.MontageSlotNode.SetAdvanceStack(FALSE);
		Proxy.MontageSlotNode.SetPoseIndex(Proxy.MontageSlotPoseIndex);
		Proxy.MontageSlotNode.SetInputPoseIndex(Proxy.CurrentPoseIndex);
		Proxy.TwoBoneIKNode.SetPoseIndex(Proxy.IKPoseIndex);
		Proxy.TwoBoneIKNode.SetInputPoseIndex(Proxy.CurrentPoseIndex);
		Proxy.OutputNode.SetPoseIndex(Proxy.OutputPoseIndex);
		Proxy.OutputNode.SetInputPoseIndex(Proxy.CurrentPoseIndex);
		Proxy.Graph.AddNode(&Proxy.CurrentClipNode);
		Proxy.Graph.AddNode(&Proxy.PreviousClipNode);
		Proxy.Graph.AddNode(&Proxy.CrossFadeNode);
		Proxy.Graph.AddNode(&Proxy.InertializedBaseNode);
		Proxy.Graph.AddNode(&Proxy.BlendSpaceNode);
		Proxy.Graph.AddNode(&Proxy.LayerClipNode);
		Proxy.Graph.AddNode(&Proxy.LayeredBlendNode);
		Proxy.Graph.AddNode(&Proxy.AdditiveSequenceNode);
		Proxy.Graph.AddNode(&Proxy.AdditiveApplyNode);
		Proxy.Graph.AddNode(&Proxy.AimOffsetNode);
		Proxy.Graph.AddNode(&Proxy.ExternalPoseNode);
		Proxy.Graph.AddNode(&Proxy.MontageSlotNode);
		Proxy.Graph.AddNode(&Proxy.TwoBoneIKNode);
		Proxy.Graph.AddNode(&Proxy.OutputNode);
		Proxy.Graph.SetOutputPoseIndex(Proxy.OutputPoseIndex);
	}

	EAnimInstance::~EAnimInstance()
	{
		AssetHolderTracker.Clear();
	}

	void EAnimInstance::SetSkeletalMeshComponent(PSkeletalMeshComponent* InComponent)
	{
		EndNotifyStates(NotifyDispatcher.ActiveBaseNotifyStates);
		EndNotifyStates(NotifyDispatcher.PreviousBaseNotifyStates);
		ClearGraphNotifyStates();
		ClearAllMontages();
		ResetRootMotionState();
		Component = InComponent;
		Proxy.Binding.Unbind();
		Proxy.BoneContainer.Reset();
		Proxy.Graph.SetBoneNum(0);
		Proxy.TwoBoneIKNode.SetEnabled(FALSE);
		TwoBoneIKUpperBoneIndex = -1;
		TwoBoneIKLowerBoneIndex = -1;
		TwoBoneIKEndBoneIndex = -1;
		Proxy.ClipPlayer.Reset();
		AnimationAssetFullPath = EString();
		AnimationAssetPublishSerial = 0u;
		LastAnimationCatalogVersion = 0u;
		CancelCrossFade();
		ClearBlendSpace();
		ClearAnimGraph();
		Proxy.ExternalPoseNode.SetExternalPose(nullptr);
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
		Proxy.AimOffsetNode.SetSettings(FAimOffsetSettings(), 1.0f);
		CurrentClipIndex = -1;
		bPoseDirty = ((AnimationAsset != nullptr) ? TRUE : FALSE);
	}

	void EAnimInstance::SetWorldQuery(const IAnimWorldQuery* InQuery)
	{
		WorldQuery = InQuery;
	}

	PSkeletalMeshComponent* EAnimInstance::GetSkeletalMeshComponent() const
	{
		return Component;
	}

	BOOL32 EAnimInstance::SetAnimationAsset(const ESkeletonAnimationAsset* InAnimationAsset)
	{
		EndNotifyStates(NotifyDispatcher.ActiveBaseNotifyStates);
		EndNotifyStates(NotifyDispatcher.PreviousBaseNotifyStates);
		ClearGraphNotifyStates();
		ClearAllMontages();
		ResetRootMotionState();
		AnimationAsset = InAnimationAsset;
		AnimationAssetLease.reset();
		if (InAnimationAsset)
		{
			TUniquePtr<TAssetLease<ESkeletonAnimationAsset, EAnimationManager>> Lease;
			if (EAnimationManager::GetManagerSingleton()->AcquireSkeletonAnimationLeaseByResource(InAnimationAsset, Lease))
			{
				AnimationAssetLease = static_cast<TUniquePtr<TAssetLease<ESkeletonAnimationAsset, EAnimationManager>>&&>(Lease);
			}
		}
		AnimationAssetFullPath = EString();
		AnimationAssetPublishSerial = 0u;
		LastAnimationCatalogVersion = 0u;
		CurrentClipIndex = -1;
		Proxy.ClipPlayer.Reset();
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
		if ((AnimGraph) || (BlendSpace) || (Proxy.MontageSlotNode.GetMontageNum() > 0))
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

		const ESkeletonAnimationClip* OldClip = Proxy.ClipPlayer.GetClip();
		const UINT64 OldClipId = (OldClip ? OldClip->ClipId : 0u);
		const EString OldClipName = (OldClip ? OldClip->ClipName : EString());
		const INT32 OldClipIndex = CurrentClipIndex;
		const FLOAT OldPosition = Proxy.ClipPlayer.GetPositionSeconds();
		const FLOAT OldPlayRate = Proxy.ClipPlayer.GetPlayRate();
		const EAnimationLoopMode OldLoopMode = Proxy.ClipPlayer.GetLoopMode();
		const INT32 OldDirection = Proxy.ClipPlayer.GetPlayDirection();
		const BOOL32 bWasPlaying = Proxy.ClipPlayer.IsPlaying();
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
			Proxy.ClipPlayer.SetClip(NewClip, NewClipIndex);
			Proxy.ClipPlayer.SetLoopMode(OldLoopMode);
			Proxy.ClipPlayer.SetPlayRate(OldPlayRate);
			Proxy.ClipPlayer.SetPositionSeconds(OldPosition);
			Proxy.ClipPlayer.SetPlayDirection(OldDirection);
			if (bWasPlaying != FALSE)
			{
				Proxy.ClipPlayer.Play();
			}
			else
			{
				Proxy.ClipPlayer.Pause();
			}
		}
		else
		{
			// The replacement removed the playing clip: keep the new asset but stop the base.
			CurrentClipIndex = -1;
			Proxy.ClipPlayer.Reset();
		}
		bPoseDirty = TRUE;
		return TRUE;
	}

	const ESkeletonAnimationAsset* EAnimInstance::GetAnimationAsset() const
	{
		return AnimationAsset;
	}

	BOOL32 EAnimInstance::Play(const EString& InClipName, BOOL32 InIsLoop, FLOAT InPlayRate, FLOAT InFadeSeconds)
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
		return Play(ClipIndex, InIsLoop, InPlayRate, InFadeSeconds);
	}

	BOOL32 EAnimInstance::Play(INT32 InClipIndex, BOOL32 InIsLoop, FLOAT InPlayRate, FLOAT InFadeSeconds)
	{
		return PlayInternal(InClipIndex, (InIsLoop ? EAnimationLoopMode::ANIMATION_LOOP_REPEAT : EAnimationLoopMode::ANIMATION_LOOP_ONCE), InPlayRate, InFadeSeconds);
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

		// Capture the outgoing/new reference frames before the graph/blend-space base and the
		// previous player are replaced. The transfer is only meaningful for clip-base playback
		// with root motion enabled; graph and blend-space bases own their own switching path.
		const BOOL32 bWasClipBase = (((AnimGraph == nullptr) && (BlendSpace == nullptr)
			&& (Proxy.ClipPlayer.GetClip() != nullptr) && (CurrentClipIndex >= 0)) ? TRUE : FALSE);
		BOOL32 bNewAlignment = FALSE;
		FAnimRootMotionDelta NewAlignmentDelta;
		Matrix4x4 NewPreviousPoseRebaseTransform = Matrix4x4::Identity();
		if ((bWasClipBase != FALSE) && (Proxy.RootMotionController.bEnabled != FALSE)
			&& (Proxy.Binding.IsValid()) && (Proxy.Binding.GetSkeleton())
			&& (Proxy.Binding.GetAnimation()))
		{
			const ESkeleton* Skeleton = Proxy.Binding.GetSkeleton();
			const ESkeletonAnimation* BoundAnimation = Proxy.Binding.GetAnimation();
			const ESkeletonAnimationClip* PreviousClip = BoundAnimation->GetAnimationClip(CurrentClipIndex);
			if (PreviousClip)
			{
				FAnimPose PreviousPose;
				FAnimPose IncomingPose;
				SampleBaseClipPose(Proxy.ClipPlayer, PreviousPose);
				EAnimationClipPlayer IncomingPlayer;
				IncomingPlayer.SetClip(Clip, InClipIndex);
				IncomingPlayer.SetLoopMode(InLoopMode);
				IncomingPlayer.SetPlayRate(InPlayRate);
				IncomingPlayer.SetPositionSeconds(0.0f);
				SampleBaseClipPose(IncomingPlayer, IncomingPose);
				const FBoneContainer* UsedContainer = (Proxy.BoneContainer.IsValid()
					? &Proxy.BoneContainer : nullptr);
				if (EAnimRootMotion::ComputeClipSwitchRootAlignmentForClips(*Skeleton
					, UsedContainer, PreviousClip, Clip, PreviousPose, IncomingPose
					, NewAlignmentDelta, NewPreviousPoseRebaseTransform, TRUE))
				{
					bNewAlignment = TRUE;
				}
			}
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
		const BOOL32 bWillInertialize = ((InFadeSeconds > 0.0f) && (Proxy.ClipPlayer.GetClip() != nullptr)
			&& (CurrentClipIndex != InClipIndex) && (bBaseClipInertializationEnabled != FALSE)) ? TRUE : FALSE;
		if (bWillInertialize != FALSE)
		{
			EndNotifyStates(NotifyDispatcher.PreviousBaseNotifyStates);
			NotifyDispatcher.PreviousBaseNotifyStates = NotifyDispatcher.ActiveBaseNotifyStates;
			NotifyDispatcher.ActiveBaseNotifyStates.Empty();
		}
		else
		{
			EndNotifyStates(NotifyDispatcher.ActiveBaseNotifyStates);
			EndNotifyStates(NotifyDispatcher.PreviousBaseNotifyStates);
		}
		ResetRootMotionState();

		// Hand the outgoing clip to the previous player before the new one takes over. A
		// same-clip restart has nothing to blend, so it switches immediately.
		Proxy.BaseClipInertia.Reset();
		bBaseClipInertiaPending = FALSE;
		Proxy.BaseClipInertiaSourcePose.Reset(0);
		Proxy.BaseClipInertiaTargetPose.Reset(0);
		if ((InFadeSeconds > 0.0f) && (Proxy.ClipPlayer.GetClip() != nullptr) && (CurrentClipIndex != InClipIndex))
		{
			Proxy.PreviousClipPlayer = Proxy.ClipPlayer;
			PreviousClipAdvanceDelta = CurrentClipAdvanceDelta;
			CrossFadeDuration = InFadeSeconds;
			CrossFadeRemaining = InFadeSeconds;
			bBaseClipInertiaPending = bBaseClipInertializationEnabled;
		}
		else
		{
			CancelCrossFade();
		}
		if (bNewAlignment != FALSE)
		{
			BaseRootMotionAlignmentDelta = NewAlignmentDelta;
			BasePreviousPoseRebaseTransform = NewPreviousPoseRebaseTransform;
			bHasBasePreviousPoseRebase = TRUE;
			bBaseRootMotionAlignmentPending = TRUE;
		}
		else
		{
			ResetBaseRootMotionAlignment();
		}

		CurrentClipIndex = InClipIndex;
		Proxy.ClipPlayer.SetClip(Clip, InClipIndex);
		Proxy.ClipPlayer.SetLoopMode(InLoopMode);
		Proxy.ClipPlayer.SetPlayRate(InPlayRate);
		Proxy.ClipPlayer.Play();
		bPoseDirty = TRUE;
		return TRUE;
	}

	void EAnimInstance::Pause()
	{
		if (BlendSpace)
		{
			Proxy.BlendSpaceNode.Pause();
		}
		Proxy.ClipPlayer.Pause();
		Proxy.LayerClipPlayer.Pause();
		Proxy.AdditiveClipPlayer.Pause();
		Proxy.AnimGraphRuntime.Pause();
		if (CrossFadeRemaining > 0.0f)
		{
			Proxy.PreviousClipPlayer.Pause();
		}
	}

	void EAnimInstance::Resume()
	{
		if (BlendSpace)
		{
			Proxy.BlendSpaceNode.Resume();
			bPoseDirty = TRUE;
		}
		if (Proxy.ClipPlayer.GetClip())
		{
			Proxy.ClipPlayer.Play();
			if (CrossFadeRemaining > 0.0f)
			{
				Proxy.PreviousClipPlayer.Play();
			}
			bPoseDirty = TRUE;
		}
		if (Proxy.LayerClipPlayer.GetClip())
		{
			Proxy.LayerClipPlayer.Play();
			bPoseDirty = TRUE;
		}
		if (Proxy.AdditiveClipPlayer.GetClip())
		{
			Proxy.AdditiveClipPlayer.Play();
			bPoseDirty = TRUE;
		}
		if (AnimGraph)
		{
			Proxy.AnimGraphRuntime.Resume();
			bPoseDirty = TRUE;
		}
	}

	void EAnimInstance::Stop()
	{
		EndNotifyStates(NotifyDispatcher.ActiveBaseNotifyStates);
		EndNotifyStates(NotifyDispatcher.PreviousBaseNotifyStates);
		ClearGraphNotifyStates();
		ClearAllMontages();
		ResetRootMotionState();
		if (BlendSpace)
		{
			Proxy.BlendSpaceNode.Stop();
		}
		Proxy.LayerClipPlayer.Pause();
		Proxy.LayerClipPlayer.SetPositionSeconds(0.0f);
		Proxy.AdditiveClipPlayer.Pause();
		Proxy.AdditiveClipPlayer.SetPositionSeconds(0.0f);
		Proxy.AnimGraphRuntime.Stop();
		Proxy.ClipPlayer.Reset();
		CancelCrossFade();
		CurrentClipIndex = -1;
		bPoseDirty = TRUE;
	}

	void EAnimInstance::SetPlayRate(FLOAT InPlayRate)
	{
		if (BlendSpace)
		{
			Proxy.BlendSpaceNode.SetPlayRate(InPlayRate);
		}
		Proxy.ClipPlayer.SetPlayRate(InPlayRate);
		LayerPlayRate = InPlayRate;
		AdditivePlayRate = InPlayRate;
		Proxy.LayerClipPlayer.SetPlayRate(InPlayRate);
		Proxy.AdditiveClipPlayer.SetPlayRate(InPlayRate);
		Proxy.AnimGraphRuntime.SetPlayRate(InPlayRate);
	}

	FLOAT EAnimInstance::GetPlayRate() const
	{
		return (BlendSpace ? Proxy.BlendSpaceNode.GetPlayRate() : Proxy.ClipPlayer.GetPlayRate());
	}

	void EAnimInstance::SetLoop(BOOL32 InIsLoop)
	{
		SetLoopMode(InIsLoop ? EAnimationLoopMode::ANIMATION_LOOP_REPEAT : EAnimationLoopMode::ANIMATION_LOOP_ONCE);
	}

	void EAnimInstance::SetLoopMode(EAnimationLoopMode InLoopMode)
	{
		if (BlendSpace)
		{
			Proxy.BlendSpaceNode.SetLoopMode(InLoopMode);
		}
		Proxy.ClipPlayer.SetLoopMode(InLoopMode);
		LayerLoopMode = InLoopMode;
		Proxy.LayerClipPlayer.SetLoopMode(InLoopMode);
	}

	EAnimationLoopMode EAnimInstance::GetLoopMode() const
	{
		return (BlendSpace ? Proxy.BlendSpaceNode.GetLoopMode() : Proxy.ClipPlayer.GetLoopMode());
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
		EndNotifyStates(NotifyDispatcher.ActiveBaseNotifyStates);
		ClearGraphNotifyStates();
		ResetRootMotionState();
		Proxy.BlendSpaceNode.SetPositionSeconds(InPositionSeconds);
		Proxy.ClipPlayer.SetPositionSeconds(InPositionSeconds);
		Proxy.LayerClipPlayer.SetPositionSeconds(InPositionSeconds);
		Proxy.AdditiveClipPlayer.SetPositionSeconds(InPositionSeconds);
		Proxy.AnimGraphRuntime.SetPositionSeconds(InPositionSeconds);
		bPoseDirty = TRUE;
	}

	FLOAT EAnimInstance::GetPositionSeconds() const
	{
		return (BlendSpace ? Proxy.BlendSpaceNode.GetPositionSeconds() : Proxy.ClipPlayer.GetPositionSeconds());
	}

	BOOL32 EAnimInstance::IsPlaying() const
	{
		if ((AnimGraph) && (Proxy.AnimGraphRuntime.IsPlaying()))
		{
			return TRUE;
		}
		if ((BlendSpace) && (Proxy.BlendSpaceNode.IsPlaying()))
		{
			return TRUE;
		}
		if (Proxy.ClipPlayer.IsPlaying())
		{
			return TRUE;
		}
		return (((Proxy.LayerClipPlayer.IsPlaying()) || (Proxy.AdditiveClipPlayer.IsPlaying())) ? TRUE : FALSE);
	}

	const ESkeletonAnimationClip* EAnimInstance::GetCurrentClip() const
	{
		if (BlendSpace)
		{
			return Proxy.BlendSpaceNode.GetDominantClip();
		}
		return Proxy.ClipPlayer.GetClip();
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
		const FAnimPose& OutputPose = Proxy.Graph.GetPose(Proxy.OutputPoseIndex);
		return EAnimCurveMath::FindValue(OutputPose.Curves, InName);
	}

	void EAnimInstance::SetBaseClipInertializationEnabled(BOOL32 InIsEnabled)
	{
		bBaseClipInertializationEnabled = InIsEnabled;
		if ((bBaseClipInertializationEnabled == FALSE)
			&& ((bBaseClipInertiaPending != FALSE) || (Proxy.BaseClipInertia.IsActive())))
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
		return Proxy.BaseClipInertia.IsActive();
	}

	FLOAT EAnimInstance::GetBaseClipInertializationAlpha() const
	{
		return Proxy.BaseClipInertia.GetAlpha();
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
		EndNotifyStates(NotifyDispatcher.ActiveBaseNotifyStates);
		ResetRootMotionState();
		Proxy.ClipPlayer.Reset();
		CancelCrossFade();
		CurrentClipIndex = -1;

		BlendSpace = InBlendSpace;
		BaseBlendSpaceLease.reset();
		{
			TUniquePtr<TAssetLease<EAnimBlendSpaceAsset, EAnimBlendSpaceManager>> Lease;
			if (EAnimBlendSpaceManager::GetManagerSingleton()->AcquireBlendSpaceLeaseByResource(InBlendSpace, Lease))
			{
				BaseBlendSpaceLease = static_cast<TUniquePtr<TAssetLease<EAnimBlendSpaceAsset, EAnimBlendSpaceManager>>&&>(Lease);
			}
		}
		if (!BindBlendSpace())
		{
			BlendSpace = nullptr;
			BaseBlendSpaceLease.reset();
			Proxy.BlendSpaceNode.Clear();
			BlendSpaceAnimationAssets.Empty();
		BlendSpaceAnimationAssetLeases.Empty();
			RefreshAnimationAssetHolders();
			return FALSE;
		}
		bPoseDirty = TRUE;
		RefreshAnimationAssetHolders();
		return TRUE;
	}

	void EAnimInstance::ClearBlendSpace()
	{
		Proxy.BlendSpaceNode.Clear();
		BlendSpace = nullptr;
		BaseBlendSpaceLease.reset();
		BlendSpaceAnimationAssets.Empty();
		BlendSpaceAnimationAssetLeases.Empty();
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
		Proxy.BlendSpaceNode.SetSamplePosition(InX, InY);
		if (BlendSpace)
		{
			bPoseDirty = TRUE;
		}
	}

	FLOAT EAnimInstance::GetBlendSpacePositionX() const
	{
		return Proxy.BlendSpaceNode.GetSamplePositionX();
	}

	FLOAT EAnimInstance::GetBlendSpacePositionY() const
	{
		return Proxy.BlendSpaceNode.GetSamplePositionY();
	}

	void EAnimInstance::SetBlendSpaceSyncPhases(BOOL32 InIsEnabled)
	{
		Proxy.BlendSpaceNode.SetSyncPhasesEnabled(InIsEnabled);
		if (BlendSpace)
		{
			bPoseDirty = TRUE;
		}
	}

	BOOL32 EAnimInstance::IsBlendSpaceSyncPhasesEnabled() const
	{
		return Proxy.BlendSpaceNode.IsSyncPhasesEnabled();
	}

	BOOL32 EAnimInstance::BindBlendSpace()
	{
		Proxy.BlendSpaceNode.Clear();
		BlendSpaceAnimationAssets.Empty();
		BlendSpaceAnimationAssetLeases.Empty();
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
				TUniquePtr<TAssetLease<ESkeletonAnimationAsset, EAnimationManager>> SampleLease;
				if (EAnimationManager::GetManagerSingleton()->AcquireSkeletonAnimationLeaseByResource(
					LoadedAnimationAsset, SampleLease))
				{
					BlendSpaceAnimationAssetLeases.Add(static_cast<TUniquePtr<TAssetLease<ESkeletonAnimationAsset, EAnimationManager>>&&>(SampleLease));
				}
			}
			SampleAnimations[SampleIndex] = LoadedAnimationAsset->GetStoragedResource();
		}

		Proxy.BlendSpaceNode.SetBoneContainer(Proxy.BoneContainer.IsValid() ? &Proxy.BoneContainer : nullptr);
		if (!Proxy.BlendSpaceNode.SetBlendSpace(BlendSpace, Skeleton, SampleAnimations))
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
		Proxy.LayerClipPlayer.Reset();
		Proxy.LayeredBlendNode.SetBoneWeights(LayerBoneWeights);
		Proxy.LayeredBlendNode.SetLayerWeight(1.0f);
		bPoseDirty = TRUE;
	}

	void EAnimInstance::SetAnimationLayerWeight(FLOAT InWeight)
	{
		LayerWeight = EMath::Clamp(InWeight, 0.0f, 1.0f);
		bPoseDirty = TRUE;
	}

	BOOL32 EAnimInstance::HasAnimationLayer() const
	{
		return (((Proxy.LayerClipPlayer.GetClip() != nullptr) && (LayerBoneWeights.Num() > 0)) ? TRUE : FALSE);
	}

	FLOAT EAnimInstance::GetAnimationLayerWeight() const
	{
		return LayerWeight;
	}

	BOOL32 EAnimInstance::BindAnimationLayer()
	{
		Proxy.LayerClipPlayer.Reset();
		LayerBoneWeights.Empty();
		Proxy.LayeredBlendNode.SetBoneWeights(LayerBoneWeights);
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
			Proxy.LayeredBlendNode.SetBoneWeights(LayerBoneWeights);
			return FALSE;
		}

		Proxy.LayeredBlendNode.SetBoneWeights(LayerBoneWeights);
		Proxy.LayerClipPlayer.SetClip(Clip, ClipIndex);
		Proxy.LayerClipPlayer.SetLoopMode(LayerLoopMode);
		Proxy.LayerClipPlayer.SetPlayRate(LayerPlayRate);
		Proxy.LayerClipPlayer.Play();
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
		Proxy.AdditiveClipPlayer.Reset();
		Proxy.AdditiveReferenceClipPlayer.Reset();
		Proxy.AdditiveApplyNode.SetBoneWeights(AdditiveBoneWeights);
		Proxy.AdditiveApplyNode.SetWeight(1.0f);
		bPoseDirty = TRUE;
	}

	void EAnimInstance::SetAdditiveAnimationLayerWeight(FLOAT InWeight)
	{
		AdditiveWeight = EMath::Clamp(InWeight, 0.0f, 1.0f);
		bPoseDirty = TRUE;
	}

	BOOL32 EAnimInstance::HasAdditiveAnimationLayer() const
	{
		return (((Proxy.AdditiveClipPlayer.GetClip() != nullptr) && (AdditiveBoneWeights.Num() > 0)) ? TRUE : FALSE);
	}

	FLOAT EAnimInstance::GetAdditiveAnimationLayerWeight() const
	{
		return AdditiveWeight;
	}

	BOOL32 EAnimInstance::BindAdditiveAnimationLayer()
	{
		Proxy.AdditiveClipPlayer.Reset();
		Proxy.AdditiveReferenceClipPlayer.Reset();
		AdditiveBoneWeights.Empty();
		Proxy.AdditiveApplyNode.SetBoneWeights(AdditiveBoneWeights);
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
			Proxy.AdditiveApplyNode.SetBoneWeights(AdditiveBoneWeights);
			return FALSE;
		}
		Proxy.AdditiveApplyNode.SetBoneWeights(AdditiveBoneWeights);

		Proxy.AdditiveClipPlayer.SetClip(Clip, ClipIndex);
		Proxy.AdditiveClipPlayer.SetLoopMode(EAnimationLoopMode::ANIMATION_LOOP_REPEAT);
		Proxy.AdditiveClipPlayer.SetPlayRate(AdditivePlayRate);
		Proxy.AdditiveClipPlayer.Play();
		if (ReferenceClip)
		{
			// The reference is a pose, not a timeline: sample it at zero and leave it paused.
			Proxy.AdditiveReferenceClipPlayer.SetClip(ReferenceClip, ReferenceClipIndex);
			Proxy.AdditiveReferenceClipPlayer.SetLoopMode(EAnimationLoopMode::ANIMATION_LOOP_ONCE);
			Proxy.AdditiveReferenceClipPlayer.SetPositionSeconds(0.0f);
			Proxy.AdditiveReferenceClipPlayer.Pause();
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

	void EAnimInstance::SetAimOffsetEnabled(BOOL32 InIsEnabled)
	{
		if ((InIsEnabled != FALSE) && (AnimGraph))
		{
			PE_LOG_LOG(EString(PE_TEXT("Animation: AnimGraph cleared because the fixed aim offset was enabled.")));
			ClearAnimGraph();
		}
		bAimOffsetEnabled = ((InIsEnabled != FALSE) ? TRUE : FALSE);
		bPoseDirty = TRUE;
	}

	BOOL32 EAnimInstance::IsAimOffsetEnabled() const
	{
		return bAimOffsetEnabled;
	}

	void EAnimInstance::SetAimOffsetWeight(FLOAT InWeight)
	{
		AimOffsetWeight = EMath::Clamp(InWeight, 0.0f, 1.0f);
		Proxy.AimOffsetNode.SetWeight(AimOffsetWeight);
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
		Proxy.AimOffsetNode.SetAngles(AimOffsetYaw, AimOffsetPitch);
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
			Proxy.AimOffsetNode.SetSettings(Settings, AimOffsetWeight);
			return;
		}

		const ESkeleton& Skeleton = *SkeletonPtr;
		const ESkeleton::EBonePart& Bones = Skeleton.GetBonePart();
		USHORT TargetBoneIndex = 0u;
		if (!Skeleton.GetBoneMapping().FindValue(AimOffsetBoneName, TargetBoneIndex)
			|| (static_cast<INT32>(TargetBoneIndex) >= Bones.Num()))
		{
			Proxy.AimOffsetNode.SetSettings(Settings, AimOffsetWeight);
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
			Proxy.AimOffsetNode.SetSettings(Settings, AimOffsetWeight);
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
		Proxy.AimOffsetNode.SetSettings(Settings, AimOffsetWeight);
	}

	void EAnimInstance::UpdateAimOffsetSettings()
	{
		Proxy.AimOffsetNode.SetAngles(AimOffsetYaw, AimOffsetPitch);
		Proxy.AimOffsetNode.SetWeight(AimOffsetWeight);
	}

	BOOL32 EAnimInstance::IsAimOffsetActive() const
	{
		return (((bAimOffsetEnabled) && (AimOffsetWeight > 1.0e-5f))
			&& (AimOffsetChain.Num() > 0)
			&& ((EMath::Abs(AimOffsetYaw) > 1.0e-4f) || (EMath::Abs(AimOffsetPitch) > 1.0e-4f))) ? TRUE : FALSE;
	}

	void EAnimInstance::SetBuiltinGraphEnabled(BOOL32 InIsEnabled)
	{
		bBuiltinGraphEnabled = ((InIsEnabled != FALSE) ? TRUE : FALSE);
		if (bBuiltinGraphEnabled == FALSE)
		{
			Proxy.BuiltinGraph.Reset();
		}
		bPoseDirty = TRUE;
	}

	BOOL32 EAnimInstance::IsBuiltinGraphEnabled() const
	{
		return bBuiltinGraphEnabled;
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
		Proxy.AimOffsetNode.SetSettings(FAimOffsetSettings(), 1.0f);

		Proxy.Parameters.Initialize(InAnimGraph->Parameters);
		AnimGraph = InAnimGraph;
		AnimGraphAssetLease.reset();
		{
			TUniquePtr<TAssetLease<EAnimGraphAsset, EAnimGraphManager>> Lease;
			if (EAnimGraphManager::GetManagerSingleton()->AcquireAnimGraphLeaseByResource(InAnimGraph, Lease))
			{
				AnimGraphAssetLease = static_cast<TUniquePtr<TAssetLease<EAnimGraphAsset, EAnimGraphManager>>&&>(Lease);
			}
		}
		if (!BindAnimGraph())
		{
			AnimGraph = nullptr;
			AnimGraphAssetLease.reset();
			Proxy.AnimGraphRuntime.Clear();
			Proxy.ExternalPoseNode.SetExternalPose(nullptr);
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
		Proxy.AnimGraphRuntime.Clear();
		Proxy.ExternalPoseNode.SetExternalPose(nullptr);
		AnimGraph = nullptr;
		AnimGraphAssetLease.reset();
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
		return Proxy.AnimGraphRuntime.GetFirstStateMachineInstance();
	}

	void EAnimInstance::SetRetargetSourcePose(const ESkeleton* InSkeleton, const FAnimPose& InPose)
	{
		Proxy.GraphRetargetSourceSkeleton = InSkeleton;
		Proxy.GraphRetargetSourceSkeletonLease.reset();
		if (InSkeleton)
		{
			TUniquePtr<TAssetLease<ESkeletonAsset, ESkeletonAssetManager>> Lease;
			if (ESkeletonAssetManager::GetManagerSingleton()->AcquireSkeletonLeaseByResource(InSkeleton, Lease))
			{
				Proxy.GraphRetargetSourceSkeletonLease = static_cast<TUniquePtr<TAssetLease<ESkeletonAsset, ESkeletonAssetManager>>&&>(Lease);
			}
		}
		Proxy.GraphRetargetSourcePose = InPose;
		Proxy.GraphRetargetSourcePoseVersion += 1u;
		Proxy.GraphExternalContext.RetargetSourcePose.Skeleton = Proxy.GraphRetargetSourceSkeleton;
		Proxy.GraphExternalContext.RetargetSourcePose.Version = Proxy.GraphRetargetSourcePoseVersion;
	}

	void EAnimInstance::ClearRetargetSourcePose()
	{
		Proxy.GraphRetargetSourceSkeleton = nullptr;
		Proxy.GraphRetargetSourceSkeletonLease.reset();
		Proxy.GraphRetargetSourcePose = FAnimPose();
		Proxy.GraphRetargetSourcePoseVersion += 1u;
		Proxy.GraphExternalContext.RetargetSourcePose.Skeleton = nullptr;
		Proxy.GraphExternalContext.RetargetSourcePose.Version = Proxy.GraphRetargetSourcePoseVersion;
	}

	BOOL32 EAnimInstance::HasRetargetSourcePose() const
	{
		return ((Proxy.GraphRetargetSourceSkeleton) && (Proxy.GraphRetargetSourcePose.GetBoneNum() > 0)) ? TRUE : FALSE;
	}

#if ENGINE_EDITOR_ONLY
	void EAnimInstance::SetPreviewSkeletonOverride(const EString& InSkeletonName, const ESkeleton* InSkeleton)
	{
		Proxy.AnimGraphRuntime.SetSkeletonOverride(InSkeletonName, InSkeleton);
	}

	void EAnimInstance::SetPreviewRetargetOverride(const EString& InAssetName, const EAnimRetarget* InRetarget)
	{
		Proxy.AnimGraphRuntime.SetRetargetAssetOverride(InAssetName, InRetarget);
	}

	void EAnimInstance::SetPreviewAnimationOverride(const EString& InAssetName, const ESkeletonAnimation* InAnimation)
	{
		Proxy.AnimGraphRuntime.SetAnimationAssetOverride(InAssetName, InAnimation);
	}

	void EAnimInstance::ClearPreviewGraphOverrides()
	{
		Proxy.AnimGraphRuntime.ClearOverrides();
	}
#endif

	void EAnimInstance::SetMotionMatchingInput(const Vector3& InDesiredVelocityLocal
		, FLOAT InDesiredYawRate)
	{
		BuildDesiredTrajectory(InDesiredVelocityLocal, Proxy.MotionMatchingTrajectory, InDesiredYawRate);
		Proxy.bMotionMatchingInputValid = TRUE;
		Proxy.GraphExternalContext.MotionMatchingTrajectory = &Proxy.MotionMatchingTrajectory;
	}

	void EAnimInstance::ClearMotionMatchingInput()
	{
		Proxy.MotionMatchingTrajectory.Samples.Empty();
		Proxy.MotionMatchingTrajectory.Version += 1u;
		Proxy.bMotionMatchingInputValid = FALSE;
		Proxy.GraphExternalContext.MotionMatchingTrajectory = nullptr;
	}

	void EAnimInstance::SetMotionMatchingIntent(const FMotionMatchingIntent& InIntent)
	{
		Proxy.GraphExternalContext.MotionMatchingIntent = InIntent;
		Proxy.GraphExternalContext.bMotionMatchingIntentValid = TRUE;
	}

	void EAnimInstance::ClearMotionMatchingIntent()
	{
		Proxy.GraphExternalContext.MotionMatchingIntent = FMotionMatchingIntent();
		Proxy.GraphExternalContext.bMotionMatchingIntentValid = FALSE;
	}

	BOOL32 EAnimInstance::HasMotionMatchingIntent() const
	{
		return Proxy.GraphExternalContext.bMotionMatchingIntentValid;
	}

	BOOL32 EAnimInstance::HasMotionMatchingInput() const
	{
		return ((Proxy.bMotionMatchingInputValid != FALSE) && (Proxy.MotionMatchingTrajectory.Samples.Num() > 0)) ? TRUE : FALSE;
	}

	const FAnimTrajectory& EAnimInstance::GetMotionMatchingTrajectory() const
	{
		return Proxy.MotionMatchingTrajectory;
	}

	void EAnimInstance::SetMotionMatchingWeightOverride(const FMotionDatabaseFeatureWeights& InWeights)
	{
		Proxy.MotionMatchingWeightOverride = InWeights;
		Proxy.bMotionMatchingWeightOverrideValid = TRUE;
		Proxy.GraphExternalContext.MotionMatchingWeightOverride = &Proxy.MotionMatchingWeightOverride;
	}

	void EAnimInstance::ClearMotionMatchingWeightOverride()
	{
		Proxy.bMotionMatchingWeightOverrideValid = FALSE;
		Proxy.MotionMatchingWeightOverride = FMotionDatabaseFeatureWeights();
		Proxy.GraphExternalContext.MotionMatchingWeightOverride = nullptr;
	}

	BOOL32 EAnimInstance::HasMotionMatchingWeightOverride() const
	{
		return Proxy.bMotionMatchingWeightOverrideValid;
	}

	void EAnimInstance::SetMotionMatchingFootLockWeight(FLOAT InWeight)
	{
		Proxy.GraphExternalContext.MotionMatchingFootLockWeightOverride = EMath::Clamp(InWeight, 0.0f, 1.0f);
	}

	void EAnimInstance::ClearMotionMatchingFootLockWeight()
	{
		Proxy.GraphExternalContext.MotionMatchingFootLockWeightOverride = -1.0f;
	}

	BOOL32 EAnimInstance::HasMotionMatchingFootLockOverride() const
	{
		return (Proxy.GraphExternalContext.MotionMatchingFootLockWeightOverride >= 0.0f) ? TRUE : FALSE;
	}

	BOOL32 EAnimInstance::GetMotionMatchingDebugSnapshot(FMotionMatchingDebugSnapshot& OutSnapshot) const
	{
		// The node's debug fields are written by the worker during EvaluatePose; wait for that
		// finish without firing commit callbacks before reading them from the game/editor thread.
		FAnimationEvaluationScheduler::Get().WaitForWorkers();
		const FAnimNode_GraphMotionMatching* Node = Proxy.AnimGraphRuntime.GetFirstMotionMatchingNode();
		return (Node ? Node->GetDebugSnapshot(OutSnapshot) : FALSE);
	}

	BOOL32 EAnimInstance::BindAnimGraph()
	{
		AnimGraphGeneration += 1u;
		ClearGraphNotifyStates();
		Proxy.AnimGraphRuntime.Clear();
		Proxy.ExternalPoseNode.SetExternalPose(nullptr);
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
		if (!Proxy.AnimGraphRuntime.Build(AnimGraph, Skeleton, Proxy.Binding, Proxy.Parameters, Error
			, &Proxy.BoneContainer, nullptr, nullptr, &Proxy.GraphExternalContext))
		{
			PE_LOG_WARN(EString(PE_TEXT("Animation: AnimGraph did not compile: ")) + AnimGraph->Name
				+ EString(PE_TEXT(" (")) + Error + EString(PE_TEXT(")")));
			Proxy.AnimGraphRuntime.Clear();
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
		Proxy.BlendSpaceNode.SetBoneLODDepth(AnimationBoneLODDepth);
		Proxy.AnimGraphRuntime.SetBoneLODDepth(AnimationBoneLODDepth);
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

	BOOL32 EAnimInstance::HasAnimationParameter(const EString& InName) const
	{
		if (!AnimGraph)
		{
			return FALSE;
		}
		return (Proxy.Parameters.FindIndex(InName) >= 0) ? TRUE : FALSE;
	}

	FAnimInstanceProxy& EAnimInstance::GetProxy()
	{
		return Proxy;
	}

	const FAnimInstanceProxy& EAnimInstance::GetProxy() const
	{
		return Proxy;
	}

	void EAnimInstance::SetTwoBoneIKEnabled(BOOL32 InIsEnabled)
	{
		bTwoBoneIKEnabled = ((InIsEnabled != FALSE) ? TRUE : FALSE);
		if (!bTwoBoneIKEnabled)
		{
			Proxy.TwoBoneIKNode.SetEnabled(FALSE);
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
		Proxy.TwoBoneIKNode.SetEnabled(FALSE);
		Proxy.GraphExternalContext.bTwoBoneIKValid = FALSE;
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
		Proxy.TwoBoneIKNode.SetSettings(Settings, TwoBoneIKWeight);
		Proxy.TwoBoneIKNode.SetEnabled(TRUE);
		Proxy.GraphExternalContext.TwoBoneIKSettings = Settings;
		Proxy.GraphExternalContext.TwoBoneIKWeight = TwoBoneIKWeight;
		Proxy.GraphExternalContext.bTwoBoneIKValid = TRUE;
	}

	void EAnimInstance::UpdateFootGroundSamples()
	{
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			Proxy.GraphExternalContext.FootGround[FootIndex] = FAnimFootGroundSample();
		}
		FAnimNode_GraphMotionMatching* Node = Proxy.AnimGraphRuntime.GetFirstMotionMatchingNode();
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

		if (!WorldQuery)
		{
			return;
		}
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
			FAnimWorldRayHit Hit;
			if ((!WorldQuery->RaycastGround(RayOrigin, -WorldUp, TraceDistance, Hit)) || (Hit.bHit == FALSE))
			{
				continue;
			}
			const Vector3 LocalHit = Matrix4x4TransformPosition(WorldToLocal, Hit.Position);
			const Vector4 LocalNormal4 = Matrix4x4TransformVector(WorldToLocal
				, Vector4(Hit.Normal.x, Hit.Normal.y, Hit.Normal.z, 0.0f));
			const Vector3 LocalNormal = Vector3::Normalize(Vector3(LocalNormal4.x, LocalNormal4.y, LocalNormal4.z));
			if (LocalNormal.Length() <= 1.0e-4f)
			{
				continue;
			}
			Proxy.GraphExternalContext.FootGround[FootIndex].bValid = TRUE;
			Proxy.GraphExternalContext.FootGround[FootIndex].Position = LocalHit;
			Proxy.GraphExternalContext.FootGround[FootIndex].Normal = LocalNormal;
		}
	}

	BOOL32 EAnimInstance::PlayMontage(const EAnimMontage* InMontage, const EString& InSectionName, FLOAT InPlayRate)
	{
		return Proxy.MontageController.PlayMontage(*this, InMontage, InSectionName, InPlayRate);
	}

	void EAnimInstance::StopMontage(FLOAT InBlendOutSeconds)
	{
		Proxy.MontageController.StopMontage(*this, InBlendOutSeconds);
	}

	void EAnimInstance::StopMontage(const EString& InSlotName, FLOAT InBlendOutSeconds)
	{
		Proxy.MontageController.StopMontage(*this, InSlotName, InBlendOutSeconds);
	}

	void EAnimInstance::PauseMontage()
	{
		Proxy.MontageController.PauseMontage(*this);
	}

	void EAnimInstance::PauseMontage(const EString& InSlotName)
	{
		Proxy.MontageController.PauseMontage(*this, InSlotName);
	}

	void EAnimInstance::ResumeMontage()
	{
		Proxy.MontageController.ResumeMontage(*this);
	}

	void EAnimInstance::ResumeMontage(const EString& InSlotName)
	{
		Proxy.MontageController.ResumeMontage(*this, InSlotName);
	}

	void EAnimInstance::SetMontagePositionSeconds(FLOAT InPositionSeconds)
	{
		Proxy.MontageController.SetMontagePositionSeconds(*this, InPositionSeconds);
	}

	void EAnimInstance::SetMontagePlayRate(FLOAT InPlayRate)
	{
		Proxy.MontageController.SetMontagePlayRate(*this, InPlayRate);
	}

	void EAnimInstance::SetMontageLoopMode(EAnimationLoopMode InLoopMode)
	{
		Proxy.MontageController.SetMontageLoopMode(*this, InLoopMode);
	}

	BOOL32 EAnimInstance::IsMontagePlaying() const
	{
		return Proxy.MontageController.IsMontagePlaying(*this);
	}

	BOOL32 EAnimInstance::IsMontagePlaying(const EString& InSlotName) const
	{
		return Proxy.MontageController.IsMontagePlaying(*this, InSlotName);
	}

	EAnimMontageInstance* EAnimInstance::GetMontageInstance() const
	{
		return Proxy.MontageController.GetMontageInstance(*this);
	}

	EAnimMontageInstance* EAnimInstance::GetMontageInstanceBySlot(const EString& InSlotName) const
	{
		return Proxy.MontageController.GetMontageInstanceBySlot(*this, InSlotName);
	}

	INT32 EAnimInstance::GetMontageInstanceCount() const
	{
		return Proxy.MontageController.GetMontageInstanceCount(*this);
	}

	EAnimMontageInstance* EAnimInstance::GetMontageInstanceAt(INT32 InIndex) const
	{
		return Proxy.MontageController.GetMontageInstanceAt(*this, InIndex);
	}

	void EAnimInstance::SetRootMotionEnabled(BOOL32 InIsEnabled)
	{
		Proxy.RootMotionController.bEnabled = (InIsEnabled ? TRUE : FALSE);
		ResetRootMotionState();
	}

	BOOL32 EAnimInstance::IsRootMotionEnabled() const
	{
		return Proxy.RootMotionController.bEnabled;
	}

	void EAnimInstance::OnSkeletonChanged()
	{
		EndNotifyStates(NotifyDispatcher.ActiveBaseNotifyStates);
		EndNotifyStates(NotifyDispatcher.PreviousBaseNotifyStates);
		ClearGraphNotifyStates();
		ClearAllMontages();
		ResetRootMotionState();
		const BOOL32 bHadBlendSpace = ((BlendSpace != nullptr) ? TRUE : FALSE);
		const FLOAT PreviousBlendX = Proxy.BlendSpaceNode.GetSamplePositionX();
		const FLOAT PreviousBlendY = Proxy.BlendSpaceNode.GetSamplePositionY();
		const FLOAT PreviousBlendPosition = Proxy.BlendSpaceNode.GetPositionSeconds();
		const BOOL32 bBlendSpaceWasPlaying = Proxy.BlendSpaceNode.IsPlaying();
		const FLOAT PreviousLayerPosition = Proxy.LayerClipPlayer.GetPositionSeconds();
		const BOOL32 bLayerWasPlaying = Proxy.LayerClipPlayer.IsPlaying();
		const FLOAT PreviousAdditivePosition = Proxy.AdditiveClipPlayer.GetPositionSeconds();
		const BOOL32 bAdditiveWasPlaying = Proxy.AdditiveClipPlayer.IsPlaying();
		const BOOL32 bWasPlaying = Proxy.ClipPlayer.IsPlaying();
		const INT32 PreviousClipIndex = CurrentClipIndex;
		const FLOAT PreviousPositionSeconds = Proxy.ClipPlayer.GetPositionSeconds();
		const FLOAT PreviousPlayRate = Proxy.ClipPlayer.GetPlayRate();
		const EAnimationLoopMode PreviousLoopMode = Proxy.ClipPlayer.GetLoopMode();

		Proxy.Binding.Unbind();
		Proxy.BoneContainer.Reset();
		Proxy.Graph.SetBoneNum(0);
		Proxy.TwoBoneIKNode.SetEnabled(FALSE);
		TwoBoneIKUpperBoneIndex = -1;
		TwoBoneIKLowerBoneIndex = -1;
		TwoBoneIKEndBoneIndex = -1;
		Proxy.ClipPlayer.Reset();
		CancelCrossFade();
		Proxy.BlendSpaceNode.Clear();
		BlendSpaceAnimationAssets.Empty();
		BlendSpaceAnimationAssetLeases.Empty();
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
					Proxy.ClipPlayer.SetPositionSeconds(PreviousPositionSeconds);
					if (!bWasPlaying)
					{
						Proxy.ClipPlayer.Pause();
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
			else if (Proxy.LayerClipPlayer.GetClip())
			{
				Proxy.LayerClipPlayer.SetPositionSeconds(PreviousLayerPosition);
				if (!bLayerWasPlaying)
				{
					Proxy.LayerClipPlayer.Pause();
				}
			}
			if (!BindAdditiveAnimationLayer())
			{
				PE_LOG_WARN(EString(PE_TEXT("Animation: additive layer did not rebind after a skeleton change: "))
					+ AdditiveClipName);
				ClearAdditiveAnimationLayer();
			}
			else if (Proxy.AdditiveClipPlayer.GetClip())
			{
				Proxy.AdditiveClipPlayer.SetPositionSeconds(PreviousAdditivePosition);
				if (!bAdditiveWasPlaying)
				{
					Proxy.AdditiveClipPlayer.Pause();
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
				Proxy.BlendSpaceNode.SetSamplePosition(PreviousBlendX, PreviousBlendY);
				Proxy.BlendSpaceNode.SetPositionSeconds(PreviousBlendPosition);
				if (!bBlendSpaceWasPlaying)
				{
					Proxy.BlendSpaceNode.Pause();
				}
			}
			else
			{
				PE_LOG_WARN(EString(PE_TEXT("Animation: blend space did not rebind after a skeleton change: "))
					+ (BlendSpace ? BlendSpace->Name : EString()));
				BlendSpace = nullptr;
				Proxy.BlendSpaceNode.Clear();
				BlendSpaceAnimationAssets.Empty();
		BlendSpaceAnimationAssetLeases.Empty();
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

		FAnimRootMotionDelta RootMotionDelta;
		if (!EvaluatePose(AdvanceResult, Skeleton, Component->GetBoneMemoryPool(), RootMotionDelta))
		{
			return FALSE;
		}
		CommitSideEffects(AdvanceResult, RootMotionDelta);
		return TRUE;
	}

	BOOL32 EAnimInstance::Advance(FLOAT InDeltaSeconds, FAnimAdvanceResult& OutAdvance)
	{
		PE_PROFILE_SCOPE(PROFILER_SCOPE_ANIM_ADVANCE);

		PoseUpdateSerial += 1u;
		if (bBaseRootMotionAlignmentPending != FALSE)
		{
			BaseRootMotionAlignmentUpdateSerial = PoseUpdateSerial;
			bBaseRootMotionAlignmentPending = FALSE;
		}
		OutAdvance = FAnimAdvanceResult();
		OutAdvance.DeltaSeconds = InDeltaSeconds;

		if (!Component)
		{
			return FALSE;
		}

		const BOOL32 bBlendSpaceActive = ((Proxy.BlendSpaceNode.HasBlendSpace())
			&& (Proxy.BlendSpaceNode.HasUsableSamples())) ? TRUE : FALSE;
		const BOOL32 bAnimGraphActive = (((AnimGraph) && (Proxy.AnimGraphRuntime.IsBuilt())) ? TRUE : FALSE);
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
		const BOOL32 bCrossFading = ((CrossFadeRemaining > 0.0f) && (Proxy.PreviousClipPlayer.GetClip() != nullptr)) ? TRUE : FALSE;
		// Snapshot both clips before either player advances: the outgoing pose is the last
		// evaluated one and the incoming pose is still at its start time.
		if ((bCrossFading) && (bBaseClipInertiaPending))
		{
			bBaseClipInertiaPending = FALSE;
			BeginBaseClipInertialization(InDeltaSeconds);
		}
		const BOOL32 bBaseClipInertializing = Proxy.BaseClipInertia.IsActive();
		const BOOL32 bAdvancing = ((Proxy.ClipPlayer.IsPlaying()) && (Proxy.ClipPlayer.GetClip() != nullptr)) ? TRUE : FALSE;
		const BOOL32 bPreviousAdvancing = ((bCrossFading) && (Proxy.PreviousClipPlayer.IsPlaying())
			&& (!bBaseClipInertializing)) ? TRUE : FALSE;
		const BOOL32 bBlendSpaceAdvancing = ((bBlendSpaceActive) && (Proxy.BlendSpaceNode.IsPlaying())) ? TRUE : FALSE;
		const BOOL32 bLayerActive = IsAnimationLayerActive();
		const BOOL32 bLayerAdvancing = ((bLayerActive) && (Proxy.LayerClipPlayer.IsPlaying())) ? TRUE : FALSE;
		const BOOL32 bAdditiveActive = IsAdditiveAnimationLayerActive();
		const BOOL32 bAdditiveAdvancing = ((bAdditiveActive) && (Proxy.AdditiveClipPlayer.IsPlaying())) ? TRUE : FALSE;
		const BOOL32 bAimActive = IsAimOffsetActive();
		const BOOL32 bMontageActive = Proxy.MontageSlotNode.HasMontages();
		// Cheap request predicate: the target conversion runs after the gate, so this must not
		// depend on the settings the update produces.
		const BOOL32 bIKActive = ((bTwoBoneIKEnabled != FALSE) && (TwoBoneIKWeight > 1.0e-4f)
			&& (TwoBoneIKUpperBoneIndex >= 0) && (TwoBoneIKLowerBoneIndex >= 0)
			&& (TwoBoneIKEndBoneIndex >= 0)) ? TRUE : FALSE;
		const BOOL32 bMontageTransitionPending = Proxy.MontageSlotNode.HasPendingSectionTransition();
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
			Proxy.AnimGraphRuntime.Update(InDeltaSeconds, (Proxy.RootMotionController.bEnabled != FALSE) ? TRUE : FALSE);
		}

			if (bAdvancing)
			{
				Proxy.ClipPlayer.Advance(InDeltaSeconds);
				CurrentClipAdvanceDelta = InDeltaSeconds;
			}
			if (bPreviousAdvancing)
			{
				Proxy.PreviousClipPlayer.Advance(InDeltaSeconds);
				PreviousClipAdvanceDelta = InDeltaSeconds;
			}
		if (bLayerAdvancing)
		{
			Proxy.LayerClipPlayer.Advance(InDeltaSeconds);
		}
		if (bAdditiveAdvancing)
		{
			// The reference player is a static pose at zero and is deliberately not advanced.
			Proxy.AdditiveClipPlayer.Advance(InDeltaSeconds);
		}

		// The crossfade clock belongs to Advance. EvaluatePose only consumes the weight, so the
		// graph's blend node never has to mutate instance state while building a pose.
		BOOL32 bCrossFadingThisFrame = bCrossFading;
		BOOL32 bBaseClipInertializingThisFrame = bBaseClipInertializing;
		if (bBaseClipInertializing)
		{
			// The inertial helper owns the duration; the linear clock is frozen because the
			// outgoing player is no longer advancing.
			Proxy.BaseClipInertia.Advance(InDeltaSeconds);
			if (Proxy.BaseClipInertia.IsActive() == FALSE)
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

		const BOOL32 bBuiltinGraphUsable = ((bBuiltinGraphEnabled) && (bAnimGraphActive == FALSE)
			&& (Proxy.Binding.IsValid()) && (Proxy.BoneContainer.IsValid())) ? TRUE : FALSE;
		if (bBuiltinGraphUsable)
		{
			FAnimBuiltinGraphSettings BuiltinSettings;
			BuiltinSettings.bLayerActive = bLayerActive;
			BuiltinSettings.LayerClipName = LayerClipName;
			BuiltinSettings.LayerBoneNames = LayerBoneNames;
			BuiltinSettings.LayerWeight = LayerWeight;
			BuiltinSettings.LayerPlayRate = LayerPlayRate;
			BuiltinSettings.LayerLoopMode = LayerLoopMode;
			BuiltinSettings.bAdditiveActive = bAdditiveActive;
			BuiltinSettings.AdditiveClipName = AdditiveClipName;
			BuiltinSettings.AdditiveReferenceClipName = AdditiveReferenceClipName;
			BuiltinSettings.AdditiveBoneNames = AdditiveBoneNames;
			BuiltinSettings.AdditiveWeight = AdditiveWeight;
			BuiltinSettings.AdditivePlayRate = AdditivePlayRate;
			BuiltinSettings.bAimActive = bAimActive;
			BuiltinSettings.AimBoneName = AimOffsetBoneName;
			BuiltinSettings.AimChainLength = AimOffsetChainLength;
			BuiltinSettings.AimWeight = AimOffsetWeight;
			BuiltinSettings.AimYaw = AimOffsetYaw;
			BuiltinSettings.AimPitch = AimOffsetPitch;
			BuiltinSettings.bSlotActive = bMontageActive;
			BuiltinSettings.bIKActive = bIKActive;
			BuiltinSettings.bBaseBlendSpaceActive = bBlendSpaceActive;
			BuiltinSettings.bBaseInertializing = bBaseClipInertializingThisFrame && (!bBlendSpaceActive);
			BuiltinSettings.bBaseCrossFading = bCrossFadingThisFrame
				&& (!bBaseClipInertializingThisFrame) && (!bBlendSpaceActive);
			BuiltinSettings.bRootMotionEnabled = (Proxy.RootMotionController.bEnabled != FALSE) ? TRUE : FALSE;
			BuiltinSettings.BaseCrossFadeWeight = OutAdvance.CrossFadeWeight;
			BuiltinSettings.BaseCurrentNode = &Proxy.CurrentClipNode;
			BuiltinSettings.BasePreviousNode = &Proxy.PreviousClipNode;
			BuiltinSettings.BaseBlendSpaceNode = &Proxy.BlendSpaceNode;
			BuiltinSettings.BaseInertia = &Proxy.BaseClipInertia;
			OutAdvance.bBuiltinGraphActive = Proxy.BuiltinGraph.Update(InDeltaSeconds, BuiltinSettings
				, Proxy.Binding.GetSkeleton(), &Proxy.Binding, &Proxy.Parameters
				, (Proxy.BoneContainer.IsValid() ? &Proxy.BoneContainer : nullptr)
				, &Proxy.MontageController.Stack, &Proxy.GraphExternalContext);
		}

		// Fixed/built-in node wiring is game-thread data; EvaluatePose only evaluates it.
		PreparePoseGraphWiring(OutAdvance);

		// Node clocks (montage layers today) advance on the game thread before the pose stage.
		// EvaluatePose only evaluates, which keeps its worker-safe contract.
		FAnimUpdateContext UpdateContext;
		UpdateContext.DeltaSeconds = InDeltaSeconds;
		UpdateContext.CrossFadeWeight = OutAdvance.CrossFadeWeight;
		UpdateContext.bCrossFading = bCrossFadingThisFrame;
		UpdateContext.bRootMotionEnabled = (Proxy.RootMotionController.bEnabled != FALSE) ? TRUE : FALSE;
		// Montage clocks are global to the instance, not to the fixed Slot node: graph Slot
		// nodes and inactive graph states still need them advanced exactly once per frame.
		Proxy.MontageController.Advance(InDeltaSeconds);
		Proxy.Graph.Update(UpdateContext);
		return TRUE;
	}

	void EAnimInstance::PreparePoseGraphWiring(const FAnimAdvanceResult& InAdvance)
	{
		const BOOL32 bGraphBase = InAdvance.bAnimGraphActive;
		const BOOL32 bBuiltinGraph = InAdvance.bBuiltinGraphActive;
		const BOOL32 bBlendSpaceBase = ((InAdvance.bBlendSpaceActive) && (!bGraphBase)) ? TRUE : FALSE;
		const BOOL32 bBaseInertializing = ((InAdvance.bBaseClipInertializing) && (!bBlendSpaceBase)
			&& (!bGraphBase)) ? TRUE : FALSE;
		const BOOL32 bBaseRebaseActive = ((bHasBasePreviousPoseRebase != FALSE)
			&& (Proxy.RootMotionController.bEnabled != FALSE) && (!bGraphBase)
			&& (!bBlendSpaceBase)) ? TRUE : FALSE;
		Proxy.PreviousClipNode.SetPoseRebaseTransform(bBaseRebaseActive != FALSE
			? &BasePreviousPoseRebaseTransform : nullptr);
		Proxy.CurrentClipNode.SetEnabled((!bBlendSpaceBase) && (!bGraphBase) && (!bBuiltinGraph));
		Proxy.PreviousClipNode.SetEnabled((!bBlendSpaceBase) && (!bGraphBase) && (!bBuiltinGraph)
			&& (InAdvance.bCrossFading) && (!bBaseInertializing));
		Proxy.CrossFadeNode.SetEnabled((!bBlendSpaceBase) && (!bGraphBase) && (!bBuiltinGraph)
			&& (InAdvance.bCrossFading) && (!bBaseInertializing));
		Proxy.CrossFadeNode.SetWeight(InAdvance.CrossFadeWeight);
		Proxy.InertializedBaseNode.SetEnabled(bBaseInertializing && (!bBuiltinGraph));
		Proxy.BlendSpaceNode.SetEnabled(bBlendSpaceBase && (!bBuiltinGraph));
		Proxy.ExternalPoseNode.SetEnabled(bGraphBase);
		if (bGraphBase == FALSE)
		{
			Proxy.ExternalPoseNode.SetExternalPose(nullptr);
		}
		const INT32 BasePoseIndex = (bGraphBase
			? Proxy.ExternalPoseIndex
			: (bBlendSpaceBase
				? Proxy.BlendSpacePoseIndex
				: (bBaseInertializing
					? Proxy.InertializedBasePoseIndex
					: (InAdvance.bCrossFading ? Proxy.BlendPoseIndex : Proxy.CurrentPoseIndex))));

		INT32 PreSlotPoseIndex = BasePoseIndex;
		const BOOL32 bLayer = ((InAdvance.bAnimationLayerActive) && (!bGraphBase)
			&& (!bBuiltinGraph)) ? TRUE : FALSE;
		Proxy.LayerClipNode.SetEnabled(bLayer);
		Proxy.LayeredBlendNode.SetEnabled(bLayer);
		if (bLayer)
		{
			Proxy.LayeredBlendNode.SetInputPoseIndices(BasePoseIndex, Proxy.LayerClipPoseIndex);
			Proxy.LayeredBlendNode.SetLayerWeight(LayerWeight);
			PreSlotPoseIndex = Proxy.LayeredPoseIndex;
		}
		const BOOL32 bAdditive = ((InAdvance.bAdditiveLayerActive) && (!bGraphBase)
			&& (!bBuiltinGraph)) ? TRUE : FALSE;
		Proxy.AdditiveSequenceNode.SetEnabled(bAdditive);
		Proxy.AdditiveApplyNode.SetEnabled(bAdditive);
		if (bAdditive)
		{
			Proxy.AdditiveApplyNode.SetInputPoseIndices(PreSlotPoseIndex, Proxy.AdditivePoseIndex);
			Proxy.AdditiveApplyNode.SetWeight(AdditiveWeight);
			PreSlotPoseIndex = Proxy.AdditiveAppliedPoseIndex;
		}
		const BOOL32 bAim = ((InAdvance.bAimOffsetActive) && (!bGraphBase)
			&& (!bBuiltinGraph)) ? TRUE : FALSE;
		Proxy.AimOffsetNode.SetEnabled(bAim);
		if (bAim)
		{
			Proxy.AimOffsetNode.SetInputPoseIndex(PreSlotPoseIndex);
			PreSlotPoseIndex = Proxy.AimPoseIndex;
		}

		const BOOL32 bGraphSlot = ((bGraphBase) && (Proxy.AnimGraphRuntime.UsesSlotNode())) ? TRUE : FALSE;
		const BOOL32 bHasMontages = ((bGraphSlot == FALSE) && (!bBuiltinGraph)
			&& (Proxy.MontageSlotNode.HasMontages())) ? TRUE : FALSE;
		Proxy.MontageSlotNode.SetEnabled(bHasMontages);
		Proxy.MontageSlotNode.SetInputPoseIndex(PreSlotPoseIndex);
		const INT32 PreIKPoseIndex = (bHasMontages ? Proxy.MontageSlotPoseIndex : PreSlotPoseIndex);
		const BOOL32 bGraphIK = ((bGraphBase) && (Proxy.AnimGraphRuntime.UsesIKNode())) ? TRUE : FALSE;
		const BOOL32 bTwoBoneIK = ((bGraphIK == FALSE) && (!bBuiltinGraph)
			&& (Proxy.TwoBoneIKNode.IsEnabled()) && (Proxy.TwoBoneIKNode.HasValidSettings())) ? TRUE : FALSE;
		Proxy.TwoBoneIKNode.SetInputPoseIndex(PreIKPoseIndex);
		Proxy.OutputNode.SetInputPoseIndex((bBuiltinGraph) ? BasePoseIndex
			: (bTwoBoneIK ? Proxy.IKPoseIndex : PreIKPoseIndex));
	}

	BOOL32 EAnimInstance::EvaluatePose(const FAnimAdvanceResult& InAdvance, const ESkeleton* InSkeleton
		, ESkeletonBoneMemoryPool& InOutBonePool, FAnimRootMotionDelta& OutRootMotionDelta) const
	{
		PE_PROFILE_SCOPE(PROFILER_SCOPE_ANIM_POSE);

		OutRootMotionDelta = FAnimRootMotionDelta();
		if (!InAdvance.bShouldEvaluate)
		{
			return FALSE;
		}

		if (InAdvance.bDefaultPoseOnly)
		{
			// The default-pose path produced no root sample; never carry a previous frame's
			// delta into CommitSideEffects.
			OutRootMotionDelta = FAnimRootMotionDelta();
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
		const BOOL32 bBuiltinGraph = InAdvance.bBuiltinGraphActive;
		if (bGraphBase)
		{
			const FAnimPose* GraphBasePose = Proxy.AnimGraphRuntime.Evaluate(&Proxy.BoneContainer
				, (Proxy.RootMotionController.bEnabled != FALSE) ? TRUE : FALSE);
			Proxy.ExternalPoseNode.SetExternalPose(GraphBasePose);
		}

		FAnimPose* GraphPose = nullptr;
		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_ANIM_GRAPH);
			FAnimEvaluateContext EvaluateContext;
			EvaluateContext.Skeleton = InSkeleton;
			EvaluateContext.Binding = &Proxy.Binding;
			EvaluateContext.BoneContainer = (Proxy.BoneContainer.IsValid() ? &Proxy.BoneContainer : nullptr);
			EvaluateContext.bRootMotionEnabled = (Proxy.RootMotionController.bEnabled != FALSE) ? TRUE : FALSE;
			GraphPose = &Proxy.Graph.Evaluate(EvaluateContext);
			if (bBuiltinGraph)
			{
				FAnimPose* BuiltinPose = Proxy.BuiltinGraph.Evaluate(EvaluateContext);
				if (BuiltinPose)
				{
					GraphPose = BuiltinPose;
				}
			}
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
		// Source clip nodes already produced a root-relative pose and this update's root
		// delta on the pose channel; no final-pose differencing or pose lock runs here.
		if ((Proxy.RootMotionController.bEnabled != FALSE) && (bGraphBase == FALSE)
			&& (InAdvance.bBlendSpaceActive == FALSE)
			&& (BaseRootMotionAlignmentUpdateSerial == PoseUpdateSerial))
		{
			GraphPose->RootMotion = EAnimRootMotion::ComposeDeltas(
				BaseRootMotionAlignmentDelta, GraphPose->RootMotion);
		}
		OutRootMotionDelta = ((Proxy.RootMotionController.bEnabled != FALSE)
			? GraphPose->RootMotion : FAnimRootMotionDelta());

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
			if (const ESkeletonAnimationClip* BaseClip = Proxy.ClipPlayer.GetClip())
			{
				UpdateNotifyStates(NotifyDispatcher.ActiveBaseNotifyStates, BaseClip->Notifies, Proxy.ClipPlayer, TRUE, InAdvance.DeltaSeconds);
			}
			DispatchNotifies(Proxy.ClipPlayer);
		}
		if (InAdvance.bBaseClipInertializing != FALSE)
		{
			if (const ESkeletonAnimationClip* PreviousClip = Proxy.PreviousClipPlayer.GetClip())
			{
				// Frozen timeline: only the already-open state windows tick; no new window is
				// opened and no instant event is replayed for a span the outgoing clip did not
				// advance through.
				UpdateNotifyStates(NotifyDispatcher.PreviousBaseNotifyStates, PreviousClip->Notifies
					, Proxy.PreviousClipPlayer, TRUE, InAdvance.DeltaSeconds, FALSE);
			}
		}
		else if (NotifyDispatcher.PreviousBaseNotifyStates.Num() > 0)
		{
			EndNotifyStates(NotifyDispatcher.PreviousBaseNotifyStates);
		}
		if ((InAdvance.bAnimGraphActive) && (InAdvance.DeltaSeconds > 0.0f))
		{
			DispatchGraphNotifies(InAdvance.DeltaSeconds);
		}
		Proxy.MontageController.CommitSideEffects(*this, InAdvance.DeltaSeconds);
		bPoseDirty = FALSE;
	}

	void EAnimInstance::ClearAllMontages()
	{
		Proxy.MontageController.ClearAllMontages(*this);
	}

	void EAnimInstance::RefreshAnimationAssetHolders()
	{
		AssetHolderTracker.Refresh((AnimationAsset ? AnimationAsset->GetStoragedResource() : nullptr)
			, BlendSpaceAnimationAssets, Proxy.MontageController.Stack);
	}

	void EAnimInstance::SortMontagesByLayerPriority()
	{
		Proxy.MontageSlotNode.SortByLayerPriority();
	}

	void EAnimInstance::DispatchNotifies(const EAnimationClipPlayer& InPlayer)
	{
		NotifyDispatcher.DispatchNotifies(*this, InPlayer);
	}

	void EAnimInstance::DispatchMontageSectionNotifies(EAnimMontageInstance& InInstance)
	{
		NotifyDispatcher.DispatchMontageSectionNotifies(*this, InInstance);
	}

	void EAnimInstance::DispatchGraphNotifies(FLOAT InDeltaSeconds)
	{
		NotifyDispatcher.DispatchGraphNotifies(*this, Proxy.AnimGraphRuntime, AnimGraphGeneration, InDeltaSeconds);
	}

	void EAnimInstance::ClearGraphNotifyStates()
	{
		NotifyDispatcher.ClearGraphNotifyStates(*this);
	}

	void EAnimInstance::UpdateNotifyStates(TArray<FActiveAnimNotifyState>& InOutActive
		, const TArray<FAnimNotifyEvent>& InNotifies, const EAnimationClipPlayer& InPlayer
		, BOOL32 InIsAdvanced, FLOAT InDeltaSeconds, BOOL32 InIsAllowOpenNew)
	{
		NotifyDispatcher.UpdateNotifyStates(*this, InOutActive, InNotifies, InPlayer
			, InIsAdvanced, InDeltaSeconds, InIsAllowOpenNew);
	}

	void EAnimInstance::EndNotifyStates(TArray<FActiveAnimNotifyState>& InOutActive)
	{
		NotifyDispatcher.EndNotifyStates(*this, InOutActive);
	}

	void EAnimInstance::ResetRootMotionState()
	{
		Proxy.RootMotionController.Reset();
		ResetBaseRootMotionAlignment();
	}

	void EAnimInstance::ResetBaseRootMotionAlignment()
	{
		BaseRootMotionAlignmentDelta = FAnimRootMotionDelta();
		BasePreviousPoseRebaseTransform = Matrix4x4::Identity();
		bHasBasePreviousPoseRebase = FALSE;
		bBaseRootMotionAlignmentPending = FALSE;
		BaseRootMotionAlignmentUpdateSerial = 0xFFFFFFFFFFFFFFFFull;
		Proxy.PreviousClipNode.SetPoseRebaseTransform(nullptr);
	}

	BOOL32 EAnimInstance::ConsumeAppliedRootMotionWorld(FAnimRootMotionDelta& OutDelta
		, UINT64& InOutConsumedVersion) const
	{
		return Proxy.RootMotionController.ConsumeAppliedWorld(OutDelta, InOutConsumedVersion);
	}

	void EAnimInstance::ApplyRootMotionDelta(const FAnimRootMotionDelta& InDelta)
	{
		Proxy.RootMotionController.Apply(*this, InDelta);
	}

	BOOL32 EAnimInstance::HasFullBodyMontage() const
	{
		return Proxy.MontageController.HasFullBodyMontage(*this);
	}

	EAnimMontageInstance* EAnimInstance::FindFullBodyMontage() const
	{
		return Proxy.MontageController.FindFullBodyMontage(*this);
	}

	BOOL32 EAnimInstance::BindAnimation()
	{
		Proxy.Binding.Unbind();
		Proxy.BoneContainer.Reset();
		Proxy.Graph.SetBoneNum(0);
		Proxy.BuiltinGraph.Reset();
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
		Proxy.BaseClipInertia.Reset();
		bBaseClipInertiaPending = FALSE;
		const INT32 BoneNum = (Proxy.BoneContainer.IsValid() ? Proxy.BoneContainer.GetBoneNum() : 0);
		const FBoneContainer* PoseContainer = (Proxy.BoneContainer.IsValid() ? &Proxy.BoneContainer : nullptr);
		Proxy.Graph.SetBoneNum(BoneNum);
		Proxy.AnimGraphRuntime.SetBoneContainer(PoseContainer);
		Proxy.BlendSpaceNode.SetBoneContainer(PoseContainer);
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
			Proxy.LayeredBlendNode.SetBoneWeights(LayerBoneWeights);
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
			Proxy.AdditiveApplyNode.SetBoneWeights(AdditiveBoneWeights);
		}
	}

	BOOL32 EAnimInstance::BeginBaseClipInertialization(FLOAT InDeltaSeconds)
	{
		if ((!Proxy.Binding.IsValid()) || (CrossFadeDuration <= 1.0e-5f))
		{
			return FALSE;
		}
		SampleBaseClipPose(Proxy.PreviousClipPlayer, Proxy.BaseClipInertiaSourcePose);
		SampleBaseClipPose(Proxy.ClipPlayer, Proxy.BaseClipInertiaTargetPose);
		if ((bHasBasePreviousPoseRebase != FALSE) && (Proxy.RootMotionController.bEnabled != FALSE)
			&& (Proxy.Binding.IsValid()) && (Proxy.Binding.GetSkeleton()))
		{
			EAnimRootMotion::ApplyPoseComponentTransform(*Proxy.Binding.GetSkeleton()
				, ((Proxy.BoneContainer.IsValid()) ? &Proxy.BoneContainer : nullptr)
				, Proxy.BaseClipInertiaSourcePose, BasePreviousPoseRebaseTransform);
		}
		TArray<EBoneTransform> Velocity;
		TArray<Vector3> AngularVelocity;
		const FLOAT PreviousDelta = ((PreviousClipAdvanceDelta > 1.0e-5f)
			? PreviousClipAdvanceDelta : InDeltaSeconds);
		if (PreviousDelta > 1.0e-5f)
		{
			FAnimPose PreviousSourcePose;
			SampleBaseClipPoseAtTime(Proxy.PreviousClipPlayer, Proxy.PreviousClipPlayer.GetPreviousPositionSeconds()
				, PreviousSourcePose);
			// The velocity source uses the same reference frame as the rebased outgoing pose.
			if ((bHasBasePreviousPoseRebase != FALSE) && (Proxy.RootMotionController.bEnabled != FALSE)
				&& (Proxy.Binding.IsValid()) && (Proxy.Binding.GetSkeleton()))
			{
				EAnimRootMotion::ApplyPoseComponentTransform(*Proxy.Binding.GetSkeleton()
					, ((Proxy.BoneContainer.IsValid()) ? &Proxy.BoneContainer : nullptr)
					, PreviousSourcePose, BasePreviousPoseRebaseTransform);
			}
			EAnimPoseMath::ComputePoseVelocity(PreviousSourcePose.LocalTransforms
				, Proxy.BaseClipInertiaSourcePose.LocalTransforms, PreviousDelta, Velocity, AngularVelocity);
		}
		TArray<INT32> ExcludedBones;
		if ((bHasBasePreviousPoseRebase == FALSE) && (Proxy.RootMotionController.bEnabled != FALSE)
			&& (Proxy.Binding.IsValid()) && (Proxy.Binding.GetSkeleton()))
		{
			const ESkeleton* Skeleton = Proxy.Binding.GetSkeleton();
			const FBoneContainer* UsedContainer = (Proxy.BoneContainer.IsValid()
				? &Proxy.BoneContainer : nullptr);
			EAnimRootMotion::AppendSkeletonRootBoneIndices(Skeleton, UsedContainer, ExcludedBones);
		}
		Proxy.BaseClipInertia.Begin(Proxy.BaseClipInertiaSourcePose, Proxy.BaseClipInertiaTargetPose
			, Velocity, CrossFadeDuration
			, ((ExcludedBones.Num() > 0) ? &ExcludedBones : nullptr)
			, ((AngularVelocity.Num() > 0) ? &AngularVelocity : nullptr));
		return Proxy.BaseClipInertia.IsActive();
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
		const BOOL32 bApplyRootMotion = (Proxy.RootMotionController.bEnabled != FALSE) ? TRUE : FALSE;
		if (Proxy.BoneContainer.IsValid())
		{
			OutPose.ResetToDefault(*Skeleton, Proxy.BoneContainer);
			if (InPlayer.GetClip())
			{
				InPlayer.Evaluate(Proxy.Binding, Proxy.BoneContainer, OutPose, bApplyRootMotion);
			}
		}
		else
		{
			OutPose.ResetToDefault(*Skeleton);
			if (InPlayer.GetClip())
			{
				InPlayer.Evaluate(Proxy.Binding, OutPose, bApplyRootMotion);
			}
		}
		OutPose.bValid = TRUE;
	}

	void EAnimInstance::CancelCrossFade()
	{
		Proxy.PreviousClipPlayer.Reset();
		CrossFadeDuration = 0.0f;
		CrossFadeRemaining = 0.0f;
		PreviousClipAdvanceDelta = 0.0f;
		Proxy.BaseClipInertia.Reset();
		bBaseClipInertiaPending = FALSE;
		ResetBaseRootMotionAlignment();
		EndNotifyStates(NotifyDispatcher.PreviousBaseNotifyStates);
	}

	void EAnimInstance::ApplyDefaultPose(const ESkeleton* InSkeleton, TArray<EBoneTransform>& InOutPose) const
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
