#include <Animation/Runtime/AnimationClipPlayer.h>

#include <Animation/Core/AnimationBoneContainer.h>
#include <Animation/Core/AnimationPose.h>
#include <Animation/Core/AnimationRootMotion.h>
#include <Animation/Core/AnimationSampler.h>
#include <Animation/Core/SkeletonBinding.h>

#include <AnimationAsset/AnimationAsset.h>
#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{

	namespace
	{
		FLOAT SampleFloatCurve(const TArray<EFloatAnimationCurve::TKey>& InKeys, FLOAT InTime)
		{
			if (InKeys.Num() <= 0)
			{
				return 0.0f;
			}
			if (InTime <= InKeys[0].Time)
			{
				return InKeys[0].Value;
			}
			const INT32 LastKeyIndex = InKeys.Num() - 1;
			if (InTime >= InKeys[LastKeyIndex].Time)
			{
				return InKeys[LastKeyIndex].Value;
			}

			INT32 LowerIndex = 0;
			INT32 UpperIndex = InKeys.Num() - 1;
			while ((LowerIndex + 1) < UpperIndex)
			{
				const INT32 MiddleIndex = (LowerIndex + UpperIndex) / 2;
				if (InKeys[MiddleIndex].Time <= InTime)
				{
					LowerIndex = MiddleIndex;
				}
				else
				{
					UpperIndex = MiddleIndex;
				}
			}
			const FLOAT Span = InKeys[UpperIndex].Time - InKeys[LowerIndex].Time;
			if (Span <= 1.0e-6f)
			{
				return InKeys[UpperIndex].Value;
			}
			const FLOAT Alpha = EMath::Clamp((InTime - InKeys[LowerIndex].Time) / Span, 0.0f, 1.0f);
			return InKeys[LowerIndex].Value + ((InKeys[UpperIndex].Value - InKeys[LowerIndex].Value) * Alpha);
		}
	}

	void EAnimationClipPlayer::Reset()
	{
		Clip = nullptr;
		ClipIndex = -1;
		PositionSeconds = 0.0f;
		PreviousPositionSeconds = 0.0f;
		PlayRate = 1.0f;
		LoopMode = ANIMATION_LOOP_REPEAT;
		PlayDirection = 1;
		bPlaying = FALSE;
		bFinished = FALSE;
		bLoopedLastAdvance = FALSE;
		bFirstAdvance = TRUE;
		LastAdvanceSegments.Empty();
		bRootMotionResetReferencePending = FALSE;
	}

	void EAnimationClipPlayer::SetClip(const ESkeletonAnimationClip* InClip, INT32 InClipIndex)
	{
		Clip = InClip;
		ClipIndex = InClipIndex;
		PositionSeconds = 0.0f;
		PreviousPositionSeconds = 0.0f;
		PlayDirection = 1;
		bFinished = FALSE;
		bLoopedLastAdvance = FALSE;
		bFirstAdvance = TRUE;
		LastAdvanceSegments.Empty();
		bRootMotionResetReferencePending = TRUE;
		if (!Clip)
		{
			bPlaying = FALSE;
		}
	}

	const ESkeletonAnimationClip* EAnimationClipPlayer::GetClip() const
	{
		return Clip;
	}

	void EAnimationClipPlayer::Play()
	{
		if (Clip)
		{
			bPlaying = TRUE;
			bFinished = FALSE;
		}
	}

	void EAnimationClipPlayer::Pause()
	{
		bPlaying = FALSE;
	}

	BOOL32 EAnimationClipPlayer::IsPlaying() const
	{
		return bPlaying;
	}

	BOOL32 EAnimationClipPlayer::HasFinished() const
	{
		return bFinished;
	}

	void EAnimationClipPlayer::SetPlayRate(FLOAT InPlayRate)
	{
		PlayRate = InPlayRate;
	}

	FLOAT EAnimationClipPlayer::GetPlayRate() const
	{
		return PlayRate;
	}

	void EAnimationClipPlayer::SetLoopMode(EAnimationLoopMode InLoopMode)
	{
		LoopMode = InLoopMode;
		PlayDirection = 1;
	}

	EAnimationLoopMode EAnimationClipPlayer::GetLoopMode() const
	{
		return LoopMode;
	}

	void EAnimationClipPlayer::SetPositionSeconds(FLOAT InPositionSeconds)
	{
		const FLOAT DurationSeconds = GetClipDurationSeconds();
		if (DurationSeconds <= 0.0f)
		{
			PositionSeconds = 0.0f;
			return;
		}
		PositionSeconds = EMath::Clamp(InPositionSeconds, 0.0f, DurationSeconds);
		// A seek is a jump, not playback; the next Advance must not treat the skipped span
		// as crossed notify events.
		PreviousPositionSeconds = PositionSeconds;
		PlayDirection = 1;
		bFinished = FALSE;
		bLoopedLastAdvance = FALSE;
		bFirstAdvance = FALSE;
		LastAdvanceSegments.Empty();
	}

	FLOAT EAnimationClipPlayer::GetPositionSeconds() const
	{
		return PositionSeconds;
	}

	void EAnimationClipPlayer::SetPositionSecondsPreservingAdvanceSegments(FLOAT InPositionSeconds)
	{
		const FLOAT DurationSeconds = GetClipDurationSeconds();
		if (DurationSeconds <= 0.0f)
		{
			PositionSeconds = 0.0f;
			return;
		}
		PositionSeconds = EMath::Clamp(InPositionSeconds, 0.0f, DurationSeconds);
		PreviousPositionSeconds = PositionSeconds;
		bFinished = FALSE;
		bFirstAdvance = FALSE;
	}

	INT32 EAnimationClipPlayer::GetPlayDirection() const
	{
		return PlayDirection;
	}

	void EAnimationClipPlayer::SetPlayDirection(INT32 InDirection)
	{
		PlayDirection = (InDirection < 0) ? -1 : 1;
	}

	FLOAT EAnimationClipPlayer::GetPreviousPositionSeconds() const
	{
		return PreviousPositionSeconds;
	}

	BOOL32 EAnimationClipPlayer::HasLoopedLastAdvance() const
	{
		return bLoopedLastAdvance;
	}

	void EAnimationClipPlayer::Advance(FLOAT InDeltaSeconds)
	{
		LastAdvanceSegments.SetNum(0);
		if ((!bPlaying) || (!Clip))
		{
			return;
		}

		const FLOAT DurationSeconds = GetClipDurationSeconds();
		if (DurationSeconds <= 0.0f)
		{
			PositionSeconds = 0.0f;
			bPlaying = FALSE;
			bFinished = TRUE;
			return;
		}

		if ((!EMath::IsFinite(InDeltaSeconds)) || (!EMath::IsFinite(PlayRate)))
		{
			return;
		}
		const FLOAT RootMotionStartSeconds = ((bFirstAdvance != FALSE) ? 0.0f : PositionSeconds);
		if (bFirstAdvance)
		{
			// Start just before zero so a notify authored at exactly 0 fires on the first
			// frame. After this frame the interval is the normal half-open (previous, current].
			PreviousPositionSeconds = -1.0f;
			bFirstAdvance = FALSE;
		}
		else
		{
			PreviousPositionSeconds = PositionSeconds;
		}
		bLoopedLastAdvance = FALSE;

		const FLOAT Travel = InDeltaSeconds * PlayRate;
		auto AddSegment = [this](FLOAT InStart, FLOAT InEnd) -> void
		{
			if (EMath::Abs(InEnd - InStart) <= 1.0e-7f)
			{
				return;
			}
			FAnimClipTimeSegment& Segment = LastAdvanceSegments.AddDefaultGetRef();
			Segment.StartSeconds = InStart;
			Segment.EndSeconds = InEnd;
		};
		switch (LoopMode)
		{
		case ANIMATION_LOOP_REPEAT:
		{
			const FLOAT UnwrappedPosition = PositionSeconds + Travel;
			bLoopedLastAdvance = ((UnwrappedPosition < 0.0f) || (UnwrappedPosition >= DurationSeconds)) ? TRUE : FALSE;
			// Root motion follows the actual clip-time path; crossing a boundary records the
			// pre-wrap and post-wrap intervals separately so no seam distance is lost.
			FLOAT Remaining = Travel;
			FLOAT Cursor = RootMotionStartSeconds;
			INT32 Guard = 0;
			while ((EMath::Abs(Remaining) > 1.0e-7f) && (Guard++ < 4096))
			{
				if (Remaining > 0.0f)
				{
					const FLOAT Distance = DurationSeconds - Cursor;
					if (Distance > 1.0e-7f)
					{
						const FLOAT Step = EMath::Min(Remaining, Distance);
						AddSegment(Cursor, Cursor + Step);
						Cursor += Step;
						Remaining -= Step;
					}
					if (Remaining > 1.0e-7f)
					{
						Cursor = 0.0f;
					}
				}
				else
				{
					const FLOAT Distance = Cursor;
					if (Distance > 1.0e-7f)
					{
						const FLOAT Step = EMath::Min(-Remaining, Distance);
						AddSegment(Cursor, Cursor - Step);
						Cursor -= Step;
						Remaining += Step;
					}
					if (Remaining < -1.0e-7f)
					{
						Cursor = DurationSeconds;
					}
				}
			}
			PositionSeconds = EMath::FMod(UnwrappedPosition, DurationSeconds);
			if (PositionSeconds < 0.0f)
			{
				PositionSeconds += DurationSeconds;
				if (PositionSeconds >= DurationSeconds)
				{
					PositionSeconds = 0.0f;
				}
			}
			break;
		}
		case ANIMATION_LOOP_PINGPONG:
		{
			const FLOAT UnwrappedPosition = PositionSeconds + (Travel * static_cast<FLOAT>(PlayDirection));
			INT32 MoveDirection = ((Travel * static_cast<FLOAT>(PlayDirection)) >= 0.0f) ? 1 : -1;
			FLOAT Remaining = EMath::Abs(Travel);
			FLOAT Cursor = RootMotionStartSeconds;
			INT32 Guard = 0;
			while ((Remaining > 1.0e-7f) && (Guard++ < 4096))
			{
				const FLOAT Distance = ((MoveDirection > 0) ? (DurationSeconds - Cursor) : Cursor);
				if (Distance > 1.0e-7f)
				{
					const FLOAT Step = EMath::Min(Remaining, Distance);
					AddSegment(Cursor, Cursor + (static_cast<FLOAT>(MoveDirection) * Step));
					Cursor += (static_cast<FLOAT>(MoveDirection) * Step);
					Remaining -= Step;
				}
				if (Remaining > 1.0e-7f)
				{
					MoveDirection = -MoveDirection;
					Cursor = ((MoveDirection > 0) ? 0.0f : DurationSeconds);
				}
			}
			if ((UnwrappedPosition > DurationSeconds) || (UnwrappedPosition < 0.0f))
			{
				const FLOAT Period = 2.0f * DurationSeconds;
				FLOAT Wrapped = EMath::FMod(UnwrappedPosition, Period);
				if (Wrapped < 0.0f)
				{
					Wrapped += Period;
				}
				if ((Wrapped > DurationSeconds) || ((UnwrappedPosition < 0.0f) && (Wrapped >= DurationSeconds)))
				{
					PositionSeconds = EMath::Clamp(Period - Wrapped, 0.0f, DurationSeconds);
					PlayDirection = -PlayDirection;
				}
				else
				{
					PositionSeconds = EMath::Clamp(Wrapped, 0.0f, DurationSeconds);
				}
			}
			else
			{
				PositionSeconds = UnwrappedPosition;
			}
			break;
		}
		case ANIMATION_LOOP_CLAMP:
			// Hold the first/last frame but stay in the playing state, so a caller can seek
			// away from the end without treating the clip as finished.
		{
			const FLOAT NewPosition = EMath::Clamp(PositionSeconds + Travel, 0.0f, DurationSeconds);
			AddSegment(RootMotionStartSeconds, NewPosition);
			PositionSeconds = NewPosition;
			break;
		}
		case ANIMATION_LOOP_ONCE:
		default:
		{
			const FLOAT NewPosition = EMath::Clamp(PositionSeconds + Travel, 0.0f, DurationSeconds);
			AddSegment(RootMotionStartSeconds, NewPosition);
			PositionSeconds += Travel;
			if ((Travel > 0.0f) && (PositionSeconds >= DurationSeconds))
			{
				PositionSeconds = DurationSeconds;
				bPlaying = FALSE;
				bFinished = TRUE;
			}
			else if ((Travel < 0.0f) && (PositionSeconds <= 0.0f))
			{
				PositionSeconds = 0.0f;
				bPlaying = FALSE;
				bFinished = TRUE;
			}
			else
			{
				PositionSeconds = NewPosition;
			}
			break;
		}
		}
	}

	BOOL32 EAnimationClipPlayer::Evaluate(const ESkeletonBinding& InBinding, TArray<EBoneTransform>& InOutPose) const
	{
		if ((!Clip) || (!InBinding.IsValid()) || (InOutPose.Num() <= 0))
		{
			return FALSE;
		}

		const FLOAT TicksPerSecond = GetTicksPerSecond();
		FLOAT KeyTime = PositionSeconds * TicksPerSecond;
		if (LoopMode == ANIMATION_LOOP_REPEAT)
		{
			KeyTime = EAnimationSampler::WrapKeyTime(KeyTime, Clip->Duration);
		}
		else
		{
			KeyTime = EMath::Clamp(KeyTime, 0.0f, Clip->Duration);
		}

		TArray<EBoneTransform>& RelativeTransforms = InOutPose;
		for (INT32 CurveIndex = 0; CurveIndex < Clip->AnimationCurves.Num(); CurveIndex++)
		{
			const INT32 BoneIndex = InBinding.GetBoneIndex(ClipIndex, CurveIndex);
			if ((BoneIndex < 0) || (BoneIndex >= RelativeTransforms.Num())
				|| (!InBinding.IsBoneActive(BoneIndex)))
			{
				continue;
			}

			const EBoneAnimationCurve& Curve = Clip->AnimationCurves[CurveIndex];
			EAnimationCompression::SampleCurve(Curve, KeyTime, Clip->Duration, RelativeTransforms[BoneIndex]);
		}
		return TRUE;
	}

	BOOL32 EAnimationClipPlayer::Evaluate(const ESkeletonBinding& InBinding, FAnimPose& InOutPose
		, BOOL32 bApplyRootMotion) const
	{
		const BOOL32 bBonesEvaluated = Evaluate(InBinding, InOutPose.LocalTransforms);
		// SetNum(0) keeps the buffer capacity; Empty() would free it every sampled frame.
		InOutPose.Curves.SetNum(0);
		if (!Clip)
		{
			return bBonesEvaluated;
		}

		const FLOAT TicksPerSecond = GetTicksPerSecond();
		FLOAT KeyTime = PositionSeconds * TicksPerSecond;
		if (LoopMode == ANIMATION_LOOP_REPEAT)
		{
			KeyTime = EAnimationSampler::WrapKeyTime(KeyTime, Clip->Duration);
		}
		else
		{
			KeyTime = EMath::Clamp(KeyTime, 0.0f, Clip->Duration);
		}
		for (INT32 CurveIndex = 0; CurveIndex < Clip->FloatCurves.Num(); CurveIndex++)
		{
			const EFloatAnimationCurve& Curve = Clip->FloatCurves[CurveIndex];
			EAnimCurveMath::SetValue(InOutPose.Curves, Curve.Name
				, SampleFloatCurve(Curve.Keys, KeyTime));
		}
		InOutPose.RootMotion = FAnimRootMotionDelta();
		if ((bApplyRootMotion != FALSE) && (Clip->RootMotion.IsEnabled() != FALSE)
			&& (ClipIndex >= 0) && (InBinding.GetSkeleton()))
		{
			const BOOL32 bRelative = EAnimRootMotion::MakePoseRootRelative(InBinding, ClipIndex, *Clip
				, InBinding.GetSkeleton(), nullptr, InOutPose);
			const BOOL32 bSampled = EAnimRootMotion::SampleClipDelta(InBinding, ClipIndex, *Clip
				, LastAdvanceSegments, InOutPose.RootMotion);
			InOutPose.RootMotion.bResetRootMotionReference = ConsumeRootMotionReferenceReset();
			(void)bRelative;
			(void)bSampled;
		}
		return ((bBonesEvaluated) || (InOutPose.Curves.Num() > 0)) ? TRUE : FALSE;
	}

	BOOL32 EAnimationClipPlayer::Evaluate(const ESkeletonBinding& InBinding, const FBoneContainer& InBoneContainer
		, FAnimPose& InOutPose, BOOL32 bApplyRootMotion) const
	{
		if ((!Clip) || (!InBinding.IsValid()) || (!InBoneContainer.IsValid())
			|| (InOutPose.LocalTransforms.Num() != InBoneContainer.GetBoneNum()))
		{
			return FALSE;
		}

		const FLOAT TicksPerSecond = GetTicksPerSecond();
		FLOAT KeyTime = PositionSeconds * TicksPerSecond;
		if (LoopMode == ANIMATION_LOOP_REPEAT)
		{
			KeyTime = EAnimationSampler::WrapKeyTime(KeyTime, Clip->Duration);
		}
		else
		{
			KeyTime = EMath::Clamp(KeyTime, 0.0f, Clip->Duration);
		}

		for (INT32 CurveIndex = 0; CurveIndex < Clip->AnimationCurves.Num(); CurveIndex++)
		{
			const INT32 SkeletonBoneIndex = InBinding.GetBoneIndex(ClipIndex, CurveIndex);
			if ((SkeletonBoneIndex < 0) || (!InBinding.IsBoneActive(SkeletonBoneIndex)))
			{
				continue;
			}
			const INT32 CompactBoneIndex = InBoneContainer.GetCompactBoneIndex(SkeletonBoneIndex);
			if ((CompactBoneIndex < 0) || (CompactBoneIndex >= InOutPose.LocalTransforms.Num()))
			{
				continue;
			}

			const EBoneAnimationCurve& Curve = Clip->AnimationCurves[CurveIndex];
			EAnimationCompression::SampleCurve(Curve, KeyTime, Clip->Duration
				, InOutPose.LocalTransforms[CompactBoneIndex]);
		}

		InOutPose.Curves.SetNum(0);
		for (INT32 CurveIndex = 0; CurveIndex < Clip->FloatCurves.Num(); CurveIndex++)
		{
			const EFloatAnimationCurve& Curve = Clip->FloatCurves[CurveIndex];
			EAnimCurveMath::SetValue(InOutPose.Curves, Curve.Name
				, SampleFloatCurve(Curve.Keys, KeyTime));
		}
		InOutPose.RootMotion = FAnimRootMotionDelta();
		if ((bApplyRootMotion != FALSE) && (Clip->RootMotion.IsEnabled() != FALSE)
			&& (ClipIndex >= 0) && (InBinding.GetSkeleton()))
		{
			const BOOL32 bRelative = EAnimRootMotion::MakePoseRootRelative(InBinding, ClipIndex, *Clip
				, InBinding.GetSkeleton(), &InBoneContainer, InOutPose);
			const BOOL32 bSampled = EAnimRootMotion::SampleClipDelta(InBinding, ClipIndex, *Clip
				, LastAdvanceSegments, InOutPose.RootMotion);
			InOutPose.RootMotion.bResetRootMotionReference = ConsumeRootMotionReferenceReset();
			(void)bRelative;
			(void)bSampled;
		}
		return ((Clip->AnimationCurves.Num() > 0) || (InOutPose.Curves.Num() > 0)) ? TRUE : FALSE;
	}

	FLOAT EAnimationClipPlayer::GetClipDurationSeconds() const
	{
		if ((!Clip) || (Clip->Duration <= 0.0f))
		{
			return 0.0f;
		}
		return (Clip->Duration / GetTicksPerSecond());
	}

	FLOAT EAnimationClipPlayer::GetTicksPerSecond() const
	{
		// A source that did not declare a tick rate is treated as 30 fps, which is the
		// convention the old animation component used and what the editor preview already
		// falls back to.
		return (((Clip) && (Clip->TicksPerSecond > 1e-3f)) ? Clip->TicksPerSecond : EEngineSettings::ENGINE_ANIMATION_DEFAULT_TICKS_PER_SECOND);
	}

}
