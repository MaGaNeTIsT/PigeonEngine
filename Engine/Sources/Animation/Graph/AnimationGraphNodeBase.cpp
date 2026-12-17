#include <Animation/Graph/AnimationGraphNodeBase.h>
#include <Animation/Core/AnimationRootMotion.h>

#include <Animation/Graph/AnimGraph.h>
#include <AnimationAsset/AnimationAsset.h>
#include <Development/EditorLogManager.h>

namespace PigeonEngine
{

	void FAnimNode_GraphBase::ClearCommonState()
	{
		InputPoseIndices.Empty();
		InputNodes.Empty();
		WeightParameterIndex = -1;
		OwnedBinding.reset();
	}

	BOOL32 FAnimNode_GraphBase::ConfigureCommon(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
		, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
		, const ESkeletonAnimation* InNodeAnimation, const FBoneContainer* InBoneContainer)
	{
		ClearCommonState();
		Node = &InNode;
		Skeleton = InSkeleton;
		Binding = InBinding;
		Parameters = InParameters;
		BoneContainer = ((InBoneContainer) && (InBoneContainer->IsValid()) ? InBoneContainer : nullptr);
		BoneContainerVersion = (BoneContainer ? BoneContainer->GetVersion() : 0u);
		BoneLODDepth = (InBinding ? InBinding->GetBoneLODDepth() : 0);
		if ((!Node) || (!Skeleton) || (!Parameters))
		{
			return FALSE;
		}
		if ((InNodeAnimation) && (InBinding) && (InBinding->GetAnimation() != InNodeAnimation))
		{
			// The node's clip lives in another animation asset (another FBX). Its bone-name
			// curves still resolve against the same skeleton, so it only needs its own
			// skeleton/animation binding.
			OwnedBinding = EMemory::MakeUnique<ESkeletonBinding>();
			if ((!OwnedBinding) || (!OwnedBinding->Bind(Skeleton, InNodeAnimation)))
			{
				OwnedBinding.reset();
				return FALSE;
			}
			OwnedBinding->SetBoneLODDepth(Binding->GetBoneLODDepth());
			Binding = OwnedBinding.get();
		}
		return ResolveFloatParameter(Node->WeightParameter, WeightParameterIndex);
	}

	BOOL32 FAnimNode_GraphBase::ResolveFloatParameter(const EString& InName, INT32& OutIndex) const
	{
		OutIndex = -1;
		if (InName.Length() <= 0u)
		{
			return TRUE;
		}
		OutIndex = Parameters->FindIndex(InName);
		if ((OutIndex < 0) || (Parameters->GetType(OutIndex) != EAnimParameterValueType::Float))
		{
			PE_LOG_WARN(EString(PE_TEXT("AnimGraph node '")) + Node->Name
				+ EString(PE_TEXT("' needs a float parameter named '")) + InName + EString(PE_TEXT("' (block has "))
				+ ToString(Parameters->GetNum()) + EString(PE_TEXT(" parameters).")));
			return FALSE;
		}
		return TRUE;
	}

	FLOAT FAnimNode_GraphBase::GetParameterFloat(INT32 InParameterIndex, FLOAT InFallback) const
	{
		if ((Parameters) && (InParameterIndex >= 0) && (InParameterIndex < Parameters->GetNum())
			&& (Parameters->GetType(InParameterIndex) == EAnimParameterValueType::Float))
		{
			return Parameters->GetFloat(InParameterIndex);
		}
		return InFallback;
	}

	FLOAT FAnimNode_GraphBase::GetWeight() const
	{
		return ((Node) ? GetParameterFloat(WeightParameterIndex, Node->Weight) : 0.0f);
	}

	BOOL32 FAnimNode_GraphBase::ResolveClip(const EString& InClipName
		, const ESkeletonAnimationClip*& OutClip, INT32& OutClipIndex) const
	{
		OutClip = nullptr;
		OutClipIndex = -1;
		if ((!Binding) || (!Binding->IsValid()) || (!Binding->GetAnimation())
			|| (InClipName.Length() <= 0u))
		{
			return FALSE;
		}
		if (!Binding->GetAnimation()->GetAnimationClipMapping().FindValue(InClipName, OutClipIndex))
		{
			return FALSE;
		}
		OutClip = Binding->GetAnimation()->GetAnimationClip(OutClipIndex);
		return (OutClip ? TRUE : FALSE);
	}

	void FAnimNode_GraphBase::SetInputPoseIndices(const TArray<INT32>& InInputPoseIndices)
	{
		InputPoseIndices = InInputPoseIndices;
	}

	void FAnimNode_GraphBase::SetInputNodes(const TArray<FAnimNode*>& InInputNodes)
	{
		InputNodes = InInputNodes;
	}

	void FAnimNode_GraphBase::AppendRootMotionExcludedBones(const ESkeleton* InSkeleton
		, const FBoneContainer* InBoneContainer, TArray<INT32>& InOutPoseIndices) const
	{
		if ((!Node) || (!Binding) || (!Binding->IsValid()) || (!Binding->GetAnimation())
			|| (Node->ClipName.Length() <= 0u))
		{
			return;
		}
		EAnimRootMotion::AppendSkeletonRootBoneIndices((InSkeleton ? InSkeleton : Skeleton)
			, (InBoneContainer ? InBoneContainer : BoneContainer), InOutPoseIndices);
	}

	const ESkeletonAnimationClip* FAnimNode_GraphBase::GetRootMotionClip() const
	{
		for (INT32 InputIndex = 0; InputIndex < InputNodes.Num(); InputIndex++)
		{
			if ((InputNodes[InputIndex]) && (InputNodes[InputIndex]->GetRootMotionClip()))
			{
				return InputNodes[InputIndex]->GetRootMotionClip();
			}
		}
		return nullptr;
	}

	void FAnimNode_GraphBase::ResolveInputNodes(const TMap<INT32, FAnimNode*>& InPoseToNode)
	{
		InputNodes.SetNum(InputPoseIndices.Num());
		for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
		{
			FAnimNode* const* FoundNode = InPoseToNode.FindValueAsPtr(InputPoseIndices[InputIndex]);
			InputNodes[InputIndex] = (FoundNode ? *FoundNode : nullptr);
		}
	}

	void FAnimNode_GraphBase::DistributeNotifyWeight(FLOAT InWeight, TArray<FLOAT>& InOutPoseWeights) const
	{
		if (InWeight <= 0.0f)
		{
			return;
		}
		for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
		{
			const INT32 InputPoseIndex = InputPoseIndices[InputIndex];
			if (InputPoseIndex < 0)
			{
				continue;
			}
			if (InputPoseIndex >= InOutPoseWeights.Num())
			{
				const INT32 OldNum = InOutPoseWeights.Num();
				InOutPoseWeights.SetNum(InputPoseIndex + 1);
				for (INT32 Index = OldNum; Index < InOutPoseWeights.Num(); Index++)
				{
					InOutPoseWeights[Index] = 0.0f;
				}
			}
			InOutPoseWeights[InputPoseIndex] = EMath::Max(InOutPoseWeights[InputPoseIndex], InWeight);
		}
	}

}
