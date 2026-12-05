#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>

#include <Animation/Core/AnimationParameters.h>
#include <Animation/Core/AnimationTypes.h>

namespace PigeonEngine
{

	class EAnimStateMachine;

	/*
	* The node set the data-driven graph supports. Sequence/BlendSpace start a pose;
	* BlendList/Layer/Additive/AimOffset deform it; Output selects the graph result.
	*
	* Layer and Additive own their source clip (plus Additive's reference clip), so the graph
	* author wires one base input instead of separate sequence + apply nodes. This keeps the
	* JSON small and matches the fixed pipeline's stages.
	*/
	enum class EAnimGraphNodeType : UINT8
	{
		Sequence = 0,
		BlendList,
		BlendSpace,
		Layer,
		Additive,
		AimOffset,
		Output,
		// Cross-frame pose cache. Save copies its input into the named cache and passes the
		// pose through; Restore outputs the cache from a previous evaluation (or the bind pose
		// while the cache is still empty). Both compile even when they are not on the path to
		// Output, so a branch can be evaluated only for its side effect.
		CachedPoseSave,
		CachedPoseRestore,
		StateMachine,
		SubGraph,
		Slot,
		TwoBoneIK,
		Curve,
		// Source node: samples a clip on another skeleton and retargets it into the graph's
		// target skeleton. It has no pose input; ClipName/LoopMode/PlayRate are reused.
		Retarget,
		// Pose-input source node: retargets a full source-skeleton pose supplied through
		// FAnimGraphExternalContext by the instance. It has no clip and no graph pose input.
		RetargetPose,
		// Motion Matching source node: reads a future trajectory from the external context,
		// searches a MotionDatabase and plays/crossfades the selected clip frame.
		MotionMatching,
		// Arbitrary parent-chain IK. BoneName is the end effector, ChainLength includes the
		// end joint (2-16); target/pole are component-local vector parameters.
		FABRIK,
		Count
	};

	/*
	* A named pose float curve drives a float graph parameter. The binding is applied after
	* the graph pose is evaluated, so the parameter reaches the nodes on the next update.
	* This lets authored clips own values such as aim, lean or additive strength without
	* gameplay code polling curves.
	*/
	struct EAnimGraphCurveBinding
	{
	public:
		EString	ParameterName;
		EString	CurveName;
		FLOAT	Scale = 1.0f;
		FLOAT	Offset = 0.0f;
		INT32	ParameterIndex = -1;
	};

	struct FAnimGraphSubGraphParameter
	{
	public:
		EString ChildName;
		EString ParentName;
	};

	struct EAnimGraphNode
	{
	public:
		EString				Name;
		EAnimGraphNodeType	Type = EAnimGraphNodeType::Sequence;
		// Input node names from JSON; InputNodeIndices is the compiled form.
		TArray<EString>		InputNames;
		TArray<INT32>		InputNodeIndices;

		// Sequence, Layer and Additive source clip.
		EString				ClipName;
		// Optional animation asset the clip resolves against. Empty means the graph's
		// Animation asset, so one graph can mix clips from several FBX assets.
		EString				AnimationAssetName;
		EAnimationLoopMode	LoopMode = ANIMATION_LOOP_REPEAT;
		FLOAT				PlayRate = 1.0f;

		// BlendList/Layer/Additive/AimOffset blend weight. A non-empty parameter name
		// overrides the constant each frame.
		FLOAT				Weight = 1.0f;
		EString				WeightParameter;
		// BlendList N-input mode: one weight (and optional float parameter) per input. When both
		// arrays are empty, exactly two inputs keep the legacy scalar Weight/WeightParameter path.
		TArray<FLOAT>		InputWeights;
		TArray<EString>		InputWeightParameters;
		// BlendList only: a discrete weight change decays the outgoing pose offset instead
		// of blending linearly. BlendTime is the decay duration (seconds). For N inputs the
		// transition is applied to the full weighted output; true per-input inertia is still
		// future work. Continuous weights should use BlendSpace.
		BOOL32				bBlendListInertialization = FALSE;
		// BlendList only: seek time-based inputs to the highest-weight input's normalized phase.
		// Unsupported inputs (curves, IK, nested graphs) are skipped.
		BOOL32				bBlendListPhaseSync = FALSE;

		// BlendSpace node.
		EString				BlendSpaceName;
		FLOAT				SampleX = 0.0f;
		FLOAT				SampleY = 0.0f;
		EString				SampleXParameter;
		EString				SampleYParameter;
		// Graph-only sample inertia: weight changes decay from the previous blended pose instead
		// of snapping. BlendTime is the decay duration. The component's direct BlendSpace path
		// remains linear because it has no graph pose-slot history.
		BOOL32				bBlendSpaceInertialization = FALSE;

		// Layer/Additive bone mask; an empty list means the full body.
		TArray<EString>		BoneMask;

		// Additive reference clip; empty means the skeleton bind pose.
		EString				ReferenceClipName;
		// When true, the additive reference clip is sampled at the same time as the source
		// clip instead of the default static time-0 reference pose.
		BOOL32				bSyncReference = FALSE;

		// CachedPoseSave/Restore cache key; empty means the node name.
		EString				CacheName;

		// StateMachine node: legacy state machine asset resolved as a nested controller.
		EString				StateMachineAssetName;

		// SubGraph node: another AnimGraph asset compiled inline into the same runtime/evaluation
		// order. Each child parameter maps to a parent parameter (empty map = same name).
		EString				SubGraphAssetName;
		TArray<FAnimGraphSubGraphParameter> SubGraphParameterMap;

		// Slot node: optional slot-name filter; an empty name applies the whole montage stack.
		EString				SlotName;

		// Curve node. Sample reads the input pose curve and writes Parameter; Set writes the
		// output pose curve from Parameter (or CurveValue when no parameter is named).
		EString				CurveName;
		EString				CurveParameter;
		EString				CurveMode;
		FLOAT				CurveValue = 0.0f;
		FLOAT				CurveScale = 1.0f;
		FLOAT				CurveOffset = 0.0f;

		// TwoBoneIK/FABRIK nodes: end bone + vector parameters (component-local target/pole).
		// Empty bone/parameters fall back to the component's fixed two-bone settings for
		// TwoBoneIK; FABRIK requires an authored chain and parameters.
		EString				TargetParameter;
		EString				PoleParameter;
		INT32				FabrikIterations = 8;
		FLOAT				FabrikTolerance = 1.0f;

		// Retarget/RetargetPose node: a RetargetAsset maps SourceSkeletonName to the graph
		// skeleton. Retarget supplies its own source clip through SourceAnimationAssetName;
		// RetargetPose has no clip and reads a full source-skeleton pose injected by the
		// instance. The fields are kept separate from the generic AnimationAssetName so a
		// graph can mix retargeted and native clips.
		EString				SourceSkeletonName;
		EString				SourceAnimationAssetName;
		EString				RetargetAssetName;

		// MotionMatching node.
		EString				MotionDatabaseName;
		FLOAT				BlendTime = 0.2f;
		FLOAT				SearchInterval = 0.1f;
		BOOL32				bMotionMatchingDebugLog = FALSE;

		// AimOffset node.
		EString				BoneName;
		INT32				ChainLength = 2;
		FLOAT				Yaw = 0.0f;
		FLOAT				Pitch = 0.0f;
		EString				YawParameter;
		EString				PitchParameter;
	};

	/*
	* The parsed, runtime form of an AnimGraph asset.
	*
	* RebuildMappings turns names into indices, resolves inputs, validates per-type fields and
	* parameter references, and produces a topological NodeOrder. The runtime then compiles
	* one FAnimNode_Graph per asset node in that order.
	*/
	class EAnimGraph : public EObjectBase, public EResourceInterface
	{
		CLASS_VIRTUAL_NOCOPY_BODY(EAnimGraph)

	public:
		virtual BOOL32	IsResourceValid() const override;
		virtual BOOL32	InitResource() override;
		virtual void	ReleaseResource() override;

	public:
		EString						Name;
		EString						SkeletonName;
		// The animation asset the sequence/layer/additive clips resolve against. It is a
		// compatibility hint; the component's bound animation asset is the actual source.
		EString						AnimationAssetName;
		TArray<FAnimParameterInit>	Parameters;
		TArray<EAnimGraphCurveBinding>	CurveBindings;
		TArray<EAnimGraphNode>		Nodes;
		TArray<INT32>				NodeOrder;
		INT32						OutputNodeIndex = -1;
		TMap<EString, INT32>		NodeMapping;
		TMap<EString, INT32>		ParameterMapping;
		// Named graphs and state machines authored in the same asset. References resolve here
		// first and then, for graphs only, in the external AnimGraph asset cache.
		TArray<TUniquePtr<EAnimGraph>>			SubGraphs;
		TMap<EString, EAnimGraph*>				SubGraphMapping;
		TArray<TUniquePtr<EAnimStateMachine>>	StateMachines;
		TMap<EString, EAnimStateMachine*>		StateMachineMapping;
		EString						SourceJson;

	public:
		void	Reset();
		// Populates name lookups without validating the graph (editor loose drafts).
		void	BuildIndexMaps();
		BOOL32	RebuildMappings();
		BOOL32	IsValid() const;
		PE_NODISCARD INT32 FindNode(const EString& InName) const;
		PE_NODISCARD INT32 FindParameter(const EString& InName) const;
		PE_NODISCARD EAnimGraph* FindSubGraph(const EString& InName);
		PE_NODISCARD const EAnimGraph* FindSubGraph(const EString& InName) const;
		PE_NODISCARD EAnimStateMachine* FindStateMachine(const EString& InName);
		PE_NODISCARD const EAnimStateMachine* FindStateMachine(const EString& InName) const;

	private:
		BOOL32	BuildNodeOrder(INT32 InNodeIndex, TArray<UINT8>& InOutStates, TArray<INT32>& OutOrder) const;
		BOOL32	ValidateNode(const EAnimGraphNode& InNode) const;
		PE_NODISCARD BOOL32 IsFloatParameter(const EString& InName) const;
		PE_NODISCARD BOOL32 IsVectorParameter(const EString& InName) const;
	};

}
