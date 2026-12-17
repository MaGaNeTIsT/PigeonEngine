#include <Animation/Graph/AnimationStateMachine.h>

#include <Development/EditorLogManager.h>

namespace PigeonEngine
{

	EAnimStateMachine::EAnimStateMachine()
	{
	}

	EAnimStateMachine::~EAnimStateMachine()
	{
	}

	BOOL32 EAnimStateMachine::IsResourceValid() const
	{
		return IsValid();
	}

	BOOL32 EAnimStateMachine::InitResource()
	{
		return TRUE;
	}

	void EAnimStateMachine::ReleaseResource()
	{
		Reset();
	}

	void EAnimStateMachine::Reset()
	{
		Name = EString();
		SkeletonName = EString();
		AnimationAssetName = EString();
		SourceJson = EString();
		bInertializationEnabled = FALSE;
		Parameters.Empty();
		States.Empty();
		Transitions.Empty();
		EntryStateIndex = -1;
		ParameterMapping.Empty();
		StateMapping.Empty();
	}

	BOOL32 EAnimStateMachine::RebuildMappings()
	{
		ParameterMapping.Empty();
		StateMapping.Empty();

		for (INT32 ParameterIndex = 0; ParameterIndex < Parameters.Num(); ParameterIndex++)
		{
			const EString& ParameterName = Parameters[ParameterIndex].Name;
			if ((ParameterName.Length() <= 0u) || (ParameterMapping.ContainsKey(ParameterName)))
			{
				return FALSE;
			}
			ParameterMapping.Add(ParameterName, ParameterIndex);
		}

		for (INT32 StateIndex = 0; StateIndex < States.Num(); StateIndex++)
		{
			const EString& StateName = States[StateIndex].Name;
			if ((StateName.Length() <= 0u) || (StateMapping.ContainsKey(StateName)))
			{
				return FALSE;
			}
			StateMapping.Add(StateName, StateIndex);
		}
		return TRUE;
	}

	BOOL32 EAnimStateMachine::IsValid() const
	{
		if ((States.Num() <= 0) || (EntryStateIndex < 0) || (EntryStateIndex >= States.Num()))
		{
			return FALSE;
		}
		if ((StateMapping.Num() != States.Num()) || (ParameterMapping.Num() != Parameters.Num()))
		{
			return FALSE;
		}
		for (INT32 StateIndex = 0; StateIndex < States.Num(); StateIndex++)
		{
			if ((States[StateIndex].ClipName.Length() <= 0u)
				&& (States[StateIndex].AnimGraphName.Length() <= 0u))
			{
				return FALSE;
			}
			if ((!EMath::IsFinite(States[StateIndex].PlayRate))
				|| (States[StateIndex].PlayRate < 0.0f)
				|| (!EMath::IsFinite(States[StateIndex].BlendSeconds))
				|| (States[StateIndex].BlendSeconds < 0.0f))
			{
				return FALSE;
			}
		}
		for (INT32 TransitionIndex = 0; TransitionIndex < Transitions.Num(); TransitionIndex++)
		{
			const EAnimStateMachineTransition& Transition = Transitions[TransitionIndex];
			if ((Transition.FromStateIndex < -1) || (Transition.FromStateIndex >= States.Num()))
			{
				return FALSE;
			}
			if ((Transition.ToStateIndex < 0) || (Transition.ToStateIndex >= States.Num()))
			{
				return FALSE;
			}
			if ((!EMath::IsFinite(Transition.BlendSeconds)) || (Transition.BlendSeconds < 0.0f)
				|| (!EMath::IsFinite(Transition.MinTimeInState)) || (Transition.MinTimeInState < 0.0f))
			{
				return FALSE;
			}
			for (INT32 ConditionIndex = 0; ConditionIndex < Transition.Conditions.Num(); ConditionIndex++)
			{
				const EAnimStateMachineCondition& Condition = Transition.Conditions[ConditionIndex];
				if ((Condition.ParameterIndex < 0) || (Condition.ParameterIndex >= Parameters.Num())
					|| (!EMath::IsFinite(Condition.Value))
					|| (static_cast<UINT8>(Condition.Compare) >= static_cast<UINT8>(EAnimStateMachineCompareType::ANIM_COMPARE_COUNT)))
				{
					return FALSE;
				}
				const EAnimStateMachineParameterType ParameterType = Parameters[Condition.ParameterIndex].Type;
				if (Condition.Compare == EAnimStateMachineCompareType::ANIM_COMPARE_TRIGGER)
				{
					if (ParameterType != EAnimStateMachineParameterType::ANIM_PARAM_TRIGGER)
					{
						return FALSE;
					}
				}
				else
				{
					if (ParameterType == EAnimStateMachineParameterType::ANIM_PARAM_TRIGGER)
					{
						return FALSE;
					}
					if ((ParameterType == EAnimStateMachineParameterType::ANIM_PARAM_BOOL)
						&& (Condition.Compare != EAnimStateMachineCompareType::ANIM_COMPARE_EQUAL)
						&& (Condition.Compare != EAnimStateMachineCompareType::ANIM_COMPARE_NOT_EQUAL))
					{
						// bool has no ordering; only equality is meaningful.
						return FALSE;
					}
				}
			}
		}
		return TRUE;
	}

	INT32 EAnimStateMachine::FindState(const EString& InName) const
	{
		INT32 Result = -1;
		StateMapping.FindValue(InName, Result);
		return Result;
	}

	INT32 EAnimStateMachine::FindParameter(const EString& InName) const
	{
		INT32 Result = -1;
		ParameterMapping.FindValue(InName, Result);
		return Result;
	}

	BOOL32 EAnimStateMachineInstance::SetMachine(const EAnimStateMachine* InMachine, FAnimParameterBlock& InOutParameters
		, const TArray<FAnimParameterInit>* InAdditionalParameters, BOOL32 bInInitializeParameters
		, const TMap<EString, EString>* InParameterNameMap)
	{
		Clear();
		if ((!InMachine) || (!InMachine->IsValid()))
		{
			return FALSE;
		}

		Machine = InMachine;
		auto MapParameterName = [InParameterNameMap](const EString& InName) -> EString
		{
			if (InParameterNameMap)
			{
				if (const EString* MappedName = InParameterNameMap->FindValueAsPtr(InName))
				{
					return *MappedName;
				}
			}
			return InName;
		};
		TArray<FAnimParameterInit> MachineParameterInits;
		MachineParameterInits.SetNum(Machine->Parameters.Num());
		for (INT32 ParameterIndex = 0; ParameterIndex < Machine->Parameters.Num(); ParameterIndex++)
		{
			const EAnimStateMachineParameter& Parameter = Machine->Parameters[ParameterIndex];
			FAnimParameterInit& Init = MachineParameterInits[ParameterIndex];
			Init.Name = MapParameterName(Parameter.Name);
			Init.Type = ((Parameter.Type == ANIM_PARAM_FLOAT) ? EAnimParameterValueType::Float
				: ((Parameter.Type == ANIM_PARAM_BOOL) ? EAnimParameterValueType::Bool : EAnimParameterValueType::Trigger));
			Init.DefaultFloat = Parameter.DefaultFloat;
			Init.DefaultBool = Parameter.DefaultBool;
		}

		if (bInInitializeParameters != FALSE)
		{
			TArray<FAnimParameterInit> ParameterInits = MachineParameterInits;
			TMap<EString, EAnimParameterValueType> SeenParameters;
			for (INT32 ParameterIndex = 0; ParameterIndex < ParameterInits.Num(); ParameterIndex++)
			{
				if (ParameterInits[ParameterIndex].Name.Length() > 0u)
				{
					SeenParameters.Add(ParameterInits[ParameterIndex].Name, ParameterInits[ParameterIndex].Type);
				}
			}
			if (InAdditionalParameters)
			{
				for (INT32 ParameterIndex = 0; ParameterIndex < InAdditionalParameters->Num(); ParameterIndex++)
				{
					FAnimParameterInit Parameter = (*InAdditionalParameters)[ParameterIndex];
					Parameter.Name = MapParameterName(Parameter.Name);
					if ((Parameter.Name.Length() <= 0u) || (SeenParameters.ContainsKey(Parameter.Name)))
					{
						continue;
					}
					SeenParameters.Add(Parameter.Name, Parameter.Type);
					ParameterInits.Add(Parameter);
				}
			}
			InOutParameters.Initialize(ParameterInits);
		}
		else
		{
			// A root graph already initialized the block. Add only declarations it does not
			// provide yet; existing values and indices stay untouched.
			TArray<FAnimParameterInit> MissingParameters;
			TMap<EString, BOOL32> SeenNames;
			for (INT32 ParameterIndex = 0; ParameterIndex < MachineParameterInits.Num(); ParameterIndex++)
			{
				const FAnimParameterInit& Parameter = MachineParameterInits[ParameterIndex];
				if ((Parameter.Name.Length() > 0u) && (InOutParameters.FindIndex(Parameter.Name) < 0)
					&& (!SeenNames.ContainsKey(Parameter.Name)))
				{
					SeenNames.Add(Parameter.Name, TRUE);
					MissingParameters.Add(Parameter);
				}
			}
			if (InAdditionalParameters)
			{
				for (INT32 ParameterIndex = 0; ParameterIndex < InAdditionalParameters->Num(); ParameterIndex++)
				{
					FAnimParameterInit Parameter = (*InAdditionalParameters)[ParameterIndex];
					Parameter.Name = MapParameterName(Parameter.Name);
					if ((Parameter.Name.Length() > 0u) && (InOutParameters.FindIndex(Parameter.Name) < 0)
						&& (!SeenNames.ContainsKey(Parameter.Name)))
					{
						SeenNames.Add(Parameter.Name, TRUE);
						MissingParameters.Add(Parameter);
					}
				}
			}
			if (MissingParameters.Num() > 0)
			{
				InOutParameters.AppendParameters(MissingParameters);
			}
		}

		ParameterBlockIndices.SetNum(Machine->Parameters.Num());
		for (INT32 ParameterIndex = 0; ParameterIndex < Machine->Parameters.Num(); ParameterIndex++)
		{
			ParameterBlockIndices[ParameterIndex] = InOutParameters.FindIndex(
				MapParameterName(Machine->Parameters[ParameterIndex].Name));
		}
		Parameters = &InOutParameters;
		CurrentStateIndex = -1;
		TimeInState = 0.0f;
		bEntryPending = TRUE;
		bEnterStateFailureLogged = FALSE;
		return TRUE;
	}

	void EAnimStateMachineInstance::Clear()
	{
		Machine = nullptr;
		Parameters = nullptr;
		ParameterBlockIndices.Empty();
		CurrentStateIndex = -1;
		TimeInState = 0.0f;
		bEntryPending = FALSE;
		bEnterStateFailureLogged = FALSE;
	}

	const EAnimStateMachine* EAnimStateMachineInstance::GetMachine() const
	{
		return Machine;
	}

	INT32 EAnimStateMachineInstance::GetCurrentStateIndex() const
	{
		return CurrentStateIndex;
	}

	FLOAT EAnimStateMachineInstance::GetTimeInState() const
	{
		return TimeInState;
	}

	FAnimParameterBlock* EAnimStateMachineInstance::GetParameters() const
	{
		return Parameters;
	}

	void EAnimStateMachineInstance::SetFloat(const EString& InName, FLOAT InValue)
	{
		if (Parameters)
		{
			Parameters->SetFloat(InName, InValue);
		}
	}

	void EAnimStateMachineInstance::SetBool(const EString& InName, BOOL32 InValue)
	{
		if (Parameters)
		{
			Parameters->SetBool(InName, InValue);
		}
	}

	void EAnimStateMachineInstance::SetTrigger(const EString& InName)
	{
		if (Parameters)
		{
			Parameters->SetTrigger(InName);
		}
	}

	FLOAT EAnimStateMachineInstance::GetFloat(const EString& InName) const
	{
		if (!Parameters)
		{
			return 0.0f;
		}
		return Parameters->GetFloat(Parameters->FindIndex(InName));
	}

	BOOL32 EAnimStateMachineInstance::GetBool(const EString& InName) const
	{
		if (!Parameters)
		{
			return FALSE;
		}
		return Parameters->GetBool(Parameters->FindIndex(InName));
	}

	BOOL32 EAnimStateMachineInstance::Update(IAnimStateMachinePlayback& InPlayback, FLOAT InDeltaSeconds)
	{
		if ((!Machine) || (!Machine->IsValid()) || (!InPlayback.IsPlaybackReady()))
		{
			return FALSE;
		}

		if (bEntryPending)
		{
			if (EnterState(InPlayback, Machine->EntryStateIndex, 0.0f))
			{
				bEntryPending = FALSE;
				bEnterStateFailureLogged = FALSE;
				CurrentStateIndex = Machine->EntryStateIndex;
				TimeInState = 0.0f;
				return TRUE;
			}
			if (!bEnterStateFailureLogged)
			{
				PE_LOG_WARN(EString("State machine '") + Machine->Name + EString("' could not enter its entry state."));
				bEnterStateFailureLogged = TRUE;
			}
			return FALSE;
		}

		TimeInState += InDeltaSeconds;

		const EAnimStateMachineTransition* BestTransition = nullptr;
		for (INT32 TransitionIndex = 0; TransitionIndex < Machine->Transitions.Num(); TransitionIndex++)
		{
			const EAnimStateMachineTransition& Transition = Machine->Transitions[TransitionIndex];
			if ((Transition.FromStateIndex != -1) && (Transition.FromStateIndex != CurrentStateIndex))
			{
				continue;
			}
			if ((Transition.ToStateIndex == CurrentStateIndex) && (!Transition.bCanTransitionToSelf))
			{
				continue;
			}
			FLOAT RequiredMinTime = Transition.MinTimeInState;
			if (Transition.bUseSourceClipDuration != FALSE)
			{
				const FLOAT SourceDuration = InPlayback.GetStateClipDurationSeconds();
				if (SourceDuration > 0.0f)
				{
					RequiredMinTime = SourceDuration;
				}
			}
			if (TimeInState < RequiredMinTime)
			{
				continue;
			}
			if (!EvaluateTransition(Transition))
			{
				continue;
			}
			if ((!BestTransition) || (Transition.Priority > BestTransition->Priority))
			{
				BestTransition = &Transition;
			}
		}

		if (!BestTransition)
		{
			return FALSE;
		}

		FLOAT EffectiveBlend = BestTransition->BlendSeconds;
		if ((BestTransition->bHasBlendSeconds == FALSE)
			&& (BestTransition->ToStateIndex >= 0)
			&& (BestTransition->ToStateIndex < Machine->States.Num()))
		{
			EffectiveBlend = Machine->States[BestTransition->ToStateIndex].BlendSeconds;
		}
		if (!EnterState(InPlayback, BestTransition->ToStateIndex, EffectiveBlend))
		{
			if (!bEnterStateFailureLogged)
			{
				PE_LOG_WARN(EString("State machine '") + Machine->Name + EString("' could not enter state index ")
					+ ToString(BestTransition->ToStateIndex) + EString("."));
				bEnterStateFailureLogged = TRUE;
			}
			return FALSE;
		}
		ConsumeTriggers(*BestTransition);
		CurrentStateIndex = BestTransition->ToStateIndex;
		TimeInState = 0.0f;
		bEnterStateFailureLogged = FALSE;
		return TRUE;
	}

	BOOL32 EAnimStateMachineInstance::EnterState(IAnimStateMachinePlayback& InPlayback, INT32 InStateIndex, FLOAT InBlendSeconds)
	{
		if ((!Machine) || (InStateIndex < 0) || (InStateIndex >= Machine->States.Num()))
		{
			return FALSE;
		}

		const EAnimStateMachineState& State = Machine->States[InStateIndex];
		if (!InPlayback.PlayState(State, InBlendSeconds))
		{
			return FALSE;
		}
		PE_LOG_LOG(EString("State machine '") + Machine->Name + EString("' entered state '") + State.Name + EString("'."));
		return TRUE;
	}

	BOOL32 EAnimStateMachineInstance::EvaluateCondition(const EAnimStateMachineCondition& InCondition) const
	{
		if ((!Machine) || (InCondition.ParameterIndex < 0) || (InCondition.ParameterIndex >= Machine->Parameters.Num()))
		{
			return FALSE;
		}

		if ((!Parameters) || (InCondition.ParameterIndex >= ParameterBlockIndices.Num()))
		{
			return FALSE;
		}
		const INT32 BlockIndex = ParameterBlockIndices[InCondition.ParameterIndex];
		if (BlockIndex < 0)
		{
			return FALSE;
		}

		const EAnimParameterValueType ParameterType = Parameters->GetType(BlockIndex);
		if (ParameterType == EAnimParameterValueType::Float)
		{
			const FLOAT ParameterValue = Parameters->GetFloat(BlockIndex);
			switch (InCondition.Compare)
			{
			case ANIM_COMPARE_GREATER:			return ((ParameterValue > InCondition.Value) ? TRUE : FALSE);
			case ANIM_COMPARE_GREATER_EQUAL:	return ((ParameterValue >= InCondition.Value) ? TRUE : FALSE);
			case ANIM_COMPARE_LESS:				return ((ParameterValue < InCondition.Value) ? TRUE : FALSE);
			case ANIM_COMPARE_LESS_EQUAL:		return ((ParameterValue <= InCondition.Value) ? TRUE : FALSE);
			case ANIM_COMPARE_EQUAL:			return ((ParameterValue == InCondition.Value) ? TRUE : FALSE);
			case ANIM_COMPARE_NOT_EQUAL:		return ((ParameterValue != InCondition.Value) ? TRUE : FALSE);
			default:							return FALSE;
			}
		}
		if (ParameterType == EAnimParameterValueType::Bool)
		{
			const BOOL32 ParameterValue = Parameters->GetBool(BlockIndex);
			const BOOL32 ExpectedValue = ((InCondition.Value != 0.0f) ? TRUE : FALSE);
			switch (InCondition.Compare)
			{
			case ANIM_COMPARE_EQUAL:		return ((ParameterValue == ExpectedValue) ? TRUE : FALSE);
			case ANIM_COMPARE_NOT_EQUAL:	return ((ParameterValue != ExpectedValue) ? TRUE : FALSE);
			default:						return FALSE;
			}
		}
		if (ParameterType == EAnimParameterValueType::Trigger)
		{
			return (((InCondition.Compare == ANIM_COMPARE_TRIGGER) && (Parameters->GetTrigger(BlockIndex) != FALSE)) ? TRUE : FALSE);
		}
		return FALSE;
	}

	BOOL32 EAnimStateMachineInstance::EvaluateTransition(const EAnimStateMachineTransition& InTransition) const
	{
		for (INT32 ConditionIndex = 0; ConditionIndex < InTransition.Conditions.Num(); ConditionIndex++)
		{
			if (!EvaluateCondition(InTransition.Conditions[ConditionIndex]))
			{
				return FALSE;
			}
		}
		return TRUE;
	}

	void EAnimStateMachineInstance::ConsumeTriggers(const EAnimStateMachineTransition& InTransition)
	{
		if (!Parameters)
		{
			return;
		}
		for (INT32 ConditionIndex = 0; ConditionIndex < InTransition.Conditions.Num(); ConditionIndex++)
		{
			const EAnimStateMachineCondition& Condition = InTransition.Conditions[ConditionIndex];
			if ((Condition.ParameterIndex < 0) || (Condition.ParameterIndex >= ParameterBlockIndices.Num()))
			{
				continue;
			}
			const INT32 BlockIndex = ParameterBlockIndices[Condition.ParameterIndex];
			if ((BlockIndex >= 0) && (Parameters->GetType(BlockIndex) == EAnimParameterValueType::Trigger))
			{
				Parameters->ConsumeTrigger(BlockIndex);
			}
		}
	}

}
