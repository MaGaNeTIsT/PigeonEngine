#include <Animation/Graph/AnimationGraphNodeTypes.h>
#include <Animation/Core/AnimationRootMotion.h>

#include <Animation/Graph/AnimGraph.h>
#include <Animation/Core/AnimationPoseMath.h>

namespace PigeonEngine
{
	constexpr FLOAT GGraphBlendListInertiaWeightDelta = 0.5f;
	constexpr FLOAT GGraphBlendListActiveWeight = 1.0e-5f;

	static BOOL32 GetBlendListInputPose(const TArray<FAnimPose>* InPoses, const TArray<INT32>& InInputPoseIndices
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

	static void AddBlendListPoseWeight(TArray<FLOAT>& InOutWeights, INT32 InPoseIndex, FLOAT InWeight)
	{
		if ((InPoseIndex < 0) || (InWeight <= 0.0f))
		{
			return;
		}
		if (InPoseIndex >= InOutWeights.Num())
		{
			const INT32 OldNum = InOutWeights.Num();
			InOutWeights.SetNum(InPoseIndex + 1);
			for (INT32 Index = OldNum; Index < InOutWeights.Num(); Index++)
			{
				InOutWeights[Index] = 0.0f;
			}
		}
		InOutWeights[InPoseIndex] = EMath::Max(InOutWeights[InPoseIndex], InWeight);
	}

	BOOL32 FAnimNode_GraphBlendList::Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
		, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
		, const ESkeletonAnimation* InNodeAnimation, const FBoneContainer* InBoneContainer)
	{
		if (InNode.Type != EAnimGraphNodeType::BlendList)
		{
			return FALSE;
		}
		InputWeightParameterIndices.Empty();
		ResetBlendListTransition();
		if (!ConfigureCommon(InNode, InSkeleton, InBinding, InParameters, InNodeAnimation, InBoneContainer))
		{
			return FALSE;
		}
		InputWeightParameterIndices.SetNum(Node->InputWeightParameters.Num());
		for (INT32 WeightIndex = 0; WeightIndex < Node->InputWeightParameters.Num(); WeightIndex++)
		{
			if (!ResolveFloatParameter(Node->InputWeightParameters[WeightIndex]
				, InputWeightParameterIndices[WeightIndex]))
			{
				return FALSE;
			}
		}
		return TRUE;
	}

	void FAnimNode_GraphBlendList::SetBoneContainer(const FBoneContainer* InBoneContainer)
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
		ResetBlendListTransition();
	}

	void FAnimNode_GraphBlendList::ResetBlendListTransition()
	{
		BlendListMultiInertia.Reset();
		PendingBlendListSources.Empty();
		LastBlendListInputTransforms.SetNum(0);
		LastBlendListUpdateDelta = 0.0f;
		LastBlendListWeights.Empty();
		bBlendListAlignmentPending = FALSE;
		PendingOldDominantInputIndex = -1;
		PendingNewDominantInputIndex = -1;
		PendingBlendListAlignmentUpdateSerial = 0xFFFFFFFFFFFFFFFFull;
		BlendListAlignmentComputedUpdateSerial = 0xFFFFFFFFFFFFFFFFull;
		BlendListAlignmentDelta = FAnimRootMotionDelta();
		PendingOutgoingRebaseTransform = Matrix4x4::Identity();
		bHasPendingOutgoingRebase = FALSE;
		PendingOutgoingPose.bValid = FALSE;
		PendingOutgoingPose.LocalTransforms.SetNum(0);
		InputRebaseTransformsScratch.Empty();
		InputRebaseValidScratch.Empty();
	}

	BOOL32 FAnimNode_GraphBlendList::IsLegacyBlendList() const
	{
		return ((Node) && (InputPoseIndices.Num() == 2) && (Node->InputWeights.Num() <= 0)
			&& (Node->InputWeightParameters.Num() <= 0)) ? TRUE : FALSE;
	}

	BOOL32 FAnimNode_GraphBlendList::ResolveBlendListWeights(TArray<FLOAT>& OutWeights) const
	{
		OutWeights.Empty();
		if ((!Node) || (InputPoseIndices.Num() <= 0))
		{
			return FALSE;
		}
		const FLOAT DefaultWeight = 1.0f / static_cast<FLOAT>(InputPoseIndices.Num());
		FLOAT TotalWeight = 0.0f;
		OutWeights.SetNum(InputPoseIndices.Num());
		for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
		{
			FLOAT Weight = DefaultWeight;
			if (InputIndex < Node->InputWeights.Num())
			{
				Weight = Node->InputWeights[InputIndex];
			}
			if ((InputIndex < InputWeightParameterIndices.Num())
				&& (InputWeightParameterIndices[InputIndex] >= 0))
			{
				Weight = GetParameterFloat(InputWeightParameterIndices[InputIndex], Weight);
			}
			if ((!EMath::IsFinite(Weight)) || (Weight < 0.0f))
			{
				Weight = 0.0f;
			}
			OutWeights[InputIndex] = Weight;
			TotalWeight += Weight;
		}
		if (TotalWeight <= GGraphBlendListActiveWeight)
		{
			OutWeights.Empty();
			return FALSE;
		}
		const FLOAT InverseTotal = 1.0f / TotalWeight;
		for (INT32 InputIndex = 0; InputIndex < OutWeights.Num(); InputIndex++)
		{
			OutWeights[InputIndex] *= InverseTotal;
		}
		return TRUE;
	}

	void FAnimNode_GraphBlendList::Update(const FAnimUpdateContext& InContext)
	{
		if (!Node)
		{
			return;
		}
		BlendListUpdateSerial += 1u;
		bHasPendingOutgoingRebase = FALSE;
		BlendListAlignmentDelta = FAnimRootMotionDelta();
		BlendListMultiInertia.Advance(InContext.DeltaSeconds);
		TArray<FLOAT> Weights;
		if (IsLegacyBlendList() != FALSE)
		{
			const FLOAT ScalarWeight = EMath::Clamp(GetWeight(), 0.0f, 1.0f);
			Weights.Add(1.0f - ScalarWeight);
			Weights.Add(ScalarWeight);
		}
		else if (!ResolveBlendListWeights(Weights))
		{
			LastBlendListWeights.Empty();
			return;
		}
		if ((Node->bBlendListPhaseSync != FALSE) && (InputNodes.Num() == InputPoseIndices.Num()))
		{
			INT32 LeaderIndex = -1;
			FLOAT LeaderWeight = 0.0f;
			for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
			{
				if ((InputIndex < Weights.Num()) && (Weights[InputIndex] > LeaderWeight)
					&& (Weights[InputIndex] > GGraphBlendListActiveWeight)
					&& (InputIndex < InputNodes.Num()) && (InputNodes[InputIndex])
					&& (InputNodes[InputIndex]->SupportsPhaseSync() != FALSE))
				{
					LeaderIndex = InputIndex;
					LeaderWeight = Weights[InputIndex];
				}
			}
			if (LeaderIndex >= 0)
			{
				const FLOAT LeaderPhase = InputNodes[LeaderIndex]->GetNormalizedPhase();
				for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
				{
					if ((InputIndex == LeaderIndex) || (InputIndex >= Weights.Num())
						|| (Weights[InputIndex] <= GGraphBlendListActiveWeight)
						|| (InputIndex >= InputNodes.Num()) || (!InputNodes[InputIndex])
						|| (InputNodes[InputIndex]->SupportsPhaseSync() == FALSE))
					{
						continue;
					}
					InputNodes[InputIndex]->SetNormalizedPhase(LeaderPhase);
				}
			}
		}

		if (InContext.bRootMotionEnabled != FALSE)
		{
			INT32 OldDominantInputIndex = -1;
			FLOAT OldDominantWeight = GGraphBlendListActiveWeight;
			for (INT32 InputIndex = 0; InputIndex < LastBlendListWeights.Num(); InputIndex++)
			{
				if (LastBlendListWeights[InputIndex] > OldDominantWeight)
				{
					OldDominantWeight = LastBlendListWeights[InputIndex];
					OldDominantInputIndex = InputIndex;
				}
			}
			INT32 NewDominantInputIndex = -1;
			FLOAT NewDominantWeight = GGraphBlendListActiveWeight;
			for (INT32 InputIndex = 0; InputIndex < Weights.Num(); InputIndex++)
			{
				if (Weights[InputIndex] > NewDominantWeight)
				{
					NewDominantWeight = Weights[InputIndex];
					NewDominantInputIndex = InputIndex;
				}
			}
			if ((OldDominantInputIndex >= 0) && (NewDominantInputIndex >= 0)
				&& (OldDominantInputIndex != NewDominantInputIndex))
			{
				bBlendListAlignmentPending = TRUE;
				PendingOldDominantInputIndex = OldDominantInputIndex;
				PendingNewDominantInputIndex = NewDominantInputIndex;
				PendingBlendListAlignmentUpdateSerial = BlendListUpdateSerial;
				PendingOutgoingPose.bValid = FALSE;
				if (InContext.PreviousPoses)
				{
					const FAnimPose* OldPose = nullptr;
					if (GetBlendListInputPose(InContext.PreviousPoses, InputPoseIndices
						, OldDominantInputIndex, OldPose) && OldPose && (OldPose->bValid != FALSE))
					{
						PendingOutgoingPose.CopyFrom(*OldPose);
					}
				}
			}
		}

		const BOOL32 bCanStartInertia = ((Node->bBlendListInertialization != FALSE)
			&& (InContext.PreviousPoses) && (Node->BlendTime > 0.0f)
			&& (LastBlendListWeights.Num() == Weights.Num())) ? TRUE : FALSE;
		if (bCanStartInertia != FALSE)
		{
			FLOAT WeightDelta = 0.0f;
			for (INT32 WeightIndex = 0; WeightIndex < Weights.Num(); WeightIndex++)
			{
				WeightDelta += EMath::Abs(Weights[WeightIndex] - LastBlendListWeights[WeightIndex]);
			}
			WeightDelta *= 0.5f;
			if (WeightDelta > GGraphBlendListInertiaWeightDelta)
			{
				const TArray<FAnimPose>& PreviousPoses = *InContext.PreviousPoses;
				PendingBlendListSources.Empty();
				for (INT32 InputIndex = 0; InputIndex < Weights.Num(); InputIndex++)
				{
					const FLOAT SourceWeight = LastBlendListWeights[InputIndex];
					if (SourceWeight <= GGraphBlendListActiveWeight)
					{
						continue;
					}
					const FAnimPose* InputPose = nullptr;
					if ((!GetBlendListInputPose(&PreviousPoses, InputPoseIndices, InputIndex, InputPose))
						|| (!InputPose) || (InputPose->bValid == FALSE)
						|| (InputPose->LocalTransforms.Num() <= 0))
					{
						continue;
					}
					FAnimInertializationSource Source;
					Source.InputIndex = InputIndex;
					Source.Weight = SourceWeight;
					Source.Pose = InputPose->LocalTransforms;
					if ((InputIndex < LastBlendListInputTransforms.Num())
						&& (LastBlendListInputTransforms[InputIndex].Num() == Source.Pose.Num())
						&& (LastBlendListUpdateDelta > 1.0e-5f))
					{
						EAnimPoseMath::ComputePoseVelocity(LastBlendListInputTransforms[InputIndex]
							, Source.Pose, LastBlendListUpdateDelta, Source.Velocity
							, Source.AngularVelocity);
					}
					PendingBlendListSources.Add(Source);
				}
				BlendListExcludedBonesScratch.SetNum(0);
				// When root motion is enabled the skeleton root bone may carry the reference
				// transfer rebase; excluding it would overwrite that correction with the target.
				if ((Skeleton) && (InContext.bRootMotionEnabled == FALSE))
				{
					const ESkeleton::EBonePart& Bones = Skeleton->GetBonePart();
					for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
					{
						if (Bones[BoneIndex].Parent >= 0)
						{
							continue;
						}
						const INT32 CompactIndex = ((BoneContainer) && (BoneContainer->IsValid()))
							? BoneContainer->GetCompactBoneIndex(BoneIndex) : BoneIndex;
						if (CompactIndex >= 0)
						{
							BlendListExcludedBonesScratch.Add(CompactIndex);
						}
					}
					for (INT32 InputIndex = 0; InputIndex < InputNodes.Num(); InputIndex++)
					{
						if (InputNodes[InputIndex])
						{
							InputNodes[InputIndex]->AppendRootMotionExcludedBones(Skeleton, BoneContainer
								, BlendListExcludedBonesScratch);
						}
					}
				}
				BlendListMultiInertia.Begin(PendingBlendListSources, Node->BlendTime
					, ((BlendListExcludedBonesScratch.Num() > 0) ? &BlendListExcludedBonesScratch : nullptr));
				PendingBlendListSources.Empty();
			}
		}
		LastBlendListWeights = Weights;
		if (Node->bBlendListInertialization != FALSE)
		{
			LastBlendListInputTransforms.SetNum(InputPoseIndices.Num());
			if (InContext.PreviousPoses)
			{
				const TArray<FAnimPose>& PreviousPoses = *InContext.PreviousPoses;
				for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
				{
					TArray<EBoneTransform>& StoredTransforms = LastBlendListInputTransforms[InputIndex];
					StoredTransforms.SetNum(0);
					const FAnimPose* InputPose = nullptr;
					if (GetBlendListInputPose(&PreviousPoses, InputPoseIndices, InputIndex, InputPose)
						&& InputPose && (InputPose->bValid != FALSE))
					{
						StoredTransforms.SetNum(InputPose->LocalTransforms.Num());
						for (INT32 BoneIndex = 0; BoneIndex < InputPose->LocalTransforms.Num(); BoneIndex++)
						{
							StoredTransforms[BoneIndex] = InputPose->LocalTransforms[BoneIndex];
						}
					}
				}
			}
			LastBlendListUpdateDelta = InContext.DeltaSeconds;
		}
	}

	BOOL32 FAnimNode_GraphBlendList::BlendBlendListInputs(const TArray<FAnimPose>& InPoses
		, const TArray<FLOAT>& InWeights, FAnimPose& OutPose, BOOL32 bPreserveSingleRootMotion) const
	{
		if (InWeights.Num() != InputPoseIndices.Num())
		{
			return FALSE;
		}
		const FAnimPose* FirstPose = nullptr;
		const FAnimPose* DominantPose = nullptr;
		FLOAT DominantWeight = 0.0f;
		for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
		{
			const FAnimPose* Pose = nullptr;
			if (!GetBlendListInputPose(&InPoses, InputPoseIndices, InputIndex, Pose))
			{
				continue;
			}
			if ((!Pose->bValid) || (Pose->LocalTransforms.Num() <= 0))
			{
				continue;
			}
			if (!FirstPose)
			{
				FirstPose = Pose;
			}
			if ((InputIndex < InWeights.Num()) && (InWeights[InputIndex] > DominantWeight))
			{
				DominantWeight = InWeights[InputIndex];
				DominantPose = Pose;
			}
		}
		if (!FirstPose)
		{
			OutPose.Reset(0);
			return FALSE;
		}
		if ((bPreserveSingleRootMotion != FALSE) && (DominantPose)
			&& (DominantWeight >= (1.0f - 1.0e-4f)))
		{
			OutPose.CopyFrom(*DominantPose);
			return TRUE;
		}
		OutPose.CopyFrom(*FirstPose);
		OutPose.Curves.Empty();
		FAnimRootMotionDelta BlendedRootMotion;
		FLOAT RootMotionWeight = 0.0f;
		EAnimRootMotion::ResetWeightedBlend(BlendedRootMotion, RootMotionWeight);
		FLOAT AccumulatedWeight = 0.0f;
		for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
		{
			if ((InputIndex >= InWeights.Num()) || (InWeights[InputIndex] <= 1.0e-5f))
			{
				continue;
			}
			const FAnimPose* Pose = nullptr;
			if (!GetBlendListInputPose(&InPoses, InputPoseIndices, InputIndex, Pose))
			{
				continue;
			}
			if ((!Pose->bValid) || (Pose->LocalTransforms.Num() <= 0))
			{
				continue;
			}
			if (AccumulatedWeight <= 0.0f)
			{
				OutPose.LocalTransforms.SetNum(Pose->LocalTransforms.Num());
				for (INT32 BoneIndex = 0; BoneIndex < Pose->LocalTransforms.Num(); BoneIndex++)
				{
					OutPose.LocalTransforms[BoneIndex] = Pose->LocalTransforms[BoneIndex];
				}
				AccumulatedWeight = InWeights[InputIndex];
				EAnimRootMotion::AddWeightedDelta(BlendedRootMotion, RootMotionWeight
					, Pose->RootMotion, InWeights[InputIndex]);
				continue;
			}
			const FLOAT NewTotalWeight = AccumulatedWeight + InWeights[InputIndex];
			const FLOAT Alpha = (NewTotalWeight > 0.0f)
				? (InWeights[InputIndex] / NewTotalWeight) : 0.0f;
			const INT32 BoneNum = EMath::Min(OutPose.LocalTransforms.Num(), Pose->LocalTransforms.Num());
			for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
			{
				const EBoneTransform& InputTransform = Pose->LocalTransforms[BoneIndex];
				EBoneTransform& OutTransform = OutPose.LocalTransforms[BoneIndex];
				OutTransform.Position = Vector3::Lerp(OutTransform.Position, InputTransform.Position, Alpha);
				OutTransform.Rotation = Quaternion::SLerp(OutTransform.Rotation, InputTransform.Rotation, Alpha);
				OutTransform.Scaling = Vector3::Lerp(OutTransform.Scaling, InputTransform.Scaling, Alpha);
			}
			EAnimRootMotion::AddWeightedDelta(BlendedRootMotion, RootMotionWeight
				, Pose->RootMotion, InWeights[InputIndex]);
			AccumulatedWeight = NewTotalWeight;
		}
		if (AccumulatedWeight > 1.0e-5f)
		{
			for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
			{
				if ((InputIndex >= InWeights.Num()) || (InWeights[InputIndex] <= 1.0e-5f))
				{
					continue;
				}
				const FAnimPose* Pose = nullptr;
				if ((!GetBlendListInputPose(&InPoses, InputPoseIndices, InputIndex, Pose))
					|| (!Pose) || (Pose->bValid == FALSE) || (Pose->LocalTransforms.Num() <= 0))
				{
					continue;
				}
				EAnimCurveMath::Accumulate(OutPose.Curves, Pose->Curves
					, InWeights[InputIndex] / AccumulatedWeight);
			}
		}
		OutPose.RootMotion = BlendedRootMotion;
		OutPose.bValid = TRUE;
		return TRUE;
	}

	void FAnimNode_GraphBlendList::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		if ((!Node) || (!InContext.Poses))
		{
			OutPose.Reset(0);
			return;
		}
		const TArray<FAnimPose>& Poses = *InContext.Poses;
		TArray<FLOAT> Weights;
		if (IsLegacyBlendList() != FALSE)
		{
			const FLOAT ScalarWeight = EMath::Clamp(GetWeight(), 0.0f, 1.0f);
			Weights.Add(1.0f - ScalarWeight);
			Weights.Add(ScalarWeight);
		}
		else if (!ResolveBlendListWeights(Weights))
		{
			OutPose.Reset(0);
			return;
		}
		auto ApplyAlignmentDelta = [&InContext, this](FAnimPose& InOutPose) -> void
		{
			if ((InContext.bRootMotionEnabled != FALSE)
				&& (BlendListAlignmentComputedUpdateSerial == BlendListUpdateSerial))
			{
				InOutPose.RootMotion = EAnimRootMotion::ComposeDeltas(
					BlendListAlignmentDelta, InOutPose.RootMotion);
			}
		};

		const TArray<FAnimPose>* PosesForBlend = &Poses;
		TArray<FAnimPose> RebasedPoses;
		InputRebaseTransformsScratch.SetNum(InputPoseIndices.Num());
		InputRebaseValidScratch.SetNum(InputPoseIndices.Num());
		for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
		{
			InputRebaseTransformsScratch[InputIndex] = Matrix4x4::Identity();
			InputRebaseValidScratch[InputIndex] = FALSE;
		}
		if ((InContext.bRootMotionEnabled != FALSE) && (Skeleton)
			&& (InputNodes.Num() == InputPoseIndices.Num()))
		{
			INT32 ReferenceInputIndex = -1;
			const FAnimPose* ReferencePose = nullptr;
			FLOAT BestWeight = GGraphBlendListActiveWeight;
			for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
			{
				if ((InputIndex >= Weights.Num()) || (Weights[InputIndex] <= BestWeight))
				{
					continue;
				}
				const FAnimPose* InputPose = nullptr;
				if (!GetBlendListInputPose(&Poses, InputPoseIndices, InputIndex, InputPose)
					|| (!InputPose) || (InputPose->bValid == FALSE))
				{
					continue;
				}
				BestWeight = Weights[InputIndex];
				ReferenceInputIndex = InputIndex;
				ReferencePose = InputPose;
			}
			if ((ReferenceInputIndex >= 0) && (ReferencePose))
			{
				const ESkeletonAnimationClip* ReferenceClip =
					((InputNodes[ReferenceInputIndex])
						? InputNodes[ReferenceInputIndex]->GetRootMotionClip() : nullptr);
				if ((bBlendListAlignmentPending != FALSE)
					&& (PendingBlendListAlignmentUpdateSerial == BlendListUpdateSerial)
					&& (BlendListAlignmentComputedUpdateSerial != BlendListUpdateSerial))
				{
					BlendListAlignmentComputedUpdateSerial = BlendListUpdateSerial;
					BlendListAlignmentDelta = FAnimRootMotionDelta();
					PendingOutgoingRebaseTransform = Matrix4x4::Identity();
					bHasPendingOutgoingRebase = FALSE;
					const ESkeletonAnimationClip* OldClip =
						((PendingOldDominantInputIndex >= 0)
							&& (PendingOldDominantInputIndex < InputNodes.Num())
							&& (InputNodes[PendingOldDominantInputIndex]))
						? InputNodes[PendingOldDominantInputIndex]->GetRootMotionClip() : nullptr;
					const INT32 NewInputIndex = ((PendingNewDominantInputIndex >= 0)
						&& (PendingNewDominantInputIndex < InputNodes.Num()))
						? PendingNewDominantInputIndex : ReferenceInputIndex;
					const ESkeletonAnimationClip* NewClip =
						((NewInputIndex >= 0) && (NewInputIndex < InputNodes.Num())
							&& (InputNodes[NewInputIndex]))
						? InputNodes[NewInputIndex]->GetRootMotionClip() : nullptr;
					const FAnimPose* NewPose = nullptr;
					if ((NewInputIndex >= 0)
						&& GetBlendListInputPose(&Poses, InputPoseIndices, NewInputIndex, NewPose)
						&& NewPose && (NewPose->bValid == FALSE))
					{
						NewPose = nullptr;
					}
					const FBoneContainer* Container = InContext.BoneContainer;
					if ((PendingOutgoingPose.bValid != FALSE) && (NewPose)
						&& (OldClip) && (NewClip))
					{
						FAnimRootMotionDelta Delta;
						Matrix4x4 RebaseTransform = Matrix4x4::Identity();
						if (EAnimRootMotion::ComputeClipSwitchRootAlignmentForClips(*Skeleton
							, Container, OldClip, NewClip, PendingOutgoingPose, *NewPose, Delta
							, RebaseTransform, TRUE))
						{
							BlendListAlignmentDelta = Delta;
							PendingOutgoingRebaseTransform = RebaseTransform;
							bHasPendingOutgoingRebase = TRUE;
						}
					}
					bBlendListAlignmentPending = FALSE;
				}
				if (ReferenceClip)
				{
					const FBoneContainer* Container = InContext.BoneContainer;
					for (INT32 InputIndex = 0; InputIndex < InputNodes.Num(); InputIndex++)
					{
						if ((InputIndex == ReferenceInputIndex) || (!InputNodes[InputIndex]))
						{
							continue;
						}
						const FAnimPose* InputPose = nullptr;
						if (!GetBlendListInputPose(&Poses, InputPoseIndices, InputIndex, InputPose)
							|| (!InputPose) || (InputPose->bValid == FALSE))
						{
							continue;
						}
						const ESkeletonAnimationClip* InputClip =
							InputNodes[InputIndex]->GetRootMotionClip();
						if (!InputClip)
						{
							continue;
						}
						FAnimRootMotionDelta SampleDelta;
						Matrix4x4 RebaseTransform = Matrix4x4::Identity();
						if (EAnimRootMotion::ComputeClipSwitchRootAlignmentForClips(*Skeleton
							, Container, InputClip, ReferenceClip, *InputPose, *ReferencePose
							, SampleDelta, RebaseTransform, FALSE))
						{
							InputRebaseTransformsScratch[InputIndex] = RebaseTransform;
							InputRebaseValidScratch[InputIndex] = TRUE;
						}
					}
				}
			}
		}
		BOOL32 bAnyRebase = FALSE;
		for (INT32 InputIndex = 0; InputIndex < InputRebaseValidScratch.Num(); InputIndex++)
		{
			if (InputRebaseValidScratch[InputIndex] != FALSE)
			{
				if (bAnyRebase == FALSE)
				{
					RebasedPoses = Poses;
					PosesForBlend = &RebasedPoses;
					bAnyRebase = TRUE;
				}
				const INT32 InputPoseSlot = InputPoseIndices[InputIndex];
				if ((InputPoseSlot >= 0) && (InputPoseSlot < RebasedPoses.Num()) && (Skeleton))
				{
					EAnimRootMotion::ApplyPoseComponentTransform(*Skeleton, InContext.BoneContainer
						, RebasedPoses[InputPoseSlot], InputRebaseTransformsScratch[InputIndex]);
				}
			}
		}

		if (BlendListMultiInertia.IsActive())
		{
			FAnimPose TargetPose;
			if ((Weights.Num() > 0) && (BlendBlendListInputs(*PosesForBlend, Weights, TargetPose, TRUE) != FALSE))
			{
				TArray<const FAnimPose*> CurrentPoses;
				TArray<FLOAT> CurrentWeights;
				CurrentPoses.SetNum(InputPoseIndices.Num());
				CurrentWeights.SetNum(InputPoseIndices.Num());
				for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
				{
					const FAnimPose* Pose = nullptr;
					GetBlendListInputPose(PosesForBlend, InputPoseIndices, InputIndex, Pose);
					CurrentPoses[InputIndex] = Pose;
					CurrentWeights[InputIndex] = ((InputIndex < Weights.Num()) ? Weights[InputIndex] : 0.0f);
				}
				const FAnimMultiPoseInertializationBlend* InertiaToApply = &BlendListMultiInertia;
				FAnimMultiPoseInertializationBlend RebasedInertia;
				BOOL32 bRebaseSources = FALSE;
				if (Skeleton && (InContext.bRootMotionEnabled != FALSE))
				{
					for (INT32 SourceIndex = 0; SourceIndex < BlendListMultiInertia.Sources.Num(); SourceIndex++)
					{
						const FAnimInertializationSource& Source = BlendListMultiInertia.Sources[SourceIndex];
						if (((Source.InputIndex >= 0) && (Source.InputIndex < InputRebaseValidScratch.Num())
								&& (InputRebaseValidScratch[Source.InputIndex] != FALSE))
							|| ((bHasPendingOutgoingRebase != FALSE)
								&& (Source.InputIndex == PendingOldDominantInputIndex)))
						{
							bRebaseSources = TRUE;
							break;
						}
					}
				}
				if (bRebaseSources != FALSE)
				{
					RebasedInertia = BlendListMultiInertia;
					for (INT32 SourceIndex = 0; SourceIndex < RebasedInertia.Sources.Num(); SourceIndex++)
					{
						FAnimInertializationSource& Source = RebasedInertia.Sources[SourceIndex];
						const Matrix4x4* RebaseTransform = nullptr;
						if ((bHasPendingOutgoingRebase != FALSE)
							&& (Source.InputIndex == PendingOldDominantInputIndex))
						{
							RebaseTransform = &PendingOutgoingRebaseTransform;
						}
						else if ((Source.InputIndex >= 0)
							&& (Source.InputIndex < InputRebaseValidScratch.Num())
							&& (InputRebaseValidScratch[Source.InputIndex] != FALSE))
						{
							RebaseTransform = &InputRebaseTransformsScratch[Source.InputIndex];
						}
						if (RebaseTransform)
						{
							EAnimRootMotion::ApplyBoneTransformsComponentTransform(*Skeleton
								, InContext.BoneContainer, Source.Pose, *RebaseTransform);
						}
					}
					InertiaToApply = &RebasedInertia;
				}
				InertiaToApply->Apply(CurrentPoses, CurrentWeights, TargetPose, OutPose);
				OutPose.RootMotion = TargetPose.RootMotion;
				ApplyAlignmentDelta(OutPose);
				return;
			}
		}
		if (IsLegacyBlendList() != FALSE)
		{
			const FAnimPose* PoseA = nullptr;
			const FAnimPose* PoseB = nullptr;
			if ((!GetBlendListInputPose(PosesForBlend, InputPoseIndices, 0, PoseA))
				|| (!GetBlendListInputPose(PosesForBlend, InputPoseIndices, 1, PoseB)))
			{
				OutPose.Reset(0);
				return;
			}
			const FLOAT Weight = GetWeight();
			if (Weight <= 0.0f)
			{
				OutPose.CopyFrom(*PoseA);
				ApplyAlignmentDelta(OutPose);
				return;
			}
			if (Weight >= 1.0f)
			{
				OutPose.CopyFrom(*PoseB);
				ApplyAlignmentDelta(OutPose);
				return;
			}
			const INT32 BoneNum = EMath::Min(PoseA->LocalTransforms.Num(), PoseB->LocalTransforms.Num());
			OutPose.LocalTransforms.SetNum(BoneNum);
			for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
			{
				const EBoneTransform& TransformA = PoseA->LocalTransforms[BoneIndex];
				const EBoneTransform& TransformB = PoseB->LocalTransforms[BoneIndex];
				EBoneTransform& OutTransform = OutPose.LocalTransforms[BoneIndex];
				OutTransform.Position = Vector3::Lerp(TransformA.Position, TransformB.Position, Weight);
				OutTransform.Rotation = Quaternion::SLerp(TransformA.Rotation, TransformB.Rotation, Weight);
				OutTransform.Scaling = Vector3::Lerp(TransformA.Scaling, TransformB.Scaling, Weight);
			}
			EAnimCurveMath::Blend(PoseA->Curves, PoseB->Curves, Weight, OutPose.Curves);
			EAnimRootMotion::BlendPoseRootMotion(PoseA->RootMotion, PoseB->RootMotion, Weight, OutPose.RootMotion);
			OutPose.bValid = TRUE;
			ApplyAlignmentDelta(OutPose);
			return;
		}
		if (!BlendBlendListInputs(*PosesForBlend, Weights, OutPose, TRUE))
		{
			OutPose.Reset(0);
			return;
		}
		ApplyAlignmentDelta(OutPose);
	}
	const ESkeletonAnimationClip* FAnimNode_GraphBlendList::GetRootMotionClip() const
	{
		TArray<FLOAT> Weights;
		if (IsLegacyBlendList() != FALSE)
		{
			const FLOAT ScalarWeight = EMath::Clamp(GetWeight(), 0.0f, 1.0f);
			Weights.Add(1.0f - ScalarWeight);
			Weights.Add(ScalarWeight);
		}
		else if (!ResolveBlendListWeights(Weights))
		{
			return nullptr;
		}
		INT32 BestInputIndex = -1;
		FLOAT BestWeight = GGraphBlendListActiveWeight;
		for (INT32 InputIndex = 0; InputIndex < InputNodes.Num(); InputIndex++)
		{
			if ((InputIndex < Weights.Num()) && (Weights[InputIndex] > BestWeight)
				&& (InputNodes[InputIndex]) && (InputNodes[InputIndex]->GetRootMotionClip()))
			{
				BestWeight = Weights[InputIndex];
				BestInputIndex = InputIndex;
			}
		}
		if (BestInputIndex >= 0)
		{
			return InputNodes[BestInputIndex]->GetRootMotionClip();
		}
		return FAnimNode_GraphBase::GetRootMotionClip();
	}

	void FAnimNode_GraphBlendList::Stop()
	{
		ResetBlendListTransition();
	}

	void FAnimNode_GraphBlendList::SetPositionSeconds(FLOAT InPositionSeconds)
	{
		(void)InPositionSeconds;
		ResetBlendListTransition();
	}

	void FAnimNode_GraphBlendList::DistributeNotifyWeight(FLOAT InWeight
		, TArray<FLOAT>& InOutPoseWeights) const
	{
		if ((!Node) || (InWeight <= 0.0f))
		{
			return;
		}
		TArray<FLOAT> Weights;
		if (IsLegacyBlendList() != FALSE)
		{
			const FLOAT Weight = EMath::Clamp(GetWeight(), 0.0f, 1.0f);
			Weights.Add(1.0f - Weight);
			Weights.Add(Weight);
		}
		else
		{
			ResolveBlendListWeights(Weights);
		}
		for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
		{
			if ((InputIndex < Weights.Num()) && (Weights[InputIndex] > GGraphBlendListActiveWeight))
			{
				AddBlendListPoseWeight(InOutPoseWeights, InputPoseIndices[InputIndex]
					, InWeight * Weights[InputIndex]);
			}
		}
		if ((BlendListMultiInertia.IsActive()) && (BlendListMultiInertia.GetSourceNotifyWeight() > GGraphBlendListActiveWeight))
		{
			const FLOAT SourceScale = InWeight * BlendListMultiInertia.GetSourceNotifyWeight();
			for (INT32 SourceIndex = 0; SourceIndex < BlendListMultiInertia.Sources.Num(); SourceIndex++)
			{
				const FAnimInertializationSource& Source = BlendListMultiInertia.Sources[SourceIndex];
				if ((Source.InputIndex >= 0) && (Source.InputIndex < InputPoseIndices.Num()))
				{
					AddBlendListPoseWeight(InOutPoseWeights, InputPoseIndices[Source.InputIndex]
						, SourceScale * Source.Weight);
				}
			}
		}
	}

}
