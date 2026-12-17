#include <Animation/Graph/AnimationGraphSlot.h>

namespace PigeonEngine
{

	void FAnimMontageStack::Update(FLOAT InDeltaSeconds)
	{
		AliveScratch.SetNum(Montages.Num());
		for (INT32 MontageIndex = 0; MontageIndex < Montages.Num(); MontageIndex++)
		{
			EAnimMontageInstance* Montage = Montages[MontageIndex].get();
			AliveScratch[MontageIndex] = ((Montage) ? Montage->Update(InDeltaSeconds) : FALSE);
		}
	}

	void FAnimMontageStack::Evaluate(const FAnimEvaluateContext& InContext, INT32 InInputPoseIndex
		, const EString& InSlotName, FAnimPose& OutPose) const
	{
		if ((InContext.Poses) && (InInputPoseIndex >= 0) && (InInputPoseIndex < InContext.Poses->Num()))
		{
			OutPose.CopyFrom((*InContext.Poses)[InInputPoseIndex]);
		}
		else
		{
			OutPose.Reset(0);
		}
		if (!InContext.Binding)
		{
			return;
		}
		const INT32 MontageNum = EMath::Min(Montages.Num(), AliveScratch.Num());
		for (INT32 MontageIndex = 0; MontageIndex < MontageNum; MontageIndex++)
		{
			if ((!AliveScratch[MontageIndex]) || (!Montages[MontageIndex]))
			{
				continue;
			}
			const EAnimMontageSection* Section = Montages[MontageIndex]->GetCurrentSection();
			if ((InSlotName.Length() > 0u) && ((!Section) || (Section->SlotName != InSlotName)))
			{
				continue;
			}
			if (InContext.BoneContainer)
			{
				Montages[MontageIndex]->Evaluate(*InContext.Binding, *InContext.BoneContainer, OutPose, InContext.bRootMotionEnabled);
			}
			else
			{
				Montages[MontageIndex]->Evaluate(*InContext.Binding, OutPose, InContext.bRootMotionEnabled);
			}
		}
	}

	void FAnimMontageStack::AddMontage(TUniquePtr<EAnimMontageInstance>&& InMontage)
	{
		if (InMontage)
		{
			Montages.Add(static_cast<TUniquePtr<EAnimMontageInstance>&&>(InMontage));
		}
	}

	void FAnimMontageStack::RemoveAt(INT32 InIndex)
	{
		if ((InIndex >= 0) && (InIndex < Montages.Num()))
		{
			Montages.RemoveAt(InIndex);
			if (InIndex < AliveScratch.Num())
			{
				AliveScratch.RemoveAt(InIndex);
			}
		}
	}

	void FAnimMontageStack::Clear()
	{
		Montages.Empty();
		AliveScratch.Empty();
	}

	void FAnimMontageStack::SortByLayerPriority()
	{
		const INT32 MontageNum = Montages.Num();
		if (MontageNum <= 1)
		{
			return;
		}
		// Keep AliveScratch aligned with Montages if a sort runs between Update and Evaluate.
		TArray<INT32> Order;
		Order.SetNum(MontageNum);
		for (INT32 Index = 0; Index < MontageNum; Index++)
		{
			Order[Index] = Index;
		}
		Order.StableSort([this](INT32 InA, INT32 InB) -> bool
			{
				const TUniquePtr<EAnimMontageInstance>& A = Montages[InA];
				const TUniquePtr<EAnimMontageInstance>& B = Montages[InB];
				if (!A)
				{
					return FALSE;
				}
				if (!B)
				{
					return TRUE;
				}
				return (A->GetLayerPriority() < B->GetLayerPriority());
			});
		TArray<TUniquePtr<EAnimMontageInstance>> SortedMontages;
		SortedMontages.Reserve(MontageNum);
		const BOOL32 bSyncAlive = (AliveScratch.Num() == MontageNum) ? TRUE : FALSE;
		TArray<BOOL32> SortedAlive;
		if (bSyncAlive)
		{
			SortedAlive.Reserve(MontageNum);
		}
		for (INT32 Index = 0; Index < MontageNum; Index++)
		{
			const INT32 SourceIndex = Order[Index];
			SortedMontages.Add(static_cast<TUniquePtr<EAnimMontageInstance>&&>(Montages[SourceIndex]));
			if (bSyncAlive)
			{
				SortedAlive.Add(AliveScratch[SourceIndex]);
			}
		}
		Montages = static_cast<TArray<TUniquePtr<EAnimMontageInstance>>&&>(SortedMontages);
		if (bSyncAlive)
		{
			AliveScratch = static_cast<TArray<BOOL32>&&>(SortedAlive);
		}
	}

	BOOL32 FAnimMontageStack::HasMontages() const
	{
		return ((Montages.Num() > 0) ? TRUE : FALSE);
	}

	BOOL32 FAnimMontageStack::HasPendingSectionTransition() const
	{
		for (INT32 MontageIndex = 0; MontageIndex < Montages.Num(); MontageIndex++)
		{
			if ((Montages[MontageIndex]) && (Montages[MontageIndex]->HasPendingSectionTransition()))
			{
				return TRUE;
			}
		}
		return FALSE;
	}

	INT32 FAnimMontageStack::GetMontageNum() const
	{
		return Montages.Num();
	}

	EAnimMontageInstance* FAnimMontageStack::GetMontageAt(INT32 InIndex) const
	{
		if ((InIndex < 0) || (InIndex >= Montages.Num()))
		{
			return nullptr;
		}
		return Montages[InIndex].get();
	}

	EAnimMontageInstance* FAnimMontageStack::GetMontageBySlot(const EString& InSlotName) const
	{
		for (INT32 MontageIndex = 0; MontageIndex < Montages.Num(); MontageIndex++)
		{
			EAnimMontageInstance* Montage = Montages[MontageIndex].get();
			const EAnimMontageSection* Section = (Montage ? Montage->GetCurrentSection() : nullptr);
			if ((Section) && (Section->SlotName == InSlotName))
			{
				return Montage;
			}
		}
		return nullptr;
	}

	const TArray<BOOL32>& FAnimMontageStack::GetAliveFlags() const
	{
		return AliveScratch;
	}

	void FAnimNode_Slot::SetStack(FAnimMontageStack* InStack)
	{
		Stack = InStack;
	}

	void FAnimNode_Slot::SetInputPoseIndex(INT32 InPoseIndex)
	{
		InputPoseIndex = InPoseIndex;
	}

	INT32 FAnimNode_Slot::GetInputPoseIndex() const
	{
		return InputPoseIndex;
	}

	void FAnimNode_Slot::SetAdvanceStack(BOOL32 bInAdvance)
	{
		bAdvanceStack = bInAdvance;
	}

	void FAnimNode_Slot::SetSlotName(const EString& InSlotName)
	{
		SlotName = InSlotName;
	}

	void FAnimNode_Slot::Update(const FAnimUpdateContext& InContext)
	{
		if ((bAdvanceStack != FALSE) && (Stack))
		{
			Stack->Update(InContext.DeltaSeconds);
		}
	}

	void FAnimNode_Slot::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		if (Stack)
		{
			Stack->Evaluate(InContext, InputPoseIndex, SlotName, OutPose);
		}
		else
		{
			OutPose.Reset(0);
		}
	}

	void FAnimNode_Slot::AddMontage(TUniquePtr<EAnimMontageInstance>&& InMontage)
	{
		if (Stack)
		{
			Stack->AddMontage(static_cast<TUniquePtr<EAnimMontageInstance>&&>(InMontage));
		}
	}

	void FAnimNode_Slot::RemoveAt(INT32 InIndex)
	{
		if (Stack)
		{
			Stack->RemoveAt(InIndex);
		}
	}

	void FAnimNode_Slot::Clear()
	{
		if (Stack)
		{
			Stack->Clear();
		}
	}

	void FAnimNode_Slot::SortByLayerPriority()
	{
		if (Stack)
		{
			Stack->SortByLayerPriority();
		}
	}

	BOOL32 FAnimNode_Slot::HasMontages() const
	{
		return (Stack ? Stack->HasMontages() : FALSE);
	}

	BOOL32 FAnimNode_Slot::HasPendingSectionTransition() const
	{
		return (Stack ? Stack->HasPendingSectionTransition() : FALSE);
	}

	INT32 FAnimNode_Slot::GetMontageNum() const
	{
		return (Stack ? Stack->GetMontageNum() : 0);
	}

	EAnimMontageInstance* FAnimNode_Slot::GetMontageAt(INT32 InIndex) const
	{
		return (Stack ? Stack->GetMontageAt(InIndex) : nullptr);
	}

	EAnimMontageInstance* FAnimNode_Slot::GetMontageBySlot(const EString& InSlotName) const
	{
		return (Stack ? Stack->GetMontageBySlot(InSlotName) : nullptr);
	}

	const TArray<BOOL32>& FAnimNode_Slot::GetAliveFlags() const
	{
		static const TArray<BOOL32> EmptyFlags;
		return (Stack ? Stack->GetAliveFlags() : EmptyFlags);
	}

}
