#include <Animation/Graph/AnimationGraphNodes.h>

#include <Animation/Core/AnimationRootMotion.h>
#include <Animation/Runtime/AnimationClipPlayer.h>
#include <Animation/Core/SkeletonBinding.h>

#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{

	void FAnimNode_SequencePlayer::Initialize(EAnimationClipPlayer& InPlayer, const ESkeletonBinding& InBinding)
	{
		Player = &InPlayer;
		Binding = &InBinding;
		PoseRebaseTransform = nullptr;
	}

	void FAnimNode_SequencePlayer::SetPoseRebaseTransform(const Matrix4x4* InTransform) const
	{
		PoseRebaseTransform = InTransform;
	}

	void FAnimNode_SequencePlayer::AppendRootMotionExcludedBones(const ESkeleton* InSkeleton
		, const FBoneContainer* InBoneContainer, TArray<INT32>& InOutPoseIndices) const
	{
		if ((!Player) || (!Binding) || (!Binding->IsValid()))
		{
			return;
		}
		EAnimRootMotion::AppendSkeletonRootBoneIndices((InSkeleton ? InSkeleton : Binding->GetSkeleton())
			, InBoneContainer, InOutPoseIndices);
	}

	void FAnimNode_SequencePlayer::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		if (!InContext.Skeleton)
		{
			OutPose.Reset(0);
			return;
		}
		// Every sample starts from the bind pose so bones the clip has no curve for keep their
		// default transform instead of whatever the previous node left in this buffer.
		if (InContext.BoneContainer)
		{
			OutPose.ResetToDefault(*InContext.Skeleton, *InContext.BoneContainer);
			if ((Player) && (Binding) && (Player->GetClip()) && (Binding->IsValid()))
			{
				Player->Evaluate(*Binding, *InContext.BoneContainer, OutPose, InContext.bRootMotionEnabled);
			}
		}
		else
		{
			OutPose.ResetToDefault(*InContext.Skeleton);
			if ((Player) && (Binding) && (Player->GetClip()) && (Binding->IsValid()))
			{
				Player->Evaluate(*Binding, OutPose, InContext.bRootMotionEnabled);
			}
		}
		OutPose.bValid = TRUE;
		if ((PoseRebaseTransform) && (InContext.Skeleton) && (InContext.bRootMotionEnabled != FALSE))
		{
			EAnimRootMotion::ApplyPoseComponentTransform(*InContext.Skeleton
				, InContext.BoneContainer, OutPose, *PoseRebaseTransform);
		}
	}

	const ESkeletonAnimationClip* FAnimNode_SequencePlayer::GetRootMotionClip() const
	{
		return ((Player) ? Player->GetClip() : nullptr);
	}

	BOOL32 FAnimNode_SequencePlayer::SupportsPhaseSync() const
	{
		// Normalized-phase alignment only makes sense for cyclic clips. One-shot/ping-pong
		// players keep their own timeline and are skipped by the parent BlendList.
		return ((Player) && (Player->GetClip()) && (Player->GetClipDurationSeconds() > 0.0f)
			&& (Player->GetLoopMode() == ANIMATION_LOOP_REPEAT)) ? TRUE : FALSE;
	}

	FLOAT FAnimNode_SequencePlayer::GetPhaseDurationSeconds() const
	{
		return (Player ? Player->GetClipDurationSeconds() : 0.0f);
	}

	FLOAT FAnimNode_SequencePlayer::GetNormalizedPhase() const
	{
		if (SupportsPhaseSync() == FALSE)
		{
			return 0.0f;
		}
		const FLOAT Duration = Player->GetClipDurationSeconds();
		FLOAT Position = Player->GetPositionSeconds();
		if (Player->GetLoopMode() == ANIMATION_LOOP_REPEAT)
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

	void FAnimNode_SequencePlayer::SetNormalizedPhase(FLOAT InPhase)
	{
		if (SupportsPhaseSync() == FALSE)
		{
			return;
		}
		const FLOAT Duration = Player->GetClipDurationSeconds();
		FLOAT Phase = InPhase;
		if (Player->GetLoopMode() == ANIMATION_LOOP_REPEAT)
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
		Player->SetPositionSecondsPreservingAdvanceSegments(Phase * Duration);
	}

	void FAnimNode_BlendList::SetInputPoseIndices(INT32 InPoseIndexA, INT32 InPoseIndexB)
	{
		PoseIndexA = InPoseIndexA;
		PoseIndexB = InPoseIndexB;
	}

	void FAnimNode_BlendList::SetWeight(FLOAT InWeight)
	{
		Weight = EMath::Clamp(InWeight, 0.0f, 1.0f);
	}

	FLOAT FAnimNode_BlendList::GetWeight() const
	{
		return Weight;
	}

	void FAnimNode_BlendList::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		const TArray<FAnimPose>* Poses = InContext.Poses;
		if (!Poses)
		{
			OutPose.Reset(0);
			return;
		}
		const BOOL32 bHasA = ((PoseIndexA >= 0) && (PoseIndexA < Poses->Num())) ? TRUE : FALSE;
		const BOOL32 bHasB = ((PoseIndexB >= 0) && (PoseIndexB < Poses->Num())) ? TRUE : FALSE;
		if ((!bHasA) && (!bHasB))
		{
			OutPose.Reset(0);
			return;
		}
		if (!bHasA)
		{
			OutPose.CopyFrom((*Poses)[PoseIndexB]);
			return;
		}
		if ((!bHasB) || (Weight <= 0.0f))
		{
			OutPose.CopyFrom((*Poses)[PoseIndexA]);
			return;
		}
		if (Weight >= 1.0f)
		{
			OutPose.CopyFrom((*Poses)[PoseIndexB]);
			return;
		}

		const FAnimPose& PoseA = (*Poses)[PoseIndexA];
		const FAnimPose& PoseB = (*Poses)[PoseIndexB];
		const INT32 BoneNum = EMath::Min(PoseA.LocalTransforms.Num(), PoseB.LocalTransforms.Num());
		OutPose.LocalTransforms.SetNum(BoneNum);
		for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
		{
			const EBoneTransform& TransformA = PoseA.LocalTransforms[BoneIndex];
			const EBoneTransform& TransformB = PoseB.LocalTransforms[BoneIndex];
			EBoneTransform& OutTransform = OutPose.LocalTransforms[BoneIndex];
			OutTransform.Position = Vector3::Lerp(TransformA.Position, TransformB.Position, Weight);
			OutTransform.Rotation = Quaternion::SLerp(TransformA.Rotation, TransformB.Rotation, Weight);
			OutTransform.Scaling = Vector3::Lerp(TransformA.Scaling, TransformB.Scaling, Weight);
		}
		EAnimCurveMath::Blend(PoseA.Curves, PoseB.Curves, Weight, OutPose.Curves);
		EAnimRootMotion::BlendPoseRootMotion(PoseA.RootMotion, PoseB.RootMotion, Weight, OutPose.RootMotion);
		OutPose.bValid = TRUE;
	}

	void FAnimNode_InertializedPose::SetInputPoseIndex(INT32 InPoseIndex)
	{
		InputPoseIndex = InPoseIndex;
	}

	void FAnimNode_InertializedPose::SetInertialization(const FAnimInertializationBlend* InBlend)
	{
		Inertialization = InBlend;
	}

	void FAnimNode_InertializedPose::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		if ((!InContext.Poses) || (InputPoseIndex < 0) || (InputPoseIndex >= InContext.Poses->Num()))
		{
			OutPose.Reset(0);
			return;
		}
		const FAnimPose& InputPose = (*InContext.Poses)[InputPoseIndex];
		if ((Inertialization) && (Inertialization->IsActive()))
		{
			Inertialization->Apply(InputPose, OutPose);
			OutPose.RootMotion = InputPose.RootMotion;
			return;
		}
		OutPose.CopyFrom(InputPose);
	}

	void FAnimNode_ExternalPose::SetExternalPose(const FAnimPose* InPose) const
	{
		ExternalPose = InPose;
	}

	void FAnimNode_ExternalPose::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		(void)InContext;
		if (!ExternalPose)
		{
			OutPose.Reset(0);
			return;
		}
		OutPose.CopyFrom(*ExternalPose);
	}

	void FAnimNode_Output::SetInputPoseIndex(INT32 InPoseIndex)
	{
		InputPoseIndex = InPoseIndex;
	}

	void FAnimNode_Output::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		if ((!InContext.Poses) || (InputPoseIndex < 0) || (InputPoseIndex >= InContext.Poses->Num()))
		{
			OutPose.Reset(0);
			return;
		}
		OutPose.CopyFrom((*InContext.Poses)[InputPoseIndex]);
	}

}
