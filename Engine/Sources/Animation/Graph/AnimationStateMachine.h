#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>

#include <Animation/Core/AnimationTypes.h>
#include <Animation/Core/AnimationParameters.h>

namespace PigeonEngine
{

	struct EAnimStateMachineState;

	/*
	* The playback target a state machine drives.
	*
	* EAnimInstance implements it over the base ClipPlayer for clip-only machines; the state
	* machine node implements it with per-state players when a state references a graph, so
	* clip and subgraph states can crossfade. A test or editor preview can implement it
	* without a component/asset.
	*/
	class IAnimStateMachinePlayback
	{
	public:
		virtual ~IAnimStateMachinePlayback() = default;
		// Same meaning as the old GetSkeletalMeshComponent() != nullptr gate.
		virtual BOOL32 IsPlaybackReady() const = 0;
		virtual BOOL32 PlayState(const EAnimStateMachineState& InState, FLOAT InBlendSeconds) = 0;
		/*
		* Duration of the currently playing source clip in state time, i.e. clip seconds
		* divided by the absolute play rate. Returns 0 when the state has no clip (for example
		* a graph state). A transition that opts into source-duration min time uses this value;
		* zero falls back to its authored MinTime.
		*/
		virtual FLOAT GetStateClipDurationSeconds() const = 0;
	};

	enum EAnimStateMachineParameterType : UINT8
	{
		ANIM_PARAM_FLOAT	= 0,
		ANIM_PARAM_BOOL		= 1,
		ANIM_PARAM_TRIGGER	= 2,
		ANIM_PARAM_COUNT
	};

	enum EAnimStateMachineCompareType : UINT8
	{
		ANIM_COMPARE_GREATER		= 0,
		ANIM_COMPARE_GREATER_EQUAL	= 1,
		ANIM_COMPARE_LESS			= 2,
		ANIM_COMPARE_LESS_EQUAL		= 3,
		ANIM_COMPARE_EQUAL			= 4,
		ANIM_COMPARE_NOT_EQUAL		= 5,
		ANIM_COMPARE_TRIGGER		= 6,
		ANIM_COMPARE_COUNT
	};

	struct EAnimStateMachineParameter
	{
		EString							Name;
		EAnimStateMachineParameterType	Type = ANIM_PARAM_FLOAT;
		FLOAT							DefaultFloat = 0.0f;
		BOOL32							DefaultBool = FALSE;
	};

	struct EAnimStateMachineState
	{
		EString					Name;
		// A state plays either one clip from the machine's animation asset or a whole graph.
		// When a machine has any graph state the state machine node owns the pose and advances
		// per-state players, so transitions crossfade between clips and graphs uniformly.
		EString					ClipName;
		// Optional animation asset for this state's clip. Empty uses the machine/component
		// animation asset. A machine with any per-state asset uses per-state players/bindings
		// even when no graph state is present.
		EString					AnimationAssetName;
		EString					AnimGraphName;
		EAnimationLoopMode		LoopMode = ANIMATION_LOOP_REPEAT;
		FLOAT					PlayRate = 1.0f;
		FLOAT					BlendSeconds = 0.2f;
	};

	struct EAnimStateMachineCondition
	{
		INT32							ParameterIndex = -1;
		EAnimStateMachineCompareType	Compare = ANIM_COMPARE_GREATER;
		FLOAT							Value = 0.0f;
	};

	struct EAnimStateMachineTransition
	{
		// -1 means the transition can start from any state.
		INT32								FromStateIndex = -1;
		INT32								ToStateIndex = -1;
		TArray<EAnimStateMachineCondition>	Conditions;
		FLOAT								BlendSeconds = 0.2f;
		// TRUE when Blend was explicitly authored; otherwise the destination state's
		// BlendSeconds is used as the default transition duration.
		BOOL32							bHasBlendSeconds = TRUE;
		FLOAT								MinTimeInState = 0.0f;
		// TRUE: use the source state's current clip duration as the minimum time. MinTimeInState
		// stays as the fallback when the state has no clip (e.g. a graph-only state).
		BOOL32								bUseSourceClipDuration = FALSE;
		INT32								Priority = 0;
		BOOL32								bCanTransitionToSelf = FALSE;
	};

	/*
	* The parsed, runtime form of a state machine asset. The JSON text is the authoring
	* source; this object is the compiled graph with name lookups and indices ready, so
	* playback does not parse strings.
	*/
	class EAnimStateMachine : public EObjectBase, public EResourceInterface
	{
		CLASS_VIRTUAL_NOCOPY_BODY(EAnimStateMachine)

	public:
		virtual BOOL32	IsResourceValid() const override;
		virtual BOOL32	InitResource() override;
		virtual void	ReleaseResource() override;

	public:
		EString								Name;
		EString								SkeletonName;
		EString								AnimationAssetName;
		EString								SourceJson;
		// Pose-velocity inertialization for per-state graph transitions. Default off for
		// compatibility; authoring JSON can opt in.
		BOOL32								bInertializationEnabled = FALSE;
		TArray<EAnimStateMachineParameter>	Parameters;
		TArray<EAnimStateMachineState>		States;
		TArray<EAnimStateMachineTransition>	Transitions;
		INT32								EntryStateIndex = -1;
		TMap<EString, INT32>				ParameterMapping;
		TMap<EString, INT32>				StateMapping;

	public:
		void Reset();
		BOOL32 RebuildMappings();
		BOOL32 IsValid() const;
		PE_NODISCARD INT32 FindState(const EString& InName) const;
		PE_NODISCARD INT32 FindParameter(const EString& InName) const;
	};

	/*
	* Per-character runtime state for one state machine. Parameters are copied from the
	* machine's defaults on SetMachine; EnterState calls the playback interface with the
	* state so the owner decides whether it drives the base ClipPlayer or its own per-state
	* players.
	*/
	class EAnimStateMachineInstance
	{
	public:
		/*
		* Parameters live in the owner's shared block so the graph, gameplay and the state
		* machine read the same values by compiled index. InAdditionalParameters are appended
		* after the machine's own parameters (graph-state parameters); duplicate names keep the
		* machine's declaration, so existing condition indices never move. InParameterNameMap
		* optionally renames parameters into the owner's block (flattened SubGraph nodes).
		*/
		BOOL32 SetMachine(const EAnimStateMachine* InMachine, FAnimParameterBlock& InOutParameters
			, const TArray<FAnimParameterInit>* InAdditionalParameters = nullptr
			, BOOL32 bInInitializeParameters = TRUE
			, const TMap<EString, EString>* InParameterNameMap = nullptr);
		void Clear();
		PE_NODISCARD const EAnimStateMachine* GetMachine() const;
		PE_NODISCARD INT32 GetCurrentStateIndex() const;
		PE_NODISCARD FLOAT GetTimeInState() const;
		PE_NODISCARD FAnimParameterBlock* GetParameters() const;

		void SetFloat(const EString& InName, FLOAT InValue);
		void SetBool(const EString& InName, BOOL32 InValue);
		void SetTrigger(const EString& InName);
		PE_NODISCARD FLOAT GetFloat(const EString& InName) const;
		PE_NODISCARD BOOL32 GetBool(const EString& InName) const;

		/*
		* Advances the state machine and enters a state when a transition fires. The caller
		* runs this before advancing the clip player, so a transition started here is sampled
		* in the same frame.
		*/
		BOOL32 Update(IAnimStateMachinePlayback& InPlayback, FLOAT InDeltaSeconds);

	private:
		BOOL32 EnterState(IAnimStateMachinePlayback& InPlayback, INT32 InStateIndex, FLOAT InBlendSeconds);
		PE_NODISCARD BOOL32 EvaluateCondition(const EAnimStateMachineCondition& InCondition) const;
		PE_NODISCARD BOOL32 EvaluateTransition(const EAnimStateMachineTransition& InTransition) const;
		void ConsumeTriggers(const EAnimStateMachineTransition& InTransition);

	private:
		const EAnimStateMachine*	Machine = nullptr;
		FAnimParameterBlock*		Parameters = nullptr;
		// Machine-local parameter index -> shared block index. The block may already be
		// initialized by a root graph, so the machine's parameters are not necessarily a prefix.
		TArray<INT32>				ParameterBlockIndices;
		INT32						CurrentStateIndex = -1;
		FLOAT						TimeInState = 0.0f;
		BOOL32						bEntryPending = FALSE;
		// Missing-clip failures are a configuration error; warn once instead of every frame.
		BOOL32						bEnterStateFailureLogged = FALSE;
	};

}
