#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>

#include <Animation/Runtime/AnimationClipPlayer.h>
#include <Animation/Runtime/AnimationNotify.h>
#include <Animation/Core/AnimationPose.h>
#include <Animation/Core/AnimationTypes.h>
#include <Animation/Core/SkeletonBinding.h>
#include <Asset/AnimationAsset/AnimationAsset.h>

namespace PigeonEngine
{
	class ESkeletonAnimation;
	class ESkeletonAnimationAsset;

	class EAnimInstance;
	class ESkeleton;
	class ESkeletonBinding;
	class FBoneContainer;

	/*
	* A bone mask is authored by bone names and compiled to a per-bone weight array when a
	* montage is bound. An empty list means "all bones", which is the full-body default.
	*/
	struct ESkeletonBoneMask
	{
		EString			Name;
		TArray<EString>	BoneNames;
		FLOAT			Weight = 1.0f;
	};

	/*
	* One playable montage section. The slot names the layer's identity and is resolved
	* against the skeleton's ordered slot groups; the bone mask decides which bones the
	* layer writes. NextSectionName chains a one-shot section into another section when it
	* reaches its end; an empty name ends the montage. Notifies are authored on the section
	* timeline and use the same event data as clip notifies.
	*/
	struct EAnimMontageSection
	{
		EString					Name;
		EString					ClipName;
		// Optional per-section animation asset. Empty uses the montage-level asset. The
		// section asset must use the montage skeleton; it is loaded/pinned at section start.
		EString					AnimationAssetName;
		EString					SlotName;
		EString					NextSectionName;
		EAnimationLoopMode		LoopMode = ANIMATION_LOOP_ONCE;
		FLOAT					PlayRate = 1.0f;
		FLOAT					BlendInSeconds = 0.1f;
		FLOAT					BlendOutSeconds = 0.2f;
		// Additive sections apply their sampled pose minus the bind pose on top of the
		// current pose instead of overriding it.
		BOOL32					bAdditive = FALSE;
		// Non-additive section transitions decay the outgoing pose offset instead of
		// crossfading linearly. Additive sections keep the linear path.
		BOOL32					bInertialization = FALSE;
		ESkeletonBoneMask		BoneMask;
		TArray<FAnimNotifyEvent>	Notifies;
	};

	class EAnimMontage : public EObjectBase, public EResourceInterface
	{
		CLASS_VIRTUAL_NOCOPY_BODY(EAnimMontage)

	public:
		virtual BOOL32	IsResourceValid() const override;
		virtual BOOL32	InitResource() override;
		virtual void	ReleaseResource() override;

	public:
		EString								Name;
		EString								SkeletonName;
		EString								AnimationAssetName;
		EString								SourceJson;
		TArray<EAnimMontageSection>			Sections;
		TMap<EString, INT32>				SectionMapping;

	public:
		void	Reset();
		BOOL32	RebuildMappings();
		BOOL32	IsValid() const;
		PE_NODISCARD INT32 FindSection(const EString& InName) const;
	};

	/*
	* Per-character playback state for one montage section. Update() advances time and the
	* fade weight; Evaluate() samples the layer and blends it onto the pose the base clip has
	* already produced, using the section's bone mask.
	*
	* When a one-shot section ends and names a next section, the transition is deferred until
	* after the caller dispatches that section's final notifies. This keeps an event authored
	* at the section end from being lost to the next section's time reset.
	*/
	class EAnimMontageInstance
	{
	public:
		BOOL32 SetMontage(const EAnimMontage* InMontage, const EString& InSectionName
			, const ESkeleton* InSkeleton, const ESkeletonAnimation* InAnimation, FLOAT InPlayRate = 1.0f);
		void Clear();

		// Returns FALSE when the montage has finished blending out and should be removed.
		// Game thread: the caller runs this in EAnimInstance::Advance.
		BOOL32 Update(FLOAT InDeltaSeconds);
		// Blends this layer's sampled pose onto InOutPose. Returns FALSE when the layer has
		// no weight or no valid clip. Worker-safe: it reads the binding and the layer's own
		// state and writes only InOutPose, so EAnimInstance::EvaluatePose can hand it to a
		// worker without passing the instance or the component.
		BOOL32 Evaluate(const ESkeletonBinding& InBinding, FAnimPose& InOutPose
			, BOOL32 bApplyRootMotion = FALSE);
		// Compact adapter: the section/mask/additive logic still uses skeleton-index scratch
		// internally, then scatters active bones back into the compact pose.
		BOOL32 Evaluate(const ESkeletonBinding& InBinding, const FBoneContainer& InBoneContainer
			, FAnimPose& InOutPose, BOOL32 bApplyRootMotion = FALSE);

		void Stop(FLOAT InBlendOutSeconds = -1.0f, BOOL32 InIsNaturalFinish = FALSE);
		// Lifecycle event bookkeeping: EAnimInstance broadcasts BlendingOut once when a layer
		// starts stopping and Ended when it leaves the stack.
		PE_NODISCARD BOOL32 HasBroadcastBlendingOut() const
		{
			return bBlendingOutBroadcast;
		}
		void MarkBlendingOutBroadcast()
		{
			bBlendingOutBroadcast = TRUE;
		}
		PE_NODISCARD BOOL32 WasNaturalFinish() const
		{
			return bNaturalFinish;
		}
		void Pause();
		void Resume();
		// Preview/seek support. Callers that own dispatch (EAnimInstance) end active notify
		// windows before moving the position; the clip player moves PreviousPositionSeconds
		// with it so a seek does not replay every event in the jumped-over range.
		void SetPositionSeconds(FLOAT InPositionSeconds);
		// Multiplies the section's authored rate. A later section switch keeps this value.
		void SetPlayRate(FLOAT InPlayRate);
		void SetLoopMode(EAnimationLoopMode InLoopMode);
		PE_NODISCARD BOOL32 IsPlaying() const;
		PE_NODISCARD BOOL32 IsStopping() const;
		// TRUE when the compiled bone mask covers every skeleton bone at full weight. A
		// full-body non-additive montage owns the pose and therefore root motion.
		PE_NODISCARD BOOL32 IsFullBody() const
		{
			return bFullBody;
		}
		PE_NODISCARD BOOL32 IsAdditive() const
		{
			return bAdditive;
		}
		// Section-override binding, or null when the caller's binding drives the player.
		PE_NODISCARD const ESkeletonBinding* GetActiveBindingOverride() const
		{
			return ((bSectionBindingActive != FALSE) ? &SectionBinding : nullptr);
		}
		// TRUE only on frames where Update() actually advanced ClipPlayer; used by notify
		// dispatch to avoid re-firing frozen windows during pause or blend-out.
		PE_NODISCARD BOOL32 HasClipAdvancedThisFrame() const;
		PE_NODISCARD INT32 GetSectionIndex() const;
		PE_NODISCARD FLOAT GetLayerWeight() const;
		PE_NODISCARD const EAnimationClipPlayer& GetClipPlayer() const;
		PE_NODISCARD const EAnimMontage* GetMontage() const;
		PE_NODISCARD const EAnimMontageSection* GetCurrentSection() const;
		// Starts another section of the same montage. With a positive blend time the old
		// section's pose fades into the new one instead of being replaced.
		BOOL32 TransitionToSection(const EString& InSectionName, FLOAT InBlendSeconds = -1.0f);
		PE_NODISCARD BOOL32 IsCrossFadingSection() const;
		// Index of the current section's slot group in the skeleton. Higher values blend
		// later and therefore override lower layers.
		PE_NODISCARD INT32 GetLayerPriority() const;
		// Per-layer state-window list. EAnimInstance owns dispatch; the instance only
		// stores which events are open for its current timeline.
		PE_NODISCARD TArray<FActiveAnimNotifyState>& GetActiveNotifyStates();
		PE_NODISCARD const TArray<FActiveAnimNotifyState>& GetActiveNotifyStates() const;
		PE_NODISCARD const ESkeletonAnimation* GetBoundAnimation() const
		{
			return ((CurrentSectionAnimation) ? CurrentSectionAnimation : BoundAnimation);
		}
		PE_NODISCARD const ESkeletonAnimation* GetOutgoingBoundAnimation() const
		{
			return ((OutgoingClipPlayer.GetClip() != nullptr)
				? ((OutgoingSectionAnimation) ? OutgoingSectionAnimation : BoundAnimation)
				: nullptr);
		}

		// Section chaining: a finished one-shot section leaves a pending target. The caller
		// dispatches notifies first, then applies the transition for the next advance.
		PE_NODISCARD BOOL32 HasPendingSectionTransition() const;
		BOOL32 ApplyPendingSectionTransition();

	private:
		BOOL32 StartSection(INT32 InSectionIndex, BOOL32 bInKeepLayerWeight, BOOL32 bInCrossFade
			, FLOAT InCrossFadeSeconds = -1.0f);
		BOOL32 CompileBoneMask(const ESkeleton* InSkeleton);
		void ClearOutgoingSection();
		// Dense and compact evaluation share this body; InBoneContainer is null for dense poses.
		BOOL32 EvaluateInternal(const ESkeletonBinding& InBinding, const FBoneContainer* InBoneContainer
			, FAnimPose& InOutPose, BOOL32 bApplyRootMotion);

	private:
		const EAnimMontage*			Montage = nullptr;
		const ESkeleton*			BoundSkeleton = nullptr;
		const ESkeletonAnimation*	BoundAnimation = nullptr;
		// Section-level override; null means the montage-level animation is current.
		TUniquePtr<TAssetLease<ESkeletonAnimationAsset, EAnimationManager>> CurrentSectionAnimationLease;
		const ESkeletonAnimationAsset* CurrentSectionAnimationAsset = nullptr;
		const ESkeletonAnimation*	CurrentSectionAnimation = nullptr;
		const ESkeletonAnimation*	OutgoingSectionAnimation = nullptr;
		TUniquePtr<TAssetLease<ESkeletonAnimationAsset, EAnimationManager>> OutgoingSectionAnimationLease;
		ESkeletonBinding			SectionBinding;
		BOOL32						bSectionBindingActive = FALSE;
		ESkeletonBinding			OutgoingSectionBinding;
		BOOL32						bOutgoingSectionBindingActive = FALSE;
		INT32						SectionIndex = -1;
		INT32					PendingSectionIndex = -1;
		EAnimationClipPlayer	ClipPlayer;
		// Previous section while a crossfade is running. It keeps its own player and pose;
		// the current section's bone mask/weights are used for the blended result.
		EAnimationClipPlayer	OutgoingClipPlayer;
		FAnimPose				OutgoingLayerPose;
		INT32					OutgoingSectionIndex = -1;
		BOOL32					bOutgoingAdditive = FALSE;
		FLOAT					SectionCrossFadeRemaining = 0.0f;
		FLOAT					SectionCrossFadeDuration = 0.0f;
		// Previous Update delta, used to sample outgoing velocity when section inertia begins in
		// Evaluate (the only stage that has the outgoing pose).
		FLOAT					LastUpdateDeltaSeconds = 0.0f;
		// Section inertialization. Begin runs in Evaluate because only that stage has the
		// sampled source/target poses; Update owns the clock and stops the outgoing player.
		FAnimInertializationBlend	SectionInertia;
		BOOL32					bSectionInertiaPending = FALSE;
		// Section-switch root reference transfer: outgoing section pose is rebased into the
		// incoming section frame; the alignment delta is emitted once on the first evaluated
		// update after the switch.
		FAnimRootMotionDelta	SectionAlignmentDelta;
		Matrix4x4				OutgoingSectionPoseRebaseTransform = Matrix4x4::Identity();
		BOOL32					bSectionAlignmentPending = FALSE;
		BOOL32					bHasSectionAlignment = FALSE;
		UINT64					SectionAlignmentUpdateSerial = 0xFFFFFFFFFFFFFFFFull;
		UINT64					EvaluationSerial = 0u;
		TArray<FLOAT>			BoneMaskWeights;
		FAnimPose				LayerPose;
		// Evaluation scratch. These are members so a steady-state frame does not allocate.
		FAnimPose				PreviousOutgoingPoseScratch;
		FAnimPose				InertialPoseScratch;
		TArray<EBoneTransform>	InertiaVelocityScratch;
		TArray<Vector3>			InertiaAngularVelocityScratch;
		TArray<INT32>			InertiaExcludedBonesScratch;
		TArray<FAnimCurveValue>	CrossFadedCurvesScratch;
		FLOAT					LayerWeight = 0.0f;
		INT32					LayerPriority = 0;
		BOOL32					bAdditive = FALSE;
		TArray<FActiveAnimNotifyState> ActiveNotifyStates;
		FLOAT					InstancePlayRate = 1.0f;
		FLOAT					BlendInSeconds = 0.1f;
		FLOAT					BlendOutSeconds = 0.2f;
		BOOL32					bStopping = FALSE;
		BOOL32					bPaused = FALSE;
		BOOL32					bFinished = FALSE;
		BOOL32					bClipAdvancedThisFrame = FALSE;
		BOOL32					bFullBody = FALSE;
		BOOL32					bBlendingOutBroadcast = FALSE;
		BOOL32					bNaturalFinish = FALSE;
	};

}
