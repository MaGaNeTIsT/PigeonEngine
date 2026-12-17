#include <Animation/Runtime/AnimationMontage.h>
#include <Animation/Core/AnimationRootMotion.h>

#include <Animation/Runtime/AnimInstance.h>
#include <Animation/Core/AnimationBoneContainer.h>
#include <Animation/Core/AnimationPoseMath.h>
#include <Animation/Core/SkeletonBinding.h>

#include <AnimationAsset/AnimationAsset.h>
#include <Development/EditorLogManager.h>
#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{

	EAnimMontage::EAnimMontage()
	{
	}

	EAnimMontage::~EAnimMontage()
	{
	}

	BOOL32 EAnimMontage::IsResourceValid() const
	{
		return IsValid();
	}

	BOOL32 EAnimMontage::InitResource()
	{
		return TRUE;
	}

	void EAnimMontage::ReleaseResource()
	{
		Reset();
	}

	void EAnimMontage::Reset()
	{
		Name = EString();
		SkeletonName = EString();
		AnimationAssetName = EString();
		SourceJson = EString();
		Sections.Empty();
		SectionMapping.Empty();
	}

	BOOL32 EAnimMontage::RebuildMappings()
	{
		SectionMapping.Empty();

		for (INT32 SectionIndex = 0; SectionIndex < Sections.Num(); SectionIndex++)
		{
			const EString& SectionName = Sections[SectionIndex].Name;
			if ((SectionName.Length() <= 0u) || (SectionMapping.ContainsKey(SectionName)))
			{
				return FALSE;
			}
			SectionMapping.Add(SectionName, SectionIndex);
		}
		return TRUE;
	}

	BOOL32 EAnimMontage::IsValid() const
	{
		if ((Sections.Num() <= 0) || (SectionMapping.Num() != Sections.Num()))
		{
			return FALSE;
		}
		for (INT32 SectionIndex = 0; SectionIndex < Sections.Num(); SectionIndex++)
		{
			const EAnimMontageSection& Section = Sections[SectionIndex];
			if ((Section.ClipName.Length() <= 0u) || (Section.SlotName.Length() <= 0u))
			{
				return FALSE;
			}
			if (Section.NextSectionName.Length() > 0u)
			{
				// A self-reference would restart a one-shot section forever, and a missing
				// target would silently end the montage instead of playing the authored chain.
				if ((Section.NextSectionName == Section.Name) || (FindSection(Section.NextSectionName) < 0))
				{
					return FALSE;
				}
			}
		}
		return TRUE;
	}

	INT32 EAnimMontage::FindSection(const EString& InName) const
	{
		INT32 Result = -1;
		SectionMapping.FindValue(InName, Result);
		return Result;
	}

	BOOL32 EAnimMontageInstance::SetMontage(const EAnimMontage* InMontage, const EString& InSectionName
		, const ESkeleton* InSkeleton, const ESkeletonAnimation* InAnimation, FLOAT InPlayRate)
	{
		Clear();
		if ((!InMontage) || (!InMontage->IsValid()) || (!InSkeleton) || (!InAnimation))
		{
			return FALSE;
		}

		const INT32 FoundSectionIndex = ((InSectionName.Length() > 0u) ? InMontage->FindSection(InSectionName) : 0);
		if ((FoundSectionIndex < 0) || (FoundSectionIndex >= InMontage->Sections.Num()))
		{
			return FALSE;
		}

		Montage = InMontage;
		BoundSkeleton = InSkeleton;
		BoundAnimation = InAnimation;
		CurrentSectionAnimationAsset = nullptr;
		CurrentSectionAnimation = nullptr;
		CurrentSectionAnimationLease.reset();
		OutgoingSectionAnimation = nullptr;
		OutgoingSectionAnimationLease.reset();
		bSectionBindingActive = FALSE;
		bOutgoingSectionBindingActive = FALSE;
		SectionBinding.Unbind();
		OutgoingSectionBinding.Unbind();
		bClipAdvancedThisFrame = FALSE;
		InstancePlayRate = InPlayRate;
		if (!StartSection(FoundSectionIndex, FALSE, FALSE))
		{
			Clear();
			return FALSE;
		}

		PE_LOG_LOG(EString("Montage '") + InMontage->Name + EString("' started section '")
			+ Montage->Sections[FoundSectionIndex].Name + EString("'."));
		return TRUE;
	}

	void EAnimMontageInstance::Clear()
	{
		Montage = nullptr;
		BoundSkeleton = nullptr;
		BoundAnimation = nullptr;
		CurrentSectionAnimationAsset = nullptr;
		CurrentSectionAnimation = nullptr;
		CurrentSectionAnimationLease.reset();
		OutgoingSectionAnimation = nullptr;
		OutgoingSectionAnimationLease.reset();
		bSectionBindingActive = FALSE;
		bOutgoingSectionBindingActive = FALSE;
		SectionBinding.Unbind();
		OutgoingSectionBinding.Unbind();
		SectionIndex = -1;
		PendingSectionIndex = -1;
		ClipPlayer.Reset();
		OutgoingClipPlayer.Reset();
		OutgoingLayerPose.Reset(0);
		OutgoingSectionIndex = -1;
		bOutgoingAdditive = FALSE;
		SectionCrossFadeRemaining = 0.0f;
		SectionCrossFadeDuration = 0.0f;
		SectionInertia.Reset();
		bSectionInertiaPending = FALSE;
		BoneMaskWeights.Empty();
		LayerPose.Reset(0);
		LayerWeight = 0.0f;
		LayerPriority = 0;
		bAdditive = FALSE;
		ActiveNotifyStates.Empty();
		bClipAdvancedThisFrame = FALSE;
		InstancePlayRate = 1.0f;
		BlendInSeconds = 0.1f;
		BlendOutSeconds = 0.2f;
		bStopping = FALSE;
		bPaused = FALSE;
		bFinished = FALSE;
	}

	BOOL32 EAnimMontageInstance::StartSection(INT32 InSectionIndex, BOOL32 bInKeepLayerWeight, BOOL32 bInCrossFade, FLOAT InCrossFadeSeconds)
	{
		if ((!Montage) || (!BoundAnimation) || (!BoundSkeleton)
			|| (InSectionIndex < 0) || (InSectionIndex >= Montage->Sections.Num()))
		{
			return FALSE;
		}

		const EAnimMontageSection& Section = Montage->Sections[InSectionIndex];
		const ESkeletonAnimation* SectionAnimation = BoundAnimation;
		const ESkeletonAnimationAsset* SectionAnimationAsset = nullptr;
		TUniquePtr<TAssetLease<ESkeletonAnimationAsset, EAnimationManager>> SectionAnimationLease;
		if (Section.AnimationAssetName.Length() > 0u)
		{
			if ((!EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
					EBaseSettings::ENGINE_ANIMATION_PATH, Section.AnimationAssetName
					, SectionAnimationAsset, TRUE))
				|| (!SectionAnimationAsset) || (!SectionAnimationAsset->GetStoragedResource()))
			{
				PE_LOG_WARN(EString("Montage '") + Montage->Name + EString("' could not load section animation '")
					+ Section.AnimationAssetName + EString("'."));
				return FALSE;
			}
			EAnimationManager::GetManagerSingleton()->AcquireSkeletonAnimationLeaseByResource(
				SectionAnimationAsset, SectionAnimationLease);
			SectionAnimation = SectionAnimationAsset->GetStoragedResource();
			const EString& SectionSkeletonName = SectionAnimation->GetSkeletonName();
			if ((SectionSkeletonName.Length() > 0u)
				&& (SectionSkeletonName != BoundSkeleton->GetSkeletonName()))
			{
				PE_LOG_WARN(EString("Montage '") + Montage->Name + EString("' section '") + Section.Name
					+ EString("' animation '") + Section.AnimationAssetName
					+ EString("' uses a different skeleton."));
				return FALSE;
			}
		}
		const ESkeletonAnimationClip* Clip = SectionAnimation->GetAnimationClip(Section.ClipName);
		if (!Clip)
		{
			PE_LOG_WARN(EString("Montage '") + Montage->Name + EString("' could not find clip '")
				+ Section.ClipName + EString("'."));
			return FALSE;
		}
		INT32 ClipIndex = -1;
		SectionAnimation->GetAnimationClipMapping().FindValue(Section.ClipName, ClipIndex);
		const BOOL32 bNewSectionOverride = ((SectionAnimationAsset != nullptr) ? TRUE : FALSE);
		// Bind the section asset before any state changes. A failed bind used to leave the
		// instance on the new section index with the old clip and a half-copied outgoing layer.
		ESkeletonBinding NewSectionBinding;
		if (bNewSectionOverride != FALSE)
		{
			if (!NewSectionBinding.Bind(BoundSkeleton, SectionAnimation))
			{
				PE_LOG_WARN(EString(PE_TEXT("Montage '")) + Montage->Name + EString(PE_TEXT("' section '")) + Section.Name
					+ EString(PE_TEXT("' could not bind its animation asset.")));
				return FALSE;
			}
		}

		// Crossfade only between two non-additive sections of the same slot. The outgoing
		// player keeps running during the fade; its notifies are intentionally not dispatched
		// because the caller switched sections before they completed.
		const EAnimMontageSection* PreviousSection = GetCurrentSection();
		const FLOAT RequestedCrossFade = ((InCrossFadeSeconds >= 0.0f)
			? InCrossFadeSeconds : Section.BlendInSeconds);
		const BOOL32 bCanCrossFade = ((bInCrossFade != FALSE) && (RequestedCrossFade > 0.001f)
			&& (SectionIndex >= 0) && (LayerWeight > 0.0f) && (ClipPlayer.GetClip() != nullptr)
			&& (PreviousSection != nullptr) && (PreviousSection->SlotName == Section.SlotName)
			&& (bAdditive == Section.bAdditive)) ? TRUE : FALSE;
		SectionInertia.Reset();
		bSectionInertiaPending = FALSE;
		if (bCanCrossFade)
		{
			bSectionAlignmentPending = TRUE;
			bHasSectionAlignment = FALSE;
			SectionAlignmentDelta = FAnimRootMotionDelta();
			OutgoingSectionPoseRebaseTransform = Matrix4x4::Identity();
			SectionAlignmentUpdateSerial = 0xFFFFFFFFFFFFFFFFull;
			OutgoingClipPlayer = ClipPlayer;
			OutgoingSectionIndex = SectionIndex;
			OutgoingSectionAnimation = CurrentSectionAnimation;
			OutgoingSectionAnimationLease = static_cast<TUniquePtr<TAssetLease<ESkeletonAnimationAsset, EAnimationManager>>&&>(CurrentSectionAnimationLease);
			bOutgoingAdditive = bAdditive;
			bOutgoingSectionBindingActive = bSectionBindingActive;
			if (bOutgoingSectionBindingActive != FALSE)
			{
				OutgoingSectionBinding = SectionBinding;
			}
			else
			{
				OutgoingSectionBinding.Unbind();
			}
			SectionCrossFadeDuration = EMath::Max(RequestedCrossFade, 0.001f);
			SectionCrossFadeRemaining = SectionCrossFadeDuration;
			// Additive crossfades keep the linear delta path; inertialization is defined on
			// absolute local poses.
			bSectionInertiaPending = ((Section.bInertialization != FALSE)
				&& (bOutgoingAdditive == FALSE) && (Section.bAdditive == FALSE)) ? TRUE : FALSE;

		}
		else
		{
			ClearOutgoingSection();
		}

		SectionIndex = InSectionIndex;
		PendingSectionIndex = -1;
		CurrentSectionAnimationAsset = SectionAnimationAsset;
		CurrentSectionAnimationLease = static_cast<TUniquePtr<TAssetLease<ESkeletonAnimationAsset, EAnimationManager>>&&>(SectionAnimationLease);
		CurrentSectionAnimation = ((SectionAnimationAsset) ? SectionAnimation : nullptr);
		bSectionBindingActive = bNewSectionOverride;
		if (bSectionBindingActive != FALSE)
		{
			SectionBinding = NewSectionBinding;
		}
		else
		{
			SectionBinding.Unbind();
		}
		bAdditive = Section.bAdditive;
		// The skeleton owns the slot order so every montage agrees which layer is on top.
		const INT32 SlotGroupIndex = BoundSkeleton->FindSlotGroup(Section.SlotName);
		LayerPriority = ((SlotGroupIndex >= 0) ? SlotGroupIndex : 0);
		if (SlotGroupIndex < 0)
		{
			PE_LOG_WARN(EString("Montage '") + Montage->Name + EString("' section '") + Section.Name
				+ EString("' uses unknown slot '") + Section.SlotName + EString("'; treating it as the base layer."));
		}
		BlendInSeconds = EMath::Max(Section.BlendInSeconds, 0.001f);
		BlendOutSeconds = EMath::Max(Section.BlendOutSeconds, 0.001f);
		if (!bInKeepLayerWeight)
		{
			LayerWeight = (Section.BlendInSeconds <= 0.001f) ? 1.0f : 0.0f;
		}
		bStopping = FALSE;
		bPaused = FALSE;
		bFinished = FALSE;
		bClipAdvancedThisFrame = FALSE;
		bBlendingOutBroadcast = FALSE;
		bNaturalFinish = FALSE;

		ClipPlayer.SetClip(Clip, ClipIndex);
		ClipPlayer.SetLoopMode(Section.LoopMode);
		if (Section.PlayRate < 0.0f)
		{
			PE_LOG_WARN(EString(PE_TEXT("Montage '")) + Montage->Name + EString(PE_TEXT("' section '")) + Section.Name
				+ EString(PE_TEXT("' has a negative PlayRate; montage playback is forward-only and the rate is clamped.")));
		}
		ClipPlayer.SetPlayRate(EMath::Max(Section.PlayRate, 0.0f) * InstancePlayRate);
		ClipPlayer.Play();
		return CompileBoneMask(BoundSkeleton);
	}

	void EAnimMontageInstance::ClearOutgoingSection()
	{
		OutgoingClipPlayer.Reset();
		OutgoingLayerPose.Reset(0);
		OutgoingSectionIndex = -1;
		OutgoingSectionAnimation = nullptr;
		OutgoingSectionAnimationLease.reset();
		bOutgoingAdditive = FALSE;
		bOutgoingSectionBindingActive = FALSE;
		OutgoingSectionBinding.Unbind();
		SectionCrossFadeRemaining = 0.0f;
		SectionCrossFadeDuration = 0.0f;
		SectionInertia.Reset();
		bSectionInertiaPending = FALSE;
		SectionAlignmentDelta = FAnimRootMotionDelta();
		OutgoingSectionPoseRebaseTransform = Matrix4x4::Identity();
		bSectionAlignmentPending = FALSE;
		bHasSectionAlignment = FALSE;
		SectionAlignmentUpdateSerial = 0xFFFFFFFFFFFFFFFFull;
	}

	BOOL32 EAnimMontageInstance::Update(FLOAT InDeltaSeconds)
	{
		EvaluationSerial += 1u;
		LastUpdateDeltaSeconds = InDeltaSeconds;
		bClipAdvancedThisFrame = FALSE;
		if ((!Montage) || (SectionIndex < 0) || (SectionIndex >= Montage->Sections.Num()) || (bFinished))
		{
			return FALSE;
		}
		// A paused montage keeps its current pose and pending transition; both continue on
		// Resume().
		if (bPaused)
		{
			return TRUE;
		}
		// The previous section ended last frame. Wait for the caller to dispatch its final
		// notifies before resetting the clip time (see ApplyPendingSectionTransition).
		if (PendingSectionIndex >= 0)
		{
			return TRUE;
		}

		if (!bStopping)
		{
			if (ClipPlayer.IsPlaying())
			{
				ClipPlayer.Advance(InDeltaSeconds);
				bClipAdvancedThisFrame = TRUE;
			}
			LayerWeight = EMath::Min(1.0f, LayerWeight + (InDeltaSeconds / BlendInSeconds));
			if (SectionInertia.IsActive())
			{
				// Inertialization owns the transition clock; the outgoing player is frozen so
				// it cannot keep dispatching its timeline while its pose only decays as an offset.
				SectionInertia.Advance(InDeltaSeconds);
				if (SectionInertia.IsActive() == FALSE)
				{
					ClearOutgoingSection();
				}
			}
			else if ((SectionCrossFadeRemaining > 0.0f) && (bSectionInertiaPending == FALSE))
			{
				// While inertia is pending (StartSection ran but Evaluate has not begun the
				// blend yet), keep the linear clock frozen so a short blend cannot expire
				// before the first evaluated frame.
				OutgoingClipPlayer.Advance(InDeltaSeconds);
				SectionCrossFadeRemaining = EMath::Max(0.0f, SectionCrossFadeRemaining - InDeltaSeconds);
				if (SectionCrossFadeRemaining <= 0.0f)
				{
					ClearOutgoingSection();
				}
			}
		}
		else
		{
			LayerWeight = EMath::Max(0.0f, LayerWeight - (InDeltaSeconds / BlendOutSeconds));
			if (LayerWeight <= 0.0f)
			{
				bFinished = TRUE;
				return FALSE;
			}
		}

		const EAnimMontageSection& Section = Montage->Sections[SectionIndex];
		// Use the live player's loop mode: SetLoopMode is a runtime control and the authored
		// section value may already be stale.
		if ((!bStopping) && (ClipPlayer.GetLoopMode() == EAnimationLoopMode::ANIMATION_LOOP_ONCE) && (!ClipPlayer.IsPlaying()))
		{
			if (Section.NextSectionName.Length() > 0u)
			{
				const INT32 NextSectionIndex = Montage->FindSection(Section.NextSectionName);
				if ((NextSectionIndex >= 0) && (NextSectionIndex < Montage->Sections.Num())
					&& (NextSectionIndex != SectionIndex))
				{
					PendingSectionIndex = NextSectionIndex;
					// Hold the last pose (and its notify window) until the caller has
					// dispatched this section's final events.
					ClipPlayer.Pause();
				}
				else
				{
					Stop(Section.BlendOutSeconds, TRUE);
				}
			}
			else
			{
				Stop(Section.BlendOutSeconds, TRUE);
			}
		}
		return TRUE;
	}

	BOOL32 EAnimMontageInstance::Evaluate(const ESkeletonBinding& InBinding, FAnimPose& InOutPose
		, BOOL32 bApplyRootMotion)
	{
		return EvaluateInternal(InBinding, nullptr, InOutPose, bApplyRootMotion);
	}

	BOOL32 EAnimMontageInstance::Evaluate(const ESkeletonBinding& InBinding
		, const FBoneContainer& InBoneContainer, FAnimPose& InOutPose, BOOL32 bApplyRootMotion)
	{
		if ((!InBoneContainer.IsValid())
			|| (InOutPose.LocalTransforms.Num() != InBoneContainer.GetBoneNum()))
		{
			return FALSE;
		}
		return EvaluateInternal(InBinding, &InBoneContainer, InOutPose, bApplyRootMotion);
	}

	BOOL32 EAnimMontageInstance::EvaluateInternal(const ESkeletonBinding& InBinding
		, const FBoneContainer* InBoneContainer, FAnimPose& InOutPose, BOOL32 bApplyRootMotion)
	{
		if ((!Montage) || (LayerWeight <= 0.0f) || (!InBinding.IsValid()) || (InOutPose.LocalTransforms.Num() <= 0))
		{
			return FALSE;
		}

		const INT32 PoseBoneNum = InOutPose.LocalTransforms.Num();
		const ESkeleton::EBonePart* BindBones = ((bAdditive && BoundSkeleton) ? &BoundSkeleton->GetBonePart() : nullptr);
		// Dense poses use the skeleton index directly; compact poses resolve through the container.
		auto ResolveSkeletonBone = [InBoneContainer](INT32 InPoseIndex) -> INT32
		{
			return ((InBoneContainer) ? InBoneContainer->GetSkeletonBoneIndex(InPoseIndex) : InPoseIndex);
		};
		auto SampleClip = [InBoneContainer, bApplyRootMotion](const EAnimationClipPlayer& InPlayer
			, const ESkeletonBinding& InSampleBinding, FAnimPose& InOutSamplePose, BOOL32 bInRootMotion) -> BOOL32
		{
			(void)bApplyRootMotion;
			return ((InBoneContainer)
				? InPlayer.Evaluate(InSampleBinding, *InBoneContainer, InOutSamplePose, bInRootMotion)
				: InPlayer.Evaluate(InSampleBinding, InOutSamplePose, bInRootMotion));
		};

		LayerPose.LocalTransforms.SetNum(PoseBoneNum);
		if (BindBones)
		{
			// The bind pose is the additive reference. Sampling starts from it so bones without
			// curves contribute a zero delta.
			for (INT32 PoseIndex = 0; PoseIndex < PoseBoneNum; PoseIndex++)
			{
				const INT32 SkeletonIndex = ResolveSkeletonBone(PoseIndex);
				if ((SkeletonIndex >= 0) && (SkeletonIndex < BindBones->Num()))
				{
					const EBoneData& BindData = (*BindBones)[SkeletonIndex];
					LayerPose.LocalTransforms[PoseIndex] = EBoneTransform(BindData.DefaultPosition
						, BindData.DefaultRotation, BindData.DefaultScaling);
				}
				else
				{
					LayerPose.LocalTransforms[PoseIndex] = EBoneTransform::Identity();
				}
			}
		}
		else
		{
			// The buffer is reused at its existing capacity; no per-frame free/alloc pair.
			for (INT32 PoseIndex = 0; PoseIndex < PoseBoneNum; PoseIndex++)
			{
				LayerPose.LocalTransforms[PoseIndex] = InOutPose.LocalTransforms[PoseIndex];
			}
		}
		const ESkeletonBinding& CurrentBinding = ((bSectionBindingActive != FALSE)
			? SectionBinding : InBinding);
		if (bSectionBindingActive != FALSE)
		{
			SectionBinding.SetBoneLODDepth(InBinding.GetBoneLODDepth());
		}
		if (!SampleClip(ClipPlayer, CurrentBinding, LayerPose, bApplyRootMotion))
		{
			return FALSE;
		}
		LayerPose.bValid = TRUE;

		FLOAT SectionAlpha = 1.0f;
		const BOOL32 bOwnsRootMotion = ((bApplyRootMotion != FALSE) && (bAdditive == FALSE)
			&& (bFullBody != FALSE)) ? TRUE : FALSE;
		// Inertia owns the outgoing pose after it starts, but it still needs this block to
		// apply; it no longer needs a live sample of the outgoing player.
		const BOOL32 bInertiaActive = SectionInertia.IsActive();
		const BOOL32 bCrossFading = (((SectionCrossFadeRemaining > 0.0f) || (bInertiaActive != FALSE))
			&& (SectionCrossFadeDuration > 0.0f) && (OutgoingClipPlayer.GetClip() != nullptr)) ? TRUE : FALSE;
		if (bCrossFading)
		{
			OutgoingLayerPose.LocalTransforms.SetNum(PoseBoneNum);
			if (bOutgoingAdditive != FALSE)
			{
				const ESkeleton::EBonePart* OutgoingBindBones = (BoundSkeleton ? &BoundSkeleton->GetBonePart() : nullptr);
				for (INT32 PoseIndex = 0; PoseIndex < PoseBoneNum; PoseIndex++)
				{
					const INT32 SkeletonIndex = ResolveSkeletonBone(PoseIndex);
					if ((OutgoingBindBones) && (SkeletonIndex >= 0) && (SkeletonIndex < OutgoingBindBones->Num()))
					{
						const EBoneData& BindData = (*OutgoingBindBones)[SkeletonIndex];
						OutgoingLayerPose.LocalTransforms[PoseIndex] = EBoneTransform(BindData.DefaultPosition
							, BindData.DefaultRotation, BindData.DefaultScaling);
					}
					else
					{
						OutgoingLayerPose.LocalTransforms[PoseIndex] = EBoneTransform::Identity();
					}
				}
			}
			else
			{
				for (INT32 PoseIndex = 0; PoseIndex < PoseBoneNum; PoseIndex++)
				{
					OutgoingLayerPose.LocalTransforms[PoseIndex] = InOutPose.LocalTransforms[PoseIndex];
				}
			}
			const ESkeletonBinding& OutgoingBinding = ((bOutgoingSectionBindingActive != FALSE)
				? OutgoingSectionBinding : InBinding);
			if (bOutgoingSectionBindingActive != FALSE)
			{
				OutgoingSectionBinding.SetBoneLODDepth(InBinding.GetBoneLODDepth());
			}
			const BOOL32 bSampleOutgoing = (bInertiaActive == FALSE) ? TRUE : FALSE;
			if ((bSampleOutgoing == FALSE) || (SampleClip(OutgoingClipPlayer, OutgoingBinding, OutgoingLayerPose, bApplyRootMotion)))
			{
				if (bSampleOutgoing != FALSE)
				{
					OutgoingLayerPose.bValid = TRUE;
				}
				if (bSectionAlignmentPending != FALSE)
				{
					bSectionAlignmentPending = FALSE;
					if ((bOwnsRootMotion != FALSE) && (bSampleOutgoing != FALSE) && (BoundSkeleton)
						&& (OutgoingLayerPose.bValid != FALSE) && (LayerPose.bValid != FALSE))
					{
						const ESkeletonAnimationClip* OutgoingClip = OutgoingClipPlayer.GetClip();
						const ESkeletonAnimationClip* CurrentClip = ClipPlayer.GetClip();
						FAnimRootMotionDelta AlignmentDelta;
						Matrix4x4 RebaseTransform = Matrix4x4::Identity();
						if (EAnimRootMotion::ComputeClipSwitchRootAlignmentForClips(*BoundSkeleton
							, InBoneContainer, OutgoingClip, CurrentClip, OutgoingLayerPose, LayerPose
							, AlignmentDelta, RebaseTransform, TRUE))
						{
							SectionAlignmentDelta = AlignmentDelta;
							OutgoingSectionPoseRebaseTransform = RebaseTransform;
							bHasSectionAlignment = TRUE;
							SectionAlignmentUpdateSerial = EvaluationSerial;
							EAnimRootMotion::ApplyPoseComponentTransform(*BoundSkeleton
								, InBoneContainer, OutgoingLayerPose, OutgoingSectionPoseRebaseTransform);
						}
					}
				}
				else if ((bHasSectionAlignment != FALSE) && (bSampleOutgoing != FALSE))
				{
					EAnimRootMotion::ApplyPoseComponentTransform(*BoundSkeleton, InBoneContainer
						, OutgoingLayerPose, OutgoingSectionPoseRebaseTransform);
				}
				if (bSectionInertiaPending)
				{
					bSectionInertiaPending = FALSE;
					InertiaVelocityScratch.SetNum(0);
					InertiaAngularVelocityScratch.SetNum(0);
					if (LastUpdateDeltaSeconds > 1.0e-5f)
					{
						EAnimationClipPlayer PreviousOutgoingPlayer = OutgoingClipPlayer;
						PreviousOutgoingPlayer.SetPositionSeconds(OutgoingClipPlayer.GetPreviousPositionSeconds());
						PreviousOutgoingPoseScratch.CopyFrom(InOutPose);
						PreviousOutgoingPoseScratch.bValid = TRUE;
						if (SampleClip(PreviousOutgoingPlayer, OutgoingBinding, PreviousOutgoingPoseScratch, bApplyRootMotion))
						{
							if ((bHasSectionAlignment != FALSE) && (BoundSkeleton))
							{
								EAnimRootMotion::ApplyPoseComponentTransform(*BoundSkeleton
									, InBoneContainer, PreviousOutgoingPoseScratch
									, OutgoingSectionPoseRebaseTransform);
							}
							EAnimPoseMath::ComputePoseVelocity(PreviousOutgoingPoseScratch.LocalTransforms
								, OutgoingLayerPose.LocalTransforms, LastUpdateDeltaSeconds
								, InertiaVelocityScratch, InertiaAngularVelocityScratch);
						}
					}
					InertiaExcludedBonesScratch.SetNum(0);
					if ((InBoneContainer) && (bHasSectionAlignment == FALSE))
					{
						for (INT32 PoseIndex = 0; PoseIndex < PoseBoneNum; PoseIndex++)
						{
							if (InBoneContainer->GetCompactParentIndex(PoseIndex) < 0)
							{
								InertiaExcludedBonesScratch.Add(PoseIndex);
							}
						}
					}
					else if ((bHasSectionAlignment == FALSE) && (BoundSkeleton)
						&& (PoseBoneNum == BoundSkeleton->GetBoneCount()))
					{
						const ESkeleton::EBonePart& Bones = BoundSkeleton->GetBonePart();
						for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
						{
							if (Bones[BoneIndex].Parent < 0)
							{
								InertiaExcludedBonesScratch.Add(BoneIndex);
							}
						}
					}
					// Start the inertia clock at the remaining linear time; Update may already
					// have advanced the crossfade before this first Evaluate.
					if ((BoundSkeleton) && (bHasSectionAlignment == FALSE))
					{
						EAnimRootMotion::AppendSkeletonRootBoneIndices(BoundSkeleton
							, InBoneContainer, InertiaExcludedBonesScratch);
					}
					SectionInertia.Begin(OutgoingLayerPose, LayerPose, InertiaVelocityScratch
						, EMath::Max(SectionCrossFadeRemaining, 0.001f)
						, ((InertiaExcludedBonesScratch.Num() > 0) ? &InertiaExcludedBonesScratch : nullptr)
						, ((InertiaAngularVelocityScratch.Num() > 0) ? &InertiaAngularVelocityScratch : nullptr));
				}
				if (SectionInertia.IsActive())
				{
					SectionInertia.Apply(LayerPose, InertialPoseScratch);
					LayerPose.CopyFrom(InertialPoseScratch);
					SectionAlpha = 1.0f;
				}
				else
				{
					SectionAlpha = EMath::Clamp(1.0f - (SectionCrossFadeRemaining / SectionCrossFadeDuration), 0.0f, 1.0f);
					const INT32 BlendBoneNum = EMath::Min(LayerPose.LocalTransforms.Num()
						, OutgoingLayerPose.LocalTransforms.Num());
					for (INT32 BoneIndex = 0; BoneIndex < BlendBoneNum; BoneIndex++)
					{
						EBoneTransform& CurrentLayer = LayerPose.LocalTransforms[BoneIndex];
						const EBoneTransform& OutgoingLayer = OutgoingLayerPose.LocalTransforms[BoneIndex];
						CurrentLayer.Position = Vector3::Lerp(OutgoingLayer.Position, CurrentLayer.Position, SectionAlpha);
						CurrentLayer.Rotation = Quaternion::SLerp(OutgoingLayer.Rotation, CurrentLayer.Rotation, SectionAlpha);
						CurrentLayer.Scaling = Vector3::Lerp(OutgoingLayer.Scaling, CurrentLayer.Scaling, SectionAlpha);
					}
				}
			}
		}

		FAnimRootMotionDelta MontageRootMotion;
		if (bOwnsRootMotion != FALSE)
		{
			MontageRootMotion = LayerPose.RootMotion;
			if ((bCrossFading != FALSE) && (SectionAlpha < 1.0f))
			{
				EAnimRootMotion::BlendPoseRootMotion(OutgoingLayerPose.RootMotion
					, LayerPose.RootMotion, SectionAlpha, MontageRootMotion);
			}
			if ((bHasSectionAlignment != FALSE) && (SectionAlignmentUpdateSerial == EvaluationSerial))
			{
				MontageRootMotion = EAnimRootMotion::ComposeDeltas(
					SectionAlignmentDelta, MontageRootMotion);
			}
		}
		for (INT32 PoseIndex = 0; PoseIndex < PoseBoneNum; PoseIndex++)
		{
			const INT32 SkeletonIndex = ResolveSkeletonBone(PoseIndex);
			if ((SkeletonIndex < 0) || (SkeletonIndex >= BoneMaskWeights.Num())
				|| (PoseIndex >= LayerPose.LocalTransforms.Num()))
			{
				continue;
			}
			const FLOAT Alpha = EMath::Clamp(BoneMaskWeights[SkeletonIndex] * LayerWeight, 0.0f, 1.0f);
			if (Alpha <= 0.0f)
			{
				continue;
			}
			EBoneTransform& CurrentTransform = InOutPose.LocalTransforms[PoseIndex];
			const EBoneTransform& LayerTransform = LayerPose.LocalTransforms[PoseIndex];
			if ((BindBones) && (SkeletonIndex < BindBones->Num()))
			{
				// Additive: layer - bind for translation/scale, and a local-space
				// rotation delta. The reference is the bind pose, not a reference clip.
				const EBoneData& BindData = (*BindBones)[SkeletonIndex];
				CurrentTransform.Position.x += (LayerTransform.Position.x - BindData.DefaultPosition.x) * Alpha;
				CurrentTransform.Position.y += (LayerTransform.Position.y - BindData.DefaultPosition.y) * Alpha;
				CurrentTransform.Position.z += (LayerTransform.Position.z - BindData.DefaultPosition.z) * Alpha;
				CurrentTransform.Scaling.x += (LayerTransform.Scaling.x - BindData.DefaultScaling.x) * Alpha;
				CurrentTransform.Scaling.y += (LayerTransform.Scaling.y - BindData.DefaultScaling.y) * Alpha;
				CurrentTransform.Scaling.z += (LayerTransform.Scaling.z - BindData.DefaultScaling.z) * Alpha;
				const Quaternion DeltaRotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
					Quaternion::Inverse(BindData.DefaultRotation), LayerTransform.Rotation));
				CurrentTransform.Rotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
					CurrentTransform.Rotation, Quaternion::SLerp(Quaternion::Identity(), DeltaRotation, Alpha)));
			}
			else
			{
				CurrentTransform.Position = Vector3::Lerp(CurrentTransform.Position, LayerTransform.Position, Alpha);
				CurrentTransform.Rotation = Quaternion::SLerp(CurrentTransform.Rotation, LayerTransform.Rotation, Alpha);
				CurrentTransform.Scaling = Vector3::Lerp(CurrentTransform.Scaling, LayerTransform.Scaling, Alpha);
			}
		}
		// Curves are not bone-masked. Additive sections add their delta; override sections
		// must replace the base value by weight, otherwise the same curve is counted twice.
		if (bAdditive != FALSE)
		{
			if ((bCrossFading != FALSE) && (SectionAlpha < 1.0f) && (OutgoingLayerPose.Curves.Num() > 0))
			{
				EAnimCurveMath::Accumulate(InOutPose.Curves, OutgoingLayerPose.Curves
					, LayerWeight * (1.0f - SectionAlpha));
			}
			if (LayerPose.Curves.Num() > 0)
			{
				EAnimCurveMath::Accumulate(InOutPose.Curves, LayerPose.Curves, LayerWeight * SectionAlpha);
			}
		}
		else
		{
			if ((bCrossFading != FALSE) && (SectionAlpha < 1.0f) && (OutgoingLayerPose.Curves.Num() > 0))
			{
				EAnimCurveMath::Blend(OutgoingLayerPose.Curves, LayerPose.Curves
					, SectionAlpha, CrossFadedCurvesScratch);
				EAnimCurveMath::Blend(InOutPose.Curves, CrossFadedCurvesScratch, LayerWeight, InOutPose.Curves);
			}
			else if (LayerPose.Curves.Num() > 0)
			{
				EAnimCurveMath::Blend(InOutPose.Curves, LayerPose.Curves, LayerWeight, InOutPose.Curves);
			}
		}
		if (bOwnsRootMotion != FALSE)
		{
			EAnimRootMotion::BlendPoseRootMotion(InOutPose.RootMotion, MontageRootMotion
				, LayerWeight, InOutPose.RootMotion);
		}
		return TRUE;
	}

	void EAnimMontageInstance::Stop(FLOAT InBlendOutSeconds, BOOL32 InIsNaturalFinish)
	{
		if (bFinished)
		{
			return;
		}
		// A stop request overrides a section transition queued for the next frame.
		PendingSectionIndex = -1;
		ClearOutgoingSection();
		bPaused = FALSE;
		if (InBlendOutSeconds >= 0.0f)
		{
			BlendOutSeconds = EMath::Max(InBlendOutSeconds, 0.001f);
		}
		if ((!bStopping) && (LayerWeight > 0.0f))
		{
			bStopping = TRUE;
			bNaturalFinish = InIsNaturalFinish;
			ClipPlayer.Pause();
		}
		else if (LayerWeight <= 0.0f)
		{
			bFinished = TRUE;
		}
	}

	void EAnimMontageInstance::Pause()
	{
		bPaused = TRUE;
		ClipPlayer.Pause();
		OutgoingClipPlayer.Pause();
	}

	void EAnimMontageInstance::Resume()
	{
		if (bFinished)
		{
			return;
		}
		bPaused = FALSE;
		// A blend-out keeps the layer sampling its held pose while the weight falls; only a
		// normal playback resumes the clip clock.
		if (!bStopping)
		{
			ClipPlayer.Play();
			if (SectionCrossFadeRemaining > 0.0f)
			{
				OutgoingClipPlayer.Play();
			}
		}
	}

	void EAnimMontageInstance::SetPositionSeconds(FLOAT InPositionSeconds)
	{
		// A seek is an explicit restart of the sampled timeline, even after a one-shot section
		// stopped the player. Notify windows are ended by the AnimInstance before this call.
		bFinished = FALSE;
		PendingSectionIndex = -1;
		bStopping = FALSE;
		bPaused = FALSE;
		ClipPlayer.SetPositionSeconds(InPositionSeconds);
		// A seek is a clean restart; an in-flight outgoing section would fight the new time.
		ClearOutgoingSection();
		bClipAdvancedThisFrame = FALSE;
	}

	void EAnimMontageInstance::SetPlayRate(FLOAT InPlayRate)
	{
		InstancePlayRate = EMath::Max(InPlayRate, 0.0f);
		if (const EAnimMontageSection* Section = GetCurrentSection())
		{
			ClipPlayer.SetPlayRate(EMath::Max(Section->PlayRate, 0.0f) * InstancePlayRate);
			if ((SectionCrossFadeRemaining > 0.0f) && (OutgoingSectionIndex >= 0)
				&& (OutgoingSectionIndex < Montage->Sections.Num()))
			{
				// The outgoing player keeps its own section's authored rate, not the target's.
				const EAnimMontageSection& OutgoingSection = Montage->Sections[OutgoingSectionIndex];
				OutgoingClipPlayer.SetPlayRate(
					EMath::Max(OutgoingSection.PlayRate, 0.0f) * InstancePlayRate);
			}
		}
	}

	void EAnimMontageInstance::SetLoopMode(EAnimationLoopMode InLoopMode)
	{
		ClipPlayer.SetLoopMode(InLoopMode);
	}

	BOOL32 EAnimMontageInstance::IsPlaying() const
	{
		return (((!bFinished) && (!bStopping) && (!bPaused)) ? TRUE : FALSE);
	}

	BOOL32 EAnimMontageInstance::IsStopping() const
	{
		return bStopping;
	}

	BOOL32 EAnimMontageInstance::HasClipAdvancedThisFrame() const
	{
		return bClipAdvancedThisFrame;
	}

	INT32 EAnimMontageInstance::GetSectionIndex() const
	{
		return SectionIndex;
	}

	FLOAT EAnimMontageInstance::GetLayerWeight() const
	{
		return LayerWeight;
	}

	const EAnimationClipPlayer& EAnimMontageInstance::GetClipPlayer() const
	{
		return ClipPlayer;
	}

	const EAnimMontage* EAnimMontageInstance::GetMontage() const
	{
		return Montage;
	}

	BOOL32 EAnimMontageInstance::TransitionToSection(const EString& InSectionName, FLOAT InBlendSeconds)
	{
		if (!Montage)
		{
			return FALSE;
		}
		const INT32 TargetSectionIndex = Montage->FindSection(InSectionName);
		if ((TargetSectionIndex < 0) || (TargetSectionIndex >= Montage->Sections.Num()))
		{
			return FALSE;
		}
		const EAnimMontageSection& TargetSection = Montage->Sections[TargetSectionIndex];
		const FLOAT BlendSeconds = ((InBlendSeconds >= 0.0f) ? InBlendSeconds : TargetSection.BlendInSeconds);
		return StartSection(TargetSectionIndex, TRUE, ((BlendSeconds > 0.001f) ? TRUE : FALSE), BlendSeconds);
	}

	BOOL32 EAnimMontageInstance::IsCrossFadingSection() const
	{
		return ((SectionCrossFadeRemaining > 0.0f) ? TRUE : FALSE);
	}

	const EAnimMontageSection* EAnimMontageInstance::GetCurrentSection() const
	{
		if ((!Montage) || (SectionIndex < 0) || (SectionIndex >= Montage->Sections.Num()))
		{
			return nullptr;
		}
		return &Montage->Sections[SectionIndex];
	}

	INT32 EAnimMontageInstance::GetLayerPriority() const
	{
		return LayerPriority;
	}

	TArray<FActiveAnimNotifyState>& EAnimMontageInstance::GetActiveNotifyStates()
	{
		return ActiveNotifyStates;
	}

	const TArray<FActiveAnimNotifyState>& EAnimMontageInstance::GetActiveNotifyStates() const
	{
		return ActiveNotifyStates;
	}

	BOOL32 EAnimMontageInstance::HasPendingSectionTransition() const
	{
		return (((!bFinished) && (!bPaused) && (PendingSectionIndex >= 0)) ? TRUE : FALSE);
	}

	BOOL32 EAnimMontageInstance::ApplyPendingSectionTransition()
	{
		if ((!Montage) || (bPaused) || (PendingSectionIndex < 0)
			|| (PendingSectionIndex >= Montage->Sections.Num())
			|| (SectionIndex < 0) || (SectionIndex >= Montage->Sections.Num()))
		{
			return FALSE;
		}

		const INT32 TargetSectionIndex = PendingSectionIndex;
		const EString PreviousSectionName = Montage->Sections[SectionIndex].Name;
		const EString NextSectionName = Montage->Sections[TargetSectionIndex].Name;
		if (!StartSection(TargetSectionIndex, TRUE, TRUE))
		{
			// Keep the failed target out of the pending slot so a bad chain stops instead of
			// retrying on every frame.
			PendingSectionIndex = -1;
			Stop(BlendOutSeconds, TRUE);
			return FALSE;
		}

		PE_LOG_LOG(EString("Montage '") + Montage->Name + EString("' section '") + PreviousSectionName
			+ EString("' -> '") + NextSectionName + EString("'."));
		return TRUE;
	}

	BOOL32 EAnimMontageInstance::CompileBoneMask(const ESkeleton* InSkeleton)
	{
		if ((!Montage) || (SectionIndex < 0) || (SectionIndex >= Montage->Sections.Num()) || (!InSkeleton))
		{
			return FALSE;
		}

		const EAnimMontageSection& Section = Montage->Sections[SectionIndex];
		const INT32 BoneNum = InSkeleton->GetBoneCount();
		BoneMaskWeights.SetNum(BoneNum);
		for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
		{
			BoneMaskWeights[BoneIndex] = 0.0f;
		}

		if (Section.BoneMask.BoneNames.Num() <= 0)
		{
			for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
			{
				BoneMaskWeights[BoneIndex] = EMath::Clamp(Section.BoneMask.Weight, 0.0f, 1.0f);
			}
			bFullBody = (BoneMaskWeights[0] >= 0.999f) ? TRUE : FALSE;
			return TRUE;
		}

		INT32 MatchedBoneNum = 0;
		for (INT32 BoneNameIndex = 0; BoneNameIndex < Section.BoneMask.BoneNames.Num(); BoneNameIndex++)
		{
			USHORT BoneIndex = 0u;
			if (InSkeleton->GetBoneMapping().FindValue(Section.BoneMask.BoneNames[BoneNameIndex], BoneIndex)
				&& (static_cast<INT32>(BoneIndex) < BoneNum))
			{
				BoneMaskWeights[BoneIndex] = EMath::Clamp(Section.BoneMask.Weight, 0.0f, 1.0f);
				MatchedBoneNum++;
			}
		}
		if (MatchedBoneNum <= 0)
		{
			// A mask with no matching bones would silently animate nothing. Fall back to the
			// full body and make the authoring mistake visible in the log.
			PE_LOG_WARN(EString("Montage '") + Montage->Name + EString("' bone mask has no matching bones; using full body."));
			for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
			{
				BoneMaskWeights[BoneIndex] = 1.0f;
			}
		}
		bFullBody = TRUE;
		for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
		{
			if (BoneMaskWeights[BoneIndex] < 0.999f)
			{
				bFullBody = FALSE;
				break;
			}
		}
		return TRUE;
	}

}
