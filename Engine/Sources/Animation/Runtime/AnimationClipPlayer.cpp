#include <Animation/Runtime/AnimationClipPlayer.h>

#include <Animation/Core/AnimationBoneContainer.h>
#include <Animation/Core/AnimationPose.h>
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
	}

	FLOAT EAnimationClipPlayer::GetPositionSeconds() const
	{
		return PositionSeconds;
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
		switch (LoopMode)
		{
		case ANIMATION_LOOP_REPEAT:
		{
			const FLOAT UnwrappedPosition = PositionSeconds + Travel;
			bLoopedLastAdvance = ((UnwrappedPosition < 0.0f) || (UnwrappedPosition >= DurationSeconds)) ? TRUE : FALSE;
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
			// Reflect at both ends in O(1) using the 2*Duration triangle period so large
			// deltas or stalls cannot spin.
			const FLOAT UnwrappedPosition = PositionSeconds + (Travel * static_cast<FLOAT>(PlayDirection));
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
			PositionSeconds = EMath::Clamp(PositionSeconds + Travel, 0.0f, DurationSeconds);
			break;
		case ANIMATION_LOOP_ONCE:
		default:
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
				PositionSeconds = EMath::Clamp(PositionSeconds, 0.0f, DurationSeconds);
			}
			break;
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

	BOOL32 EAnimationClipPlayer::Evaluate(const ESkeletonBinding& InBinding, FAnimPose& InOutPose) const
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
			FAnimCurveValue Value;
			Value.Name = Curve.Name;
			Value.Value = SampleFloatCurve(Curve.Keys, KeyTime);
			InOutPose.Curves.Add(Value);
		}
		return ((bBonesEvaluated) || (InOutPose.Curves.Num() > 0)) ? TRUE : FALSE;
	}

	BOOL32 EAnimationClipPlayer::Evaluate(const ESkeletonBinding& InBinding, const FBoneContainer& InBoneContainer
		, FAnimPose& InOutPose) const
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
			FAnimCurveValue Value;
			Value.Name = Curve.Name;
			Value.Value = SampleFloatCurve(Curve.Keys, KeyTime);
			InOutPose.Curves.Add(Value);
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
