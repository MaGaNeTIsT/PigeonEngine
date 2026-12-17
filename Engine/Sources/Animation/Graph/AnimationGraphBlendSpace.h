#pragma once

#include <Animation/Graph/AnimationGraph.h>
#include <Animation/BlendSpace/AnimationBlendSpace.h>
#include <Animation/Runtime/AnimationClipPlayer.h>
#include <Animation/Core/SkeletonBinding.h>

namespace PigeonEngine
{

	class ESkeleton;
	class ESkeletonAnimation;

	/*
	* 1D/2D blend space node.
	*
	* Each sample owns its clip player and its binding, so samples may come from different
	* animation assets. Update (game thread) advances the players, aligns their normalized
	* phase when synchronization is enabled and samples every active player into a pose;
	* Evaluate (worker-safe) only combines those poses with the cached weights. That split is
	* what keeps the evaluation stage free of player mutation.
	*
	* Weights: a 1D space linearly interpolates the two neighbouring samples; a 2D space uses
	* inverse squared distance. Both clamp outside the authored range, so a caller may pass a
	* raw gameplay value without pre-clamping.
	*
	* Phase sync: the sample with the highest weight is the leader; every other active sample
	* is moved to the leader's normalized clip time. This keeps locomotion clips aligned
	* without authored sync markers. Samples with different durations are only approximated by
	* normalized time; marker-based sync groups are the next refinement.
	*/
	class FAnimNode_BlendSpace : public FAnimNode
	{
	public:
		/*
		* InSampleAnimations is parallel to the resource's Samples array. Passing a null entry
		* leaves that sample unusable, which lets a partially loaded blend space keep the other
		* samples working.
		*/
		BOOL32 SetBlendSpace(const EAnimBlendSpace* InBlendSpace, const ESkeleton* InSkeleton
			, const TArray<const ESkeletonAnimation*>& InSampleAnimations);
		void Clear();
		PE_NODISCARD BOOL32 HasBlendSpace() const;
		PE_NODISCARD BOOL32 HasUsableSamples() const;
		PE_NODISCARD const EAnimBlendSpace* GetBlendSpace() const;

		void SetSamplePosition(FLOAT InX, FLOAT InY);
		PE_NODISCARD FLOAT GetSamplePositionX() const;
		PE_NODISCARD FLOAT GetSamplePositionY() const;
		// Applies the same animation bone LOD threshold to every sample binding.
		void SetBoneLODDepth(INT32 InDepth);
		PE_NODISCARD INT32 GetBoneLODDepth() const;
		// Compact pose domain shared with the owning instance. Null keeps the identity/dense path.
		void SetBoneContainer(const FBoneContainer* InBoneContainer);
		void AppendRootMotionExcludedBones(const ESkeleton* InSkeleton
			, const FBoneContainer* InBoneContainer, TArray<INT32>& InOutPoseIndices) const;

		void SetSyncPhasesEnabled(BOOL32 InIsEnabled);
		PE_NODISCARD BOOL32 IsSyncPhasesEnabled() const;

		void SetPlayRate(FLOAT InPlayRate);
		PE_NODISCARD FLOAT GetPlayRate() const;
		void SetLoopMode(EAnimationLoopMode InLoopMode);
		PE_NODISCARD EAnimationLoopMode GetLoopMode() const;
		void SetPositionSeconds(FLOAT InPositionSeconds);
		PE_NODISCARD FLOAT GetPositionSeconds() const;
		void Pause();
		void Resume();
		void Stop();
		PE_NODISCARD BOOL32 IsPlaying() const;

		PE_NODISCARD const ESkeletonAnimationClip* GetDominantClip() const;
		virtual const ESkeletonAnimationClip* GetRootMotionClip() const override
		{
			return GetDominantClip();
		}
		PE_NODISCARD const EAnimationClipPlayer* GetDominantPlayer() const;

		// Graph-node sample inertia. SetPreviousOutputPose is called by the owning graph node
		// before Update so the node can start a decay from the previous blended output; the
		// component's direct BlendSpace path passes null and stays linear.
		void SetInertialization(BOOL32 InIsEnabled, FLOAT InBlendTime);
		void SetPreviousOutputPose(const FAnimPose* InPose);
		PE_NODISCARD BOOL32 IsInertializing() const;
		PE_NODISCARD FLOAT GetInertializationAlpha() const;

		virtual void Update(const FAnimUpdateContext& InContext) override;
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;

	public:
		PE_NODISCARD INT32 GetSampleNum() const;
		PE_NODISCARD FLOAT GetSampleWeight(INT32 InSampleIndex) const;
		PE_NODISCARD const EAnimationClipPlayer* GetSamplePlayer(INT32 InSampleIndex) const;

	private:
		struct FRuntimeSample
		{
			const ESkeletonAnimation*	Animation = nullptr;
			ESkeletonBinding			Binding;
			EAnimationClipPlayer		Player;
			INT32						ClipIndex = -1;
		};

		struct FBlendSpaceTriangle
		{
			INT32	A = -1;
			INT32	B = -1;
			INT32	C = -1;
		};

		struct FBoundaryEdge
		{
			INT32	A = -1;
			INT32	B = -1;
		};

	private:
		PE_NODISCARD BOOL32 IsSampleUsable(INT32 InSampleIndex) const;
		void ComputeWeights() const;
		void BuildTriangulation();
		PE_NODISCARD BOOL32 ComputeTriangulationWeights(FLOAT InX, FLOAT InY) const;
		// Outside the convex hull, project onto the nearest boundary edge and interpolate
		// along it so crossing the hull edge does not snap to the global IDW fallback.
		PE_NODISCARD BOOL32 ComputeBoundaryEdgeWeights(FLOAT InX, FLOAT InY) const;
		void ResetTriangulation();
		void SynchronizePhases();
		void SamplePlayers(BOOL32 bInApplyRootMotion = FALSE) const;
		void BlendSamples(const FBoneContainer* InContainer, FAnimPose& OutPose) const;
		void ResetInertialization();
		void ResetRootMotionReferenceState();
		void RebuildInertializationExcludedBones();

	private:
		const EAnimBlendSpace*			BlendSpace = nullptr;
		const ESkeleton*				Skeleton = nullptr;
		const FBoneContainer*			BoneContainer = nullptr;
		TArray<FRuntimeSample>			RuntimeSamples;
		mutable TArray<FAnimPose>		SamplePoses;
		mutable TArray<FLOAT>			Weights;
		TArray<FBlendSpaceTriangle>		Triangles;
		// Convex-hull boundary edges, cached with the triangulation instead of rebuilt every
		// outside query.
		TArray<FBoundaryEdge>			BoundaryEdges;
		// Sorted marker times per sample and per sync-curve index (sample * CurveNum + curve).
		// Built once at SetBlendSpace; the per-frame sync path only reads them.
		TArray<EName>					SyncCurveNames;
		TArray<TArray<FLOAT>>			SampleSyncMarkers;
		mutable BOOL32					bWeightsDirty = TRUE;
		FLOAT							SampleX = 0.0f;
		FLOAT							SampleY = 0.0f;
		FLOAT							PlayRate = 1.0f;
		EAnimationLoopMode				LoopMode = ANIMATION_LOOP_REPEAT;
		BOOL32							bSyncPhases = TRUE;
		INT32							BoneLODDepth = 0;
		mutable FAnimInertializationBlend Inertialization;
		mutable TArray<FLOAT>			LastWeights;
		TArray<INT32>					InertializationExcludedBones;
		mutable const FAnimPose*		PreviousOutputPose = nullptr;
		BOOL32							bInertializationEnabled = FALSE;
		FLOAT							InertializationBlendTime = 0.0f;
		// Dominant-sample switches transfer the previous output reference frame into the new
		// dominant sample frame. Active samples are aligned to the dominant frame before
		// blending so clips with different start references do not drift or smear.
		UINT64							UpdateSerial = 0u;
		mutable BOOL32					bDominantChangePending = FALSE;
		INT32							PendingOldDominantIndex = -1;
		INT32							PendingNewDominantIndex = -1;
		UINT64							PendingAlignmentUpdateSerial = 0xFFFFFFFFFFFFFFFFull;
		mutable UINT64					AlignmentComputedUpdateSerial = 0xFFFFFFFFFFFFFFFFull;
		mutable FAnimRootMotionDelta	AlignmentDelta;
		mutable Matrix4x4				PreviousOutputRebaseTransform = Matrix4x4::Identity();
		mutable BOOL32					bHasPreviousOutputRebase = FALSE;
		mutable FAnimPose				LastOutputPoseScratch;
		INT32							LastDominantSampleIndex = -1;
	};

}
