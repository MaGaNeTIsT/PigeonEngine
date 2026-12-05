#include <Animation/Core/AnimationParameters.h>

namespace PigeonEngine
{

	void FAnimParameterBlock::Initialize(const TArray<FAnimParameterInit>& InParameters)
	{
		Reset();
		const INT32 ParameterNum = InParameters.Num();
		Descs.SetNum(ParameterNum);
		FloatValues.SetNum(ParameterNum);
		BoolValues.SetNum(ParameterNum);
		TriggerValues.SetNum(ParameterNum);
		VectorValues.SetNum(ParameterNum);
		EnumValues.SetNum(ParameterNum);
		for (INT32 ParameterIndex = 0; ParameterIndex < ParameterNum; ParameterIndex++)
		{
			const FAnimParameterInit& Parameter = InParameters[ParameterIndex];
			Descs[ParameterIndex] = Parameter;
			FloatValues[ParameterIndex] = Parameter.DefaultFloat;
			BoolValues[ParameterIndex] = Parameter.DefaultBool;
			TriggerValues[ParameterIndex] = FALSE;
			VectorValues[ParameterIndex] = Parameter.DefaultVector;
			EnumValues[ParameterIndex] = Parameter.DefaultEnum;
			if (Parameter.Name.Length() > 0u)
			{
				NameToIndex.Add(Parameter.Name, ParameterIndex);
			}
		}
	}

	void FAnimParameterBlock::Reset()
	{
		Descs.Empty();
		FloatValues.Empty();
		BoolValues.Empty();
		TriggerValues.Empty();
		VectorValues.Empty();
		EnumValues.Empty();
		NameToIndex.Empty();
	}

	INT32 FAnimParameterBlock::AppendParameters(const TArray<FAnimParameterInit>& InParameters)
	{
		const INT32 BaseIndex = Descs.Num();
		for (INT32 ParameterIndex = 0; ParameterIndex < InParameters.Num(); ParameterIndex++)
		{
			const FAnimParameterInit& Parameter = InParameters[ParameterIndex];
			const INT32 BlockIndex = Descs.Num();
			Descs.Add(Parameter);
			FloatValues.Add(Parameter.DefaultFloat);
			BoolValues.Add(Parameter.DefaultBool);
			TriggerValues.Add(FALSE);
			VectorValues.Add(Parameter.DefaultVector);
			EnumValues.Add(Parameter.DefaultEnum);
			if ((Parameter.Name.Length() > 0u) && (!NameToIndex.FindValueAsPtr(Parameter.Name)))
			{
				NameToIndex.Add(Parameter.Name, BlockIndex);
			}
		}
		return BaseIndex;
	}

	BOOL32 FAnimParameterBlock::IsEmpty() const
	{
		return ((Descs.Num() <= 0) ? TRUE : FALSE);
	}

	INT32 FAnimParameterBlock::GetNum() const
	{
		return Descs.Num();
	}

	INT32 FAnimParameterBlock::FindIndex(const EString& InName) const
	{
		INT32 ParameterIndex = -1;
		NameToIndex.FindValue(InName, ParameterIndex);
		return ParameterIndex;
	}

	EAnimParameterValueType FAnimParameterBlock::GetType(INT32 InIndex) const
	{
		if ((InIndex < 0) || (InIndex >= Descs.Num()))
		{
			return EAnimParameterValueType::Count;
		}
		return Descs[InIndex].Type;
	}

	BOOL32 FAnimParameterBlock::SetFloat(const EString& InName, FLOAT InValue)
	{
		return SetFloat(FindIndex(InName), InValue);
	}

	BOOL32 FAnimParameterBlock::SetBool(const EString& InName, BOOL32 InValue)
	{
		return SetBool(FindIndex(InName), InValue);
	}

	BOOL32 FAnimParameterBlock::SetTrigger(const EString& InName)
	{
		return SetTrigger(FindIndex(InName));
	}

	BOOL32 FAnimParameterBlock::SetVector(const EString& InName, const Vector3& InValue)
	{
		return SetVector(FindIndex(InName), InValue);
	}

	BOOL32 FAnimParameterBlock::SetEnum(const EString& InName, INT32 InValue)
	{
		return SetEnum(FindIndex(InName), InValue);
	}

	BOOL32 FAnimParameterBlock::SetFloat(INT32 InIndex, FLOAT InValue)
	{
		if (!IsType(InIndex, EAnimParameterValueType::Float))
		{
			return FALSE;
		}
		FloatValues[InIndex] = InValue;
		return TRUE;
	}

	BOOL32 FAnimParameterBlock::SetBool(INT32 InIndex, BOOL32 InValue)
	{
		if (!IsType(InIndex, EAnimParameterValueType::Bool))
		{
			return FALSE;
		}
		BoolValues[InIndex] = InValue;
		return TRUE;
	}

	BOOL32 FAnimParameterBlock::SetTrigger(INT32 InIndex)
	{
		if (!IsType(InIndex, EAnimParameterValueType::Trigger))
		{
			return FALSE;
		}
		TriggerValues[InIndex] = TRUE;
		return TRUE;
	}

	BOOL32 FAnimParameterBlock::SetVector(INT32 InIndex, const Vector3& InValue)
	{
		if (!IsType(InIndex, EAnimParameterValueType::Vector))
		{
			return FALSE;
		}
		VectorValues[InIndex] = InValue;
		return TRUE;
	}

	BOOL32 FAnimParameterBlock::SetEnum(INT32 InIndex, INT32 InValue)
	{
		if (!IsType(InIndex, EAnimParameterValueType::Enum))
		{
			return FALSE;
		}
		EnumValues[InIndex] = InValue;
		return TRUE;
	}

	FLOAT FAnimParameterBlock::GetFloat(INT32 InIndex) const
	{
		if (!IsType(InIndex, EAnimParameterValueType::Float))
		{
			return 0.0f;
		}
		return FloatValues[InIndex];
	}

	BOOL32 FAnimParameterBlock::GetBool(INT32 InIndex) const
	{
		if (!IsType(InIndex, EAnimParameterValueType::Bool))
		{
			return FALSE;
		}
		return BoolValues[InIndex];
	}

	BOOL32 FAnimParameterBlock::GetTrigger(INT32 InIndex) const
	{
		if (!IsType(InIndex, EAnimParameterValueType::Trigger))
		{
			return FALSE;
		}
		return TriggerValues[InIndex];
	}

	Vector3 FAnimParameterBlock::GetVector(INT32 InIndex) const
	{
		if (!IsType(InIndex, EAnimParameterValueType::Vector))
		{
			return Vector3::Zero();
		}
		return VectorValues[InIndex];
	}

	INT32 FAnimParameterBlock::GetEnum(INT32 InIndex) const
	{
		if (!IsType(InIndex, EAnimParameterValueType::Enum))
		{
			return 0;
		}
		return EnumValues[InIndex];
	}

	BOOL32 FAnimParameterBlock::ConsumeTrigger(INT32 InIndex)
	{
		if (!IsType(InIndex, EAnimParameterValueType::Trigger))
		{
			return FALSE;
		}
		const BOOL32 bWasSet = TriggerValues[InIndex];
		TriggerValues[InIndex] = FALSE;
		return bWasSet;
	}

	BOOL32 FAnimParameterBlock::IsType(INT32 InIndex, EAnimParameterValueType InType) const
	{
		if ((InIndex < 0) || (InIndex >= Descs.Num()) || (InIndex >= FloatValues.Num())
			|| (InIndex >= BoolValues.Num()) || (InIndex >= TriggerValues.Num())
			|| (InIndex >= VectorValues.Num()) || (InIndex >= EnumValues.Num()))
		{
			return FALSE;
		}
		return ((Descs[InIndex].Type == InType) ? TRUE : FALSE);
	}

}
