#include <Animation/Core/SkeletalPaletteMapping.h>

namespace PigeonEngine
{
	BOOL32 BuildSkeletalPaletteMapping(const TArray<FSkeletalPaletteMappingEntry>& InEntries
		, const TArray<INT32>& InSkeletonToSnapshotIndex
		, BOOL32 bInCompact, BOOL32 bInRequestedCompact, INT32 InBoneLODDepth
		, INT32 InSnapshotMatrixNum, INT32 InPaletteSlotNum
		, FSkeletalPaletteMapping& OutMapping)
	{
		TArray<INT32> NoParents;
		TArray<INT32> NoEntryByBone;
		return BuildSkeletalPaletteMapping(InEntries, InSkeletonToSnapshotIndex, NoParents, NoEntryByBone
			, bInCompact, bInRequestedCompact, InBoneLODDepth, InSnapshotMatrixNum, InPaletteSlotNum
			, OutMapping);
	}

	BOOL32 BuildSkeletalPaletteMapping(const TArray<FSkeletalPaletteMappingEntry>& InEntries
		, const TArray<INT32>& InSkeletonToSnapshotIndex
		, const TArray<INT32>& InBoneParentIndices
		, const TArray<INT32>& InEntryIndexByBone
		, BOOL32 bInCompact, BOOL32 bInRequestedCompact, INT32 InBoneLODDepth
		, INT32 InSnapshotMatrixNum, INT32 InPaletteSlotNum
		, FSkeletalPaletteMapping& OutMapping)
	{
		OutMapping.Mode = ESkeletalPaletteMappingMode::None;
		OutMapping.ResolvedSnapshotIndex.Empty();
		OutMapping.ActiveEntryIndices.Empty();
		OutMapping.ActiveSlots.Empty();
		OutMapping.FallbackEntryIndices.Empty();
		OutMapping.FallbackUploadSlots.Empty();
		OutMapping.FallbackSlotSources.Empty();
		OutMapping.ActiveEntryNum = 0u;
		OutMapping.FallbackEntryNum = 0u;

		const INT32 SlotNum = EMath::Max(InPaletteSlotNum, 0);
		OutMapping.ResolvedSnapshotIndex.SetNum(InEntries.Num());
		OutMapping.FallbackEntryIndices.SetNum(InEntries.Num());
		OutMapping.FallbackUploadSlots.SetNum(InEntries.Num());
		OutMapping.ActiveSlots.SetNum(SlotNum);
		OutMapping.FallbackSlotSources.SetNum(SlotNum);
		TArray<BOOL32> EntryActive;
		EntryActive.SetNum(InEntries.Num());
		for (INT32 SlotIndex = 0; SlotIndex < SlotNum; SlotIndex++)
		{
			OutMapping.ActiveSlots[SlotIndex] = 0u;
			OutMapping.FallbackSlotSources[SlotIndex] = 0xFFFFu;
		}
		for (INT32 EntryIndex = 0; EntryIndex < InEntries.Num(); EntryIndex++)
		{
			OutMapping.ResolvedSnapshotIndex[EntryIndex] = -1;
			OutMapping.FallbackEntryIndices[EntryIndex] = -1;
			OutMapping.FallbackUploadSlots[EntryIndex] = 0xFFFFu;
			EntryActive[EntryIndex] = FALSE;
		}

		BOOL32 bResolved = FALSE;
		if (bInRequestedCompact == FALSE)
		{
			OutMapping.Mode = ESkeletalPaletteMappingMode::Dense;
			for (INT32 EntryIndex = 0; EntryIndex < InEntries.Num(); EntryIndex++)
			{
				const FSkeletalPaletteMappingEntry& Entry = InEntries[EntryIndex];
				const BOOL32 bActiveByDepth = ((InBoneLODDepth <= 0) || (Entry.BoneDepth <= InBoneLODDepth))
					? TRUE : FALSE;
				if ((bActiveByDepth != FALSE) && (Entry.BoneIndex < InSnapshotMatrixNum)
					&& (Entry.UploadSlot < SlotNum))
				{
					OutMapping.ResolvedSnapshotIndex[EntryIndex] = static_cast<INT32>(Entry.BoneIndex);
					OutMapping.ActiveEntryIndices.Add(EntryIndex);
					OutMapping.ActiveSlots[Entry.UploadSlot] = 1u;
					OutMapping.ActiveEntryNum += 1u;
					EntryActive[EntryIndex] = TRUE;
					bResolved = TRUE;
				}
			}
		}
		else if (bInCompact == FALSE)
		{
			// A malformed compact snapshot must not be reinterpreted as dense.
			OutMapping.Mode = ESkeletalPaletteMappingMode::FailClosed;
			return FALSE;
		}
		else
		{
			OutMapping.Mode = ESkeletalPaletteMappingMode::Compact;
			for (INT32 EntryIndex = 0; EntryIndex < InEntries.Num(); EntryIndex++)
			{
				const FSkeletalPaletteMappingEntry& Entry = InEntries[EntryIndex];
				INT32 SnapshotIndex = -1;
				if ((Entry.UploadSlot < SlotNum) && (Entry.BoneIndex < InSkeletonToSnapshotIndex.Num()))
				{
					SnapshotIndex = InSkeletonToSnapshotIndex[Entry.BoneIndex];
				}
				if ((SnapshotIndex >= 0) && (SnapshotIndex < InSnapshotMatrixNum))
				{
					OutMapping.ResolvedSnapshotIndex[EntryIndex] = SnapshotIndex;
					OutMapping.ActiveEntryIndices.Add(EntryIndex);
					OutMapping.ActiveSlots[Entry.UploadSlot] = 1u;
					OutMapping.ActiveEntryNum += 1u;
					EntryActive[EntryIndex] = TRUE;
					bResolved = TRUE;
				}
			}
		}

		// Inactive bones follow their nearest active ancestor. Copying the ancestor's final
		// palette row is the rigid bind-relative transform; it avoids the old inverse-bind
		// fallback that collapsed the mesh into bone-local space.
		if (InBoneParentIndices.Num() > 0)
		{
			for (INT32 EntryIndex = 0; EntryIndex < InEntries.Num(); EntryIndex++)
			{
				if (EntryActive[EntryIndex] != FALSE)
				{
					continue;
				}
				const FSkeletalPaletteMappingEntry& Entry = InEntries[EntryIndex];
				INT32 ParentIndex = ((Entry.BoneIndex < InBoneParentIndices.Num())
					? InBoneParentIndices[Entry.BoneIndex] : -1);
				INT32 Guard = 0;
				while ((ParentIndex >= 0) && (ParentIndex < InBoneParentIndices.Num())
					&& (ParentIndex < InEntryIndexByBone.Num()) && (Guard++ < InEntryIndexByBone.Num()))
				{
					const INT32 AncestorEntryIndex = InEntryIndexByBone[ParentIndex];
					if ((AncestorEntryIndex >= 0) && (AncestorEntryIndex < EntryActive.Num())
						&& (EntryActive[AncestorEntryIndex] != FALSE))
					{
						OutMapping.FallbackEntryIndices[EntryIndex] = AncestorEntryIndex;
						OutMapping.FallbackUploadSlots[EntryIndex] = InEntries[AncestorEntryIndex].UploadSlot;
						if (Entry.UploadSlot < SlotNum)
						{
							OutMapping.ActiveSlots[Entry.UploadSlot] = 1u;
							OutMapping.FallbackSlotSources[Entry.UploadSlot]
								= InEntries[AncestorEntryIndex].UploadSlot;
							OutMapping.FallbackEntryNum += 1u;
						}
						break;
					}
					ParentIndex = InBoneParentIndices[ParentIndex];
				}
			}
		}
		return bResolved;
	}
}
