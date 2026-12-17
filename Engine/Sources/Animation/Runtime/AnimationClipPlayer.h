#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>
#include <SkeletonAsset/SkeletonAsset.h>

#include <Animation/Core/AnimationTypes.h>

namespace PigeonEngine
{

	struct ESkeletonAnimationClip;
	struct FAnimPose;
	class ESkeletonBinding;
	class FBoneContainer;

	/*
	* Playback state for one animation clip.
	*
	* The player owns time, play rate, loop mode and pause state; it does not own the clip
	* or the skeleton. Evaluate() writes sampled local transforms into the pose buffer the
	* caller already filled with the skeleton's default pose, so a clip that animates only
	* part of the skeleton leaves the other bones in their bind pose.
	*
	* PositionSeconds is the playback position in seconds. The asset stores key times in
	* ticks and Duration in ticks, so sampling converts with TicksPerSecond (falling back to
	* 30 when the source did not declare one).
	*/
	class EAnimationClipPlayer
	{
	public:
		void Reset();

		void SetClip(const ESkeletonAnimationClip* InClip, INT32 InClipIndex);
		PE_NODISCARD const ESkeletonAnimationClip* GetClip() const;
		PE_NODISCARD INT32 GetClipIndex() const { return ClipIndex; }

		void Play();
		void Pause();
		PE_NODISCARD BOOL32 IsPlaying() const;
		// TRUE after a one-shot clip reached its end and stopped. Pause() does not set it,
		// so a paused clip can resume without being treated as finished.
		PE_NODISCARD BOOL32 HasFinished() const;

		void SetPlayRate(FLOAT InPlayRate);
		PE_NODISCARD FLOAT GetPlayRate() const;

		void SetLoopMode(EAnimationLoopMode InLoopMode);
		PE_NODISCARD EAnimationLoopMode GetLoopMode() const;

		void SetPositionSeconds(FLOAT InPositionSeconds);
		/*
		* Phase-sync adjustment: moves the playhead without discarding the advance segments
		* sampled for this frame, so root motion still reflects the clip's evaluated path.
		* Explicit seeks still use SetPositionSeconds and produce zero root motion.
		*/
		void SetPositionSecondsPreservingAdvanceSegments(FLOAT InPositionSeconds);
		PE_NODISCARD FLOAT GetPositionSeconds() const;
		PE_NODISCARD FLOAT GetPreviousPositionSeconds() const;
		PE_NODISCARD BOOL32 HasLoopedLastAdvance() const;
		PE_NODISCARD FLOAT GetClipDurationSeconds() const;
		// Ping-pong travel direction; +1 forward, -1 backward. Other loop modes derive their
		// direction from the play rate sign, so preserving this only matters for ping-pong.
		PE_NODISCARD INT32 GetPlayDirection() const;
		void SetPlayDirection(INT32 InDirection);

		/*
		* Advances the playback position by InDeltaSeconds according to the loop mode. A
		* negative play rate is supported; ping-pong keeps its own direction so a seek does
		* not leave it travelling the wrong way.
		*/
		void Advance(FLOAT InDeltaSeconds);

		/*
		* Samples the clip at the current position and writes the driven bones into
		* InOutPose. The caller owns the array and has already filled it with the base pose,
		* so bones without a curve keep their base value. Returns FALSE when there is no clip
		* or no usable binding.
		*/
		BOOL32 Evaluate(const ESkeletonBinding& InBinding, TArray<EBoneTransform>& InOutPose) const;
		/*
		* Samples bones and the clip's named float curves. The pose's curve list is replaced
		* with the clip's values; callers that blend poses merge the lists by name.
		*
		* bApplyRootMotion converts the motion bone to root-relative pose and writes the
		* advance interval's component-space root delta into OutPose.RootMotion. When false the
		* authored pose is returned unchanged and RootMotion is zero.
		*/
		BOOL32 Evaluate(const ESkeletonBinding& InBinding, FAnimPose& InOutPose
			, BOOL32 bApplyRootMotion = FALSE) const;
		/*
		* Compact form: curves are still resolved to skeleton indices by the binding, then
		* mapped through InBoneContainer. The caller fills the pose with the container's bind
		* pose first; inactive or unbound bones are skipped.
		*/
		BOOL32 Evaluate(const ESkeletonBinding& InBinding, const FBoneContainer& InBoneContainer
			, FAnimPose& InOutPose, BOOL32 bApplyRootMotion = FALSE) const;

		PE_NODISCARD const TArray<FAnimClipTimeSegment>& GetLastAdvanceSegments() const
		{
			return LastAdvanceSegments;
		}
		// TRUE once after SetClip: the next root-motion evaluation starts a new segment.
		PE_NODISCARD BOOL32 ConsumeRootMotionReferenceReset() const
		{
			const BOOL32 bReset = bRootMotionResetReferencePending;
			bRootMotionResetReferencePending = FALSE;
			return bReset;
		}

	private:
		PE_NODISCARD FLOAT GetTicksPerSecond() const;

	private:
		const ESkeletonAnimationClip*	Clip = nullptr;
		INT32							ClipIndex = -1;
		FLOAT							PositionSeconds = 0.0f;
		// The position at the start of the last Advance, used to find the notify events
		// crossed this frame. SetPositionSeconds moves it with the position so a seek does
		// not replay every event between the old and new time.
		FLOAT							PreviousPositionSeconds = 0.0f;
		FLOAT							PlayRate = 1.0f;
		EAnimationLoopMode				LoopMode = ANIMATION_LOOP_REPEAT;
		// +1 forward, -1 backward. Only ping-pong changes it at runtime; the other modes
		// derive their direction from the sign of PlayRate.
		INT32							PlayDirection = 1;
		BOOL32							bPlaying = FALSE;
		BOOL32							bFinished = FALSE;
		// TRUE only when REPEAT wrapped around an end. Ping-pong reflections are handled as
		// a normal forward/backward interval, which is the documented first-version policy.
		BOOL32							bLoopedLastAdvance = FALSE;
		// The first advance after Play/SetClip starts from "before zero" for notify purposes,
		// so an event authored at time 0 still fires once.
		BOOL32							bFirstAdvance = TRUE;
		// Clip-time path traversed by the last Advance. Empty after Reset/SetClip/seek and
		// zero-delta frames; root motion sampling reads these segments directly.
		TArray<FAnimClipTimeSegment>	LastAdvanceSegments;
		mutable BOOL32				bRootMotionResetReferencePending = FALSE;
	};

}
