#pragma once

#include <CoreMinimal.h>

namespace PigeonEngine
{

	/*
	* Runtime animation parameter values.
	*
	* Parameters are compiled once from an asset (state machine or AnimGraph): names become
	* dense indices, and condition/node evaluation reads by index. Only the public setter/getter
	* boundary performs a name lookup, which keeps per-frame evaluation free of string work.
	*/
	enum class EAnimParameterValueType : UINT8
	{
		Float = 0,
		Bool,
		Trigger,
		Vector,
		Enum,
		Count
	};

	struct FAnimParameterInit
	{
	public:
		EString					Name;
		EAnimParameterValueType	Type = EAnimParameterValueType::Float;
		FLOAT					DefaultFloat = 0.0f;
		BOOL32					DefaultBool = FALSE;
		Vector3					DefaultVector = Vector3::Zero();
		INT32					DefaultEnum = 0;
	};

	class FAnimParameterBlock
	{
	public:
		void Initialize(const TArray<FAnimParameterInit>& InParameters);
		// Appends a contiguous block and returns its base index. Existing values are preserved;
		// duplicate names keep the first declaration's name lookup, while the appended slot
		// remains addressable by index for the caller's own mapping.
		INT32 AppendParameters(const TArray<FAnimParameterInit>& InParameters);
		void Reset();

		PE_NODISCARD BOOL32 IsEmpty() const;
		PE_NODISCARD INT32 GetNum() const;
		PE_NODISCARD INT32 FindIndex(const EString& InName) const;
		PE_NODISCARD EAnimParameterValueType GetType(INT32 InIndex) const;

		BOOL32 SetFloat(const EString& InName, FLOAT InValue);
		BOOL32 SetBool(const EString& InName, BOOL32 InValue);
		BOOL32 SetTrigger(const EString& InName);
		BOOL32 SetVector(const EString& InName, const Vector3& InValue);
		BOOL32 SetEnum(const EString& InName, INT32 InValue);
		BOOL32 SetFloat(INT32 InIndex, FLOAT InValue);
		BOOL32 SetBool(INT32 InIndex, BOOL32 InValue);
		BOOL32 SetTrigger(INT32 InIndex);
		BOOL32 SetVector(INT32 InIndex, const Vector3& InValue);
		BOOL32 SetEnum(INT32 InIndex, INT32 InValue);

		PE_NODISCARD FLOAT GetFloat(INT32 InIndex) const;
		PE_NODISCARD BOOL32 GetBool(INT32 InIndex) const;
		PE_NODISCARD BOOL32 GetTrigger(INT32 InIndex) const;
		PE_NODISCARD Vector3 GetVector(INT32 InIndex) const;
		PE_NODISCARD INT32 GetEnum(INT32 InIndex) const;
		BOOL32 ConsumeTrigger(INT32 InIndex);

	private:
		PE_NODISCARD BOOL32 IsType(INT32 InIndex, EAnimParameterValueType InType) const;

	private:
		TArray<FAnimParameterInit>	Descs;
		TArray<FLOAT>				FloatValues;
		TArray<BOOL32>				BoolValues;
		TArray<BOOL32>				TriggerValues;
		TArray<Vector3>				VectorValues;
		TArray<INT32>				EnumValues;
		TMap<EString, INT32>		NameToIndex;
	};

}
