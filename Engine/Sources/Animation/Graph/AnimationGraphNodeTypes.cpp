#include <Animation/Graph/AnimationGraphNodeTypes.h>

#include <Animation/Graph/AnimGraph.h>
#include <Animation/Core/AnimationPoseMath.h>

namespace PigeonEngine
{
	namespace
	{
		BOOL32 GetNodeInputPose(const TArray<FAnimPose>* InPoses, const TArray<INT32>& InInputPoseIndices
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

	void FAnimNode_GraphBlendSpace::Pause() { BlendSpaceNode.Pause(); }
	void FAnimNode_GraphBlendSpace::Resume() { BlendSpaceNode.Resume(); }
	void FAnimNode_GraphBlendSpace::Stop() { BlendSpaceNode.Stop(); }
	void FAnimNode_GraphBlendSpace::SetPlayRate(FLOAT InPlayRate) { BlendSpaceNode.SetPlayRate(InPlayRate); }
	void FAnimNode_GraphBlendSpace::SetPositionSeconds(FLOAT InPositionSeconds) { BlendSpaceNode.SetPositionSeconds(InPositionSeconds); }
	BOOL32 FAnimNode_GraphBlendSpace::IsPlaying() const { return BlendSpaceNode.IsPlaying(); }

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
