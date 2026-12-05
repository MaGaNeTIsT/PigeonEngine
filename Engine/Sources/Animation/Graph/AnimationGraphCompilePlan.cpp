#include <Animation/Graph/AnimationGraphCompilePlan.h>

namespace PigeonEngine
{

	namespace
	{
		struct FCompilePlanStackScope
		{
		public:
			FCompilePlanStackScope(TArray<const EAnimGraph*>& InStack, const EAnimGraph& InGraph)
				: Stack(InStack)
			{
				Stack.Add(&InGraph);
			}
			~FCompilePlanStackScope()
			{
				Stack.RemoveAt(Stack.Num() - 1);
			}
		private:
			TArray<const EAnimGraph*>& Stack;
		};

		EAnimGraphCompileNodeKind GetPlanNodeKind(const EAnimGraphNodeType InType)
		{
			switch (InType)
			{
			case EAnimGraphNodeType::Slot:
				return EAnimGraphCompileNodeKind::Slot;
			case EAnimGraphNodeType::TwoBoneIK:
				return EAnimGraphCompileNodeKind::TwoBoneIK;
			case EAnimGraphNodeType::FABRIK:
				return EAnimGraphCompileNodeKind::Fabrik;
			case EAnimGraphNodeType::Curve:
				return EAnimGraphCompileNodeKind::Curve;
			case EAnimGraphNodeType::Retarget:
				return EAnimGraphCompileNodeKind::Retarget;
			case EAnimGraphNodeType::RetargetPose:
				return EAnimGraphCompileNodeKind::RetargetPose;
			case EAnimGraphNodeType::MotionMatching:
				return EAnimGraphCompileNodeKind::MotionMatching;
			case EAnimGraphNodeType::StateMachine:
				return EAnimGraphCompileNodeKind::StateMachine;
			default:
				return EAnimGraphCompileNodeKind::Graph;
			}
		}
	}

	BOOL32 FAnimGraphCompilePlanBuilder::Build(const EAnimGraph* InGraph
		, FAnimGraphCompilePlan& OutPlan, EString& OutError)
	{
		OutPlan = FAnimGraphCompilePlan();
		OutError = EString();
		if (!InGraph)
		{
			OutError = EString("AnimGraph compile plan needs a graph.");
			return FALSE;
		}
		if (!InGraph->IsValid())
		{
			OutError = EString("AnimGraph is invalid: ") + InGraph->Name;
			return FALSE;
		}
		if ((InGraph->OutputNodeIndex < 0) || (InGraph->OutputNodeIndex >= InGraph->Nodes.Num()))
		{
			OutError = EString("AnimGraph has no output node: ") + InGraph->Name;
			return FALSE;
		}

		OutPlan.RootGraph = InGraph;
		TMap<EString, EString> RootParameterToPlanRoot;
		for (INT32 ParameterIndex = 0; ParameterIndex < InGraph->Parameters.Num(); ParameterIndex++)
		{
			const EString& ParameterName = InGraph->Parameters[ParameterIndex].Name;
			if (ParameterName.Length() > 0u)
			{
				RootParameterToPlanRoot.Add(ParameterName, ParameterName);
			}
		}

		TArray<const EAnimGraph*> Stack;
		INT32 OutputPlanIndex = -1;
		if (!Flatten(*InGraph, EString(), RootParameterToPlanRoot, Stack, OutPlan, OutputPlanIndex, OutError))
		{
			OutPlan.bValid = FALSE;
			OutPlan.Error = OutError;
			return FALSE;
		}
		if ((OutputPlanIndex < 0) || (OutputPlanIndex >= OutPlan.Nodes.Num()))
		{
			OutError = EString("AnimGraph output was not compiled: ") + InGraph->Name;
			OutPlan.bValid = FALSE;
			OutPlan.Error = OutError;
			return FALSE;
		}
		OutPlan.OutputNodePlanIndex = OutputPlanIndex;
		OutPlan.bValid = TRUE;
		return TRUE;
	}

	BOOL32 FAnimGraphCompilePlanBuilder::Flatten(const EAnimGraph& InGraph, const EString& InPrefix
		, const TMap<EString, EString>& InParameterToPlanRoot
		, TArray<const EAnimGraph*>& InOutStack
		, FAnimGraphCompilePlan& InOutPlan, INT32& OutOutputPlanIndex, EString& OutError)
	{
		OutOutputPlanIndex = -1;
		for (INT32 StackIndex = 0; StackIndex < InOutStack.Num(); StackIndex++)
		{
			if (InOutStack[StackIndex] == &InGraph)
			{
				OutError = EString("AnimGraph compile plan cycle: ") + InGraph.Name;
				return FALSE;
			}
		}
		if (InOutStack.Num() >= 16)
		{
			OutError = EString("AnimGraph compile plan depth exceeded: ") + InGraph.Name;
			return FALSE;
		}
		FCompilePlanStackScope StackScope(InOutStack, InGraph);

		if ((InGraph.OutputNodeIndex < 0) || (InGraph.OutputNodeIndex >= InGraph.Nodes.Num()))
		{
			OutError = EString("AnimGraph has no output node: ") + InGraph.Name;
			return FALSE;
		}

		FAnimGraphCompileScope Scope;
		Scope.GraphName = InGraph.Name;
		Scope.Prefix = InPrefix;
		Scope.ParameterToPlanRoot = InParameterToPlanRoot;
		const INT32 ScopeIndex = InOutPlan.Scopes.Num();
		InOutPlan.Scopes.Add(Scope);

		for (INT32 BindingIndex = 0; BindingIndex < InGraph.CurveBindings.Num(); BindingIndex++)
		{
			FAnimGraphCompileCurveBinding PlanBinding;
			PlanBinding.Binding = InGraph.CurveBindings[BindingIndex];
			PlanBinding.Binding.ParameterIndex = -1;
			PlanBinding.ScopeIndex = ScopeIndex;
			InOutPlan.CurveBindings.Add(PlanBinding);
		}

		TArray<INT32> NodePlanIndices;
		NodePlanIndices.SetNum(InGraph.Nodes.Num());
		for (INT32 NodeIndex = 0; NodeIndex < NodePlanIndices.Num(); NodeIndex++)
		{
			NodePlanIndices[NodeIndex] = -1;
		}

		for (INT32 OrderIndex = 0; OrderIndex < InGraph.NodeOrder.Num(); OrderIndex++)
		{
			const INT32 AssetNodeIndex = InGraph.NodeOrder[OrderIndex];
			if ((AssetNodeIndex < 0) || (AssetNodeIndex >= InGraph.Nodes.Num()))
			{
				OutError = EString("AnimGraph node order is invalid: ") + InGraph.Name;
				return FALSE;
			}
			const EAnimGraphNode& AssetNode = InGraph.Nodes[AssetNodeIndex];

			if (AssetNode.Type == EAnimGraphNodeType::SubGraph)
			{
				const EAnimGraph* ChildGraph = InGraph.FindSubGraph(AssetNode.SubGraphAssetName);
				if (ChildGraph)
				{
					TMap<EString, EString> ChildParameterToPlanRoot;
					if (!BuildChildParameterMap(InGraph, AssetNode, *ChildGraph
						, InParameterToPlanRoot, ChildParameterToPlanRoot, OutError))
					{
						return FALSE;
					}
					const EString ChildPrefix = InPrefix + AssetNode.Name + EString("/");
					INT32 ChildOutputPlanIndex = -1;
					if (!Flatten(*ChildGraph, ChildPrefix, ChildParameterToPlanRoot
						, InOutStack, InOutPlan, ChildOutputPlanIndex, OutError))
					{
						return FALSE;
					}
					NodePlanIndices[AssetNodeIndex] = ChildOutputPlanIndex;
					continue;
				}
				if (AssetNode.SubGraphAssetName.Length() <= 0u)
				{
					OutError = EString("AnimGraph SubGraph node has no target: ") + AssetNode.Name;
					return FALSE;
				}

				FAnimGraphCompilePlanNode PlanNode;
				PlanNode.Kind = EAnimGraphCompileNodeKind::ExternalSubGraph;
				PlanNode.Node = AssetNode;
				PlanNode.SourceGraph = &InGraph;
				PlanNode.ScopeIndex = ScopeIndex;
				const INT32 PlanIndex = InOutPlan.Nodes.Num();
				InOutPlan.Nodes.Add(PlanNode);
				InOutPlan.ExternalSubGraphs.Add(AssetNode.SubGraphAssetName);
				NodePlanIndices[AssetNodeIndex] = PlanIndex;
				continue;
			}

			FAnimGraphCompilePlanNode PlanNode;
			PlanNode.Kind = GetPlanNodeKind(AssetNode.Type);
			PlanNode.Node = AssetNode;
			PlanNode.SourceGraph = &InGraph;
			PlanNode.ScopeIndex = ScopeIndex;
			PlanNode.InputPlanIndices.SetNum(AssetNode.InputNodeIndices.Num());
			for (INT32 InputIndex = 0; InputIndex < AssetNode.InputNodeIndices.Num(); InputIndex++)
			{
				const INT32 InputAssetNodeIndex = AssetNode.InputNodeIndices[InputIndex];
				if ((InputAssetNodeIndex < 0) || (InputAssetNodeIndex >= NodePlanIndices.Num())
					|| (NodePlanIndices[InputAssetNodeIndex] < 0))
				{
					OutError = EString("AnimGraph input is not compiled before its consumer: ")
						+ AssetNode.Name + EString(" (") + InGraph.Name + EString(")");
					return FALSE;
				}
				PlanNode.InputPlanIndices[InputIndex] = NodePlanIndices[InputAssetNodeIndex];
			}
			NodePlanIndices[AssetNodeIndex] = InOutPlan.Nodes.Num();
			InOutPlan.Nodes.Add(PlanNode);
		}

		if ((InGraph.OutputNodeIndex < 0) || (InGraph.OutputNodeIndex >= NodePlanIndices.Num())
			|| (NodePlanIndices[InGraph.OutputNodeIndex] < 0))
		{
			OutError = EString("AnimGraph output node was not compiled: ") + InGraph.Name;
			return FALSE;
		}
		OutOutputPlanIndex = NodePlanIndices[InGraph.OutputNodeIndex];
		return TRUE;
	}

	BOOL32 FAnimGraphCompilePlanBuilder::BuildChildParameterMap(const EAnimGraph& InParentGraph
		, const EAnimGraphNode& InSubGraphNode, const EAnimGraph& InChildGraph
		, const TMap<EString, EString>& InParentToPlanRoot
		, TMap<EString, EString>& OutChildToPlanRoot, EString& OutError)
	{
		OutChildToPlanRoot.Empty();
		for (INT32 MappingIndex = 0; MappingIndex < InSubGraphNode.SubGraphParameterMap.Num(); MappingIndex++)
		{
			const FAnimGraphSubGraphParameter& Mapping = InSubGraphNode.SubGraphParameterMap[MappingIndex];
			if (InChildGraph.FindParameter(Mapping.ChildName) < 0)
			{
				OutError = EString("SubGraph parameter map names a missing child parameter: ")
					+ InSubGraphNode.Name + EString(".") + Mapping.ChildName;
				return FALSE;
			}
		}

		for (INT32 ParameterIndex = 0; ParameterIndex < InChildGraph.Parameters.Num(); ParameterIndex++)
		{
			const FAnimParameterInit& ChildParameter = InChildGraph.Parameters[ParameterIndex];
			if (ChildParameter.Name.Length() <= 0u)
			{
				continue;
			}
			EString ParentName = ChildParameter.Name;
			for (INT32 MappingIndex = 0; MappingIndex < InSubGraphNode.SubGraphParameterMap.Num(); MappingIndex++)
			{
				const FAnimGraphSubGraphParameter& Mapping = InSubGraphNode.SubGraphParameterMap[MappingIndex];
				if (Mapping.ChildName == ChildParameter.Name)
				{
					ParentName = Mapping.ParentName;
					break;
				}
			}
			const INT32 ParentParameterIndex = InParentGraph.FindParameter(ParentName);
			if (ParentParameterIndex < 0)
			{
				OutError = EString("SubGraph parameter is missing in parent: ")
					+ ChildParameter.Name + EString(" -> ") + ParentName
					+ EString(" (") + InSubGraphNode.Name + EString(")");
				return FALSE;
			}
			if (InParentGraph.Parameters[ParentParameterIndex].Type != ChildParameter.Type)
			{
				OutError = EString("SubGraph parameter type mismatch: ")
					+ ChildParameter.Name + EString(" -> ") + ParentName
					+ EString(" (") + InSubGraphNode.Name + EString(")");
				return FALSE;
			}
			const EString* PlanRootName = InParentToPlanRoot.FindValueAsPtr(ParentName);
			if (!PlanRootName)
			{
				OutError = EString("SubGraph parameter is missing in the plan root: ")
					+ ParentName + EString(" (") + InSubGraphNode.Name + EString(")");
				return FALSE;
			}
			OutChildToPlanRoot.Add(ChildParameter.Name, *PlanRootName);
		}
		return TRUE;
	}

}

