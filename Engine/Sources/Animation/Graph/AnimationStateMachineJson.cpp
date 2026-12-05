#include <Animation/Graph/AnimationStateMachineJson.h>

#include <RapidJson/Headers/JsonObject.h>

namespace PigeonEngine
{

	namespace
	{
		EAnimationLoopMode ParseLoopMode(const EString& InText)
		{
			if ((InText == EString("Once")) || (InText == EString("ONCE")) || (InText == EString("once")))
			{
				return ANIMATION_LOOP_ONCE;
			}
			if ((InText == EString("PingPong")) || (InText == EString("PINGPONG")) || (InText == EString("pingpong")))
			{
				return ANIMATION_LOOP_PINGPONG;
			}
			if ((InText == EString("Clamp")) || (InText == EString("CLAMP")) || (InText == EString("clamp")))
			{
				return ANIMATION_LOOP_CLAMP;
			}
			return ANIMATION_LOOP_REPEAT;
		}

		EAnimStateMachineParameterType ParseParameterType(const EString& InText)
		{
			if ((InText == EString("bool")) || (InText == EString("Bool")) || (InText == EString("BOOL")))
			{
				return ANIM_PARAM_BOOL;
			}
			if ((InText == EString("trigger")) || (InText == EString("Trigger")) || (InText == EString("TRIGGER")))
			{
				return ANIM_PARAM_TRIGGER;
			}
			return ANIM_PARAM_FLOAT;
		}

		EAnimStateMachineCompareType ParseCompareType(const EString& InText)
		{
			if (InText == EString(">=")) { return ANIM_COMPARE_GREATER_EQUAL; }
			if (InText == EString("<=")) { return ANIM_COMPARE_LESS_EQUAL; }
			if (InText == EString("==")) { return ANIM_COMPARE_EQUAL; }
			if (InText == EString("!=")) { return ANIM_COMPARE_NOT_EQUAL; }
			if (InText == EString("<")) { return ANIM_COMPARE_LESS; }
			if ((InText == EString("trigger")) || (InText == EString("Trigger"))) { return ANIM_COMPARE_TRIGGER; }
			return ANIM_COMPARE_GREATER;
		}

		struct FJsonObjectArrayGuard
		{
			explicit FJsonObjectArrayGuard(TArray<CJsonObject*>& InObjects) : Objects(InObjects) {}
			~FJsonObjectArrayGuard()
			{
				for (INT32 Index = 0; Index < Objects.Num(); Index++)
				{
					delete Objects[Index];
				}
				Objects.Empty();
			}
			TArray<CJsonObject*>& Objects;
		};
	}

	BOOL32 ParseStateMachineJson(EAnimStateMachine& OutMachine, const EString& InJsonText, EString& OutError
		, BOOL32 bValidate)
	{
		OutMachine.Reset();
		OutError = EString();
		if (InJsonText.Length() <= 0u)
		{
			OutError = EString("State machine JSON is empty.");
			return FALSE;
		}

		// The const char* constructor does not assert on a malformed document; IsValid()
		// reports both a parse error and a non-object root.
		CJsonObject Root(*InJsonText);
		if (!Root.IsValid())
		{
			OutError = EString("State machine JSON is not a valid object.");
			return FALSE;
		}

		Root.GetStringField(PE_TEXT("Name"), OutMachine.Name);
		Root.GetStringField(PE_TEXT("Skeleton"), OutMachine.SkeletonName);
		Root.GetStringField(PE_TEXT("Animation"), OutMachine.AnimationAssetName);
		Root.GetBoolField(PE_TEXT("Inertialization"), OutMachine.bInertializationEnabled);

		{
			TArray<CJsonObject*> ParameterObjects;
			Root.GetObjectArrayField(PE_TEXT("Parameters"), ParameterObjects);
			FJsonObjectArrayGuard ParameterGuard(ParameterObjects);
			for (INT32 ParameterIndex = 0; ParameterIndex < ParameterObjects.Num(); ParameterIndex++)
			{
				CJsonObject* ParameterObject = ParameterObjects[ParameterIndex];
				if (!ParameterObject)
				{
					continue;
				}
				EAnimStateMachineParameter Parameter;
				ParameterObject->GetStringField(PE_TEXT("Name"), Parameter.Name);
				EString TypeText;
				ParameterObject->GetStringField(PE_TEXT("Type"), TypeText);
				Parameter.Type = ParseParameterType(TypeText);
				if (Parameter.Type == ANIM_PARAM_FLOAT)
				{
					FLOAT DefaultValue = 0.0f;
					if (ParameterObject->GetFloatField(PE_TEXT("Default"), DefaultValue))
					{
						Parameter.DefaultFloat = DefaultValue;
					}
				}
				else if (Parameter.Type == ANIM_PARAM_BOOL)
				{
					BOOL8 DefaultValue = FALSE;
					if (ParameterObject->GetBoolField(PE_TEXT("Default"), DefaultValue))
					{
						Parameter.DefaultBool = DefaultValue;
					}
				}
				OutMachine.Parameters.Add(Parameter);
			}
		}

		{
			TArray<CJsonObject*> StateObjects;
			if (!(Root.GetObjectArrayField(PE_TEXT("States"), StateObjects)))
			{
				for (INT32 StateIndex = 0; StateIndex < StateObjects.Num(); StateIndex++)
				{
					delete StateObjects[StateIndex];
				}
				OutError = EString("State machine JSON has no states array.");
				return FALSE;
			}
			FJsonObjectArrayGuard StateGuard(StateObjects);
			for (INT32 StateIndex = 0; StateIndex < StateObjects.Num(); StateIndex++)
			{
				CJsonObject* StateObject = StateObjects[StateIndex];
				if (!StateObject)
				{
					continue;
				}
				EAnimStateMachineState State;
				StateObject->GetStringField(PE_TEXT("Name"), State.Name);
				StateObject->GetStringField(PE_TEXT("Clip"), State.ClipName);
				StateObject->GetStringField(PE_TEXT("Animation"), State.AnimationAssetName);
				StateObject->GetStringField(PE_TEXT("Graph"), State.AnimGraphName);
				EString LoopText;
				StateObject->GetStringField(PE_TEXT("Loop"), LoopText);
				State.LoopMode = ParseLoopMode(LoopText);
				FLOAT PlayRate = 1.0f;
				if (StateObject->GetFloatField(PE_TEXT("Rate"), PlayRate))
				{
					State.PlayRate = PlayRate;
				}
				FLOAT BlendSeconds = 0.2f;
				if (StateObject->GetFloatField(PE_TEXT("Blend"), BlendSeconds))
				{
					State.BlendSeconds = BlendSeconds;
				}
				if ((State.Name.Length() <= 0u)
					|| ((State.ClipName.Length() <= 0u) && (State.AnimGraphName.Length() <= 0u)))
				{
					OutError = EString("Every state needs a name and a clip or graph.");
					return FALSE;
				}
				OutMachine.States.Add(State);
			}
		}

		if ((!OutMachine.RebuildMappings()) && (bValidate != FALSE))
		{
			OutError = EString("State or parameter names are empty or duplicated.");
			return FALSE;
		}

		{
			TArray<CJsonObject*> TransitionObjects;
			Root.GetObjectArrayField(PE_TEXT("Transitions"), TransitionObjects);
			FJsonObjectArrayGuard TransitionGuard(TransitionObjects);
			for (INT32 TransitionIndex = 0; TransitionIndex < TransitionObjects.Num(); TransitionIndex++)
			{
				CJsonObject* TransitionObject = TransitionObjects[TransitionIndex];
				if (!TransitionObject)
				{
					continue;
				}
				EAnimStateMachineTransition Transition;
				EString FromText;
				EString ToText;
				TransitionObject->GetStringField(PE_TEXT("From"), FromText);
				TransitionObject->GetStringField(PE_TEXT("To"), ToText);
				const BOOL32 bAnyState = ((FromText.Length() <= 0u) || (FromText == EString("Any")));
				Transition.FromStateIndex = (bAnyState ? -1 : OutMachine.FindState(FromText));
				Transition.ToStateIndex = OutMachine.FindState(ToText);
				if ((Transition.ToStateIndex < 0) || ((!bAnyState) && (Transition.FromStateIndex < 0)))
				{
					OutError = EString("Transition references an unknown state (from '") + FromText + EString("', to '") + ToText + EString("').");
					return FALSE;
				}

				INT32 Priority = 0;
				if (TransitionObject->GetIntField(PE_TEXT("Priority"), Priority))
				{
					Transition.Priority = Priority;
				}
				FLOAT BlendSeconds = 0.2f;
				if (TransitionObject->GetFloatField(PE_TEXT("Blend"), BlendSeconds))
				{
					Transition.BlendSeconds = BlendSeconds;
				}
				FLOAT MinTimeInState = 0.0f;
				if (TransitionObject->GetFloatField(PE_TEXT("MinTime"), MinTimeInState))
				{
					Transition.MinTimeInState = MinTimeInState;
				}
				BOOL8 bUseSourceClipDuration = FALSE;
				if (TransitionObject->GetBoolField(PE_TEXT("UseClipDuration"), bUseSourceClipDuration))
				{
					Transition.bUseSourceClipDuration = bUseSourceClipDuration;
				}
				BOOL8 bCanTransitionToSelf = FALSE;
				if (TransitionObject->GetBoolField(PE_TEXT("CanSelf"), bCanTransitionToSelf))
				{
					Transition.bCanTransitionToSelf = bCanTransitionToSelf;
				}

				{
					TArray<CJsonObject*> ConditionObjects;
					TransitionObject->GetObjectArrayField(PE_TEXT("Conditions"), ConditionObjects);
					FJsonObjectArrayGuard ConditionGuard(ConditionObjects);
					for (INT32 ConditionIndex = 0; ConditionIndex < ConditionObjects.Num(); ConditionIndex++)
					{
						CJsonObject* ConditionObject = ConditionObjects[ConditionIndex];
						if (!ConditionObject)
						{
							continue;
						}
						EAnimStateMachineCondition Condition;
						EString ParameterName;
						EString CompareText;
						ConditionObject->GetStringField(PE_TEXT("Param"), ParameterName);
						ConditionObject->GetStringField(PE_TEXT("Op"), CompareText);
						Condition.ParameterIndex = OutMachine.FindParameter(ParameterName);
						if (Condition.ParameterIndex < 0)
						{
							OutError = EString("Transition condition references unknown parameter '") + ParameterName + EString("'.");
							return FALSE;
						}
						Condition.Compare = ParseCompareType(CompareText);
						FLOAT CompareValue = 0.0f;
						if (ConditionObject->GetFloatField(PE_TEXT("Value"), CompareValue))
						{
							Condition.Value = CompareValue;
						}
						Transition.Conditions.Add(Condition);
					}
				}

				OutMachine.Transitions.Add(Transition);
			}
		}

		EString EntryName;
		Root.GetStringField(PE_TEXT("Entry"), EntryName);
		OutMachine.EntryStateIndex = ((EntryName.Length() > 0u) ? OutMachine.FindState(EntryName) : 0);
		if (OutMachine.EntryStateIndex < 0)
		{
			OutError = EString("State machine entry state '") + EntryName + EString("' does not exist.");
			return FALSE;
		}

		OutMachine.SourceJson = InJsonText;
		if ((bValidate != FALSE) && (!OutMachine.IsValid()))
		{
			OutError = EString("State machine graph is invalid.");
			return FALSE;
		}
		return TRUE;
	}

}
