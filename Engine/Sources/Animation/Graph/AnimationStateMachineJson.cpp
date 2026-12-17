#include <Animation/Graph/AnimationStateMachineJson.h>

#include <RapidJson/Headers/JsonObject.h>

namespace PigeonEngine
{

	namespace
	{
		BOOL32 ParseLoopMode(const EString& InText, EAnimationLoopMode& OutMode)
		{
			if ((InText == EString("Once")) || (InText == EString("ONCE")) || (InText == EString("once")))
			{
				OutMode = EAnimationLoopMode::ANIMATION_LOOP_ONCE;
				return TRUE;
			}
			if ((InText == EString(PE_TEXT("Repeat"))) || (InText == EString(PE_TEXT("REPEAT"))) || (InText == EString(PE_TEXT("repeat"))))
			{
				OutMode = EAnimationLoopMode::ANIMATION_LOOP_REPEAT;
				return TRUE;
			}
			if ((InText == EString("PingPong")) || (InText == EString("PINGPONG")) || (InText == EString("pingpong")))
			{
				OutMode = EAnimationLoopMode::ANIMATION_LOOP_PINGPONG;
				return TRUE;
			}
			if ((InText == EString("Clamp")) || (InText == EString("CLAMP")) || (InText == EString("clamp")))
			{
				OutMode = EAnimationLoopMode::ANIMATION_LOOP_CLAMP;
				return TRUE;
			}
			return FALSE;
		}

		BOOL32 ParseParameterType(const EString& InText, EAnimStateMachineParameterType& OutType)
		{
			if ((InText == EString("bool")) || (InText == EString("Bool")) || (InText == EString("BOOL")))
			{
				OutType = EAnimStateMachineParameterType::ANIM_PARAM_BOOL;
				return TRUE;
			}
			if ((InText == EString("trigger")) || (InText == EString("Trigger")) || (InText == EString("TRIGGER")))
			{
				OutType = EAnimStateMachineParameterType::ANIM_PARAM_TRIGGER;
				return TRUE;
			}
			if ((InText == EString(PE_TEXT("float"))) || (InText == EString(PE_TEXT("Float"))) || (InText == EString(PE_TEXT("FLOAT"))))
			{
				OutType = EAnimStateMachineParameterType::ANIM_PARAM_FLOAT;
				return TRUE;
			}
			return FALSE;
		}

		BOOL32 ParseCompareType(const EString& InText, EAnimStateMachineCompareType& OutCompare)
		{
			if (InText == EString(PE_TEXT(">=")))
			{
				OutCompare = EAnimStateMachineCompareType::ANIM_COMPARE_GREATER_EQUAL;
				return TRUE;
			}
			if (InText == EString(PE_TEXT("<=")))
			{
				OutCompare = EAnimStateMachineCompareType::ANIM_COMPARE_LESS_EQUAL;
				return TRUE;
			}
			if (InText == EString(PE_TEXT("==")))
			{
				OutCompare = EAnimStateMachineCompareType::ANIM_COMPARE_EQUAL;
				return TRUE;
			}
			if (InText == EString(PE_TEXT("!=")))
			{
				OutCompare = EAnimStateMachineCompareType::ANIM_COMPARE_NOT_EQUAL;
				return TRUE;
			}
			if (InText == EString(PE_TEXT("<")))
			{
				OutCompare = EAnimStateMachineCompareType::ANIM_COMPARE_LESS;
				return TRUE;
			}
			if (InText == EString(PE_TEXT(">")))
			{
				OutCompare = EAnimStateMachineCompareType::ANIM_COMPARE_GREATER;
				return TRUE;
			}
			if ((InText == EString(PE_TEXT("trigger"))) || (InText == EString(PE_TEXT("Trigger"))))
			{
				OutCompare = EAnimStateMachineCompareType::ANIM_COMPARE_TRIGGER;
				return TRUE;
			}
			return FALSE;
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
				if ((TypeText.Length() > 0u) && (ParseParameterType(TypeText, Parameter.Type) == FALSE))
				{
					OutError = EString(PE_TEXT("State parameter '")) + Parameter.Name + EString(PE_TEXT("' has an unknown type '"))
						+ TypeText + EString(PE_TEXT("'."));
					return FALSE;
				}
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
				if ((LoopText.Length() > 0u) && (ParseLoopMode(LoopText, State.LoopMode) == FALSE))
				{
					OutError = EString(PE_TEXT("State '")) + State.Name + EString(PE_TEXT("' has an unknown loop mode '"))
						+ LoopText + EString(PE_TEXT("'."));
					return FALSE;
				}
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

		// A machine whose name maps cannot be built is unusable regardless of the caller's
		// validation flag; continuing would leave transitions indexed against stale maps.
		if (!OutMachine.RebuildMappings())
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
				Transition.bHasBlendSeconds = FALSE;
				FLOAT BlendSeconds = 0.2f;
				if (TransitionObject->GetFloatField(PE_TEXT("Blend"), BlendSeconds))
				{
					Transition.BlendSeconds = BlendSeconds;
					Transition.bHasBlendSeconds = TRUE;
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
						if ((CompareText.Length() > 0u)
							&& (ParseCompareType(CompareText, Condition.Compare) == FALSE))
						{
							OutError = EString(PE_TEXT("Transition condition has an unknown operator '"))
								+ CompareText + EString(PE_TEXT("'."));
							return FALSE;
						}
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
