#include <Animation/Graph/AnimationGraphRetarget.h>

#include <Animation/Graph/AnimationGraphRuntime.h>
#include <Animation/Core/AnimationPoseMath.h>
#include <Development/EditorLogManager.h>

namespace PigeonEngine
{
	static BOOL32 AreRetargetSkeletonsCompatible(const ESkeleton* InA, const ESkeleton* InB)
	{
		if (InA == InB)
		{
			return TRUE;
		}
		if ((!InA) || (!InB))
		{
			return FALSE;
		}
		const EString NameA = InA->GetSkeletonName();
		const EString NameB = InB->GetSkeletonName();
		return (((NameA.Length() > 0u) && (NameA == NameB)) ? TRUE : FALSE);
	}

	BOOL32 FAnimNode_GraphRetarget::Configure(const EAnimGraphNode& InNode
		, const ESkeleton* InSourceSkeleton, const ESkeleton* InTargetSkeleton
		, const ESkeletonAnimation* InSourceAnimation, const EAnimRetarget* InRetarget
		, EString& OutError)
	{
		SourceSkeleton = InSourceSkeleton;
		TargetSkeleton = InTargetSkeleton;
		Clip = nullptr;
		ClipIndex = -1;
		ExternalContext = nullptr;
		bPoseInput = FALSE;
		bWarnedSourcePoseMismatch = FALSE;
		ConsumedSourcePoseVersion = 0xFFFFFFFFu;
		SourcePlayer.Reset();
		Retargeter.Reset();
		OutError = EString();
		if ((!SourceSkeleton) || (!TargetSkeleton) || (!InSourceAnimation) || (!InRetarget))
		{
			OutError = EString(PE_TEXT("Retarget node is missing its source skeleton, target skeleton, animation or asset."));
			return FALSE;
		}
		if (InRetarget->bAdditive != FALSE)
		{
			OutError = EString(PE_TEXT("Additive RetargetAsset must be baked and consumed by an Additive node; the Retarget source node does not apply additive deltas."));
			return FALSE;
		}
		if ((InRetarget->TargetSkeletonName.Length() > 0u)
			&& (TargetSkeleton->GetSkeletonName().Length() > 0u)
			&& (InRetarget->TargetSkeletonName != TargetSkeleton->GetSkeletonName()))
		{
			OutError = EString(PE_TEXT("Retarget asset target skeleton '")) + InRetarget->TargetSkeletonName
				+ EString(PE_TEXT("' does not match the graph skeleton '")) + TargetSkeleton->GetSkeletonName()
				+ EString(PE_TEXT("'."));
			return FALSE;
		}
		if (!SourceBinding.Bind(SourceSkeleton, InSourceAnimation))
		{
			OutError = EString(PE_TEXT("Retarget source animation could not bind to the source skeleton."));
			return FALSE;
		}
		if (!InSourceAnimation->GetAnimationClipMapping().FindValue(InNode.ClipName, ClipIndex))
		{
			OutError = EString(PE_TEXT("Retarget source clip is missing: ")) + InNode.ClipName;
			return FALSE;
		}
		Clip = InSourceAnimation->GetAnimationClip(ClipIndex);
		if (!Clip)
		{
			OutError = EString(PE_TEXT("Retarget source clip is invalid: ")) + InNode.ClipName;
			return FALSE;
		}
		if (!Retargeter.Build(*SourceSkeleton, *TargetSkeleton, *InRetarget, OutError))
		{
			return FALSE;
		}
		SourcePlayer.SetClip(Clip, ClipIndex);
		SourcePlayer.SetLoopMode(InNode.LoopMode);
		SourcePlayer.SetPlayRate(InNode.PlayRate);
		SourcePlayer.SetPositionSeconds(0.0f);
		SourcePlayer.Play();
		SampleAndRetarget(FALSE);
		return RetargetedPose.bValid;
	}

	BOOL32 FAnimNode_GraphRetarget::ConfigurePoseInput(const EAnimGraphNode& InNode
		, const ESkeleton* InSourceSkeleton, const ESkeleton* InTargetSkeleton
		, const EAnimRetarget* InRetarget, const FAnimGraphExternalContext* InContext
		, EString& OutError)
	{
		SourceSkeleton = InSourceSkeleton;
		TargetSkeleton = InTargetSkeleton;
		Clip = nullptr;
		ClipIndex = -1;
		ExternalContext = InContext;
		bPoseInput = TRUE;
		bWarnedSourcePoseMismatch = FALSE;
		ConsumedSourcePoseVersion = 0xFFFFFFFFu;
		SourceBinding.Unbind();
		SourcePlayer.Reset();
		Retargeter.Reset();
		SourceScratch = FAnimPose();
		RetargetedPose = FAnimPose();
		OutError = EString();
		if ((!SourceSkeleton) || (!TargetSkeleton) || (!InRetarget))
		{
			OutError = EString(PE_TEXT("RetargetPose node is missing its source skeleton, target skeleton or asset."));
			return FALSE;
		}
		if (InRetarget->bAdditive != FALSE)
		{
			OutError = EString(PE_TEXT("Additive RetargetAsset cannot be used by a RetargetPose node; bake it and use an Additive node."));
			return FALSE;
		}
		if ((InRetarget->TargetSkeletonName.Length() > 0u)
			&& (TargetSkeleton->GetSkeletonName().Length() > 0u)
			&& (InRetarget->TargetSkeletonName != TargetSkeleton->GetSkeletonName()))
		{
			OutError = EString(PE_TEXT("Retarget asset target skeleton '")) + InRetarget->TargetSkeletonName
				+ EString(PE_TEXT("' does not match the graph skeleton '")) + TargetSkeleton->GetSkeletonName()
				+ EString(PE_TEXT("'."));
			return FALSE;
		}
		(void)InNode;
		return Retargeter.Build(*SourceSkeleton, *TargetSkeleton, *InRetarget, OutError);
	}

	void FAnimNode_GraphRetarget::SampleAndRetarget(BOOL32 bInApplyRootMotion) const
	{
		bLastRootMotionEnabled = ((bInApplyRootMotion != FALSE) ? TRUE : FALSE);
		if ((!SourceSkeleton) || (!TargetSkeleton) || (!Clip))
		{
			RetargetedPose.bValid = FALSE;
			return;
		}
		SourceScratch.ResetToDefault(*SourceSkeleton);
		if (!SourcePlayer.Evaluate(SourceBinding, SourceScratch, bLastRootMotionEnabled))
		{
			RetargetedPose.bValid = FALSE;
			return;
		}
		RetargetScratchPose();
	}

	void FAnimNode_GraphRetarget::RetargetScratchPose() const
	{
		if ((!SourceSkeleton) || (!TargetSkeleton) || (!SourceScratch.bValid)
			|| (!Retargeter.IsValid()))
		{
			RetargetedPose.bValid = FALSE;
			return;
		}
		// Write the retarget output straight into the cached pose; RetargetPose preserves the
		// destination capacity instead of returning a fresh array.
		if (!Retargeter.RetargetPose(SourceScratch.LocalTransforms, RetargetedPose.LocalTransforms))
		{
			RetargetedPose.bValid = FALSE;
			return;
		}
		RetargetedPose.Curves.SetNum(SourceScratch.Curves.Num());
		for (INT32 CurveIndex = 0; CurveIndex < SourceScratch.Curves.Num(); CurveIndex++)
		{
			RetargetedPose.Curves[CurveIndex] = SourceScratch.Curves[CurveIndex];
		}
		RetargetedPose.RootMotion = FAnimRootMotionDelta();
		if ((bLastRootMotionEnabled != FALSE) && (Clip) && (Clip->RootMotion.IsEnabled() != FALSE))
		{
			Retargeter.MapRootMotionDelta(Clip->RootMotion, SourceScratch.RootMotion
				, RetargetedPose.RootMotion);
		}
		RetargetedPose.bValid = TRUE;
	}

	void FAnimNode_GraphRetarget::UpdateSourcePoseInput() const
	{
		if (!ExternalContext)
		{
			RetargetedPose.bValid = FALSE;
			return;
		}
		const FAnimGraphExternalPose& SourceInput = ExternalContext->RetargetSourcePose;
		if (SourceInput.Version == ConsumedSourcePoseVersion)
		{
			return;
		}
		ConsumedSourcePoseVersion = SourceInput.Version;
		if ((SourceInput.Version == 0u) || (!SourceInput.Skeleton)
			|| (!SourceInput.LocalTransforms) || (SourceInput.LocalTransforms->Num() == 0))
		{
			// No pose injected (or it was cleared); stay on the bind pose without warning.
			RetargetedPose.bValid = FALSE;
			return;
		}
		const INT32 SourceBoneNum = (SourceSkeleton ? SourceSkeleton->GetBoneCount() : 0);
		const BOOL32 bSkeletonMatches = AreRetargetSkeletonsCompatible(SourceInput.Skeleton, SourceSkeleton);
		const BOOL32 bPoseMatches = ((SourceInput.LocalTransforms)
			&& (SourceInput.LocalTransforms->Num() == SourceBoneNum) && (SourceBoneNum > 0)) ? TRUE : FALSE;
		if ((bSkeletonMatches == FALSE) || (bPoseMatches == FALSE))
		{
			RetargetedPose.bValid = FALSE;
			if (bWarnedSourcePoseMismatch == FALSE)
			{
				bWarnedSourcePoseMismatch = TRUE;
				const EString SourceName = (SourceInput.Skeleton ? SourceInput.Skeleton->GetSkeletonName() : EString(PE_TEXT("null")));
				const EString ExpectedName = (SourceSkeleton ? SourceSkeleton->GetSkeletonName() : EString(PE_TEXT("null")));
				PE_LOG_WARN(EString(PE_TEXT("AnimGraph RetargetPose: external pose skeleton '")) + SourceName
					+ EString(PE_TEXT("' does not match '")) + ExpectedName + EString(PE_TEXT("' or has the wrong bone count.")));
			}
			return;
		}
		bWarnedSourcePoseMismatch = FALSE;
		SourceScratch.LocalTransforms.SetNum(SourceInput.LocalTransforms->Num());
		for (INT32 BoneIndex = 0; BoneIndex < SourceInput.LocalTransforms->Num(); BoneIndex++)
		{
			SourceScratch.LocalTransforms[BoneIndex] = (*SourceInput.LocalTransforms)[BoneIndex];
		}
		SourceScratch.Curves.SetNum(SourceInput.Curves ? SourceInput.Curves->Num() : 0);
		if (SourceInput.Curves)
		{
			for (INT32 CurveIndex = 0; CurveIndex < SourceInput.Curves->Num(); CurveIndex++)
			{
				SourceScratch.Curves[CurveIndex] = (*SourceInput.Curves)[CurveIndex];
			}
		}
		SourceScratch.RootMotion = FAnimRootMotionDelta();
		SourceScratch.bValid = TRUE;
		RetargetScratchPose();
	}

	void FAnimNode_GraphRetarget::Update(const FAnimUpdateContext& InContext)
	{
		if (bPoseInput != FALSE)
		{
			return;
		}
		if ((!Clip) || (!SourcePlayer.IsPlaying()))
		{
			return;
		}
		SourcePlayer.Advance(InContext.DeltaSeconds);
	}

	void FAnimNode_GraphRetarget::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		if (bPoseInput != FALSE)
		{
			UpdateSourcePoseInput();
		}
		else if (Clip)
		{
			SampleAndRetarget(((InContext.bRootMotionEnabled != FALSE) ? TRUE : FALSE));
		}
		if (RetargetedPose.bValid != FALSE)
		{
			const FBoneContainer* Container = InContext.BoneContainer;
			if ((Container) && (Container->IsValid()) && (TargetSkeleton)
				&& (Container->GetBoneNum() < TargetSkeleton->GetBoneCount()))
			{
				OutPose.ResetToDefault(*TargetSkeleton, *Container);
				for (INT32 CompactIndex = 0; CompactIndex < Container->GetBoneNum(); CompactIndex++)
				{
					const INT32 SkeletonIndex = Container->GetSkeletonBoneIndex(CompactIndex);
					if ((SkeletonIndex >= 0) && (SkeletonIndex < RetargetedPose.LocalTransforms.Num()))
					{
						OutPose.LocalTransforms[CompactIndex] = RetargetedPose.LocalTransforms[SkeletonIndex];
					}
				}
				OutPose.Curves.SetNum(RetargetedPose.Curves.Num());
				for (INT32 CurveIndex = 0; CurveIndex < RetargetedPose.Curves.Num(); CurveIndex++)
				{
					OutPose.Curves[CurveIndex] = RetargetedPose.Curves[CurveIndex];
				}
				OutPose.RootMotion = RetargetedPose.RootMotion;
				OutPose.bValid = TRUE;
				return;
			}
			OutPose.CopyFrom(RetargetedPose);
			return;
		}
		if (TargetSkeleton)
		{
			OutPose.ResetToDefault(*TargetSkeleton);
			OutPose.bValid = TRUE;
			return;
		}
		OutPose.Reset(0);
	}

	void FAnimNode_GraphRetarget::Pause()
	{
		if (bPoseInput == FALSE)
		{
			SourcePlayer.Pause();
		}
	}

	void FAnimNode_GraphRetarget::Resume()
	{
		if (bPoseInput == FALSE)
		{
			SourcePlayer.Play();
		}
	}

	void FAnimNode_GraphRetarget::Stop()
	{
		if (bPoseInput != FALSE)
		{
			// Re-consume the next injected pose even if its version did not change.
			RetargetedPose.bValid = FALSE;
			ConsumedSourcePoseVersion = 0xFFFFFFFFu;
			return;
		}
		SourcePlayer.Reset();
		RetargetedPose.bValid = FALSE;
	}

	void FAnimNode_GraphRetarget::SetPlayRate(FLOAT InPlayRate)
	{
		if (bPoseInput == FALSE)
		{
			SourcePlayer.SetPlayRate(InPlayRate);
		}
	}

	void FAnimNode_GraphRetarget::SetPositionSeconds(FLOAT InPositionSeconds)
	{
		if (bPoseInput != FALSE)
		{
			return;
		}
		SourcePlayer.SetPositionSeconds(InPositionSeconds);
		SampleAndRetarget(bLastRootMotionEnabled);
	}

	BOOL32 FAnimNode_GraphRetarget::IsPlaying() const
	{
		return ((bPoseInput != FALSE) ? RetargetedPose.bValid : SourcePlayer.IsPlaying());
	}

	void FAnimNode_GraphRetarget::GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const
	{
		if ((bPoseInput == FALSE) && (SourcePlayer.GetClip()) && (SourcePlayer.IsPlaying()))
		{
			OutPlayers.Add(&SourcePlayer);
		}
	}


}
