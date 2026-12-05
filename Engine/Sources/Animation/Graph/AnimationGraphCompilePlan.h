#pragma once

#include <Animation/Graph/AnimGraph.h>

namespace PigeonEngine
{

	/*
	* Immutable, game-thread-independent description of one compiled AnimGraph.
	*
	* The plan builder only reads the parsed EAnimGraph tree: it flattens inline SubGraphs,
	* resolves input edges to plan indices and records the parameter scope of every source
	* graph. Asset loading, skeleton binding, pose allocation and node Configure still happen
	* on the game thread in FAnimGraphRuntime::CompilePlan; external SubGraphs stay as
	* placeholders and are resolved recursively by the runtime.
	*/
	enum class EAnimGraphCompileNodeKind : UINT8
	{
		Graph = 0,
		Slot,
		TwoBoneIK,
		Fabrik,
		Curve,
		Retarget,
		RetargetPose,
		MotionMatching,
		StateMachine,
		ExternalSubGraph
	};

	struct FAnimGraphCompileScope
	{
	public:
		EString					GraphName;
		// Prefix relative to the plan root. Nested inline SubGraphs concatenate their node
		// names with '/', matching the runtime CachedPose and node-name convention.
		EString					Prefix;
		// Source-graph parameter name -> plan-root parameter name.
		TMap<EString, EString>	ParameterToPlanRoot;
	};

	struct FAnimGraphCompilePlanNode
	{
	public:
		EAnimGraphCompileNodeKind	Kind = EAnimGraphCompileNodeKind::Graph;
		EAnimGraphNode				Node;
		// Non-owning; the plan is cached only while the owning EAnimGraph is alive.
		const EAnimGraph*			SourceGraph = nullptr;
		INT32						ScopeIndex = -1;
		TArray<INT32>				InputPlanIndices;
	};

	struct FAnimGraphCompileCurveBinding
	{
	public:
		EAnimGraphCurveBinding	Binding;
		INT32					ScopeIndex = -1;
	};

	struct FAnimGraphCompilePlan
	{
	public:
		BOOL32									bValid = FALSE;
		EString									Error;
		const EAnimGraph*						RootGraph = nullptr;
		TArray<FAnimGraphCompileScope>			Scopes;
		TArray<FAnimGraphCompilePlanNode>		Nodes;
		TArray<FAnimGraphCompileCurveBinding>	CurveBindings;
		INT32									OutputNodePlanIndex = -1;
		TArray<EString>							ExternalSubGraphs;
	};

	class FAnimGraphCompilePlanBuilder
	{
	public:
		// Pure graph-structure build. Safe to call on the compile-service worker; it never
		// touches the asset managers, skeleton binding or the runtime parameter block.
		static BOOL32 Build(const EAnimGraph* InGraph, FAnimGraphCompilePlan& OutPlan, EString& OutError);

	private:
		static BOOL32 Flatten(const EAnimGraph& InGraph, const EString& InPrefix
			, const TMap<EString, EString>& InParameterToPlanRoot
			, TArray<const EAnimGraph*>& InOutStack
			, FAnimGraphCompilePlan& InOutPlan, INT32& OutOutputPlanIndex, EString& OutError);
		static BOOL32 BuildChildParameterMap(const EAnimGraph& InParentGraph, const EAnimGraphNode& InSubGraphNode
			, const EAnimGraph& InChildGraph, const TMap<EString, EString>& InParentToPlanRoot
			, TMap<EString, EString>& OutChildToPlanRoot, EString& OutError);
	};

}

