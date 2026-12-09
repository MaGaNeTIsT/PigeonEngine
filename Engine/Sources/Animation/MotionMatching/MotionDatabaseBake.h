#pragma once

#include <CoreMinimal.h>
#include <Animation/MotionMatching/AnimationTrajectory.h>
#include <Animation/MotionMatching/MotionDatabase.h>

namespace PigeonEngine
{

	class ESkeleton;
	class ESkeletonAnimation;
	struct ESkeletonAnimationClip;
	class EAnimMotionDatabase;
	struct FMotionDatabaseFeatureWeights;

	/*
	* Detected stance data for one baked frame. Mask bit 0 is the left foot, bit 1 the right;
	* Phase is 0 at contact start and 1 at lift, or -1 while the foot is swinging.
	*/
	struct FMotionDatabaseFootContact
	{
	public:
		UINT8	Mask = 0u;
		FLOAT	Phase[2] = { -1.0f, -1.0f };
	};

	/*
	* One baked sample of the motion database. FeatureOffset points into the flat feature
	* array; the node resolves the animation asset/clip again on selection.
	*/
	struct FMotionDatabaseFrame
	{
	public:
		EString	AnimationAssetName;
		EString	ClipName;
		UINT64	ClipId = 0u;
		INT32	ClipIndex = -1;
		FLOAT	Time = 0.0f;
		UINT32	FeatureOffset = 0u;
		FMotionDatabaseFootContact Contact;
	};

	struct FMotionDatabaseBakedData
	{
	public:
		TArray<FMotionDatabaseFrame>	Frames;
		TArray<FLOAT>					Features;
		INT32							FeatureNum = 0;
		TArray<FLOAT>					ClipDurations;
		// Root speed magnitude at the first/last sampled frame, parallel to the clip list.
		TArray<FLOAT>					ClipStartSpeeds;
		TArray<FLOAT>					ClipEndSpeeds;
		FLOAT							MaxClipSpeed = 0.0f;
		// Per-channel normalization for the raw cm/cm-per-second/degrees-per-second features.
		// Features are stored as (raw - Mean) * InvStdDev; the clip speeds above stay raw.
		TArray<FLOAT>					FeatureMean;
		TArray<FLOAT>					FeatureInvStdDev;
		BOOL32							bFeaturesNormalized = FALSE;
		// Wall-clock time of the last bake. Cache hits keep the original value so the editor
		// can show what the shared payload cost.
		FLOAT							BakeMilliseconds = 0.0f;
	};

	/*
	* Fingerprint of the recipe, skeleton and animation resources that produced a baked
	* payload. It is used by the per-asset in-process cache; unlike the retarget stamp it may
	* include resource addresses because the cache never crosses a process restart.
	*/
	UINT64 ComputeMotionDatabaseBakeFingerprint(const EAnimMotionDatabase& InDatabase
		, const ESkeleton& InSkeleton, const TArray<const ESkeletonAnimation*>& InAnimations);

	struct FMotionSearchQuery
	{
	public:
		TArray<FLOAT>	Features;
		INT32			CurrentClipIndex = -1;
		FLOAT			CurrentTime = 0.0f;
		UINT8			FootContactMask = 0u;
		// Role policy speed inputs (cm/s). Zero leaves the transition direction filter disabled.
		FLOAT			CurrentClipSpeed = 0.0f;
		FLOAT			DesiredSpeed = 0.0f;
		// Raw signed yaw rate for role thresholds; Features[20] is a normalized score.
		FLOAT			DesiredYawRateDegrees = 0.0f;
		// Optional role filter for start/stop/transition intent. All roles by default so editor
		// previews and legacy recipes keep the flat search behavior.
		UINT32			RoleMask = MotionDatabaseAllRoleMask;
		// Optional stance filter; Any keeps legacy recipes unchanged.
		BOOL32			bFilterStance = FALSE;
		EMotionDatabaseStance	DesiredStance = EMotionDatabaseStance::Any;
	};

	enum class EMotionMatchingGroundState : UINT8
	{
		Grounded = 0,
		InAir,
		Count
	};

	struct FMotionMatchingIntent
	{
	public:
		BOOL32					bCrouched = FALSE;
		EMotionMatchingGroundState	GroundState = EMotionMatchingGroundState::Grounded;
		BOOL32					bJumpPressed = FALSE;
		BOOL32					bLanded = FALSE;
		FLOAT					VerticalSpeed = 0.0f;
	};

	struct FMotionSearchCandidate
	{
	public:
		INT32	FrameIndex = -1;
		FLOAT	Cost = 0.0f;
		FLOAT	RootCost = 0.0f;
		FLOAT	TrajectoryCost = 0.0f;
		FLOAT	FootPositionCost = 0.0f;
		FLOAT	FootVelocityCost = 0.0f;
		FLOAT	TurnRateCost = 0.0f;
		FLOAT	EntryCost = 0.0f;
		FLOAT	ContactCost = 0.0f;
		FLOAT	ContinuityCost = 0.0f;
	};

	struct FMotionSearchResult
	{
	public:
		BOOL32	bFound = FALSE;
		INT32	FrameIndex = -1;
		FLOAT	Cost = 0.0f;
		FLOAT	RootCost = 0.0f;
		FLOAT	TrajectoryCost = 0.0f;
		// Position + velocity + contact; kept as one aggregate for existing UI/tests.
		FLOAT	FootCost = 0.0f;
		FLOAT	FootPositionCost = 0.0f;
		FLOAT	FootVelocityCost = 0.0f;
		FLOAT	TurnRateCost = 0.0f;
		FLOAT	EntryCost = 0.0f;
		FLOAT	ContactCost = 0.0f;
		FLOAT	ContinuityCost = 0.0f;
		FLOAT	SearchMilliseconds = 0.0f;
		// Best candidate inside the current clip, used by the clip-switch hysteresis. It is the
		// same weighted score as Cost, without any cross-clip bias.
		BOOL32	bHasCurrentClipCandidate = FALSE;
		INT32	CurrentClipFrameIndex = -1;
		FLOAT	CurrentClipCost = 0.0f;
		// Sorted by Cost ascending; top-N diagnostics for the demo panel.
		static constexpr INT32 MaxCandidateNum = 5;
		FMotionSearchCandidate Candidates[MaxCandidateNum];
		INT32	CandidateNum = 0;
	};

	// Feature dimensions: root velocity XY (2), future root offsets XY (3x2), foot L/R
	// positions relative to root XYZ (2x3), foot L/R velocities XYZ (2x3), signed body yaw
	// rate in degrees/second (1).
	constexpr INT32 MotionDatabaseFeatureNum = 21;

	/*
	* Detects contact runs from sampled component-space foot positions. A foot is in contact
	* when it is within HeightThreshold of its clip minimum and its vertical speed is below
	* SpeedThreshold; runs shorter than roughly 0.05s are treated as noise. Phase is assigned
	* inside each run so diagnostics can compare stance timing; the search itself only uses Mask.
	*/
	void ClassifyFootContacts(const TArray<Vector3>& InLeftFootPositions
		, const TArray<Vector3>& InRightFootPositions
		, const Vector3& InUpAxis, FLOAT InSampleRate
		, FLOAT InHeightThreshold, FLOAT InSpeedThreshold
		, TArray<FMotionDatabaseFootContact>& OutContacts);

	class FAnimMotionDatabaseBaker
	{
	public:
		// Animations must be parallel to Database.Clips and already loaded.
		static BOOL32 Bake(const EAnimMotionDatabase& InDatabase, const ESkeleton& InSkeleton
			, const TArray<const ESkeletonAnimation*>& InAnimations
			, FMotionDatabaseBakedData& OutData, EString& OutError);
	};

	class FAnimMotionDatabaseSearch
	{
	public:
		static void BuildQuery(const FAnimTrajectory& InTrajectory
			, const TArray<Vector3>& InFootPositionsRelativeRoot
			, const TArray<Vector3>& InFootVelocities
			, FMotionSearchQuery& OutQuery
			, const Vector3& InGroundAxisX = Vector3::XVector()
			, const Vector3& InGroundAxisY = Vector3::YVector()
			, const FMotionDatabaseBakedData* InBakedData = nullptr);
		// Role filter for the next search. Current speed comes from the baked start/end speeds of
		// the current clip; desired speed comes from the query features. Auto/Crouch (or a missing
		// current clip) returns all roles so legacy recipes keep the flat search.
		static UINT32 ResolveRoleMask(const FMotionDatabaseBakedData& InData
			, const EAnimMotionDatabase& InDatabase, const FMotionSearchQuery& InQuery
			, INT32 InCurrentClipIndex, const FMotionMatchingIntent* InIntent = nullptr);
		static FMotionSearchResult FindBest(const FMotionDatabaseBakedData& InData
			, const EAnimMotionDatabase& InDatabase, const FMotionSearchQuery& InQuery
			, const FMotionDatabaseFeatureWeights* InWeightsOverride = nullptr);
	};

}
