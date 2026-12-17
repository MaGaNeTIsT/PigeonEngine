#include <Animation/Runtime/AnimMontageController.h>

#include <Animation/Runtime/AnimInstance.h>
#include <Animation/Runtime/AnimationMontage.h>
#include <Animation/Runtime/AnimationNotify.h>
#include <AnimationAsset/AnimationAsset.h>
#include <Development/EditorLogManager.h>

namespace PigeonEngine
{

	static INT32 FindMontageIndex(const FAnimNode_Slot& InSlotNode, const EAnimMontageInstance* InMontage)
	{
		for (INT32 Index = 0; Index < InSlotNode.GetMontageNum(); Index++)
		{
			if (InSlotNode.GetMontageAt(Index) == InMontage)
			{
				return Index;
			}
		}
		return -1;
	}

	void FAnimMontageController::Advance(FLOAT InDeltaSeconds)
	{
		Stack.Update(InDeltaSeconds);
	}

	BOOL32 FAnimMontageController::PlayMontage(EAnimInstance& InInstance, const EAnimMontage* InMontage
		, const EString& InSectionName, FLOAT InPlayRate)
	{
		if ((!InInstance.Component) || (!InInstance.Proxy.Binding.IsValid()) || (!InMontage) || (!InMontage->IsValid()))
		{
			return FALSE;
		}
		if ((InInstance.AnimationAsset) && (InMontage->AnimationAssetName.Length() > 0u)
			&& (InMontage->AnimationAssetName != InInstance.AnimationAsset->GetAssetName()))
		{
			PE_LOG_WARN(EString(PE_TEXT("Montage '")) + InMontage->Name + EString(PE_TEXT("' expects animation asset '"))
				+ InMontage->AnimationAssetName + EString(PE_TEXT("' but the component has '"))
				+ InInstance.AnimationAsset->GetAssetName() + EString(PE_TEXT("'.")));
			return FALSE;
		}

		const INT32 TargetSectionIndex = ((InSectionName.Length() > 0u)
			? InMontage->FindSection(InSectionName) : 0);
		if ((TargetSectionIndex < 0) || (TargetSectionIndex >= InMontage->Sections.Num()))
		{
			return FALSE;
		}
		const EAnimMontageSection& TargetSection = InMontage->Sections[TargetSectionIndex];

		// Playing another section of the same montage on the same slot is a section
		// transition, not a replacement: keep the old instance and crossfade its pose.
		for (INT32 Index = InInstance.Proxy.MontageSlotNode.GetMontageNum() - 1; Index >= 0; Index--)
		{
			EAnimMontageInstance* Existing = InInstance.Proxy.MontageSlotNode.GetMontageAt(Index);
			const EAnimMontageSection* ExistingSection = (Existing ? Existing->GetCurrentSection() : nullptr);
			if ((Existing) && (Existing->GetMontage() == InMontage) && (ExistingSection)
				&& (ExistingSection->SlotName == TargetSection.SlotName) && (!Existing->IsStopping()))
			{
				InInstance.EndNotifyStates(Existing->GetActiveNotifyStates());
				const BOOL32 bTransitioned = Existing->TransitionToSection(TargetSection.Name
					, TargetSection.BlendInSeconds);
				if (bTransitioned != FALSE)
				{
					// The new section's first pose must not be differenced against the old one.
					Existing->SetPlayRate(InPlayRate);
					InInstance.bPoseDirty = TRUE;
					InInstance.ResetRootMotionState();
				}
				RefreshMontageAssetLeases();
				InInstance.RefreshAnimationAssetHolders();
				return bTransitioned;
			}
		}

		TUniquePtr<EAnimMontageInstance> NewInstance = EMemory::MakeUnique<EAnimMontageInstance>();
		if (!NewInstance)
		{
			return FALSE;
		}
		if (!NewInstance->SetMontage(InMontage, InSectionName, InInstance.Proxy.Binding.GetSkeleton()
			, InInstance.Proxy.Binding.GetAnimation(), InPlayRate))
		{
			return FALSE;
		}
		const EAnimMontageSection* NewSection = NewInstance->GetCurrentSection();
		if (!NewSection)
		{
			return FALSE;
		}

		// A slot can only host one montage. Replace the layer with the same current slot;
		// other slots remain stacked.
		for (INT32 Index = InInstance.Proxy.MontageSlotNode.GetMontageNum() - 1; Index >= 0; Index--)
		{
			EAnimMontageInstance* Existing = InInstance.Proxy.MontageSlotNode.GetMontageAt(Index);
			const EAnimMontageSection* ExistingSection = (Existing ? Existing->GetCurrentSection() : nullptr);
			if ((ExistingSection) && (ExistingSection->SlotName == NewSection->SlotName))
			{
				InInstance.EndNotifyStates(Existing->GetActiveNotifyStates());
				const EAnimMontage* ExistingAsset = Existing->GetMontage();
				InInstance.Proxy.MontageSlotNode.RemoveAt(Index);
				if (ExistingAsset)
				{
					InInstance.OnMontageBlendingOut.Broadcast(ExistingAsset, TRUE);
					InInstance.OnMontageEnded.Broadcast(ExistingAsset, TRUE);
				}
			}
		}

		InInstance.Proxy.MontageSlotNode.AddMontage(static_cast<TUniquePtr<EAnimMontageInstance>&&>(NewInstance));
		InInstance.Proxy.MontageSlotNode.SortByLayerPriority();
		InInstance.bPoseDirty = TRUE;
		// Start extraction from the first montage pose instead of the previous base pose.
		InInstance.ResetRootMotionState();
		RefreshMontageAssetLeases();
		InInstance.RefreshAnimationAssetHolders();
		return TRUE;
	}

	void FAnimMontageController::StopMontage(EAnimInstance& InInstance, FLOAT InBlendOutSeconds)
	{
		for (INT32 Index = 0; Index < InInstance.Proxy.MontageSlotNode.GetMontageNum(); Index++)
		{
			EAnimMontageInstance* Montage = InInstance.Proxy.MontageSlotNode.GetMontageAt(Index);
			if (Montage)
			{
				// A stop closes the windows immediately; the pose can still blend out.
				InInstance.EndNotifyStates(Montage->GetActiveNotifyStates());
				Montage->Stop(InBlendOutSeconds);
				InInstance.ResetRootMotionState();
			}
		}
	}

	void FAnimMontageController::StopMontage(EAnimInstance& InInstance, const EString& InSlotName, FLOAT InBlendOutSeconds)
	{
		for (INT32 Index = 0; Index < InInstance.Proxy.MontageSlotNode.GetMontageNum(); Index++)
		{
			EAnimMontageInstance* Montage = InInstance.Proxy.MontageSlotNode.GetMontageAt(Index);
			const EAnimMontageSection* Section = (Montage ? Montage->GetCurrentSection() : nullptr);
			if ((Section) && (Section->SlotName == InSlotName))
			{
				InInstance.EndNotifyStates(Montage->GetActiveNotifyStates());
				Montage->Stop(InBlendOutSeconds);
				InInstance.ResetRootMotionState();
			}
		}
	}

	void FAnimMontageController::PauseMontage(EAnimInstance& InInstance)
	{
		for (INT32 Index = 0; Index < InInstance.Proxy.MontageSlotNode.GetMontageNum(); Index++)
		{
			if (InInstance.Proxy.MontageSlotNode.GetMontageAt(Index))
			{
				InInstance.Proxy.MontageSlotNode.GetMontageAt(Index)->Pause();
			}
		}
	}

	void FAnimMontageController::PauseMontage(EAnimInstance& InInstance, const EString& InSlotName)
	{
		for (INT32 Index = 0; Index < InInstance.Proxy.MontageSlotNode.GetMontageNum(); Index++)
		{
			EAnimMontageInstance* Montage = InInstance.Proxy.MontageSlotNode.GetMontageAt(Index);
			const EAnimMontageSection* Section = (Montage ? Montage->GetCurrentSection() : nullptr);
			if ((Section) && (Section->SlotName == InSlotName))
			{
				Montage->Pause();
			}
		}
	}

	void FAnimMontageController::ResumeMontage(EAnimInstance& InInstance)
	{
		for (INT32 Index = 0; Index < InInstance.Proxy.MontageSlotNode.GetMontageNum(); Index++)
		{
			if (InInstance.Proxy.MontageSlotNode.GetMontageAt(Index))
			{
				InInstance.Proxy.MontageSlotNode.GetMontageAt(Index)->Resume();
			}
		}
	}

	void FAnimMontageController::ResumeMontage(EAnimInstance& InInstance, const EString& InSlotName)
	{
		for (INT32 Index = 0; Index < InInstance.Proxy.MontageSlotNode.GetMontageNum(); Index++)
		{
			EAnimMontageInstance* Montage = InInstance.Proxy.MontageSlotNode.GetMontageAt(Index);
			const EAnimMontageSection* Section = (Montage ? Montage->GetCurrentSection() : nullptr);
			if ((Section) && (Section->SlotName == InSlotName))
			{
				Montage->Resume();
			}
		}
	}

	void FAnimMontageController::SetMontagePositionSeconds(EAnimInstance& InInstance, FLOAT InPositionSeconds)
	{
		for (INT32 Index = 0; Index < InInstance.Proxy.MontageSlotNode.GetMontageNum(); Index++)
		{
			EAnimMontageInstance* Montage = InInstance.Proxy.MontageSlotNode.GetMontageAt(Index);
			if (Montage)
			{
				InInstance.EndNotifyStates(Montage->GetActiveNotifyStates());
				Montage->SetPositionSeconds(InPositionSeconds);
				InInstance.ResetRootMotionState();
			}
		}
		InInstance.bPoseDirty = TRUE;
	}

	void FAnimMontageController::SetMontagePlayRate(EAnimInstance& InInstance, FLOAT InPlayRate)
	{
		for (INT32 Index = 0; Index < InInstance.Proxy.MontageSlotNode.GetMontageNum(); Index++)
		{
			if (InInstance.Proxy.MontageSlotNode.GetMontageAt(Index))
			{
				InInstance.Proxy.MontageSlotNode.GetMontageAt(Index)->SetPlayRate(InPlayRate);
			}
		}
	}

	void FAnimMontageController::SetMontageLoopMode(EAnimInstance& InInstance, EAnimationLoopMode InLoopMode)
	{
		for (INT32 Index = 0; Index < InInstance.Proxy.MontageSlotNode.GetMontageNum(); Index++)
		{
			if (InInstance.Proxy.MontageSlotNode.GetMontageAt(Index))
			{
				InInstance.Proxy.MontageSlotNode.GetMontageAt(Index)->SetLoopMode(InLoopMode);
			}
		}
	}

	BOOL32 FAnimMontageController::IsMontagePlaying(const EAnimInstance& InInstance) const
	{
		for (INT32 Index = 0; Index < InInstance.Proxy.MontageSlotNode.GetMontageNum(); Index++)
		{
			if ((InInstance.Proxy.MontageSlotNode.GetMontageAt(Index))
				&& (InInstance.Proxy.MontageSlotNode.GetMontageAt(Index)->IsPlaying()))
			{
				return TRUE;
			}
		}
		return FALSE;
	}

	BOOL32 FAnimMontageController::IsMontagePlaying(const EAnimInstance& InInstance, const EString& InSlotName) const
	{
		for (INT32 Index = 0; Index < InInstance.Proxy.MontageSlotNode.GetMontageNum(); Index++)
		{
			EAnimMontageInstance* Montage = InInstance.Proxy.MontageSlotNode.GetMontageAt(Index);
			const EAnimMontageSection* Section = (Montage ? Montage->GetCurrentSection() : nullptr);
			if ((Section) && (Section->SlotName == InSlotName) && (Montage->IsPlaying()))
			{
				return TRUE;
			}
		}
		return FALSE;
	}

	EAnimMontageInstance* FAnimMontageController::GetMontageInstance(const EAnimInstance& InInstance) const
	{
		for (INT32 Index = 0; Index < InInstance.Proxy.MontageSlotNode.GetMontageNum(); Index++)
		{
			if (InInstance.Proxy.MontageSlotNode.GetMontageAt(Index))
			{
				return InInstance.Proxy.MontageSlotNode.GetMontageAt(Index);
			}
		}
		return nullptr;
	}

	EAnimMontageInstance* FAnimMontageController::GetMontageInstanceBySlot(const EAnimInstance& InInstance
		, const EString& InSlotName) const
	{
		for (INT32 Index = 0; Index < InInstance.Proxy.MontageSlotNode.GetMontageNum(); Index++)
		{
			EAnimMontageInstance* Montage = InInstance.Proxy.MontageSlotNode.GetMontageAt(Index);
			const EAnimMontageSection* Section = (Montage ? Montage->GetCurrentSection() : nullptr);
			if ((Section) && (Section->SlotName == InSlotName))
			{
				return Montage;
			}
		}
		return nullptr;
	}

	INT32 FAnimMontageController::GetMontageInstanceCount(const EAnimInstance& InInstance) const
	{
		return InInstance.Proxy.MontageSlotNode.GetMontageNum();
	}

	EAnimMontageInstance* FAnimMontageController::GetMontageInstanceAt(const EAnimInstance& InInstance
		, INT32 InIndex) const
	{
		if ((InIndex < 0) || (InIndex >= InInstance.Proxy.MontageSlotNode.GetMontageNum()))
		{
			return nullptr;
		}
		return InInstance.Proxy.MontageSlotNode.GetMontageAt(InIndex);
	}

	void FAnimMontageController::CommitSideEffects(EAnimInstance& InInstance, FLOAT InDeltaSeconds)
	{
		BOOL32 bMontageOrderDirty = FALSE;
		BOOL32 bMontagesRemoved = FALSE;
		TArray<EAnimMontageInstance*> PassMontages;
		TArray<BOOL32> PassAliveFlags;
		{
			const TArray<BOOL32>& MontageAliveFlags = InInstance.Proxy.MontageSlotNode.GetAliveFlags();
			const INT32 PassCount = EMath::Min(MontageAliveFlags.Num(), InInstance.Proxy.MontageSlotNode.GetMontageNum());
			PassMontages.Reserve(PassCount);
			PassAliveFlags.Reserve(PassCount);
			for (INT32 Index = 0; Index < PassCount; Index++)
			{
				PassMontages.Add(InInstance.Proxy.MontageSlotNode.GetMontageAt(Index));
				PassAliveFlags.Add(MontageAliveFlags[Index]);
			}
		}
		for (INT32 Index = 0; Index < PassMontages.Num(); Index++)
		{
			EAnimMontageInstance* Montage = PassMontages[Index];
			if ((!Montage) || (FindMontageIndex(InInstance.Proxy.MontageSlotNode, Montage) < 0))
			{
				continue;
			}
			const BOOL32 bAlive = PassAliveFlags[Index];
			const BOOL32 bAdvanced = Montage->HasClipAdvancedThisFrame();
			if (bAdvanced)
			{
				const EAnimMontageSection* MontageSection = Montage->GetCurrentSection();
				if (MontageSection)
				{
					InInstance.UpdateNotifyStates(Montage->GetActiveNotifyStates(), MontageSection->Notifies
						, Montage->GetClipPlayer(), TRUE, InDeltaSeconds);
				}
				if (FindMontageIndex(InInstance.Proxy.MontageSlotNode, Montage) < 0)
				{
					continue;
				}
				InInstance.DispatchNotifies(Montage->GetClipPlayer());
				if (FindMontageIndex(InInstance.Proxy.MontageSlotNode, Montage) < 0)
				{
					continue;
				}
				InInstance.DispatchMontageSectionNotifies(*Montage);
				if (FindMontageIndex(InInstance.Proxy.MontageSlotNode, Montage) < 0)
				{
					continue;
				}
			}
			if ((!bAlive) || (Montage->IsStopping()))
			{
				InInstance.EndNotifyStates(Montage->GetActiveNotifyStates());
				if (FindMontageIndex(InInstance.Proxy.MontageSlotNode, Montage) < 0)
				{
					continue;
				}
				if (Montage->HasBroadcastBlendingOut() == FALSE)
				{
					Montage->MarkBlendingOutBroadcast();
					const EAnimMontage* EndedMontage = Montage->GetMontage();
					const BOOL32 bInterrupted = (Montage->WasNaturalFinish() == FALSE) ? TRUE : FALSE;
					if (EndedMontage)
					{
						InInstance.OnMontageBlendingOut.Broadcast(EndedMontage, bInterrupted);
					}
					if (FindMontageIndex(InInstance.Proxy.MontageSlotNode, Montage) < 0)
					{
						continue;
					}
				}
			}
			// The section's final notify window is consumed above; only now is it safe to
			// reset the clip time for the chained section.
			if (Montage->HasPendingSectionTransition())
			{
				// The chained section has its own timeline; close the old windows first.
				InInstance.EndNotifyStates(Montage->GetActiveNotifyStates());
				if (FindMontageIndex(InInstance.Proxy.MontageSlotNode, Montage) < 0)
				{
					continue;
				}
				Montage->ApplyPendingSectionTransition();
				// The chained section restarts its timeline; do not difference across the cut.
				InInstance.ResetRootMotionState();
				const EAnimMontageSection* AppliedSection = Montage->GetCurrentSection();
				if (AppliedSection)
				{
					// A slot hosts one layer. A chained section that moved to another slot must
					// clear any layer that already occupied it.
					for (INT32 OtherIndex = InInstance.Proxy.MontageSlotNode.GetMontageNum() - 1; OtherIndex >= 0; OtherIndex--)
					{
						EAnimMontageInstance* Other = InInstance.Proxy.MontageSlotNode.GetMontageAt(OtherIndex);
						const EAnimMontageSection* OtherSection = (Other ? Other->GetCurrentSection() : nullptr);
						if ((Other) && (Other != Montage) && (OtherSection)
							&& (OtherSection->SlotName == AppliedSection->SlotName))
						{
							InInstance.EndNotifyStates(Other->GetActiveNotifyStates());
							const EAnimMontage* ReplacedAsset = Other->GetMontage();
							InInstance.Proxy.MontageSlotNode.RemoveAt(OtherIndex);
							if (ReplacedAsset)
							{
								InInstance.OnMontageBlendingOut.Broadcast(ReplacedAsset, TRUE);
								InInstance.OnMontageEnded.Broadcast(ReplacedAsset, TRUE);
							}
						}
					}
				}
				InInstance.RefreshAnimationAssetHolders();
				bMontageOrderDirty = TRUE;
			}
		}
		// Remove finished layers after every callback has seen this frame. Resolve by pointer
		// because a notify callback may have inserted, reordered or removed montages.
		for (INT32 Index = PassMontages.Num() - 1; Index >= 0; Index--)
		{
			if (PassAliveFlags[Index])
			{
				continue;
			}
			const INT32 CurrentIndex = FindMontageIndex(InInstance.Proxy.MontageSlotNode, PassMontages[Index]);
			if (CurrentIndex < 0)
			{
				continue;
			}
			const EAnimMontage* EndedAsset = nullptr;
			BOOL32 bInterrupted = TRUE;
			if (EAnimMontageInstance* Montage = InInstance.Proxy.MontageSlotNode.GetMontageAt(CurrentIndex))
			{
				InInstance.EndNotifyStates(Montage->GetActiveNotifyStates());
				EndedAsset = Montage->GetMontage();
				bInterrupted = (Montage->WasNaturalFinish() == FALSE) ? TRUE : FALSE;
			}
			const INT32 RemoveIndex = FindMontageIndex(InInstance.Proxy.MontageSlotNode, PassMontages[Index]);
			if (RemoveIndex >= 0)
			{
				InInstance.Proxy.MontageSlotNode.RemoveAt(RemoveIndex);
				bMontagesRemoved = TRUE;
			}
			if (EndedAsset)
			{
				InInstance.OnMontageEnded.Broadcast(EndedAsset, bInterrupted);
			}
		}
		if (bMontagesRemoved)
		{
			InInstance.RefreshAnimationAssetHolders();
		}
		if (bMontageOrderDirty)
		{
			InInstance.Proxy.MontageSlotNode.SortByLayerPriority();
		}
		RefreshMontageAssetLeases();
	}

	void FAnimMontageController::ClearAllMontages(EAnimInstance& InInstance)
	{
		for (INT32 Index = 0; Index < InInstance.Proxy.MontageSlotNode.GetMontageNum(); Index++)
		{
			if (EAnimMontageInstance* Montage = InInstance.Proxy.MontageSlotNode.GetMontageAt(Index))
			{
				InInstance.EndNotifyStates(Montage->GetActiveNotifyStates());
			}
		}
		InInstance.Proxy.MontageSlotNode.Clear();
		InInstance.ResetRootMotionState();
		RefreshMontageAssetLeases();
		InInstance.RefreshAnimationAssetHolders();
	}

	void FAnimMontageController::RefreshMontageAssetLeases()
	{
		ActiveMontageScratch.SetNum(0);
		for (INT32 Index = 0; Index < Stack.GetMontageNum(); Index++)
		{
			const EAnimMontageInstance* Instance = Stack.GetMontageAt(Index);
			const EAnimMontage* Montage = (Instance ? Instance->GetMontage() : nullptr);
			if ((!Montage) || (ActiveMontageScratch.Find(Montage) != static_cast<UINT32>(-1)))
			{
				continue;
			}
			ActiveMontageScratch.Add(Montage);
		}
		// Reconcile incrementally: keep leases for still-active montages, release only the
		// ones that left the stack, and prune the not-managed marker the same way.
		for (INT32 Index = LeasedMontageAssets.Num() - 1; Index >= 0; Index--)
		{
			const EAnimMontage* Montage = LeasedMontageAssets[Index];
			if (ActiveMontageScratch.Find(Montage) == static_cast<UINT32>(-1))
			{
				LeasedMontageAssets.RemoveAt(Index);
				MontageAssetLeases.RemoveAt(Index);
			}
		}
		for (INT32 Index = UnleasedMontages.Num() - 1; Index >= 0; Index--)
		{
			if (ActiveMontageScratch.Find(UnleasedMontages[Index]) == static_cast<UINT32>(-1))
			{
				UnleasedMontages.RemoveAt(Index);
			}
		}
		for (INT32 Index = 0; Index < ActiveMontageScratch.Num(); Index++)
		{
			const EAnimMontage* Montage = ActiveMontageScratch[Index];
			if ((LeasedMontageAssets.Find(Montage) != static_cast<UINT32>(-1))
				|| (UnleasedMontages.Find(Montage) != static_cast<UINT32>(-1)))
			{
				continue;
			}
			TUniquePtr<TAssetLease<EAnimMontageAsset, EAnimMontageManager>> Lease;
			if (EAnimMontageManager::GetManagerSingleton()->AcquireMontageLeaseByResource(Montage, Lease))
			{
				LeasedMontageAssets.Add(Montage);
				MontageAssetLeases.Add(static_cast<TUniquePtr<TAssetLease<EAnimMontageAsset, EAnimMontageManager>>&&>(Lease));
			}
			else
			{
				UnleasedMontages.Add(Montage);
			}
		}
	}

	BOOL32 FAnimMontageController::HasFullBodyMontage(const EAnimInstance& InInstance) const
	{
		return ((FindFullBodyMontage(InInstance) != nullptr) ? TRUE : FALSE);
	}

	EAnimMontageInstance* FAnimMontageController::FindFullBodyMontage(const EAnimInstance& InInstance) const
	{
		for (INT32 Index = 0; Index < InInstance.Proxy.MontageSlotNode.GetMontageNum(); Index++)
		{
			EAnimMontageInstance* Montage = InInstance.Proxy.MontageSlotNode.GetMontageAt(Index);
			if ((Montage) && (Montage->IsFullBody() != FALSE) && (Montage->IsAdditive() == FALSE)
				&& (Montage->GetLayerWeight() > 1.0e-4f))
			{
				return Montage;
			}
		}
		return nullptr;
	}

}
