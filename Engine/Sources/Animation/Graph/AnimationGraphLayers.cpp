#include <Animation/Graph/AnimationGraphLayers.h>
#include <Animation/Core/AnimationRootMotion.h>

#include <Animation/Core/AnimationBoneContainer.h>
#include <Animation/Core/AnimationPose.h>
#include <Animation/Core/SkeletonBinding.h>

#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{

	void FAnimNode_LayeredBlendPerBone::SetInputPoseIndices(INT32 InBasePoseIndex, INT32 InLayerPoseIndex)
	{
		BasePoseIndex = InBasePoseIndex;
		LayerPoseIndex = InLayerPoseIndex;
	}

	void FAnimNode_LayeredBlendPerBone::SetBoneWeights(const TArray<FLOAT>& InBoneWeights)
	{
		BoneWeights = InBoneWeights;
	}

	void FAnimNode_LayeredBlendPerBone::SetLayerWeight(FLOAT InWeight)
	{
		LayerWeight = EMath::Clamp(InWeight, 0.0f, 1.0f);
	}

	FLOAT FAnimNode_LayeredBlendPerBone::GetLayerWeight() const
	{
		return LayerWeight;
	}

	BOOL32 FAnimNode_LayeredBlendPerBone::HasBoneWeights() const
	{
		return ((BoneWeights.Num() > 0) ? TRUE : FALSE);
	}

	void FAnimNode_LayeredBlendPerBone::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		const TArray<FAnimPose>* Poses = InContext.Poses;
		if ((!Poses) || (BasePoseIndex < 0) || (BasePoseIndex >= Poses->Num()))
		{
			OutPose.Reset(0);
			return;
		}
		const FAnimPose& BasePose = (*Poses)[BasePoseIndex];
		OutPose.CopyFrom(BasePose);

		if ((LayerWeight <= 1.0e-5f) || (BoneWeights.Num() <= 0)
			|| (LayerPoseIndex < 0) || (LayerPoseIndex >= Poses->Num()))
		{
			return;
		}
		const FAnimPose& LayerPose = (*Poses)[LayerPoseIndex];
		if ((!LayerPose.bValid) || (LayerPose.LocalTransforms.Num() <= 0))
		{
			return;
		}

		const INT32 BoneNum = EMath::Min(OutPose.LocalTransforms.Num()
			, EMath::Min(LayerPose.LocalTransforms.Num(), BoneWeights.Num()));
		for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
		{
			const FLOAT Alpha = EMath::Clamp(BoneWeights[BoneIndex] * LayerWeight, 0.0f, 1.0f);
			if (Alpha <= 0.0f)
			{
				continue;
			}
			EBoneTransform& BaseTransform = OutPose.LocalTransforms[BoneIndex];
			const EBoneTransform& LayerTransform = LayerPose.LocalTransforms[BoneIndex];
			BaseTransform.Position = Vector3::Lerp(BaseTransform.Position, LayerTransform.Position, Alpha);
			BaseTransform.Rotation = Quaternion::SLerp(BaseTransform.Rotation, LayerTransform.Rotation, Alpha);
			BaseTransform.Scaling = Vector3::Lerp(BaseTransform.Scaling, LayerTransform.Scaling, Alpha);
		}
	}

	void FAnimNode_AdditiveSequencePlayer::Initialize(EAnimationClipPlayer& InSourcePlayer
		, EAnimationClipPlayer& InReferencePlayer, const ESkeletonBinding& InBinding)
	{
		SourcePlayer = &InSourcePlayer;
		ReferencePlayer = &InReferencePlayer;
		Binding = &InBinding;
	}

	void FAnimNode_AdditiveSequencePlayer::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		if ((!InContext.Skeleton) || (!SourcePlayer) || (!Binding) || (!Binding->IsValid())
			|| (!SourcePlayer->GetClip()) || (!ReferencePlayer))
		{
			OutPose.Reset(0);
			return;
		}

		const ESkeleton::EBonePart& Bones = InContext.Skeleton->GetBonePart();
		const BOOL32 bCompact = ((InContext.BoneContainer) && (InContext.BoneContainer->IsValid())) ? TRUE : FALSE;
		const INT32 BoneNum = (bCompact ? InContext.BoneContainer->GetBoneNum() : Bones.Num());
		if (BoneNum <= 0)
		{
			OutPose.Reset(0);
			return;
		}

		FAnimPose SourcePose;
		FAnimPose ReferencePose;
		if (bCompact)
		{
			SourcePose.ResetToDefault(*InContext.Skeleton, *InContext.BoneContainer);
			SourcePlayer->Evaluate(*Binding, *InContext.BoneContainer, SourcePose, InContext.bRootMotionEnabled);
		}
		else
		{
			SourcePose.ResetToDefault(*InContext.Skeleton);
			SourcePlayer->Evaluate(*Binding, SourcePose, InContext.bRootMotionEnabled);
		}

		const ESkeletonAnimationClip* ReferenceClip = ReferencePlayer->GetClip();
		if (ReferenceClip)
		{
			if (bCompact)
			{
				ReferencePose.ResetToDefault(*InContext.Skeleton, *InContext.BoneContainer);
				ReferencePlayer->Evaluate(*Binding, *InContext.BoneContainer, ReferencePose, InContext.bRootMotionEnabled);
			}
			else
			{
				ReferencePose.ResetToDefault(*InContext.Skeleton);
				ReferencePlayer->Evaluate(*Binding, ReferencePose, InContext.bRootMotionEnabled);
			}
		}

		OutPose.Reset(BoneNum);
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
				const INT32 SkeletonIndex = InContext.BoneContainer->GetSkeletonBoneIndex(BoneIndex);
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

			EBoneTransform& Delta = OutPose.LocalTransforms[BoneIndex];
			Delta.Position = SourceTransform.Position - ReferenceTransform.Position;
			// Row-vector convention: Base * Delta yields Source when Base == Reference
			// iff Delta = Inverse(Reference) * Source.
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
		if ((Binding) && (Binding->IsValid()) && (InContext.Skeleton))
		{
			(void)EAnimRootMotion::AppendClipRootMotionBoneIndex(*Binding, SourcePlayer->GetClipIndex()
				, InContext.Skeleton, InContext.BoneContainer, ExcludedMotionBones);
			if (ReferenceClip)
			{
				(void)EAnimRootMotion::AppendClipRootMotionBoneIndex(*Binding, ReferencePlayer->GetClipIndex()
					, InContext.Skeleton, InContext.BoneContainer, ExcludedMotionBones);
			}
		}
		for (INT32 ExcludedIndex = 0; ExcludedIndex < ExcludedMotionBones.Num(); ExcludedIndex++)
		{
			const INT32 ExcludedPose = ExcludedMotionBones[ExcludedIndex];
			if ((ExcludedPose >= 0) && (ExcludedPose < OutPose.LocalTransforms.Num()))
			{
				OutPose.LocalTransforms[ExcludedPose] = EBoneTransform::Identity();
			}
		}
		OutPose.Curves.SetNum(0);
		OutPose.RootMotion = FAnimRootMotionDelta();
		OutPose.bValid = TRUE;
	}

	void FAnimNode_ApplyAdditive::SetInputPoseIndices(INT32 InBasePoseIndex, INT32 InAdditivePoseIndex)
	{
		BasePoseIndex = InBasePoseIndex;
		AdditivePoseIndex = InAdditivePoseIndex;
	}

	void FAnimNode_ApplyAdditive::SetBoneWeights(const TArray<FLOAT>& InBoneWeights)
	{
		BoneWeights = InBoneWeights;
	}

	void FAnimNode_ApplyAdditive::SetWeight(FLOAT InWeight)
	{
		Weight = EMath::Clamp(InWeight, 0.0f, 1.0f);
	}

	FLOAT FAnimNode_ApplyAdditive::GetWeight() const
	{
		return Weight;
	}

	BOOL32 FAnimNode_ApplyAdditive::HasBoneWeights() const
	{
		return ((BoneWeights.Num() > 0) ? TRUE : FALSE);
	}

	void FAnimNode_ApplyAdditive::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		const TArray<FAnimPose>* Poses = InContext.Poses;
		if ((!Poses) || (BasePoseIndex < 0) || (BasePoseIndex >= Poses->Num()))
		{
			OutPose.Reset(0);
			return;
		}
		OutPose.CopyFrom((*Poses)[BasePoseIndex]);

		if ((Weight <= 1.0e-5f) || (BoneWeights.Num() <= 0)
			|| (AdditivePoseIndex < 0) || (AdditivePoseIndex >= Poses->Num()))
		{
			return;
		}
		const FAnimPose& AdditivePose = (*Poses)[AdditivePoseIndex];
		if ((!AdditivePose.bValid) || (AdditivePose.LocalTransforms.Num() <= 0))
		{
			return;
		}

		const INT32 BoneNum = EMath::Min(OutPose.LocalTransforms.Num()
			, EMath::Min(AdditivePose.LocalTransforms.Num(), BoneWeights.Num()));
		for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
		{
			const FLOAT Alpha = EMath::Clamp(BoneWeights[BoneIndex] * Weight, 0.0f, 1.0f);
			if (Alpha <= 0.0f)
			{
				continue;
			}
			EBoneTransform& BaseTransform = OutPose.LocalTransforms[BoneIndex];
			const EBoneTransform& Delta = AdditivePose.LocalTransforms[BoneIndex];
			BaseTransform.Position = BaseTransform.Position + (Delta.Position * Alpha);
			BaseTransform.Rotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
				BaseTransform.Rotation, Quaternion::SLerp(Quaternion::Identity(), Delta.Rotation, Alpha)));
			const Vector3 ScalingDelta = Vector3::Lerp(Vector3::One(), Delta.Scaling, Alpha);
			BaseTransform.Scaling = Vector3(
				BaseTransform.Scaling.x * ScalingDelta.x,
				BaseTransform.Scaling.y * ScalingDelta.y,
				BaseTransform.Scaling.z * ScalingDelta.z);
		}
	}

}
