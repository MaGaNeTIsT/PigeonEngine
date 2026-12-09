#pragma once

#include <Animation/Graph/AnimationGraph.h>
#include <Animation/Core/AnimationBoneContainer.h>
#include <Animation/Core/SkeletonBinding.h>
#include <Animation/Core/AnimationRootMotion.h>
#include <Animation/MotionMatching/MotionDatabase.h>
#include <Animation/MotionMatching/MotionDatabaseBake.h>
#include <Animation/Runtime/AnimationClipPlayer.h>

namespace PigeonEngine
{

	struct FAnimGraphExternalContext;

	/*
	* Read-only view of the Motion Matching node's current state. The demo panel reads this
	* instead of scraping the log: the search runs on an interval, so the last result is
	* intentionally not recomputed every frame.
	*/
	struct FMotionMatchingCandidateSnapshot
	{
	public:
		INT32	FrameIndex = -1;
		EString	ClipName;
		FLOAT	Time = 0.0f;
		FLOAT	Cost = 0.0f;
		FLOAT	RootCost = 0.0f;
		FLOAT	TrajectoryCost = 0.0f;
		FLOAT	FootPositionCost = 0.0f;
		FLOAT	FootVelocityCost = 0.0f;
		FLOAT	TurnRateCost = 0.0f;
		FLOAT	ContactCost = 0.0f;
		FLOAT	ContinuityCost = 0.0f;
		UINT8	FootContactMask = 0u;
		FLOAT	FootContactPhase[2] = { -1.0f, -1.0f };
	};

	struct FMotionMatchingDebugSnapshot
	{
		// Availability. A configured node can exist before its first search selects a clip.
		BOOL32		bNodePresent = FALSE;
		BOOL32		bValid = FALSE;
		BOOL32		bTrajectoryValid = FALSE;
		UINT32		TrajectoryVersion = 0u;
		UINT32		SearchSerial = 0u;
		// Search cadence. The panel shows the latest result, which may be older than the frame.
		FLOAT		TimeToNextSearchSeconds = 0.0f;
		// Playback selected at the last clip switch or same-clip seek. CurrentTimeSeconds is the
		// live playhead; CurrentFrameIndex is the frame chosen by that selection.
		EString		CurrentClipName;
		INT32		CurrentClipIndex = -1;
		INT32		CurrentFrameIndex = -1;
		FLOAT		CurrentTimeSeconds = 0.0f;
		FLOAT		CurrentClipDurationSeconds = 0.0f;
		INT32		DatabaseClipNum = 0;
		INT32		DatabaseFrameNum = 0;
		// Latest search's best candidate. With the v1 clip-switch-only rule this may name a
		// frame in the current clip even though playback did not jump to it.
		BOOL32		bSearchResultValid = FALSE;
		INT32		ResultFrameIndex = -1;
		EString		ResultClipName;
		FLOAT		ResultFrameTime = 0.0f;
		FLOAT		Cost = 0.0f;
		FLOAT		RootCost = 0.0f;
		FLOAT		TrajectoryCost = 0.0f;
		FLOAT		FootCost = 0.0f;
		FLOAT		TurnRateCost = 0.0f;
		FLOAT		EntryCost = 0.0f;
		// FindBest's continuity term is not stored separately; this is the remainder.
		FLOAT		ContinuityCost = 0.0f;
		FLOAT		SearchMilliseconds = 0.0f;
		FLOAT		SearchInterval = 0.0f;
		BOOL32		bBlending = FALSE;
		FLOAT		BlendAlpha = 0.0f;
		// The latest search may keep the current clip and seek forward to its best frame. This is
		// separate from a clip switch: the panel uses it to explain why playback jumped.
		BOOL32		bFrameSeeked = FALSE;
		FLOAT		FrameSeekAheadSeconds = 0.0f;
		INT32		SameClipSeekCount = 0;
		// The best overall candidate was another clip but the current-clip hysteresis kept the
		// current gait; the value is the current clip's best cost.
		BOOL32		bSwitchSuppressed = FALSE;
		FLOAT		CurrentClipBestCost = 0.0f;
		// Role policy / committed one-shot (Start/Stop/Transition) diagnostics.
		BOOL32		bCommittedOneShot = FALSE;
		INT32		CommittedClipIndex = -1;
		EString		CommittedClipName;
		EMotionDatabaseClipRole	CommittedRole = EMotionDatabaseClipRole::Auto;
		BOOL32		bRoleFallback = FALSE;
		FLOAT		CurrentClipSpeed = 0.0f;
		FLOAT		DesiredSpeed = 0.0f;
		// Live trajectory input summary.
		FLOAT		DesiredVelocityX = 0.0f;
		FLOAT		DesiredVelocityY = 0.0f;
		FLOAT		DesiredYawRate = 0.0f;
		INT32		TrajectorySampleNum = 0;
		// Top-N search diagnostics, sorted by cost.
		TArray<FMotionMatchingCandidateSnapshot>	TopCandidates;
		FLOAT		FootPositionCost = 0.0f;
		FLOAT		FootVelocityCost = 0.0f;
		FLOAT		ContactCost = 0.0f;
		// Current playback foot state and the horizontal slide measured while a foot is planted.
		UINT8		CurrentFootContactMask = 0u;
		FLOAT		CurrentFootContactSeconds[2] = { 0.0f, 0.0f };
		FLOAT		LeftFootSlideSpeed = 0.0f;
		FLOAT		RightFootSlideSpeed = 0.0f;
		// Foot lock v1: recipe setting, live override and per-foot applied weight/target error.
		BOOL32		bFootLockEnabled = FALSE;
		BOOL32		bFootLockOverridden = FALSE;
		FLOAT		FootLockWeightSetting = 0.0f;
		FLOAT		FootLockWeight[2] = { 0.0f, 0.0f };
		FLOAT		FootLockTargetError[2] = { 0.0f, 0.0f };
		BOOL32		bInertializationEnabled = FALSE;
		BOOL32		bInertializationActive = FALSE;
		FLOAT		InertializationAlpha = 1.0f;
		BOOL32		bFootPlacementEnabled = FALSE;
		FAnimFootGroundSample	FootGround[2];
		FLOAT		FootPlacementPelvisOffset = 0.0f;
		FLOAT		FootRollWeightSetting = 0.0f;
		// Weights used by the latest search (recipe values or the live override).
		FMotionDatabaseFeatureWeights	ActiveWeights;
		BOOL32		bWeightsOverridden = FALSE;
		// Recipe summary and warnings collected at Configure.
		EString		DatabaseName;
		EString		DatabaseSkeletonName;
		EString		DatabaseRootBone;
		FLOAT		DatabaseSampleRate = 0.0f;
		FLOAT		DatabaseFootContactHeight = 0.0f;
		FLOAT		DatabaseFootContactSpeed = 0.0f;
		Vector3		DatabaseFootContactUpAxis = Vector3::YVector();
		TArray<EString>	DatabaseFootBones;
		TArray<EString>	DatabaseClipNames;
		TArray<FMotionDatabaseValidationIssue>	ValidationIssues;
	};

	/*
	* Result of the same-clip reselection policy. Motion Matching can correct the current clip's
	* phase by seeking forward to the best frame, but only inside a small window: backward seeks
	* would loop the pose, and far seeks read as pops even with a short blend.
	*/
	struct FMotionMatchingSeekDecision
	{
		BOOL32	bSeek = FALSE;
		FLOAT	AheadSeconds = 0.0f;
	};

	PE_NODISCARD FMotionMatchingSeekDecision ResolveMotionMatchingSameClipSeek(
		FLOAT InCurrentTimeSeconds, FLOAT InFrameTimeSeconds, FLOAT InClipDurationSeconds
		, FLOAT InFrameDurationSeconds, FLOAT InSearchIntervalSeconds, BOOL32 bInBlending);

	// Foot lock chain: the end bone is an ankle, lower is its parent (calf), upper the
	// grandparent (thigh). Returns FALSE for a broken chain.
	PE_NODISCARD BOOL32 ResolveFootLockChain(const ESkeleton& InSkeleton, INT32 InEndBoneIndex
		, INT32& OutUpperBoneIndex, INT32& OutLowerBoneIndex, INT32& OutEndBoneIndex);

	// Keeps a component-space foot target stationary while the component applies root motion.
	void AdvanceFootLockTarget(Vector3& InOutTarget, const FAnimRootMotionDelta& InRootMotion);

	// Foot placement: returns TRUE and the ground height when the sample is inside the step
	// budget. Out-of-budget samples are ignored so a foot cannot snap to a distant floor.
	PE_NODISCARD BOOL32 ResolveFootGroundHeight(FLOAT InReferenceHeight, FLOAT InGroundHeight
		, FLOAT InMaxStep, FLOAT& OutHeight);

	// Foot placement: clamps the pelvis lift derived from grounded feet to the recipe budget.
	PE_NODISCARD FLOAT ResolveFootPlacementPelvisOffset(FLOAT InDesiredOffset, FLOAT InMaxOffset);

	// Foot placement: shortest rotation from the foot up axis to the ground normal, capped at
	// InMaxRollRadians. Zero-length inputs return identity instead of producing NaNs.
	PE_NODISCARD Quaternion ResolveFootRollDelta(const Vector3& InFootUpAxis
		, const Vector3& InGroundNormal, FLOAT InMaxRollRadians);

	struct FMotionMatchingFootLockState
	{
	public:
		BOOL32	bActive = FALSE;
		BOOL32	bWasContact = FALSE;
		FLOAT	Weight = 0.0f;
		// Locked contact-bone position in component space, already compensated for root motion.
		Vector3	TargetBall = Vector3::Zero();
		// Desired ankle position for this frame (TargetBall minus the current ball->foot offset).
		Vector3	TargetEnd = Vector3::Zero();
		BOOL32	bGroundValid = FALSE;
		Vector3	GroundNormal = Vector3::YVector();
	};

	// Cross-clip hysteresis: a different clip must beat the current clip's best frame by a
	// margin before the node switches. Without it, tiny cost noise re-selects Idle/Walk every
	// search and restarts the crossfade. A finished one-shot bypasses the margin so it can hand
	// off immediately.
	PE_NODISCARD BOOL32 ShouldSwitchMotionMatchingClip(FLOAT InBestCost
		, FLOAT InCurrentClipBestCost, BOOL32 bHasCurrentClipCandidate
		, BOOL32 bCurrentClipFinished = FALSE);

	/*
	* Motion Matching scorer: bakes the database once, runs a weighted linear search on an
	* interval, plays the selected clip and keeps a previous pose for a short crossfade.
	* Update samples both players on the game thread; Evaluate only combines cached poses.
	*/
	class FAnimNode_GraphMotionMatching final : public FAnimNode
	{
	public:
		BOOL32 Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
			, const EAnimMotionDatabase* InDatabase
			, const TArray<const ESkeletonAnimation*>& InAnimations
			, const FBoneContainer* InBoneContainer
			, const FAnimGraphExternalContext* InContext
			, const TSharedPtr<const FMotionDatabaseBakedData>& InSharedBakedData, EString& OutError);
		virtual void SetBoneContainer(const FBoneContainer* InBoneContainer) override;
		virtual void Update(const FAnimUpdateContext& InContext) override;
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;
		virtual void Pause() override;
		virtual void Resume() override;
		virtual void Stop() override;
		virtual void SetPlayRate(FLOAT InPlayRate) override;
		virtual void SetPositionSeconds(FLOAT InPositionSeconds) override;
		PE_NODISCARD BOOL32 IsPlaying() const override;
		virtual void GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const override;
		virtual void CollectNotifyPlayers(FLOAT InWeight, TArray<FAnimNotifyPlayerRef>& OutPlayers) const override;
		virtual void DistributeNotifyWeight(FLOAT InWeight, TArray<FLOAT>& InOutPoseWeights) const override;
		PE_NODISCARD const EString& GetCurrentClipName() const;
		PE_NODISCARD FLOAT GetLastSearchMilliseconds() const;
		PE_NODISCARD INT32 GetCurrentFrameIndex() const;
		// Foot placement v2 query hooks for the owning instance.
		PE_NODISCARD BOOL32 WantsFootGroundSamples() const;
		PE_NODISCARD INT32 GetFootBoneIndex(INT32 InFootIndex) const;
		PE_NODISCARD FLOAT GetFootGroundTraceDistance() const;
		PE_NODISCARD BOOL32 GetDebugSnapshot(FMotionMatchingDebugSnapshot& OutSnapshot) const;

	private:
		void RunSearch();
		void SelectFrame(INT32 InFrameIndex, const FMotionSearchResult& InResult
			, FLOAT InBlendTime = -1.0f, const EBoneTransform* InSeekFromRoot = nullptr);
		void SamplePose(EAnimationClipPlayer& InPlayer, INT32 InBindingIndex, FAnimPose& OutPose) const;
		void UpdateRootMotion();
		void ConsumePendingSeekRootMotion();
		void UpdateFootHistory(FLOAT InDeltaSeconds);
		void UpdateFootLocks(FLOAT InDeltaSeconds, BOOL32 bInHistoryValid);
		void ApplyFootLocksToPose();
		void UpdateFootSlideMetric(FLOAT InDeltaSeconds);
		void ResetFootLockState();
		void ResetFootTracking();
		PE_NODISCARD FLOAT ResolveFootLockWeightSetting() const;
		PE_NODISCARD FLOAT GetBlendAlpha() const;
		PE_NODISCARD INT32 ResolveCompactBoneIndex(INT32 InSkeletonIndex) const;
		PE_NODISCARD BOOL32 GetPoseBoneLocalTransform(const FAnimPose& InPose
			, INT32 InSkeletonIndex, EBoneTransform& OutTransform) const;
		PE_NODISCARD Vector3 GetPoseBonePosition(const FAnimPose& InPose, INT32 InSkeletonIndex) const;
		PE_NODISCARD Quaternion GetPoseBoneRotation(const FAnimPose& InPose, INT32 InSkeletonIndex) const;

	private:
		const ESkeleton*				Skeleton = nullptr;
		const EAnimMotionDatabase*		Database = nullptr;
		const FBoneContainer*			BoneContainer = nullptr;
		UINT32							BoneContainerVersion = 0u;
		const FAnimGraphExternalContext*	ExternalContext = nullptr;
		TArray<const ESkeletonAnimation*>	Animations;
		TArray<ESkeletonBinding>		Bindings;
		TArray<INT32>					AnimationClipIndices;
		TSharedPtr<const FMotionDatabaseBakedData>	BakedData;
		EAnimationClipPlayer			CurrentPlayer;
		EAnimationClipPlayer			PreviousPlayer;
		INT32							CurrentBindingIndex = -1;
		INT32							PreviousBindingIndex = -1;
		INT32							CurrentFrameIndex = -1;
		FAnimPose						CurrentPose;
		FAnimPose						PreviousPose;
		BOOL32							bBlending = FALSE;
		FLOAT							BlendRemaining = 0.0f;
		FLOAT							ActiveBlendTime = 0.0f;
		FLOAT							SearchRemaining = 0.0f;
		FLOAT							BlendTime = 0.2f;
		FLOAT							SearchInterval = 0.1f;
		BOOL32							bDebugLog = FALSE;
		BOOL32							bLastSearchSeeked = FALSE;
		FLOAT							LastSeekAheadSeconds = 0.0f;
		INT32							SameClipSeekCount = 0;
		BOOL32							bLastSwitchSuppressed = FALSE;
		FLOAT							LastCurrentClipBestCost = 0.0f;
		FLOAT							ClipSwitchCooldownRemaining = 0.0f;
		BOOL32							bCommittedOneShot = FALSE;
		BOOL32							bPendingLandHandoff = FALSE;
		INT32							CommittedClipIndex = -1;
		EMotionDatabaseClipRole			CommittedRole = EMotionDatabaseClipRole::Auto;
		BOOL32							bForceSwitchAfterOneShot = FALSE;
		BOOL32							bLastRoleFallback = FALSE;
		// Edge tracking for stance/air/landing intent so a state change can bypass SearchInterval.
		BOOL32							bLastIntentJumpPressed = FALSE;
		BOOL32							bLastIntentLanded = FALSE;
		BOOL32							bLastIntentCrouched = FALSE;
		EMotionMatchingGroundState		LastIntentGroundState = EMotionMatchingGroundState::Grounded;
		BOOL32							bHasPendingSeekRootMotion = FALSE;
		FAnimRootMotionDelta			PendingSeekRootMotion;
		// Actual root component transform at the sampled playhead (not the locked pose value),
		// used by foot history and search features.
		EBoneTransform					PreviousRootTransform;
		BOOL32							bHasPreviousRoot = FALSE;
		FAnimRootMotionExtractor		RootMotionExtractor;
		TArray<Vector3>					LastFootPositions;
		TArray<Vector3>					LastFootVelocities;
		BOOL32							bHasLastFootPositions = FALSE;
		// RunSearch scratch: the foot query arrays, trajectory and feature query are reused so a
		// search does not allocate.
		TArray<Vector3>					SearchFootPositions;
		TArray<Vector3>					SearchFootVelocities;
		FAnimTrajectory					SearchTrajectory;
		FMotionSearchQuery				SearchQuery;
		// Root-relative foot state used for contact detection and slide metrics. Kept separate
		// from the search features so existing foot placement behavior does not change.
		TArray<Vector3>					LastPoseFootPositions;
		BOOL32							bHasLastPoseFootPositions = FALSE;
		FLOAT							MinPoseFootHeights[2] = { 0.0f, 0.0f };
		BOOL32							bHasMinPoseFootHeights = FALSE;
		UINT8							LastFootContactMask = 0u;
		FLOAT							FootContactSeconds[2] = { 0.0f, 0.0f };
		FLOAT							FootSlideSpeeds[2] = { 0.0f, 0.0f };
		// Foot lock v1 state. Chains are skeleton indices; the applied rotation is written into
		// CurrentPose after contact detection, so Evaluate consumes a locked pose.
		FMotionMatchingFootLockState	FootLocks[2];
		INT32							FootLockUpperBone[2] = { -1, -1 };
		INT32							FootLockLowerBone[2] = { -1, -1 };
		INT32							FootLockEndBone[2] = { -1, -1 };
		BOOL32							bFootLockEnabled = FALSE;
		FLOAT							FootLockWeightSetting = 0.0f;
		FLOAT							FootLockBlendSeconds = 0.0f;
		FLOAT							FootLockTargetErrors[2] = { 0.0f, 0.0f };
		TArray<Vector3>					LastLockedFootPositions;
		BOOL32							bHasLastLockedFootPositions = FALSE;
		// Inertialization v2a: source snapshot + one-pose linear/angular velocity for clip switches.
		BOOL32							bInertializationEnabled = FALSE;
		FAnimInertializationBlend		Inertialization;
		FAnimPose						InertializedPoseScratch;
		TArray<EBoneTransform>			LastSampledPose;
		TArray<EBoneTransform>			SampledPoseVelocity;
		TArray<Vector3>					SampledPoseAngularVelocity;
		BOOL32							bHasLastSampledPose = FALSE;
		TArray<INT32>					InertializationExcludedBones;
		// Foot placement v2 configuration and smoothed pelvis correction.
		BOOL32							bFootPlacementEnabled = FALSE;
		FLOAT							FootGroundTraceDistance = 100.0f;
		FLOAT							FootGroundMaxStep = 15.0f;
		FLOAT							FootPlacementMaxPelvisOffset = 25.0f;
		FLOAT							FootRollWeight = 0.0f;
		INT32							PelvisBoneIndex = -1;
		FLOAT							PelvisOffsetSmoothed = 0.0f;
		Vector3							FootRollBoneUpAxis[2] = { Vector3::YVector(), Vector3::YVector() };
		TArray<FMotionDatabaseValidationIssue>	ValidationIssues;
		INT32							RootBoneIndex = -1;
		INT32							FootBoneIndices[2] = { -1, -1 };
		FLOAT							LastUpdateDelta = 0.0f;
		FLOAT							LastSearchMilliseconds = 0.0f;
		UINT32							SearchSerial = 0u;
		FMotionSearchResult				LastSearchResult;
	};


}
