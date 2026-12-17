#include <Animation/Graph/AnimationGraphNodeTypes.h>
#include <Animation/Core/AnimationRootMotion.h>
#include <AnimationAsset/AnimationAsset.h>

#include <Animation/Graph/AnimGraph.h>
#include <Animation/Core/AnimationBoneMask.h>
#include <Animation/Core/AnimationPoseMath.h>

namespace PigeonEngine
{
	static BOOL32 GetLayerBasePose(const TArray<FAnimPose>* InPoses, const TArray<INT32>& InInputPoseIndices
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

	// ---------------------------------------------------------------- Layer
	BOOL32 FAnimNode_GraphLayer::Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
		, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
		, const ESkeletonAnimation* InNodeAnimation, const FBoneContainer* InBoneContainer)
	{
		SourcePlayer.Reset();
		BoneWeights.Empty();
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
		RebuildBoneMask();
		if (BoneContainer)
		{
			ScratchPose.ResetToDefault(*Skeleton, *BoneContainer);
		}
		else
		{
			ScratchPose.ResetToDefault(*Skeleton);
		}
		return (BoneWeights.Num() > 0) ? TRUE : FALSE;
	}

	void FAnimNode_GraphLayer::RebuildBoneMask()
	{
		BoneWeights.Empty();
		if ((!Node) || (!Skeleton))
		{
			return;
		}
		FAnimBoneMask Mask;
		Mask.Name = Node->ClipName;
		Mask.BoneNames = Node->BoneMask;
		Mask.Weight = 1.0f;
		const BOOL32 bCompiled = (BoneContainer
			? Mask.Compile(*Skeleton, *BoneContainer, BoneWeights)
			: Mask.Compile(*Skeleton, BoneWeights));
		if (bCompiled == FALSE)
		{
			BoneWeights.Empty();
		}
	}

	void FAnimNode_GraphLayer::SetBoneLODDepth(INT32 InDepth)
	{
		BoneLODDepth = EMath::Max(InDepth, 0);
		if (OwnedBinding)
		{
			OwnedBinding->SetBoneLODDepth(BoneLODDepth);
		}
	}

	void FAnimNode_GraphLayer::SetBoneContainer(const FBoneContainer* InBoneContainer)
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
		RebuildBoneMask();
		if ((!Skeleton) || (BoneWeights.Num() <= 0))
		{
			ScratchPose.Reset(0);
			return;
		}
		if (BoneContainer)
		{
			ScratchPose.ResetToDefault(*Skeleton, *BoneContainer);
		}
		else
		{
			ScratchPose.ResetToDefault(*Skeleton);
		}
	}

	void FAnimNode_GraphLayer::UpdateScratch(BOOL32 bInApplyRootMotion)
	{
		if ((GetWeight() <= 1.0e-5f) || (!SourcePlayer.GetClip()) || (!Skeleton) || (!Binding)
			|| (!Binding->IsValid()))
		{
			return;
		}
		if (BoneContainer)
		{
			ScratchPose.ResetToDefault(*Skeleton, *BoneContainer);
			if (SourcePlayer.Evaluate(*Binding, *BoneContainer, ScratchPose, bInApplyRootMotion))
			{
				ScratchPose.bValid = TRUE;
			}
		}
		else
		{
			ScratchPose.ResetToDefault(*Skeleton);
			if (SourcePlayer.Evaluate(*Binding, ScratchPose, bInApplyRootMotion))
			{
				ScratchPose.bValid = TRUE;
			}
		}
	}

	void FAnimNode_GraphLayer::Update(const FAnimUpdateContext& InContext)
	{
		if (!Node)
		{
			return;
		}
		bLastRootMotionEnabled = InContext.bRootMotionEnabled;
		if ((SourcePlayer.IsPlaying()) && (SourcePlayer.GetClip()))
		{
			SourcePlayer.Advance(InContext.DeltaSeconds);
		}
		UpdateScratch(bLastRootMotionEnabled);
	}

	void FAnimNode_GraphLayer::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		const FAnimPose* BasePose = nullptr;
		if (!GetLayerBasePose(InContext.Poses, InputPoseIndices, 0, BasePose))
		{
			OutPose.Reset(0);
			return;
		}
		OutPose.CopyFrom(*BasePose);
		const FLOAT Weight = GetWeight();
		if ((Weight <= 1.0e-5f) || (!ScratchPose.bValid) || (BoneWeights.Num() <= 0))
		{
			return;
		}
		const INT32 BoneNum = EMath::Min(OutPose.LocalTransforms.Num()
			, EMath::Min(ScratchPose.LocalTransforms.Num(), BoneWeights.Num()));
		for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
		{
			const FLOAT Alpha = EMath::Clamp(BoneWeights[BoneIndex] * Weight, 0.0f, 1.0f);
			if (Alpha <= 0.0f)
			{
				continue;
			}
			EBoneTransform& BaseTransform = OutPose.LocalTransforms[BoneIndex];
			const EBoneTransform& LayerTransform = ScratchPose.LocalTransforms[BoneIndex];
			BaseTransform.Position = Vector3::Lerp(BaseTransform.Position, LayerTransform.Position, Alpha);
			BaseTransform.Rotation = Quaternion::SLerp(BaseTransform.Rotation, LayerTransform.Rotation, Alpha);
			BaseTransform.Scaling = Vector3::Lerp(BaseTransform.Scaling, LayerTransform.Scaling, Alpha);
		}
	}

	void FAnimNode_GraphLayer::Pause()
	{
		SourcePlayer.Pause();
	}
	void FAnimNode_GraphLayer::Resume()
	{
		if (SourcePlayer.GetClip())
		{
			SourcePlayer.Play();
		}
	}
	void FAnimNode_GraphLayer::Stop()
	{
		SourcePlayer.Pause();
		SourcePlayer.SetPositionSeconds(0.0f);
		UpdateScratch(bLastRootMotionEnabled);
	}
	void FAnimNode_GraphLayer::SetPlayRate(FLOAT InPlayRate)
	{
		SourcePlayer.SetPlayRate(InPlayRate);
	}
	void FAnimNode_GraphLayer::SetPositionSeconds(FLOAT InPositionSeconds)
	{
		SourcePlayer.SetPositionSeconds(InPositionSeconds);
		UpdateScratch(bLastRootMotionEnabled);
	}
	BOOL32 FAnimNode_GraphLayer::IsPlaying() const
	{
		return SourcePlayer.IsPlaying();
	}

	void FAnimNode_GraphLayer::GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const
	{
		if ((SourcePlayer.GetClip()) && (SourcePlayer.IsPlaying()))
		{
			OutPlayers.Add(&SourcePlayer);
		}
	}

	void FAnimNode_GraphLayer::CollectNotifyPlayers(FLOAT InWeight
		, TArray<FAnimNotifyPlayerRef>& OutPlayers) const
	{
		if ((InWeight <= 0.0f) || (!SourcePlayer.GetClip()) || (SourcePlayer.IsPlaying() == FALSE))
		{
			return;
		}
		FAnimNotifyPlayerRef Ref;
		Ref.Player = &SourcePlayer;
		Ref.Weight = EMath::Clamp(InWeight * GetWeight(), 0.0f, 1.0f);
		OutPlayers.Add(Ref);
	}

	// ---------------------------------------------------------------- Additive
	BOOL32 FAnimNode_GraphAdditive::Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
		, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
		, const ESkeletonAnimation* InNodeAnimation, const FBoneContainer* InBoneContainer)
	{
		SourcePlayer.Reset();
		ReferencePlayer.Reset();
		BoneWeights.Empty();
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
		if (Node->ReferenceClipName.Length() > 0u)
		{
			const ESkeletonAnimationClip* ReferenceClip = nullptr;
			INT32 ReferenceClipIndex = -1;
			if (!ResolveClip(Node->ReferenceClipName, ReferenceClip, ReferenceClipIndex))
			{
				return FALSE;
			}
			ReferencePlayer.SetClip(ReferenceClip, ReferenceClipIndex);
			if (Node->bSyncReference != FALSE)
			{
				ReferencePlayer.SetLoopMode(EAnimationLoopMode::ANIMATION_LOOP_REPEAT);
				ReferencePlayer.SetPlayRate(Node->PlayRate);
				ReferencePlayer.SetPositionSeconds(0.0f);
				ReferencePlayer.Play();
			}
			else
			{
				ReferencePlayer.SetLoopMode(EAnimationLoopMode::ANIMATION_LOOP_ONCE);
				ReferencePlayer.SetPositionSeconds(0.0f);
				ReferencePlayer.Pause();
			}
		}
		RebuildBoneMask();
		if (BoneContainer)
		{
			ScratchPose.ResetToDefault(*Skeleton, *BoneContainer);
			ReferencePose.ResetToDefault(*Skeleton, *BoneContainer);
		}
		else
		{
			ScratchPose.ResetToDefault(*Skeleton);
			ReferencePose.ResetToDefault(*Skeleton);
		}
		return (BoneWeights.Num() > 0) ? TRUE : FALSE;
	}

	void FAnimNode_GraphAdditive::RebuildBoneMask()
	{
		BoneWeights.Empty();
		if ((!Node) || (!Skeleton))
		{
			return;
		}
		FAnimBoneMask Mask;
		Mask.Name = Node->ClipName;
		Mask.BoneNames = Node->BoneMask;
		Mask.Weight = 1.0f;
		const BOOL32 bCompiled = (BoneContainer
			? Mask.Compile(*Skeleton, *BoneContainer, BoneWeights)
			: Mask.Compile(*Skeleton, BoneWeights));
		if (bCompiled == FALSE)
		{
			BoneWeights.Empty();
		}
	}

	void FAnimNode_GraphAdditive::SetBoneLODDepth(INT32 InDepth)
	{
		BoneLODDepth = EMath::Max(InDepth, 0);
		if (OwnedBinding)
		{
			OwnedBinding->SetBoneLODDepth(BoneLODDepth);
		}
	}

	void FAnimNode_GraphAdditive::SetBoneContainer(const FBoneContainer* InBoneContainer)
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
		RebuildBoneMask();
		if ((!Skeleton) || (BoneWeights.Num() <= 0))
		{
			ScratchPose.Reset(0);
			ReferencePose.Reset(0);
			return;
		}
		if (BoneContainer)
		{
			ScratchPose.ResetToDefault(*Skeleton, *BoneContainer);
			ReferencePose.ResetToDefault(*Skeleton, *BoneContainer);
		}
		else
		{
			ScratchPose.ResetToDefault(*Skeleton);
			ReferencePose.ResetToDefault(*Skeleton);
		}
	}

	void FAnimNode_GraphAdditive::AppendRootMotionExcludedBones(const ESkeleton* InSkeleton
		, const FBoneContainer* InBoneContainer, TArray<INT32>& InOutPoseIndices) const
	{
		const ESkeleton* UsedSkeleton = (InSkeleton ? InSkeleton : Skeleton);
		if (!Node || !Binding || !UsedSkeleton)
		{
			return;
		}
		EAnimRootMotion::AppendSkeletonRootBoneIndices(UsedSkeleton
			, (InBoneContainer ? InBoneContainer : BoneContainer), InOutPoseIndices);
	}

	void FAnimNode_GraphAdditive::UpdateScratch(BOOL32 bInApplyRootMotion)
	{
		if ((GetWeight() <= 1.0e-5f) || (!SourcePlayer.GetClip()) || (!Skeleton) || (!Binding)
			|| (!Binding->IsValid()))
		{
			return;
		}
		const ESkeleton::EBonePart& Bones = Skeleton->GetBonePart();
		const BOOL32 bCompact = ((BoneContainer) && (BoneContainer->IsValid())) ? TRUE : FALSE;
		const INT32 BoneNum = (bCompact ? BoneContainer->GetBoneNum() : Bones.Num());
		if (BoneNum <= 0)
		{
			return;
		}
		FAnimPose SourcePose;
		if (bCompact)
		{
			SourcePose.ResetToDefault(*Skeleton, *BoneContainer);
			SourcePlayer.Evaluate(*Binding, *BoneContainer, SourcePose, bInApplyRootMotion);
		}
		else
		{
			SourcePose.ResetToDefault(*Skeleton);
			SourcePlayer.Evaluate(*Binding, SourcePose, bInApplyRootMotion);
		}
		const ESkeletonAnimationClip* ReferenceClip = ReferencePlayer.GetClip();
		if (ReferenceClip)
		{
			if (bCompact)
			{
				ReferencePose.ResetToDefault(*Skeleton, *BoneContainer);
				ReferencePlayer.Evaluate(*Binding, *BoneContainer, ReferencePose, bInApplyRootMotion);
			}
			else
			{
				ReferencePose.ResetToDefault(*Skeleton);
				ReferencePlayer.Evaluate(*Binding, ReferencePose, bInApplyRootMotion);
			}
		}
		ScratchPose.Reset(BoneNum);
		for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
		{
			const EBoneTransform& SourceTransform = SourcePose.LocalTransforms[BoneIndex];
			EBoneTransform ReferenceTransform;
			if (ReferenceClip)
			{
				ReferenceTransform = ReferencePose.LocalTransforms[BoneIndex];
			}
			else if (bCompact)
			{
				const INT32 SkeletonIndex = BoneContainer->GetSkeletonBoneIndex(BoneIndex);
				if ((SkeletonIndex >= 0) && (SkeletonIndex < Bones.Num()))
				{
					const EBoneData& Bone = Bones[SkeletonIndex];
					ReferenceTransform = EBoneTransform(Bone.DefaultPosition, Bone.DefaultRotation, Bone.DefaultScaling);
				}
				else
				{
					ReferenceTransform = EBoneTransform::Identity();
				}
			}
			else
			{
				const EBoneData& Bone = Bones[BoneIndex];
				ReferenceTransform = EBoneTransform(Bone.DefaultPosition, Bone.DefaultRotation, Bone.DefaultScaling);
			}
			EBoneTransform& Delta = ScratchPose.LocalTransforms[BoneIndex];
			Delta.Position = SourceTransform.Position - ReferenceTransform.Position;
			Delta.Rotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
				Quaternion::Inverse(ReferenceTransform.Rotation), SourceTransform.Rotation));
			Delta.Scaling = Vector3(
				(EMath::Abs(ReferenceTransform.Scaling.x) > 1.0e-5f)
					? (SourceTransform.Scaling.x / ReferenceTransform.Scaling.x) : 1.0f,
				(EMath::Abs(ReferenceTransform.Scaling.y) > 1.0e-5f)
					? (SourceTransform.Scaling.y / ReferenceTransform.Scaling.y) : 1.0f,
				(EMath::Abs(ReferenceTransform.Scaling.z) > 1.0e-5f)
					? (SourceTransform.Scaling.z / ReferenceTransform.Scaling.z) : 1.0f);
		}
		TArray<INT32> ExcludedMotionBones;
		if ((Skeleton) && (Binding) && (Binding->IsValid()))
		{
			const FBoneContainer* UsedContainer = (bCompact ? BoneContainer : nullptr);
			(void)EAnimRootMotion::AppendClipRootMotionBoneIndex(*Binding, SourcePlayer.GetClipIndex()
				, Skeleton, UsedContainer, ExcludedMotionBones);
			if (ReferenceClip)
			{
				(void)EAnimRootMotion::AppendClipRootMotionBoneIndex(*Binding, ReferencePlayer.GetClipIndex()
					, Skeleton, UsedContainer, ExcludedMotionBones);
			}
		}
		for (INT32 ExcludedIndex = 0; ExcludedIndex < ExcludedMotionBones.Num(); ExcludedIndex++)
		{
			const INT32 ExcludedPose = ExcludedMotionBones[ExcludedIndex];
			if ((ExcludedPose >= 0) && (ExcludedPose < ScratchPose.LocalTransforms.Num()))
			{
				ScratchPose.LocalTransforms[ExcludedPose] = EBoneTransform::Identity();
			}
		}
		ScratchPose.bValid = TRUE;
	}

	void FAnimNode_GraphAdditive::Update(const FAnimUpdateContext& InContext)
	{
		if (!Node)
		{
			return;
		}
		bLastRootMotionEnabled = InContext.bRootMotionEnabled;
		if ((SourcePlayer.IsPlaying()) && (SourcePlayer.GetClip()))
		{
			SourcePlayer.Advance(InContext.DeltaSeconds);
		}
		if ((Node) && (Node->bSyncReference != FALSE) && (ReferencePlayer.GetClip()))
		{
			ReferencePlayer.SetPositionSecondsPreservingAdvanceSegments(SourcePlayer.GetPositionSeconds());
		}
		UpdateScratch(bLastRootMotionEnabled);
	}

	void FAnimNode_GraphAdditive::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		const FAnimPose* BasePose = nullptr;
		if (!GetLayerBasePose(InContext.Poses, InputPoseIndices, 0, BasePose))
		{
			OutPose.Reset(0);
			return;
		}
		OutPose.CopyFrom(*BasePose);
		const FLOAT Weight = GetWeight();
		if ((Weight <= 1.0e-5f) || (!ScratchPose.bValid) || (BoneWeights.Num() <= 0))
		{
			return;
		}
		const INT32 BoneNum = EMath::Min(OutPose.LocalTransforms.Num()
			, EMath::Min(ScratchPose.LocalTransforms.Num(), BoneWeights.Num()));
		for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
		{
			const FLOAT Alpha = EMath::Clamp(BoneWeights[BoneIndex] * Weight, 0.0f, 1.0f);
			if (Alpha <= 0.0f)
			{
				continue;
			}
			EBoneTransform& BaseTransform = OutPose.LocalTransforms[BoneIndex];
			const EBoneTransform& Delta = ScratchPose.LocalTransforms[BoneIndex];
			BaseTransform.Position = BaseTransform.Position + (Delta.Position * Alpha);
			BaseTransform.Rotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
				BaseTransform.Rotation, Quaternion::SLerp(Quaternion::Identity(), Delta.Rotation, Alpha)));
			const Vector3 ScalingDelta = Vector3::Lerp(Vector3::One(), Delta.Scaling, Alpha);
			BaseTransform.Scaling = Vector3(BaseTransform.Scaling.x * ScalingDelta.x
				, BaseTransform.Scaling.y * ScalingDelta.y, BaseTransform.Scaling.z * ScalingDelta.z);
		}
	}

	void FAnimNode_GraphAdditive::Pause()
	{
		SourcePlayer.Pause();
		if ((Node) && (Node->bSyncReference != FALSE))
		{
			ReferencePlayer.Pause();
		}
	}

	void FAnimNode_GraphAdditive::Resume()
	{
		if (SourcePlayer.GetClip())
		{
			SourcePlayer.Play();
		}
		if ((Node) && (Node->bSyncReference != FALSE) && (ReferencePlayer.GetClip()))
		{
			ReferencePlayer.Play();
		}
	}

	void FAnimNode_GraphAdditive::Stop()
	{
		SourcePlayer.Pause();
		SourcePlayer.SetPositionSeconds(0.0f);
		if ((Node) && (Node->bSyncReference != FALSE))
		{
			ReferencePlayer.Pause();
			ReferencePlayer.SetPositionSeconds(0.0f);
		}
		UpdateScratch(bLastRootMotionEnabled);
	}

	void FAnimNode_GraphAdditive::SetPlayRate(FLOAT InPlayRate)
	{
		SourcePlayer.SetPlayRate(InPlayRate);
		if ((Node) && (Node->bSyncReference != FALSE))
		{
			ReferencePlayer.SetPlayRate(InPlayRate);
		}
	}

	void FAnimNode_GraphAdditive::SetPositionSeconds(FLOAT InPositionSeconds)
	{
		SourcePlayer.SetPositionSeconds(InPositionSeconds);
		if ((Node) && (Node->bSyncReference != FALSE))
		{
			ReferencePlayer.SetPositionSeconds(InPositionSeconds);
		}
		UpdateScratch(bLastRootMotionEnabled);
	}

	BOOL32 FAnimNode_GraphAdditive::IsPlaying() const
	{
		return SourcePlayer.IsPlaying();
	}

	void FAnimNode_GraphAdditive::GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const
	{
		if ((SourcePlayer.GetClip()) && (SourcePlayer.IsPlaying()))
		{
			OutPlayers.Add(&SourcePlayer);
		}
	}

	void FAnimNode_GraphAdditive::CollectNotifyPlayers(FLOAT InWeight
		, TArray<FAnimNotifyPlayerRef>& OutPlayers) const
	{
		if ((InWeight <= 0.0f) || (!SourcePlayer.GetClip()) || (SourcePlayer.IsPlaying() == FALSE))
		{
			return;
		}
		FAnimNotifyPlayerRef Ref;
		Ref.Player = &SourcePlayer;
		Ref.Weight = EMath::Clamp(InWeight * GetWeight(), 0.0f, 1.0f);
		OutPlayers.Add(Ref);
	}

}
