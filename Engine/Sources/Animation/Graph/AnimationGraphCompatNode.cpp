#include <Animation/Graph/AnimationGraphNodeTypes.h>
#include <Animation/Graph/AnimationGraphRuntime.h>

namespace PigeonEngine
{
	static TUniquePtr<FAnimNode_GraphBase> CreateCompatibilityGraphNode(EAnimGraphNodeType InType)
	{
		switch (InType)
		{
		case EAnimGraphNodeType::Sequence:
			return EMemory::MakeUnique<FAnimNode_GraphSequence>();
		case EAnimGraphNodeType::BlendList:
			return EMemory::MakeUnique<FAnimNode_GraphBlendList>();
		case EAnimGraphNodeType::BlendSpace:
			return EMemory::MakeUnique<FAnimNode_GraphBlendSpace>();
		case EAnimGraphNodeType::Layer:
			return EMemory::MakeUnique<FAnimNode_GraphLayer>();
		case EAnimGraphNodeType::Additive:
			return EMemory::MakeUnique<FAnimNode_GraphAdditive>();
		case EAnimGraphNodeType::AimOffset:
			return EMemory::MakeUnique<FAnimNode_GraphAimOffset>();
		case EAnimGraphNodeType::Output:
			return EMemory::MakeUnique<FAnimNode_GraphOutput>();
		case EAnimGraphNodeType::CachedPoseSave:
		case EAnimGraphNodeType::CachedPoseRestore:
			return EMemory::MakeUnique<FAnimNode_GraphCachedPose>();
		default:
			break;
		}
		return TUniquePtr<FAnimNode_GraphBase>();
	}

	FAnimNode_Graph::FAnimNode_Graph() = default;
	FAnimNode_Graph::~FAnimNode_Graph() = default;

	void FAnimNode_Graph::SyncImplementationPoseIndex()
	{
		if (Impl)
		{
			Impl->SetPoseIndex(GetPoseIndex());
		}
	}

	BOOL32 FAnimNode_Graph::Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
		, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
		, const ESkeletonAnimation* InNodeAnimation, const FBoneContainer* InBoneContainer)
	{
		Impl = CreateCompatibilityGraphNode(InNode.Type);
		if (!Impl)
		{
			return FALSE;
		}
		SyncImplementationPoseIndex();
		return Impl->Configure(InNode, InSkeleton, InBinding, InParameters, InNodeAnimation, InBoneContainer);
	}

	BOOL32 FAnimNode_Graph::BindBlendSpace(const EAnimBlendSpace* InBlendSpace
		, const TArray<const ESkeletonAnimation*>& InSampleAnimations)
	{
		return ((Impl) ? Impl->BindBlendSpace(InBlendSpace, InSampleAnimations) : FALSE);
	}

	void FAnimNode_Graph::SetInputPoseIndices(const TArray<INT32>& InInputPoseIndices)
	{
		if (Impl)
		{
			Impl->SetInputPoseIndices(InInputPoseIndices);
		}
	}

	void FAnimNode_Graph::SetInputNodes(const TArray<FAnimNode*>& InInputNodes)
	{
		if (Impl)
		{
			Impl->SetInputNodes(InInputNodes);
		}
	}

	void FAnimNode_Graph::AppendRootMotionExcludedBones(const ESkeleton* InSkeleton
		, const FBoneContainer* InBoneContainer, TArray<INT32>& InOutPoseIndices) const
	{
		if (Impl)
		{
			Impl->AppendRootMotionExcludedBones(InSkeleton, InBoneContainer, InOutPoseIndices);
		}
	}

	void FAnimNode_Graph::ResolveInputNodes(const TMap<INT32, FAnimNode*>& InPoseToNode)
	{
		if (Impl)
		{
			Impl->ResolveInputNodes(InPoseToNode);
		}
	}

	void FAnimNode_Graph::SetBoneLODDepth(INT32 InDepth)
	{
		if (Impl)
		{
			Impl->SetBoneLODDepth(InDepth);
		}
	}

	void FAnimNode_Graph::SetBoneContainer(const FBoneContainer* InBoneContainer)
	{
		if (Impl)
		{
			Impl->SetBoneContainer(InBoneContainer);
		}
	}

	void FAnimNode_Graph::Pause()
	{
		if (Impl)
		{
			Impl->Pause();
		}
	}
	void FAnimNode_Graph::Resume()
	{
		if (Impl)
		{
			Impl->Resume();
		}
	}
	void FAnimNode_Graph::Stop()
	{
		if (Impl)
		{
			Impl->Stop();
		}
	}
	void FAnimNode_Graph::SetPlayRate(FLOAT InPlayRate)
	{
		if (Impl)
		{
			Impl->SetPlayRate(InPlayRate);
		}
	}
	void FAnimNode_Graph::SetPositionSeconds(FLOAT InPositionSeconds)
	{
		if (Impl)
		{
			Impl->SetPositionSeconds(InPositionSeconds);
		}
	}
	BOOL32 FAnimNode_Graph::IsPlaying() const
	{
		return ((Impl) ? Impl->IsPlaying() : FALSE);
	}

	void FAnimNode_Graph::GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const
	{
		if (Impl)
		{
			Impl->GetNotifyPlayers(OutPlayers);
		}
	}

	void FAnimNode_Graph::CollectNotifyPlayers(FLOAT InWeight
		, TArray<FAnimNotifyPlayerRef>& OutPlayers) const
	{
		if (Impl)
		{
			Impl->CollectNotifyPlayers(InWeight, OutPlayers);
		}
	}

	void FAnimNode_Graph::DistributeNotifyWeight(FLOAT InWeight, TArray<FLOAT>& InOutPoseWeights) const
	{
		if (Impl)
		{
			Impl->DistributeNotifyWeight(InWeight, InOutPoseWeights);
		}
	}

	const EAnimGraphNode* FAnimNode_Graph::GetAuthoredNode() const
	{
		return ((Impl) ? Impl->GetAuthoredNode() : nullptr);
	}

	const TArray<INT32>* FAnimNode_Graph::GetInputPoseIndicesPtr() const
	{
		return ((Impl) ? Impl->GetInputPoseIndicesPtr() : nullptr);
	}

	void FAnimNode_Graph::Update(const FAnimUpdateContext& InContext)
	{
		if (Impl)
		{
			SyncImplementationPoseIndex();
			Impl->Update(InContext);
		}
	}

	void FAnimNode_Graph::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		if (Impl)
		{
			const_cast<FAnimNode_Graph*>(this)->SyncImplementationPoseIndex();
			Impl->Evaluate(InContext, OutPose);
			return;
		}
		OutPose.Reset(0);
	}

	BOOL32 FAnimNode_Graph::SupportsPhaseSync() const
	{
		return ((Impl) ? Impl->SupportsPhaseSync() : FALSE);
	}

	FLOAT FAnimNode_Graph::GetPhaseDurationSeconds() const
	{
		return ((Impl) ? Impl->GetPhaseDurationSeconds() : 0.0f);
	}

	const ESkeletonAnimationClip* FAnimNode_Graph::GetRootMotionClip() const
	{
		return ((Impl) ? Impl->GetRootMotionClip() : nullptr);
	}

	FLOAT FAnimNode_Graph::GetNormalizedPhase() const
	{
		return ((Impl) ? Impl->GetNormalizedPhase() : 0.0f);
	}

	void FAnimNode_Graph::SetNormalizedPhase(FLOAT InPhase)
	{
		if (Impl)
		{
			Impl->SetNormalizedPhase(InPhase);
		}
	}

}
