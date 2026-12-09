#pragma once

#include <CoreMinimal.h>

namespace PigeonEngine
{

	/*
	* Resolves the mesh bind-pose palette against one skeletal snapshot. The proxy calls this
	* only when its mapping key changes; the per-frame path then walks ActiveEntryIndices and
	* multiplies only those entries.
	*/
	enum class ESkeletalPaletteMappingMode : UINT8
	{
		None = 0,
		Dense,
		Compact,
		FailClosed
	};

	struct FSkeletalPaletteMappingEntry
	{
	public:
		USHORT	BoneIndex = 0u;
		USHORT	UploadSlot = 0u;
		INT32	BoneDepth = 0;
	};

	struct FSkeletalPaletteMapping
	{
	public:
		ESkeletalPaletteMappingMode	Mode = ESkeletalPaletteMappingMode::None;
		// One value per entry; -1 means inactive. Inactive entries with an active ancestor use
		// FallbackEntryIndices to copy that ancestor's final palette row.
		TArray<INT32>	ResolvedSnapshotIndex;
		// Entries that produce an animated matrix this update, in palette order.
		TArray<INT32>	ActiveEntryIndices;
		// One byte per palette upload slot; nonzero when the slot is animated or follows an
		// active ancestor.
		TArray<UINT8>	ActiveSlots;
		UINT32			ActiveEntryNum = 0u;
		// Parallel to entries: nearest active ancestor entry, or -1 when the slot stays on the
		// bind/identity baseline.
		TArray<INT32>	FallbackEntryIndices;
		UINT32			FallbackEntryNum = 0u;
		// Parallel to entries: upload slot of the nearest active ancestor, or 0xFFFF. A fallback
		// slot can copy that ancestor's uploaded inverse-transpose row instead of inverting.
		TArray<USHORT>	FallbackUploadSlots;
		// Parallel to upload slots: ancestor slot to copy, or 0xFFFF. Upload-time form of the
		// entry mapping above.
		TArray<USHORT>	FallbackSlotSources;
	};

	BOOL32 BuildSkeletalPaletteMapping(const TArray<FSkeletalPaletteMappingEntry>& InEntries
		, const TArray<INT32>& InSkeletonToSnapshotIndex
		, const TArray<INT32>& InBoneParentIndices
		, const TArray<INT32>& InEntryIndexByBone
		, BOOL32 bInCompact, BOOL32 bInRequestedCompact, INT32 InBoneLODDepth
		, INT32 InSnapshotMatrixNum, INT32 InPaletteSlotNum
		, FSkeletalPaletteMapping& OutMapping);

	// Compatibility overload without ancestor information (tests and callers that only need
	// active/inactive slots).
	BOOL32 BuildSkeletalPaletteMapping(const TArray<FSkeletalPaletteMappingEntry>& InEntries
		, const TArray<INT32>& InSkeletonToSnapshotIndex
		, BOOL32 bInCompact, BOOL32 bInRequestedCompact, INT32 InBoneLODDepth
		, INT32 InSnapshotMatrixNum, INT32 InPaletteSlotNum
		, FSkeletalPaletteMapping& OutMapping);

}
