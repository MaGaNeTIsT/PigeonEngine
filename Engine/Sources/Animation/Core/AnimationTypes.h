#pragma once

#include <CoreMinimal.h>

namespace PigeonEngine
{

	/*
	* How a clip behaves when playback reaches one of its ends.
	*
	* ONCE      plays forward once and stops on the last frame.
	* REPEAT    wraps around in the playback direction, which also supports a negative rate.
	* PINGPONG  reverses at each end and keeps going.
	* CLAMP     clamps to the first/last frame but stays in the playing state, which is the
	*           useful behaviour for a caller that wants to hold a pose and seek later.
	*/
	enum EAnimationLoopMode : UINT8
	{
		ANIMATION_LOOP_ONCE		= 0,
		ANIMATION_LOOP_REPEAT	= 1,
		ANIMATION_LOOP_PINGPONG	= 2,
		ANIMATION_LOOP_CLAMP	= 3
	};

	/*
	* Root motion is an animation channel authored in skeleton component space. A clip
	* profile chooses which components of its source bone motion belong to the root channel;
	* the remaining channels stay in the root-relative pose. This is the same split a
	* humanoid importer exposes as rotation / vertical / horizontal bake settings, and it
	* lets pelvis-authored clips drive a character root without special runtime cases.
	*/
	enum class EAnimationRootMotionTranslation : UINT8
	{
		ANIMATION_ROOT_TRANSLATION_NONE = 0,
		ANIMATION_ROOT_TRANSLATION_FULL3D = 1,
		ANIMATION_ROOT_TRANSLATION_GROUND_PLANE = 2
	};

	enum class EAnimationRootMotionRotation : UINT8
	{
		ANIMATION_ROOT_ROTATION_NONE = 0,
		ANIMATION_ROOT_ROTATION_FULL3D = 1,
		ANIMATION_ROOT_ROTATION_YAW = 2
	};

	/*
	* Per-clip root motion profile. Disabled clips sample their authored pose unchanged and
	* emit no root delta. SourceBoneName names the bone whose component-space motion carries
	* the root channel; GroundAxis is the component-space up axis used by projection modes.
	* Scale applies to extracted translation (retargeted clips use it for proportion changes).
	*/
	struct FAnimationRootMotionProfile
	{
	public:
		BOOL32							bEnabled = FALSE;
		EString							SourceBoneName;
		EAnimationRootMotionTranslation	TranslationMode = EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_NONE;
		EAnimationRootMotionRotation		RotationMode = EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_NONE;
		Vector3						GroundAxis = Vector3(0.0f, 1.0f, 0.0f);
		FLOAT							Scale = 1.0f;

		PE_NODISCARD BOOL32 IsEnabled() const
		{
			return ((bEnabled != FALSE) && (SourceBoneName.Length() > 0u)
				&& ((TranslationMode != EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_NONE)
					|| (RotationMode != EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_NONE))) ? TRUE : FALSE;
		}
	};

	/* One contiguous portion of clip time traversed by an advance. StartSeconds may be
	* greater than EndSeconds for reverse playback; both are clamped to the clip duration. */
	struct FAnimClipTimeSegment
	{
	public:
		FLOAT StartSeconds = 0.0f;
		FLOAT EndSeconds = 0.0f;
	};

	/*
	* The root motion one evaluated frame asks the game thread to move the owner by.
	*
	* EvaluatePose can compute this from the pose alone, but it must not touch the actor: the
	* actor transform is game-thread state and a render snapshot may read it. CommitSideEffects
	* applies it on the game thread, before the frame's notifies run, which is the order the
	* sequential update always used.
	*/
	struct FAnimRootMotionDelta
	{
	public:
		BOOL32		bHasDelta = FALSE;
		// The delta starts a new root-motion segment (clip change/seek at the source):
		// the applier recaptures its component-to-world reference before applying this delta.
		BOOL32		bResetRootMotionReference = FALSE;
		Vector3		DeltaPosition = Vector3::Zero();
		Quaternion	DeltaRotation = Quaternion::Identity();
	};

}
