#include <Animation/Graph/AnimationGraphNodeTypes.h>

#include <Animation/Graph/AnimGraph.h>
#include <Animation/Core/AnimationPoseMath.h>

namespace PigeonEngine
{
	static BOOL32 GetNodeInputPose(const TArray<FAnimPose>* InPoses, const TArray<INT32>& InInputPoseIndices
		, INT32 InInputIndex, const FAnimPose*& OutPose)
	{
		OutPose = nullptr;
		if ((!InPoses) || (InInputIndex < 0) || (InInputIndex >= InInputPoseIndices.Num()))
		{
			return FALSE;
		}
		const INT32 PoseIndex = InInputPoseIndices[InInputIndex];
		if ((PoseIndex < 0) || (PoseIndex >= InPoses->Num()))
		{
			return FALSE;
		}
		OutPose = &(*InPoses)[PoseIndex];
		return TRUE;
	}

	// ---------------------------------------------------------------- Sequence
	BOOL32 FAnimNode_GraphSequence::Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
		, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
		, const ESkeletonAnimation* InNodeAnimation, const FBoneContainer* InBoneContainer)
	{
		SourcePlayer.Reset();
		if (!ConfigureCommon(InNode, InSkeleton, InBinding, InParameters, InNodeAnimation, InBoneContainer))
		{
			return FALSE;
		}
		const ESkeletonAnimationClip* Clip = nullptr;
		INT32 ClipIndex = -1;
		if (!ResolveClip(Node->ClipName, Clip, ClipIndex))
		{
			return FALSE;
		}
		SourcePlayer.SetClip(Clip, ClipIndex);
		SourcePlayer.SetLoopMode(Node->LoopMode);
		SourcePlayer.SetPlayRate(Node->PlayRate);
		SourcePlayer.Play();
		return TRUE;
	}

	void FAnimNode_GraphSequence::Update(const FAnimUpdateContext& InContext)
	{
		if ((SourcePlayer.IsPlaying()) && (SourcePlayer.GetClip()))
		{
			SourcePlayer.Advance(InContext.DeltaSeconds);
		}
	}

	void FAnimNode_GraphSequence::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		if (!InContext.Skeleton)
		{
			OutPose.Reset(0);
			return;
		}
		if (InContext.BoneContainer)
		{
			OutPose.ResetToDefault(*InContext.Skeleton, *InContext.BoneContainer);
			if ((SourcePlayer.GetClip()) && (Binding) && (Binding->IsValid()))
			{
				SourcePlayer.Evaluate(*Binding, *InContext.BoneContainer, OutPose, InContext.bRootMotionEnabled);
			}
		}
		else
		{
			OutPose.ResetToDefault(*InContext.Skeleton);
			if ((SourcePlayer.GetClip()) && (Binding) && (Binding->IsValid()))
			{
				SourcePlayer.Evaluate(*Binding, OutPose, InContext.bRootMotionEnabled);
			}
		}
		OutPose.bValid = TRUE;
	}

	const ESkeletonAnimationClip* FAnimNode_GraphSequence::GetRootMotionClip() const
	{
		return SourcePlayer.GetClip();
	}

	void FAnimNode_GraphSequence::Pause()
	{
		SourcePlayer.Pause();
	}
	void FAnimNode_GraphSequence::Resume()
	{
		if (SourcePlayer.GetClip())
		{
			SourcePlayer.Play();
		}
	}
	void FAnimNode_GraphSequence::Stop()
	{
		SourcePlayer.Pause();
		SourcePlayer.SetPositionSeconds(0.0f);
	}
	void FAnimNode_GraphSequence::SetPlayRate(FLOAT InPlayRate)
	{
		SourcePlayer.SetPlayRate(InPlayRate);
	}
	void FAnimNode_GraphSequence::SetPositionSeconds(FLOAT InPositionSeconds)
	{
		SourcePlayer.SetPositionSeconds(InPositionSeconds);
	}
	BOOL32 FAnimNode_GraphSequence::IsPlaying() const
	{
		return SourcePlayer.IsPlaying();
	}

	void FAnimNode_GraphSequence::GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const
	{
		if ((SourcePlayer.GetClip()) && (SourcePlayer.IsPlaying()))
		{
			OutPlayers.Add(&SourcePlayer);
		}
	}

	void FAnimNode_GraphSequence::CollectNotifyPlayers(FLOAT InWeight
		, TArray<FAnimNotifyPlayerRef>& OutPlayers) const
	{
		if ((InWeight <= 0.0f) || (!SourcePlayer.GetClip()) || (SourcePlayer.IsPlaying() == FALSE))
		{
			return;
		}
		FAnimNotifyPlayerRef Ref;
		Ref.Player = &SourcePlayer;
		Ref.Weight = InWeight;
		OutPlayers.Add(Ref);
	}

	BOOL32 FAnimNode_GraphSequence::SupportsPhaseSync() const
	{
		return ((SourcePlayer.GetClip()) && (SourcePlayer.GetClipDurationSeconds() > 0.0f)
			&& (SourcePlayer.GetLoopMode() == EAnimationLoopMode::ANIMATION_LOOP_REPEAT)) ? TRUE : FALSE;
	}

	FLOAT FAnimNode_GraphSequence::GetPhaseDurationSeconds() const
	{
		return SourcePlayer.GetClipDurationSeconds();
	}

	FLOAT FAnimNode_GraphSequence::GetNormalizedPhase() const
	{
		if (SupportsPhaseSync() == FALSE)
		{
			return 0.0f;
		}
		const FLOAT Duration = SourcePlayer.GetClipDurationSeconds();
		FLOAT Position = SourcePlayer.GetPositionSeconds();
		if (SourcePlayer.GetLoopMode() == EAnimationLoopMode::ANIMATION_LOOP_REPEAT)
		{
			Position = EMath::FMod(Position, Duration);
			if (Position < 0.0f)
			{
				Position += Duration;
			}
		}
		else
		{
			Position = EMath::Clamp(Position, 0.0f, Duration);
		}
		return Position / Duration;
	}

	void FAnimNode_GraphSequence::SetNormalizedPhase(FLOAT InPhase)
	{
		if (SupportsPhaseSync() == FALSE)
		{
			return;
		}
		const FLOAT Duration = SourcePlayer.GetClipDurationSeconds();
		FLOAT Phase = InPhase;
		if (SourcePlayer.GetLoopMode() == EAnimationLoopMode::ANIMATION_LOOP_REPEAT)
		{
			Phase = EMath::FMod(Phase, 1.0f);
			if (Phase < 0.0f)
			{
				Phase += 1.0f;
			}
		}
		else
		{
			Phase = EMath::Clamp(Phase, 0.0f, 1.0f);
		}
		SourcePlayer.SetPositionSecondsPreservingAdvanceSegments(Phase * Duration);
	}

	// ---------------------------------------------------------------- BlendSpace
	BOOL32 FAnimNode_GraphBlendSpace::Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
		, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
		, const ESkeletonAnimation* InNodeAnimation, const FBoneContainer* InBoneContainer)
	{
		SampleXParameterIndex = -1;
		SampleYParameterIndex = -1;
		if (!ConfigureCommon(InNode, InSkeleton, InBinding, InParameters, InNodeAnimation, InBoneContainer))
		{
			return FALSE;
		}
		return ((ResolveFloatParameter(Node->SampleXParameter, SampleXParameterIndex))
			&& (ResolveFloatParameter(Node->SampleYParameter, SampleYParameterIndex))) ? TRUE : FALSE;
	}

	BOOL32 FAnimNode_GraphBlendSpace::BindBlendSpace(const EAnimBlendSpace* InBlendSpace
		, const TArray<const ESkeletonAnimation*>& InSampleAnimations)
	{
		if ((!Node) || (!Skeleton) || (Node->Type != EAnimGraphNodeType::BlendSpace))
		{
			return FALSE;
		}
		BlendSpaceNode.SetBoneContainer(BoneContainer);
		const BOOL32 bBound = BlendSpaceNode.SetBlendSpace(InBlendSpace, Skeleton, InSampleAnimations);
		if (bBound != FALSE)
		{
			BlendSpaceNode.SetBoneLODDepth(BoneLODDepth);
			BlendSpaceNode.SetInertialization((Node->bBlendSpaceInertialization != FALSE) ? TRUE : FALSE
				, Node->BlendTime);
		}
		return bBound;
	}

	void FAnimNode_GraphBlendSpace::SetBoneLODDepth(INT32 InDepth)
	{
		BoneLODDepth = EMath::Max(InDepth, 0);
		if (OwnedBinding)
		{
			OwnedBinding->SetBoneLODDepth(BoneLODDepth);
		}
		BlendSpaceNode.SetBoneLODDepth(BoneLODDepth);
	}

	void FAnimNode_GraphBlendSpace::AppendRootMotionExcludedBones(const ESkeleton* InSkeleton
		, const FBoneContainer* InBoneContainer, TArray<INT32>& InOutPoseIndices) const
	{
		BlendSpaceNode.AppendRootMotionExcludedBones(InSkeleton, InBoneContainer, InOutPoseIndices);
	}

	void FAnimNode_GraphBlendSpace::SetBoneContainer(const FBoneContainer* InBoneContainer)
	{
		const FBoneContainer* NewContainer = ((InBoneContainer) && (InBoneContainer->IsValid()))
			? InBoneContainer : nullptr;
		const UINT32 NewVersion = (NewContainer ? NewContainer->GetVersion() : 0u);
		if ((BoneContainer == NewContainer) && (BoneContainerVersion == NewVersion))
		{
			return;
		}
		BoneContainer = NewContainer;
		BoneContainerVersion = NewVersion;
		BlendSpaceNode.SetBoneContainer(BoneContainer);
	}

	void FAnimNode_GraphBlendSpace::Update(const FAnimUpdateContext& InContext)
	{
		if (!Node)
		{
			return;
		}
		BlendSpaceNode.SetSamplePosition(GetParameterFloat(SampleXParameterIndex, Node->SampleX)
			, GetParameterFloat(SampleYParameterIndex, Node->SampleY));
		const FAnimPose* PreviousOutput = nullptr;
		if (InContext.PreviousPoses)
		{
			const INT32 OutputPoseIndex = GetPoseIndex();
			const TArray<FAnimPose>& PreviousPoses = *InContext.PreviousPoses;
			if ((OutputPoseIndex >= 0) && (OutputPoseIndex < PreviousPoses.Num()))
			{
				PreviousOutput = &PreviousPoses[OutputPoseIndex];
			}
		}
		BlendSpaceNode.SetPreviousOutputPose(PreviousOutput);
		BlendSpaceNode.Update(InContext);
	}

	void FAnimNode_GraphBlendSpace::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		BlendSpaceNode.Evaluate(InContext, OutPose);
	}

	const ESkeletonAnimationClip* FAnimNode_GraphBlendSpace::GetRootMotionClip() const
	{
		return BlendSpaceNode.GetDominantClip();
	}

	void FAnimNode_GraphBlendSpace::Pause()
	{
		BlendSpaceNode.Pause();
	}
	void FAnimNode_GraphBlendSpace::Resume()
	{
		BlendSpaceNode.Resume();
	}
	void FAnimNode_GraphBlendSpace::Stop()
	{
		BlendSpaceNode.Stop();
	}
	void FAnimNode_GraphBlendSpace::SetPlayRate(FLOAT InPlayRate)
	{
		BlendSpaceNode.SetPlayRate(InPlayRate);
	}
	void FAnimNode_GraphBlendSpace::SetPositionSeconds(FLOAT InPositionSeconds)
	{
		BlendSpaceNode.SetPositionSeconds(InPositionSeconds);
	}
	BOOL32 FAnimNode_GraphBlendSpace::IsPlaying() const
	{
		return BlendSpaceNode.IsPlaying();
	}

	void FAnimNode_GraphBlendSpace::GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const
	{
		for (INT32 SampleIndex = 0; SampleIndex < BlendSpaceNode.GetSampleNum(); SampleIndex++)
		{
			const EAnimationClipPlayer* SamplePlayer = BlendSpaceNode.GetSamplePlayer(SampleIndex);
			if ((SamplePlayer) && (SamplePlayer->IsPlaying())
				&& (BlendSpaceNode.GetSampleWeight(SampleIndex) > 1.0e-5f))
			{
				OutPlayers.Add(SamplePlayer);
			}
		}
	}

	void FAnimNode_GraphBlendSpace::CollectNotifyPlayers(FLOAT InWeight
		, TArray<FAnimNotifyPlayerRef>& OutPlayers) const
	{
		if (InWeight <= 0.0f)
		{
			return;
		}
		const INT32 SampleNum = BlendSpaceNode.GetSampleNum();
		FLOAT MaxWeight = 0.0f;
		for (INT32 SampleIndex = 0; SampleIndex < SampleNum; SampleIndex++)
		{
			MaxWeight = EMath::Max(MaxWeight, BlendSpaceNode.GetSampleWeight(SampleIndex));
		}
		for (INT32 SampleIndex = 0; SampleIndex < SampleNum; SampleIndex++)
		{
			const FLOAT SampleWeight = BlendSpaceNode.GetSampleWeight(SampleIndex);
			const EAnimationClipPlayer* SamplePlayer = BlendSpaceNode.GetSamplePlayer(SampleIndex);
			if ((SampleWeight <= 1.0e-5f) || (!SamplePlayer) || (SamplePlayer->IsPlaying() == FALSE))
			{
				continue;
			}
			FAnimNotifyPlayerRef Ref;
			Ref.Player = SamplePlayer;
			Ref.Weight = InWeight * SampleWeight;
			Ref.bDominant = (SampleWeight >= MaxWeight - 1.0e-5f);
			OutPlayers.Add(Ref);
		}
	}

	// ---------------------------------------------------------------- AimOffset
	BOOL32 FAnimNode_GraphAimOffset::Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
		, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
		, const ESkeletonAnimation* InNodeAnimation, const FBoneContainer* InBoneContainer)
	{
		YawParameterIndex = -1;
		PitchParameterIndex = -1;
		if (!ConfigureCommon(InNode, InSkeleton, InBinding, InParameters, InNodeAnimation, InBoneContainer))
		{
			return FALSE;
		}
		if ((!ResolveFloatParameter(Node->YawParameter, YawParameterIndex))
			|| (!ResolveFloatParameter(Node->PitchParameter, PitchParameterIndex)))
		{
			return FALSE;
		}
		const ESkeleton::EBonePart& BoneParts = Skeleton->GetBonePart();
		USHORT TargetBoneIndex = 0u;
		if ((Node->BoneName.Length() <= 0u)
			|| (!Skeleton->GetBoneMapping().FindValue(Node->BoneName, TargetBoneIndex))
			|| (static_cast<INT32>(TargetBoneIndex) >= BoneParts.Num()))
		{
			return FALSE;
		}
		TArray<INT32> ReverseChain;
		INT32 CurrentBoneIndex = static_cast<INT32>(TargetBoneIndex);
		while ((CurrentBoneIndex >= 0) && (CurrentBoneIndex < BoneParts.Num())
			&& (ReverseChain.Num() < Node->ChainLength))
		{
			ReverseChain.Add(CurrentBoneIndex);
			CurrentBoneIndex = static_cast<INT32>(BoneParts[CurrentBoneIndex].Parent);
		}
		if (ReverseChain.Num() <= 0)
		{
			return FALSE;
		}
		FAimOffsetSettings Settings;
		Settings.YawDegrees = Node->Yaw;
		Settings.PitchDegrees = Node->Pitch;
		const FLOAT ChainWeight = 1.0f / static_cast<FLOAT>(ReverseChain.Num());
		for (INT32 ReverseIndex = ReverseChain.Num() - 1; ReverseIndex >= 0; ReverseIndex--)
		{
			Settings.BoneIndices.Add(ReverseChain[ReverseIndex]);
			Settings.BoneWeights.Add(ChainWeight);
		}
		AimNode.SetSettings(Settings, Node->Weight);
		return TRUE;
	}

	void FAnimNode_GraphAimOffset::SetInputPoseIndices(const TArray<INT32>& InInputPoseIndices)
	{
		FAnimNode_GraphBase::SetInputPoseIndices(InInputPoseIndices);
		if (InputPoseIndices.Num() > 0)
		{
			AimNode.SetInputPoseIndex(InputPoseIndices[0]);
		}
	}

	void FAnimNode_GraphAimOffset::Update(const FAnimUpdateContext& InContext)
	{
		(void)InContext;
		if (!Node)
		{
			return;
		}
		AimNode.SetAngles(GetParameterFloat(YawParameterIndex, Node->Yaw)
			, GetParameterFloat(PitchParameterIndex, Node->Pitch));
		AimNode.SetWeight(GetWeight());
	}

	void FAnimNode_GraphAimOffset::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		AimNode.Evaluate(InContext, OutPose);
	}

	// ---------------------------------------------------------------- Output
	BOOL32 FAnimNode_GraphOutput::Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
		, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
		, const ESkeletonAnimation* InNodeAnimation, const FBoneContainer* InBoneContainer)
	{
		return ConfigureCommon(InNode, InSkeleton, InBinding, InParameters, InNodeAnimation, InBoneContainer);
	}

	void FAnimNode_GraphOutput::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		const FAnimPose* InputPose = nullptr;
		if ((!InContext.Poses) || (!GetNodeInputPose(InContext.Poses, InputPoseIndices, 0, InputPose)))
		{
			OutPose.Reset(0);
			return;
		}
		OutPose.CopyFrom(*InputPose);
	}

	// ---------------------------------------------------------------- Cached pose
	BOOL32 FAnimNode_GraphCachedPose::Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
		, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
		, const ESkeletonAnimation* InNodeAnimation, const FBoneContainer* InBoneContainer)
	{
		bSave = (InNode.Type == EAnimGraphNodeType::CachedPoseSave) ? TRUE : FALSE;
		CacheName = EString();
		if (!ConfigureCommon(InNode, InSkeleton, InBinding, InParameters, InNodeAnimation, InBoneContainer))
		{
			return FALSE;
		}
		CacheName = (Node->CacheName.Length() > 0u) ? Node->CacheName : Node->Name;
		return TRUE;
	}

	void FAnimNode_GraphCachedPose::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		if (bSave != FALSE)
		{
			const FAnimPose* InputPose = nullptr;
			if ((!InContext.Poses) || (!GetNodeInputPose(InContext.Poses, InputPoseIndices, 0, InputPose)))
			{
				OutPose.Reset(0);
				return;
			}
			OutPose.CopyFrom(*InputPose);
			if ((InContext.PoseCache) && (OutPose.bValid) && (InContext.Skeleton))
			{
				FAnimPose DensePose;
				DensePose.ResetToDefault(*InContext.Skeleton);
				const INT32 SkeletonBoneNum = InContext.Skeleton->GetBoneCount();
				if ((InContext.BoneContainer) && (InContext.BoneContainer->IsValid())
					&& (OutPose.LocalTransforms.Num() == InContext.BoneContainer->GetBoneNum()))
				{
					for (INT32 CompactIndex = 0; CompactIndex < OutPose.LocalTransforms.Num(); CompactIndex++)
					{
						const INT32 SkeletonIndex = InContext.BoneContainer->GetSkeletonBoneIndex(CompactIndex);
						if ((SkeletonIndex >= 0) && (SkeletonIndex < SkeletonBoneNum))
						{
							DensePose.LocalTransforms[SkeletonIndex] = OutPose.LocalTransforms[CompactIndex];
						}
					}
				}
				else if (OutPose.LocalTransforms.Num() == SkeletonBoneNum)
				{
					DensePose.LocalTransforms = OutPose.LocalTransforms;
				}
				else
				{
					return;
				}
				DensePose.Curves = OutPose.Curves;
				DensePose.bValid = TRUE;
				InContext.PoseCache->Add(CacheName, DensePose);
			}
			return;
		}

		const FAnimPose* CachedPose = (InContext.PoseCache
			? InContext.PoseCache->FindValueAsPtr(CacheName) : nullptr);
		if ((CachedPose) && (CachedPose->bValid) && (InContext.Skeleton)
			&& (CachedPose->LocalTransforms.Num() == InContext.Skeleton->GetBoneCount()))
		{
			if ((InContext.BoneContainer) && (InContext.BoneContainer->IsValid()))
			{
				OutPose.ResetToDefault(*InContext.Skeleton, *InContext.BoneContainer);
				for (INT32 CompactIndex = 0; CompactIndex < OutPose.LocalTransforms.Num(); CompactIndex++)
				{
					const INT32 SkeletonIndex = InContext.BoneContainer->GetSkeletonBoneIndex(CompactIndex);
					if ((SkeletonIndex >= 0) && (SkeletonIndex < CachedPose->LocalTransforms.Num()))
					{
						OutPose.LocalTransforms[CompactIndex] = CachedPose->LocalTransforms[SkeletonIndex];
					}
				}
			}
			else
			{
				OutPose.CopyFrom(*CachedPose);
			}
			OutPose.Curves = CachedPose->Curves;
			OutPose.bValid = CachedPose->bValid;
			OutPose.RootMotion = FAnimRootMotionDelta();
			return;
		}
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
	}

}
