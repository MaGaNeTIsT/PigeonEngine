#pragma once

#include <CoreMinimal.h>

#include <Animation/MotionMatching/MotionDatabaseBake.h>

namespace PigeonEngine
{
	/*
	* One contiguous contact interval in a baked MotionDatabase clip. Mask bit 0 is the left
	* foot and bit 1 the right; a zero mask is a both-feet-swing interval. Times are clip
	* seconds, and the segment is clipped to one clip so a timeline never spans two clips.
	*/
	struct FMotionDatabaseContactSegment
	{
	public:
		INT32	ClipIndex = -1;
		FLOAT	StartTime = 0.0f;
		FLOAT	EndTime = 0.0f;
		UINT8	FootMask = 0u;
	};

	/*
	* Pure contact-timeline builder shared by the editor and the sanity check. Consecutive
	* frames with the same mask merge; a clip boundary always starts a new segment.
	*/
	inline void BuildMotionDatabaseContactTimeline(const FMotionDatabaseBakedData& InData
		, FLOAT InSampleRate, TArray<FMotionDatabaseContactSegment>& OutSegments)
	{
		OutSegments.Empty();
		if (InData.Frames.Num() <= 0)
		{
			return;
		}
		const FLOAT FrameStep = ((InSampleRate > 1.0e-4f) ? (1.0f / InSampleRate) : 0.0333333f);
		// One frame step past the last sample is a contact-window convenience, but a segment
		// must never run past its clip's authored duration.
		auto ResolveSegmentEnd = [&InData](INT32 InClipIndex, FLOAT InEndTime) -> FLOAT
		{
			if ((InClipIndex >= 0) && (InClipIndex < InData.ClipDurations.Num())
				&& (InData.ClipDurations[InClipIndex] > 0.0f))
			{
				return EMath::Min(InEndTime, InData.ClipDurations[InClipIndex]);
			}
			return InEndTime;
		};
		INT32 CurrentClip = -1;
		UINT8 CurrentMask = 0u;
		FLOAT SegmentStart = 0.0f;
		FLOAT LastTime = 0.0f;
		BOOL32 bHasSegment = FALSE;
		for (INT32 FrameIndex = 0; FrameIndex < InData.Frames.Num(); FrameIndex++)
		{
			const FMotionDatabaseFrame& Frame = InData.Frames[FrameIndex];
			const FLOAT FrameTime = EMath::Max(Frame.Time, 0.0f);
			if ((bHasSegment == FALSE) || (Frame.ClipIndex != CurrentClip)
				|| (Frame.Contact.Mask != CurrentMask))
			{
				if (bHasSegment != FALSE)
				{
					FMotionDatabaseContactSegment Segment;
					Segment.ClipIndex = CurrentClip;
					Segment.StartTime = SegmentStart;
					Segment.EndTime = ResolveSegmentEnd(CurrentClip, ((Frame.ClipIndex != CurrentClip)
						? (LastTime + FrameStep) : FrameTime));
					Segment.FootMask = CurrentMask;
					if (Segment.EndTime > Segment.StartTime + 1.0e-5f)
					{
						OutSegments.Add(Segment);
					}
				}
				CurrentClip = Frame.ClipIndex;
				CurrentMask = Frame.Contact.Mask;
				SegmentStart = FrameTime;
				bHasSegment = TRUE;
			}
			LastTime = FrameTime;
		}
		if (bHasSegment != FALSE)
		{
			FMotionDatabaseContactSegment Segment;
			Segment.ClipIndex = CurrentClip;
			Segment.StartTime = SegmentStart;
			Segment.EndTime = ResolveSegmentEnd(CurrentClip, LastTime + FrameStep);
			Segment.FootMask = CurrentMask;
			if (Segment.EndTime > Segment.StartTime + 1.0e-5f)
			{
				OutSegments.Add(Segment);
			}
		}
	}
}
