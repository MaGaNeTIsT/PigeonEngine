#include <Animation/Graph/AnimGraph.h>
#include <Animation/Graph/AnimationGraphCompileService.h>
#include <Animation/Graph/AnimationStateMachine.h>

namespace PigeonEngine
{
	namespace
	{
		INT32 GetNodeInputCount(const EAnimGraphNodeType InType)
		{
			switch (InType)
			{
			case EAnimGraphNodeType::BlendList:
				return 2;
			case EAnimGraphNodeType::Layer:
			case EAnimGraphNodeType::Additive:
			case EAnimGraphNodeType::AimOffset:
			case EAnimGraphNodeType::Output:
			case EAnimGraphNodeType::CachedPoseSave:
			case EAnimGraphNodeType::Slot:
			case EAnimGraphNodeType::TwoBoneIK:
			case EAnimGraphNodeType::FABRIK:
			case EAnimGraphNodeType::Curve:
				return 1;
			case EAnimGraphNodeType::Sequence:
			case EAnimGraphNodeType::BlendSpace:
			case EAnimGraphNodeType::CachedPoseRestore:
			case EAnimGraphNodeType::StateMachine:
			case EAnimGraphNodeType::SubGraph:
			case EAnimGraphNodeType::Retarget:
			case EAnimGraphNodeType::RetargetPose:
			case EAnimGraphNodeType::MotionMatching:
			default:
				return 0;
			}
		}
	}

	EAnimGraph::EAnimGraph()
	{
	}

	EAnimGraph::~EAnimGraph()
	{
		// The precompile cache is keyed by graph address; drop the entry before the address can
		// be reused by another graph, otherwise TryGet could return a stale node layout.
		EAnimGraphCompileService::Get().Forget(this);
	}

	BOOL32 EAnimGraph::IsResourceValid() const
	{
		return IsValid();
	}

	BOOL32 EAnimGraph::InitResource()
	{
		return TRUE;
	}

	void EAnimGraph::ReleaseResource()
	{
		Reset();
	}

	void EAnimGraph::Reset()
	{
		// A cached compile plan describes the old node/parameter layout.
		EAnimGraphCompileService::Get().Forget(this);
		Name = EString();
		SkeletonName = EString();
		AnimationAssetName = EString();
		Parameters.Empty();
		CurveBindings.Empty();
		Nodes.Empty();
		NodeOrder.Empty();
		OutputNodeIndex = -1;
		NodeMapping.Empty();
		ParameterMapping.Empty();
		SubGraphs.Empty();
		SubGraphMapping.Empty();
		StateMachines.Empty();
		StateMachineMapping.Empty();
		SourceJson = EString();
	}

	void EAnimGraph::BuildIndexMaps()
	{
		NodeMapping.Empty();
		ParameterMapping.Empty();
		SubGraphMapping.Empty();
		StateMachineMapping.Empty();
		for (INT32 ParameterIndex = 0; ParameterIndex < Parameters.Num(); ParameterIndex++)
		{
			if ((Parameters[ParameterIndex].Name.Length() > 0u)
				&& (!ParameterMapping.ContainsKey(Parameters[ParameterIndex].Name)))
			{
				ParameterMapping.Add(Parameters[ParameterIndex].Name, ParameterIndex);
			}
		}
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			if ((Nodes[NodeIndex].Name.Length() > 0u) && (!NodeMapping.ContainsKey(Nodes[NodeIndex].Name)))
			{
				NodeMapping.Add(Nodes[NodeIndex].Name, NodeIndex);
			}
		}
		for (INT32 SubGraphIndex = 0; SubGraphIndex < SubGraphs.Num(); SubGraphIndex++)
		{
			EAnimGraph* SubGraph = SubGraphs[SubGraphIndex].get();
			if ((SubGraph) && (SubGraph->Name.Length() > 0u) && (!SubGraphMapping.ContainsKey(SubGraph->Name)))
			{
				SubGraphMapping.Add(SubGraph->Name, SubGraph);
			}
		}
		for (INT32 MachineIndex = 0; MachineIndex < StateMachines.Num(); MachineIndex++)
		{
			EAnimStateMachine* Machine = StateMachines[MachineIndex].get();
			if ((Machine) && (Machine->Name.Length() > 0u) && (!StateMachineMapping.ContainsKey(Machine->Name)))
			{
				StateMachineMapping.Add(Machine->Name, Machine);
			}
		}
	}

	BOOL32 EAnimGraph::RebuildMappings()
	{
		// Node/parameter order and scopes may change; never serve the previous plan.
		EAnimGraphCompileService::Get().Forget(this);
		NodeMapping.Empty();
		ParameterMapping.Empty();
		NodeOrder.Empty();
		SubGraphMapping.Empty();
		StateMachineMapping.Empty();

		for (INT32 SubGraphIndex = 0; SubGraphIndex < SubGraphs.Num(); SubGraphIndex++)
		{
			EAnimGraph* SubGraph = SubGraphs[SubGraphIndex].get();
			if ((!SubGraph) || (SubGraph->Name.Length() <= 0u)
				|| (SubGraphMapping.ContainsKey(SubGraph->Name)) || (!SubGraph->IsValid()))
			{
				return FALSE;
			}
			SubGraphMapping.Add(SubGraph->Name, SubGraph);
		}
		for (INT32 MachineIndex = 0; MachineIndex < StateMachines.Num(); MachineIndex++)
		{
			EAnimStateMachine* Machine = StateMachines[MachineIndex].get();
			if ((!Machine) || (Machine->Name.Length() <= 0u)
				|| (StateMachineMapping.ContainsKey(Machine->Name)) || (!Machine->IsValid()))
			{
				return FALSE;
			}
			StateMachineMapping.Add(Machine->Name, Machine);
		}

		for (INT32 ParameterIndex = 0; ParameterIndex < Parameters.Num(); ParameterIndex++)
		{
			const EString& ParameterName = Parameters[ParameterIndex].Name;
			if ((ParameterName.Length() <= 0u) || (ParameterMapping.ContainsKey(ParameterName)))
			{
				return FALSE;
			}
			ParameterMapping.Add(ParameterName, ParameterIndex);
		}

		for (INT32 BindingIndex = 0; BindingIndex < CurveBindings.Num(); BindingIndex++)
		{
			EAnimGraphCurveBinding& Binding = CurveBindings[BindingIndex];
			Binding.ParameterIndex = -1;
			if ((Binding.ParameterName.Length() <= 0u) || (Binding.CurveName.IsValid() == FALSE))
			{
				return FALSE;
			}
			INT32 ParameterIndex = -1;
			if ((!ParameterMapping.FindValue(Binding.ParameterName, ParameterIndex))
				|| (!IsFloatParameter(Binding.ParameterName)))
			{
				return FALSE;
			}
			for (INT32 Previous = 0; Previous < BindingIndex; Previous++)
			{
				if (CurveBindings[Previous].ParameterIndex == ParameterIndex)
				{
					return FALSE;
				}
			}
			Binding.ParameterIndex = ParameterIndex;
		}

		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			const EString& NodeName = Nodes[NodeIndex].Name;
			if ((NodeName.Length() <= 0u) || (NodeMapping.ContainsKey(NodeName)))
			{
				return FALSE;
			}
			NodeMapping.Add(NodeName, NodeIndex);
		}

		INT32 OutputNum = 0;
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			EAnimGraphNode& Node = Nodes[NodeIndex];
			Node.InputNodeIndices.SetNum(Node.InputNames.Num());
			for (INT32 InputIndex = 0; InputIndex < Node.InputNames.Num(); InputIndex++)
			{
				INT32 InputNodeIndex = -1;
				if (!NodeMapping.FindValue(Node.InputNames[InputIndex], InputNodeIndex))
				{
					return FALSE;
				}
				if (InputNodeIndex == NodeIndex)
				{
					return FALSE;
				}
				for (INT32 PreviousInput = 0; PreviousInput < InputIndex; PreviousInput++)
				{
					if (Node.InputNodeIndices[PreviousInput] == InputNodeIndex)
					{
						return FALSE;
					}
				}
				Node.InputNodeIndices[InputIndex] = InputNodeIndex;
			}
			if (Node.Type == EAnimGraphNodeType::BlendList)
			{
				// BlendList is the N-input weighted blend; the legacy scalar path is a 2-input
				// special case handled by ValidateNode.
				if ((Node.InputNames.Num() < 2) || (Node.InputNames.Num() > 16))
				{
					return FALSE;
				}
			}
			else if (Node.InputNames.Num() != GetNodeInputCount(Node.Type))
			{
				return FALSE;
			}
			if (Node.Type == EAnimGraphNodeType::Output)
			{
				OutputNum++;
			}
		}
		if (OutputNum != 1)
		{
			return FALSE;
		}

		if ((OutputNodeIndex < 0) || (OutputNodeIndex >= Nodes.Num())
			|| (Nodes[OutputNodeIndex].Type != EAnimGraphNodeType::Output))
		{
			OutputNodeIndex = -1;
			for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
			{
				if (Nodes[NodeIndex].Type == EAnimGraphNodeType::Output)
				{
					OutputNodeIndex = NodeIndex;
					break;
				}
			}
		}
		if (OutputNodeIndex < 0)
		{
			return FALSE;
		}

		// Order every node, not only the nodes the Output reaches: a CachedPoseSave branch may
		// exist solely for its side effect and must still update before the next frame. The
		// DFS also detects cycles in branches that never reach the Output.
		TArray<UINT8> VisitStates;
		VisitStates.SetNum(Nodes.Num());
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			VisitStates[NodeIndex] = 0u;
		}
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			if (!BuildNodeOrder(NodeIndex, VisitStates, NodeOrder))
			{
				NodeOrder.Empty();
				return FALSE;
			}
		}
		return (NodeOrder.Num() == Nodes.Num()) ? TRUE : FALSE;
	}

	BOOL32 EAnimGraph::IsValid() const
	{
		if ((Nodes.Num() <= 0) || (NodeOrder.Num() <= 0)
			|| (OutputNodeIndex < 0) || (OutputNodeIndex >= Nodes.Num()))
		{
			return FALSE;
		}
		if ((NodeMapping.Num() != Nodes.Num()) || (ParameterMapping.Num() != Parameters.Num())
			|| (SubGraphMapping.Num() != SubGraphs.Num())
			|| (StateMachineMapping.Num() != StateMachines.Num()))
		{
			return FALSE;
		}
		for (INT32 SubGraphIndex = 0; SubGraphIndex < SubGraphs.Num(); SubGraphIndex++)
		{
			if ((!SubGraphs[SubGraphIndex]) || (!SubGraphs[SubGraphIndex]->IsValid()))
			{
				return FALSE;
			}
		}
		for (INT32 MachineIndex = 0; MachineIndex < StateMachines.Num(); MachineIndex++)
		{
			if ((!StateMachines[MachineIndex]) || (!StateMachines[MachineIndex]->IsValid()))
			{
				return FALSE;
			}
		}
		for (INT32 BindingIndex = 0; BindingIndex < CurveBindings.Num(); BindingIndex++)
		{
			const EAnimGraphCurveBinding& Binding = CurveBindings[BindingIndex];
			if ((Binding.ParameterIndex < 0) || (Binding.ParameterIndex >= Parameters.Num())
				|| (Binding.CurveName.IsValid() == FALSE))
			{
				return FALSE;
			}
		}
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			if (!ValidateNode(Nodes[NodeIndex]))
			{
				return FALSE;
			}
		}
		return ((Nodes[OutputNodeIndex].Type == EAnimGraphNodeType::Output) ? TRUE : FALSE);
	}

	INT32 EAnimGraph::FindNode(const EString& InName) const
	{
		INT32 NodeIndex = -1;
		return (NodeMapping.FindValue(InName, NodeIndex) ? NodeIndex : -1);
	}

	INT32 EAnimGraph::FindParameter(const EString& InName) const
	{
		INT32 ParameterIndex = -1;
		return (ParameterMapping.FindValue(InName, ParameterIndex) ? ParameterIndex : -1);
	}

	EAnimGraph* EAnimGraph::FindSubGraph(const EString& InName)
	{
		EAnimGraph* Result = nullptr;
		SubGraphMapping.FindValue(InName, Result);
		return Result;
	}

	const EAnimGraph* EAnimGraph::FindSubGraph(const EString& InName) const
	{
		EAnimGraph* Result = nullptr;
		SubGraphMapping.FindValue(InName, Result);
		return Result;
	}

	EAnimStateMachine* EAnimGraph::FindStateMachine(const EString& InName)
	{
		EAnimStateMachine* Result = nullptr;
		StateMachineMapping.FindValue(InName, Result);
		return Result;
	}

	const EAnimStateMachine* EAnimGraph::FindStateMachine(const EString& InName) const
	{
		EAnimStateMachine* Result = nullptr;
		StateMachineMapping.FindValue(InName, Result);
		return Result;
	}

	BOOL32 EAnimGraph::BuildNodeOrder(INT32 InNodeIndex, TArray<UINT8>& InOutStates
		, TArray<INT32>& OutOrder) const
	{
		if ((InNodeIndex < 0) || (InNodeIndex >= Nodes.Num()) || (InNodeIndex >= InOutStates.Num()))
		{
			return FALSE;
		}
		if (InOutStates[InNodeIndex] == 1u)
		{
			return FALSE;	// Cycle.
		}
		if (InOutStates[InNodeIndex] == 2u)
		{
			return TRUE;
		}
		// Explicit stack instead of recursion: long node chains must not overflow the call
		// stack, and the post-order is identical to the previous DFS.
		struct FFrame
		{
			INT32	NodeIndex = -1;
			INT32	NextInput = 0;
		};
		TArray<FFrame> Stack;
		InOutStates[InNodeIndex] = 1u;
		FFrame RootFrame;
		RootFrame.NodeIndex = InNodeIndex;
		Stack.Add(RootFrame);
		while (Stack.Num() > 0)
		{
			FFrame& Frame = Stack[Stack.Num() - 1];
			const EAnimGraphNode& Node = Nodes[Frame.NodeIndex];
			if (Frame.NextInput < Node.InputNodeIndices.Num())
			{
				const INT32 ChildIndex = Node.InputNodeIndices[Frame.NextInput];
				Frame.NextInput += 1;
				if ((ChildIndex < 0) || (ChildIndex >= Nodes.Num()) || (ChildIndex >= InOutStates.Num()))
				{
					return FALSE;
				}
				if (InOutStates[ChildIndex] == 1u)
				{
					return FALSE;	// Cycle.
				}
				if (InOutStates[ChildIndex] == 2u)
				{
					continue;
				}
				InOutStates[ChildIndex] = 1u;
				FFrame ChildFrame;
				ChildFrame.NodeIndex = ChildIndex;
				Stack.Add(ChildFrame);
				continue;
			}
			InOutStates[Frame.NodeIndex] = 2u;
			OutOrder.Add(Frame.NodeIndex);
			Stack.SetNum(Stack.Num() - 1);
		}
		return TRUE;
	}

	BOOL32 EAnimGraph::ValidateNode(const EAnimGraphNode& InNode) const
	{
		if (InNode.InputNames.Num() != InNode.InputNodeIndices.Num())
		{
			return FALSE;
		}
		for (INT32 InputIndex = 0; InputIndex < InNode.InputNodeIndices.Num(); InputIndex++)
		{
			if ((InNode.InputNodeIndices[InputIndex] < 0) || (InNode.InputNodeIndices[InputIndex] >= Nodes.Num()))
			{
				return FALSE;
			}
		}

		switch (InNode.Type)
		{
		case EAnimGraphNodeType::Sequence:
			if (InNode.ClipName.Length() <= 0u)
			{
				return FALSE;
			}
			break;
		case EAnimGraphNodeType::BlendList:
		{
			if ((!EMath::IsFinite(InNode.BlendTime)) || (InNode.BlendTime < 0.0f))
			{
				return FALSE;
			}
			const INT32 InputNum = InNode.InputNames.Num();
			const BOOL32 bLegacy = ((InputNum == 2) && (InNode.InputWeights.Num() <= 0)
				&& (InNode.InputWeightParameters.Num() <= 0)) ? TRUE : FALSE;
			if (bLegacy != FALSE)
			{
				if (!IsFloatParameter(InNode.WeightParameter))
				{
					return FALSE;
				}
				break;
			}
			if (InNode.InputWeights.Num() > 0)
			{
				if (InNode.InputWeights.Num() != InputNum)
				{
					return FALSE;
				}
				FLOAT WeightSum = 0.0f;
				for (INT32 WeightIndex = 0; WeightIndex < InNode.InputWeights.Num(); WeightIndex++)
				{
					const FLOAT WeightValue = InNode.InputWeights[WeightIndex];
					if ((!EMath::IsFinite(WeightValue)) || (WeightValue < 0.0f))
					{
						return FALSE;
					}
					WeightSum += WeightValue;
				}
				if ((InNode.InputWeightParameters.Num() <= 0) && (WeightSum <= 1.0e-5f))
				{
					return FALSE;
				}
			}
			if (InNode.InputWeightParameters.Num() > 0)
			{
				if (InNode.InputWeightParameters.Num() != InputNum)
				{
					return FALSE;
				}
				for (INT32 WeightIndex = 0; WeightIndex < InNode.InputWeightParameters.Num(); WeightIndex++)
				{
					if (!IsFloatParameter(InNode.InputWeightParameters[WeightIndex]))
					{
						return FALSE;
					}
				}
			}
			break;
		}
		case EAnimGraphNodeType::BlendSpace:
			if ((InNode.BlendSpaceName.Length() <= 0u)
				|| (!IsFloatParameter(InNode.SampleXParameter))
				|| (!IsFloatParameter(InNode.SampleYParameter))
				|| (!EMath::IsFinite(InNode.BlendTime)) || (InNode.BlendTime < 0.0f))
			{
				return FALSE;
			}
			break;
		case EAnimGraphNodeType::Layer:
			if ((InNode.ClipName.Length() <= 0u) || (!IsFloatParameter(InNode.WeightParameter)))
			{
				return FALSE;
			}
			break;
		case EAnimGraphNodeType::Additive:
			if ((InNode.ClipName.Length() <= 0u) || (!IsFloatParameter(InNode.WeightParameter)))
			{
				return FALSE;
			}
			break;
		case EAnimGraphNodeType::AimOffset:
			if ((InNode.BoneName.Length() <= 0u) || (InNode.ChainLength <= 0) || (InNode.ChainLength > 16)
				|| (!IsFloatParameter(InNode.WeightParameter))
				|| (!IsFloatParameter(InNode.YawParameter))
				|| (!IsFloatParameter(InNode.PitchParameter)))
			{
				return FALSE;
			}
			break;
		case EAnimGraphNodeType::Output:
		case EAnimGraphNodeType::CachedPoseSave:
		case EAnimGraphNodeType::CachedPoseRestore:
			break;
		case EAnimGraphNodeType::StateMachine:
			if (InNode.StateMachineAssetName.Length() <= 0u)
			{
				return FALSE;
			}
			break;
		case EAnimGraphNodeType::SubGraph:
			if (InNode.SubGraphAssetName.Length() <= 0u)
			{
				return FALSE;
			}
			for (INT32 MappingIndex = 0; MappingIndex < InNode.SubGraphParameterMap.Num(); MappingIndex++)
			{
				const FAnimGraphSubGraphParameter& Mapping = InNode.SubGraphParameterMap[MappingIndex];
				if ((Mapping.ChildName.Length() <= 0u) || (Mapping.ParentName.Length() <= 0u)
					|| (FindParameter(Mapping.ParentName) < 0))
				{
					return FALSE;
				}
			}
			break;
		case EAnimGraphNodeType::Slot:
			break;
		case EAnimGraphNodeType::TwoBoneIK:
			if ((!IsFloatParameter(InNode.WeightParameter))
				|| (!IsVectorParameter(InNode.TargetParameter))
				|| (!IsVectorParameter(InNode.PoleParameter)))
			{
				return FALSE;
			}
			break;
		case EAnimGraphNodeType::FABRIK:
			if ((InNode.BoneName.Length() <= 0u)
				|| (InNode.ChainLength < 2) || (InNode.ChainLength > 16)
				|| (InNode.FabrikIterations < 1) || (InNode.FabrikIterations > 32)
				|| (!EMath::IsFinite(InNode.FabrikTolerance)) || (InNode.FabrikTolerance < 0.0f)
				|| (!EMath::IsFinite(InNode.Weight)) || (InNode.Weight < 0.0f)
				|| (InNode.TargetParameter.Length() <= 0u)
				|| (!IsFloatParameter(InNode.WeightParameter))
				|| (!IsVectorParameter(InNode.TargetParameter))
				|| (!IsVectorParameter(InNode.PoleParameter)))
			{
				return FALSE;
			}
			break;
		case EAnimGraphNodeType::Curve:
			if ((InNode.CurveName.IsValid() == FALSE) || (InNode.CurveMode.Length() <= 0u)
				|| (!IsFloatParameter(InNode.CurveParameter)))
			{
				return FALSE;
			}
			if (InNode.CurveMode != EString("Sample"))
			{
				if (InNode.CurveMode != EString("Set"))
				{
					return FALSE;
				}
			}
			else if (InNode.CurveParameter.Length() <= 0u)
			{
				return FALSE;
			}
			break;
		case EAnimGraphNodeType::Retarget:
			if ((InNode.SourceAnimationAssetName.Length() <= 0u)
				|| (InNode.RetargetAssetName.Length() <= 0u) || (InNode.ClipName.Length() <= 0u))
			{
				return FALSE;
			}
			break;
		case EAnimGraphNodeType::RetargetPose:
			// The source skeleton may be left empty and resolved from the RetargetAsset.
			if (InNode.RetargetAssetName.Length() <= 0u)
			{
				return FALSE;
			}
			break;
		case EAnimGraphNodeType::MotionMatching:
			if ((InNode.MotionDatabaseName.Length() <= 0u)
				|| (!EMath::IsFinite(InNode.BlendTime)) || (InNode.BlendTime < 0.0f)
				|| (!EMath::IsFinite(InNode.SearchInterval)) || (InNode.SearchInterval <= 0.0f))
			{
				return FALSE;
			}
			break;
		default:
			return FALSE;
		}
		return TRUE;
	}

	BOOL32 EAnimGraph::IsVectorParameter(const EString& InName) const
	{
		if (InName.Length() <= 0u)
		{
			return TRUE;
		}
		const INT32 ParameterIndex = FindParameter(InName);
		return ((ParameterIndex >= 0)
			&& (Parameters[ParameterIndex].Type == EAnimParameterValueType::Vector)) ? TRUE : FALSE;
	}

	BOOL32 EAnimGraph::IsFloatParameter(const EString& InName) const
	{
		if (InName.Length() <= 0u)
		{
			return TRUE;
		}
		INT32 ParameterIndex = -1;
		if (!ParameterMapping.FindValue(InName, ParameterIndex))
		{
			return FALSE;
		}
		return ((Parameters[ParameterIndex].Type == EAnimParameterValueType::Float) ? TRUE : FALSE);
	}

}
