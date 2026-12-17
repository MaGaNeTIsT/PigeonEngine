#pragma once

#include <CoreMinimal.h>
#include <SkeletonAsset/SkeletonAsset.h>

#include <Animation/Core/AnimationTypes.h>

namespace PigeonEngine
{

	class FBoneContainer;

	/*
	* One named float track carried by a pose. Names are preserved through blends and caches,
	* so a query does not depend on which clip or asset produced the value.
	*/
	struct FAnimCurveValue
	{
	public:
		EName	Name;
		FLOAT	Value = 0.0f;
	};

	/*
	* One evaluated pose.
	*
	* The pose is the unit the graph exchanges: nodes sample, blend and deform it without
	* touching the component's bone pool. The pool is only written by the final output step, so
	* a pose can be cached, copied and (later) evaluated on a worker.
	*
	* Curves are part of the pose contract: they carry float tracks (aim offsets, facial values,
	* animation tags) alongside the bone transforms. They are stored by name because clips from
	* different animation assets can be mixed; a compact index table is a later optimization.
	*/
	struct FAnimPose
	{
	public:
		TArray<EBoneTransform>	LocalTransforms;
		TArray<FAnimCurveValue>	Curves;
		/*
		* Incremental root motion for one evaluated update interval, in skeleton component
		* space. This is not a cumulative root transform: source clip nodes sample
		* root-relative local transforms and emit the interval delta here; blend nodes combine
		* it with their weights, and EAnimInstance::CommitSideEffects applies it once.
		* bResetRootMotionReference marks the start of a new source segment (clip change).
		*/
		FAnimRootMotionDelta	RootMotion;
		BOOL32					bValid = FALSE;

	public:
		// Sizes the buffer and fills it with identity transforms. Used for scratch poses that a
		// node is about to overwrite completely.
		void Reset(INT32 InBoneNum);
		// Sizes the buffer to the skeleton and copies its bind pose. This is the base every
		// sequence sample starts from, so bones without curves keep their bind transform.
		void ResetToDefault(const ESkeleton& InSkeleton);
		// Compact form: one slot per container bone, filled from the matching skeleton bind.
		void ResetToDefault(const ESkeleton& InSkeleton, const FBoneContainer& InBoneContainer);
		void CopyFrom(const FAnimPose& InOther);

		PE_NODISCARD INT32 GetBoneNum() const;
	};

	/*
	* Pose-local inertialization: snapshot the outgoing pose and its linear/angular velocity,
	* then decay the offset from the target pose instead of crossfading two live poses. The
	* Hermite basis preserves the sampled velocity at the start and reaches zero at the end;
	* target curves/root motion stay authoritative.
	*/
	struct FAnimInertializationBlend
	{
	public:
		BOOL32					bActive = FALSE;
		FLOAT					Duration = 0.0f;
		FLOAT					Elapsed = 0.0f;
		// Per-bone constants prepared by Begin so Apply only evaluates the Hermite basis.
		// Offsets are source - target-at-start; RotationDelta is the shortest axis-angle
		// (axis * radians) from target-at-start to source.
		TArray<Vector3>			PositionOffset;
		TArray<Vector3>			ScalingOffset;
		TArray<Vector3>			RotationDelta;
		TArray<Vector3>			PositionVelocity;
		TArray<Vector3>			ScalingVelocity;
		// Axis-angle radians per second; a quaternion velocity cannot represent this
		// unambiguously.
		TArray<Vector3>			AngularVelocity;
		// Parallel to the offsets; root bones are excluded so root motion stays authoritative.
		TArray<BOOL32>			ExcludedBones;

	public:
		void Reset();
		// Velocity may be empty (zero velocity). Mismatched pose sizes leave the blend inactive
		// and callers keep their existing crossfade path.
		void Begin(const FAnimPose& InSource, const FAnimPose& InTarget
			, const TArray<EBoneTransform>& InSourceVelocity, FLOAT InDuration
			, const TArray<INT32>* InExcludedBoneIndices = nullptr
			, const TArray<Vector3>* InSourceAngularVelocity = nullptr);
		void Advance(FLOAT InDeltaSeconds);
		void Apply(const FAnimPose& InTargetCurrent, FAnimPose& OutPose) const;
		PE_NODISCARD BOOL32 IsActive() const;
		PE_NODISCARD FLOAT GetAlpha() const;
	};

	/*
	* One source branch of a multi-input inertial transition. InputIndex identifies which
	* current input pose the offset belongs to; Weight is the branch weight at the moment the
	* transition started, so two branches moving in opposite directions keep their own offset.
	*/
	struct FAnimInertializationSource
	{
	public:
		INT32					InputIndex = -1;
		FLOAT					Weight = 0.0f;
		TArray<EBoneTransform>	Pose;
		TArray<EBoneTransform>	Velocity;
		TArray<Vector3>			AngularVelocity;
	};

	/*
	* Multi-input inertialization for BlendList. Each active source branch keeps its own
	* decaying offset from the current pose; the output is the current weighted blend plus the
	* weighted offsets. This is what a single whole-node offset cannot express when several
	* branches change weight in the same frame. Curves and root motion stay target-authoritative.
	*/
	struct FAnimMultiPoseInertializationBlend
	{
	public:
		BOOL32							bActive = FALSE;
		FLOAT							Duration = 0.0f;
		FLOAT							Elapsed = 0.0f;
		TArray<FAnimInertializationSource> Sources;
		TArray<BOOL32>					ExcludedBones;
		// Per-input lookup prepared by Begin: source index, or -1. Avoids rebuilding the
		// mapping inside the per-frame Apply.
		TArray<INT32>					SourceByInput;
		// Accumulation buffer reused by Apply; a blend instance is only evaluated by its
		// owning node, so the scratch is not shared across threads.
		mutable TArray<EBoneTransform>	AccumulatedScratch;

	public:
		void Reset();
		// Sources are snapshots taken before the weight change; the caller supplies the current
		// input poses again in ApplyOffsets.
		void Begin(const TArray<FAnimInertializationSource>& InSources, FLOAT InDuration
			, const TArray<INT32>* InExcludedBoneIndices = nullptr);
		void Advance(FLOAT InDeltaSeconds);
		PE_NODISCARD BOOL32 IsActive() const;
		PE_NODISCARD FLOAT GetAlpha() const;
		// Weight scale for outgoing notify; 1 at the start of the transition, 0 at the end.
		PE_NODISCARD FLOAT GetSourceNotifyWeight() const;
		/*
		* Blends the current inputs with per-input inertialized poses and weights:
		* pose_i(s) = current_i + (source_i - current_i) * P(s) + velocity_i * Q(s)
		* weight_i(s) = currentWeight_i * (1 - P(s)) + sourceWeight_i * P(s)
		* The result therefore equals the previous blend at s=0 and the current target at s=1.
		* InCurrentPoses is indexed by input index; null/mismatched entries fall back to the
		* target. Curves/root motion and excluded bones stay target-authoritative.
		*/
		void Apply(const TArray<const FAnimPose*>& InCurrentPoses, const TArray<FLOAT>& InCurrentWeights
			, const FAnimPose& InTarget, FAnimPose& OutPose) const;
	};

	/*
	* Curve blend rules shared by every pose-producing node. A curve that only one side has
	* contributes zero from the missing side, which is what a weight-blended pose means for a
	* track that the other clip does not author.
	*/
	namespace EAnimCurveMath
	{
		PE_NODISCARD FLOAT FindValue(const TArray<FAnimCurveValue>& InCurves, const EName& InName
			, FLOAT InDefault = 0.0f);
		// Out = A * (1 - Weight) + B * Weight, by curve name.
		void Blend(const TArray<FAnimCurveValue>& InA, const TArray<FAnimCurveValue>& InB
			, FLOAT InWeight, TArray<FAnimCurveValue>& Out);
		// Out += In * Scale, by curve name.
		void Accumulate(TArray<FAnimCurveValue>& InOut, const TArray<FAnimCurveValue>& In
			, FLOAT InScale);
		// Replaces a named curve, or appends it when absent.
		void SetValue(TArray<FAnimCurveValue>& InOut, const EName& InName, FLOAT InValue);
	}

}
