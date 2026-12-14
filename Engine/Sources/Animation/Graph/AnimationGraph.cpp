#include <Animation/Graph/AnimationGraph.h>

namespace PigeonEngine
{

	void FAnimGraphInstance::Reset()
	{
		Poses.Empty();
		Nodes.Empty();
		OutputPoseIndex = -1;
		BoneNum = 0;
		InvalidPose.Reset(0);
	}

	void FAnimGraphInstance::SetBoneNum(INT32 InBoneNum)
	{
		BoneNum = EMath::Max(InBoneNum, 0);
		for (INT32 PoseIndex = 0; PoseIndex < Poses.Num(); PoseIndex++)
		{
			Poses[PoseIndex].Reset(BoneNum);
		}
	}

	INT32 FAnimGraphInstance::AllocatePose()
	{
		FAnimPose NewPose;
		NewPose.Reset(BoneNum);
		Poses.Add(NewPose);
		return (Poses.Num() - 1);
	}

	void FAnimGraphInstance::AddNode(FAnimNode* InNode)
	{
		if (InNode)
		{
			Nodes.Add(InNode);
		}
	}

	void FAnimGraphInstance::SetOutputPoseIndex(INT32 InPoseIndex)
	{
		OutputPoseIndex = InPoseIndex;
	}

	INT32 FAnimGraphInstance::GetOutputPoseIndex() const
	{
		return OutputPoseIndex;
	}

	void FAnimGraphInstance::Update(const FAnimUpdateContext& InContext)
	{
		// Update runs before this frame's Evaluate, so Poses still holds the previous frame's
		// samples. Inertial blend nodes use it to snapshot the outgoing pose without mutating
		// state during Evaluate.
		FAnimUpdateContext Context = InContext;
		Context.PreviousPoses = &Poses;
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			FAnimNode* Node = Nodes[NodeIndex];
			if ((Node) && (Node->IsEnabled()))
			{
				Node->Update(Context);
			}
		}
	}

	FAnimPose& FAnimGraphInstance::Evaluate(const FAnimEvaluateContext& InContext) const
	{
		FAnimEvaluateContext Context = InContext;
		Context.Poses = &Poses;
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			FAnimNode* Node = Nodes[NodeIndex];
			if ((!Node) || (!Node->IsEnabled()))
			{
				continue;
			}
			const INT32 PoseIndex = Node->GetPoseIndex();
			if ((PoseIndex < 0) || (PoseIndex >= Poses.Num()))
			{
				continue;
			}
			Node->Evaluate(Context, Poses[PoseIndex]);
		}
		if ((OutputPoseIndex >= 0) && (OutputPoseIndex < Poses.Num()))
		{
			return Poses[OutputPoseIndex];
		}
		return InvalidPose;
	}

	FAnimPose& FAnimGraphInstance::GetPose(INT32 InPoseIndex)
	{
		if ((InPoseIndex < 0) || (InPoseIndex >= Poses.Num()))
		{
			return InvalidPose;
		}
		return Poses[InPoseIndex];
	}

	const FAnimPose& FAnimGraphInstance::GetPose(INT32 InPoseIndex) const
	{
		if ((InPoseIndex < 0) || (InPoseIndex >= Poses.Num()))
		{
			return InvalidPose;
		}
		return Poses[InPoseIndex];
	}

	const TArray<FAnimPose>& FAnimGraphInstance::GetPoses() const
	{
		return Poses;
	}

}
