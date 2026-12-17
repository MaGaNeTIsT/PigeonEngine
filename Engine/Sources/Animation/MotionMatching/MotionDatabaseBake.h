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
	struct FAnimPose;
	class FBoneContainer;

	// Legacy base feature count and layout. New optional channels are appended after these
	// 21 slots so recipes that do not configure them keep the identical feature vector.
	constexpr INT32 MotionDatabaseFeatureNum = 21;
	constexpr INT32 MotionDatabaseFeatureLayoutVersion = 2;
	constexpr INT32 MotionDatabaseFeatureRootVelocityXIndex = 0;
	constexpr INT32 MotionDatabaseFeatureRootVelocityYIndex = 1;
	constexpr INT32 MotionDatabaseFeatureTrajectoryBaseIndex = 2;
	constexpr INT32 MotionDatabaseFeatureFootPositionBaseIndex = 8;
	constexpr INT32 MotionDatabaseFeatureFootVelocityBaseIndex = 14;
	constexpr INT32 MotionDatabaseFeatureYawRateDegreesIndex = 20;
	// Frames per feature block for the search AABB lower bound. 64 keeps the block table small
	// while still skipping useful amounts of work on large databases.
	constexpr INT32 MotionDatabaseFeatureBlockSize = 64;
	constexpr INT32 MotionDatabaseKDTreeLeafSize = 8;
	constexpr INT32 MotionDatabasePoseChannelsPerBone = 3;
	constexpr INT32 MotionDatabaseHistoryChannelsPerSample = 2;
	constexpr UINT32 MotionDatabaseBakedPayloadMagic = 0x5044424Du;
	constexpr UINT32 MotionDatabaseBakedPayloadVersion = 1u;

	struct FMotionDatabaseFeatureLayout
	{
	public:
		INT32	Version = MotionDatabaseFeatureLayoutVersion;
		INT32	FeatureNum = MotionDatabaseFeatureNum;
		INT32	FacingIndex = -1;
		INT32	HistoryStart = -1;
		INT32	HistorySampleNum = 0;
		INT32	PoseStart = -1;
		INT32	PoseSampleNum = 0;
	};
	FMotionDatabaseFeatureLayout BuildMotionDatabaseFeatureLayout(const EAnimMotionDatabase& InDatabase);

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
	* array. Clip metadata lives once in FMotionDatabaseClipInfo and is resolved by ClipIndex,
	* which keeps a frame small enough to stay cache friendly during the linear search.
	*/
	struct FMotionDatabaseFrame
	{
	public:
		INT32	ClipIndex = -1;
		FLOAT	Time = 0.0f;
		UINT32	FeatureOffset = 0u;
		FMotionDatabaseFootContact Contact;
	};
	static_assert(sizeof(FMotionDatabaseFrame) <= 32, PE_TEXT("Motion database frames must stay compact."));

	// Per-clip metadata shared by every frame of that clip.
	struct FMotionDatabaseClipInfo
	{
	public:
		EString	AnimationAssetName;
		EString	ClipName;
		UINT64	ClipId = 0u;
	};

	/*
	* Per-channel feature bounds over a contiguous slice of one bucket. A query computes a
	* weighted lower bound from these; when the bound cannot beat the current candidates the
	* whole block is skipped.
	*/
	struct FMotionDatabaseFeatureBlock
	{
	public:
		TArray<FLOAT>	Min;
		TArray<FLOAT>	Max;
		INT32			FirstFrame = 0;
		INT32			FrameCount = 0;
	};

	/*
	* One node of a bucket KD-tree. Begin/End index Bucket.FrameIndices after the tree has
	* partitioned it; BoundsOffset indexes Bucket.KDNodeBounds (2 * FeatureNum floats).
	*/
	struct FMotionDatabaseKDNode
	{
	public:
		INT32	Axis = -1;
		FLOAT	Split = 0.0f;
		INT32	Left = -1;
		INT32	Right = -1;
		INT32	Begin = 0;
		INT32	End = 0;
		INT32	BoundsOffset = -1;
		FLOAT	MinExtraCost = 0.0f;
	};

	/*
	* Search bucket: every frame of one (role, stance) pair with its block bounds. The search
	* only visits buckets selected by the query's role mask and stance filter.
	*/
	struct FMotionDatabaseBucket
	{
	public:
		EMotionDatabaseClipRole		Role = EMotionDatabaseClipRole::Auto;
		EMotionDatabaseStance		Stance = EMotionDatabaseStance::Any;
		TArray<INT32>				FrameIndices;
		TArray<FMotionDatabaseFeatureBlock>	Blocks;
		TArray<FMotionDatabaseKDNode>	KDNodes;
		TArray<FLOAT>				KDNodeBounds;
		BOOL32						bKDTreeValid = FALSE;
	};

	struct FMotionDatabaseBakedData
	{
	public:
		INT32							FeatureLayoutVersion = MotionDatabaseFeatureLayoutVersion;
		TArray<FMotionDatabaseFrame>	Frames;
		TArray<FLOAT>					Features;
		INT32							FeatureNum = 0;
		// Feature v2 layout metadata. Legacy recipes keep the defaults (no extra channels).
		INT32							FacingFeatureIndex = -1;
		INT32							HistoryFeatureStart = -1;
		TArray<FLOAT>					HistoryOffsets;
		INT32							PoseFeatureStart = -1;
		TArray<EString>					PoseBoneNames;
		TArray<FLOAT>					PoseBoneWeights;
		EString							RootBoneName;
		EString							TurnBoneName;
		Vector3							TurnUpAxis = Vector3::YVector();
		TArray<FMotionDatabaseClipInfo>	ClipInfos;
		// Search acceleration built after normalization; empty for hand-built test payloads,
		// which fall back to the flat scan.
		TArray<FMotionDatabaseBucket>	Buckets;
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

	// Frame clip metadata now lives once per clip; these keep consumers from open-coding the
	// ClipIndex hop and its bounds checks.
	PE_NODISCARD inline const EString& GetMotionDatabaseFrameClipName(const FMotionDatabaseBakedData& InData
		, INT32 InFrameIndex)
	{
		static const EString Empty;
		if ((InFrameIndex < 0) || (InFrameIndex >= InData.Frames.Num()))
		{
			return Empty;
		}
		const INT32 ClipIndex = InData.Frames[InFrameIndex].ClipIndex;
		if ((ClipIndex < 0) || (ClipIndex >= InData.ClipInfos.Num()))
		{
			return Empty;
		}
		return InData.ClipInfos[ClipIndex].ClipName;
	}

	PE_NODISCARD inline const EString& GetMotionDatabaseFrameAnimationAssetName(
		const FMotionDatabaseBakedData& InData, INT32 InFrameIndex)
	{
		static const EString Empty;
		if ((InFrameIndex < 0) || (InFrameIndex >= InData.Frames.Num()))
		{
			return Empty;
		}
		const INT32 ClipIndex = InData.Frames[InFrameIndex].ClipIndex;
		if ((ClipIndex < 0) || (ClipIndex >= InData.ClipInfos.Num()))
		{
			return Empty;
		}
		return InData.ClipInfos[ClipIndex].AnimationAssetName;
	}

	PE_NODISCARD inline UINT64 GetMotionDatabaseFrameClipId(const FMotionDatabaseBakedData& InData
		, INT32 InFrameIndex)
	{
		if ((InFrameIndex < 0) || (InFrameIndex >= InData.Frames.Num()))
		{
			return 0u;
		}
		const INT32 ClipIndex = InData.Frames[InFrameIndex].ClipIndex;
		if ((ClipIndex < 0) || (ClipIndex >= InData.ClipInfos.Num()))
		{
			return 0u;
		}
		return InData.ClipInfos[ClipIndex].ClipId;
	}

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
		// Raw signed yaw rate for role thresholds; the feature channel at
		// MotionDatabaseFeatureYawRateDegreesIndex is the normalized score.
		FLOAT			DesiredYawRateDegrees = 0.0f;
		// Optional role filter for start/stop/transition intent. All roles by default so editor
		// previews and legacy recipes keep the flat search behavior.
		UINT32			RoleMask = MotionDatabaseAllRoleMask;
		// Optional stance filter; Any keeps legacy recipes unchanged.
		BOOL32			bFilterStance = FALSE;
		EMotionDatabaseStance	DesiredStance = EMotionDatabaseStance::Any;
		// One-shot handoff: prefer an actual looping clip and never re-pick the finished clip.
		BOOL32			bRequireLoopingClip = FALSE;
		BOOL32			bExcludeCurrentClip = FALSE;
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
		FLOAT	FacingCost = 0.0f;
		FLOAT	HistoryCost = 0.0f;
		FLOAT	PoseCost = 0.0f;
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
		FLOAT	FacingCost = 0.0f;
		FLOAT	HistoryCost = 0.0f;
		FLOAT	PoseCost = 0.0f;
		FLOAT	EntryCost = 0.0f;
		FLOAT	ContactCost = 0.0f;
		FLOAT	ContinuityCost = 0.0f;
		FLOAT	SearchMilliseconds = 0.0f;
		BOOL32	bUsedKDTree = FALSE;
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
			, const FMotionDatabaseBakedData* InBakedData = nullptr
			, const TArray<Vector3>* InPastRootPositions = nullptr
			, const FAnimPose* InQueryPose = nullptr
			, const ESkeleton* InQuerySkeleton = nullptr
			, const FBoneContainer* InQueryBoneContainer = nullptr);
		// Rebuilds derived block bounds and KD-trees from baked frames/features and recipe
		// weights. Called by the baker and after loading an offline baked payload.
		static void RebuildSearchTables(FMotionDatabaseBakedData& InOutData
			, const EAnimMotionDatabase& InDatabase);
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

	/*
	* Versioned offline baked payload appended after the recipe JSON in a MotionDatabase PAsset.
	* Serialization is explicit per field (no struct memcpy), guarded by a magic/version header,
	* feature layout version, content fingerprint and checksum.
	*/
	PE_NODISCARD BOOL32 SerializeMotionDatabaseBakedPayload(const FMotionDatabaseBakedData& InData
		, const EAnimMotionDatabase& InDatabase, const ESkeleton& InSkeleton
		, const TArray<const ESkeletonAnimation*>& InAnimations
		, TArray<UINT8>& OutBytes, EString& OutError);
	PE_NODISCARD BOOL32 DeserializeMotionDatabaseBakedPayload(const TArray<UINT8>& InBytes
		, const EAnimMotionDatabase& InDatabase, const ESkeleton& InSkeleton
		, const TArray<const ESkeletonAnimation*>& InAnimations
		, FMotionDatabaseBakedData& OutData, EString& OutError);

}
