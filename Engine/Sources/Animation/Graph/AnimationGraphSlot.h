#pragma once

#include <Animation/Graph/AnimationGraph.h>
#include <Animation/Runtime/AnimationMontage.h>

namespace PigeonEngine
{

	/*
	* Montage layer stack shared by the fixed pipeline and graph Slot nodes. EAnimInstance
	* owns one stack and advances it once per frame; nodes only evaluate it at their graph
	* position. Notify/section orchestration stays in EAnimInstance::CommitSideEffects.
	*/
	class FAnimMontageStack
	{
	public:
		void Update(FLOAT InDeltaSeconds);
		void Evaluate(const FAnimEvaluateContext& InContext, INT32 InInputPoseIndex
			, const EString& InSlotName, FAnimPose& OutPose) const;

		void AddMontage(TUniquePtr<EAnimMontageInstance>&& InMontage);
		void RemoveAt(INT32 InIndex);
		void Clear();
		void SortByLayerPriority();
		PE_NODISCARD BOOL32 HasMontages() const;
		PE_NODISCARD BOOL32 HasPendingSectionTransition() const;
		PE_NODISCARD INT32 GetMontageNum() const;
		PE_NODISCARD EAnimMontageInstance* GetMontageAt(INT32 InIndex) const;
		PE_NODISCARD EAnimMontageInstance* GetMontageBySlot(const EString& InSlotName) const;
		PE_NODISCARD const TArray<BOOL32>& GetAliveFlags() const;

	private:
		TArray<TUniquePtr<EAnimMontageInstance>>	Montages;
		TArray<BOOL32>								AliveScratch;
	};

	/*
	* Fixed-pipeline Slot node. It points at the instance's shared montage stack; the stack
	* owns the layers and evaluation.
	*/
	class FAnimNode_Slot : public FAnimNode
	{
	public:
		void SetStack(FAnimMontageStack* InStack);
		void SetInputPoseIndex(INT32 InPoseIndex);
		PE_NODISCARD INT32 GetInputPoseIndex() const;
		// EAnimInstance advances the shared stack once per frame, so its fixed node does not.
		void SetAdvanceStack(BOOL32 bInAdvance);
		void SetSlotName(const EString& InSlotName);

		virtual void Update(const FAnimUpdateContext& InContext) override;
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;

	public:
		void AddMontage(TUniquePtr<EAnimMontageInstance>&& InMontage);
		void RemoveAt(INT32 InIndex);
		void Clear();
		void SortByLayerPriority();
		PE_NODISCARD BOOL32 HasMontages() const;
		PE_NODISCARD BOOL32 HasPendingSectionTransition() const;
		PE_NODISCARD INT32 GetMontageNum() const;
		PE_NODISCARD EAnimMontageInstance* GetMontageAt(INT32 InIndex) const;
		PE_NODISCARD EAnimMontageInstance* GetMontageBySlot(const EString& InSlotName) const;
		PE_NODISCARD const TArray<BOOL32>& GetAliveFlags() const;

	private:
		// Standalone nodes (tests/preview) own a stack; EAnimInstance redirects Stack at the
		// instance-level stack via SetStack.
		FAnimMontageStack	OwnedStack;
		FAnimMontageStack*	Stack = &OwnedStack;
		EString				SlotName;
		INT32				InputPoseIndex = -1;
		BOOL32				bAdvanceStack = TRUE;
	};

}
