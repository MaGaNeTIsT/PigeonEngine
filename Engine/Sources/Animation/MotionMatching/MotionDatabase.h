#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>

namespace PigeonEngine
{

	/*
	* Selection policy role. Auto preserves legacy recipes (only Loop is used); explicit roles let
	* the runtime prefer starts, stops and gait transitions only when the speed intent matches.
	*/
	enum class EMotionDatabaseClipRole : UINT8
	{
		Auto = 0,
		Locomotion,
		Start,
		Stop,
		Transition,
		Turn,
		Crouch,
		Jump,
		Fall,
		Land,
		CrouchEnter,
		CrouchExit,
		Count
	};

	constexpr UINT32 MotionDatabaseAllRoleMask = (1u << static_cast<UINT32>(EMotionDatabaseClipRole::Count)) - 1u;
	constexpr UINT32 MotionDatabaseClipRoleBit(EMotionDatabaseClipRole InRole)
	{
		return 1u << static_cast<UINT32>(InRole);
	}
	const CHAR* GetMotionDatabaseClipRoleName(EMotionDatabaseClipRole InRole);
	EMotionDatabaseClipRole ParseMotionDatabaseClipRole(const EString& InName);
	// Roles that are authored as one-shots and must be entered at their start frame. Keep the
	// search, selection and validation paths on this single definition so their sets cannot
	// drift apart.
	BOOL32 IsMotionDatabaseOneShotRole(EMotionDatabaseClipRole InRole);

	enum class EMotionDatabaseStance : UINT8
	{
		Any = 0,
		Standing,
		Crouching,
		Count
	};
	const CHAR* GetMotionDatabaseStanceName(EMotionDatabaseStance InStance);
	EMotionDatabaseStance ParseMotionDatabaseStance(const EString& InName);

	/*
	* One clip source in a motion database recipe. The database stores clip identity, not a
	* raw ESkeletonAnimationClip pointer: runtime nodes resolve the asset/clip when they build
	* their baked search table.
	*/
	struct FMotionDatabaseClip
	{
	public:
		EString	AnimationAssetName;
		EString	ClipName;
		// One-shot clips hold their final frame instead of restarting; turn and stop clips are
		// authored that way. Looping clips (idle/walk/run) keep repeating.
		BOOL32	bLoop = TRUE;
		EMotionDatabaseClipRole Role = EMotionDatabaseClipRole::Auto;
		EMotionDatabaseStance Stance = EMotionDatabaseStance::Any;
	};
	// A clip is one-shot when its role says so or the authored clip does not loop. All
	// selection, search and handoff paths share this predicate.
	BOOL32 IsMotionDatabaseOneShotClip(const FMotionDatabaseClip& InClip);

	struct FMotionDatabaseFeatureWeights
	{
	public:
		FLOAT	RootVelocity = 1.0f;
		FLOAT	Trajectory = 1.0f;
		// Foot features stay opt-in: the reference frames are only safe for clips whose root
		// rotation matches bind, and a database that omits Weights must not silently enable them.
		FLOAT	FootPosition = 0.0f;
		FLOAT	FootVelocity = 0.0f;
		// Signed body yaw-rate match. The trajectory input is radians/second; the baked feature
		// is the clip-average signed yaw rate in degrees/second, so a turn clip is recognizable
		// from its first frame even when the authored rotation happens late.
		FLOAT	TurnRate = 0.0f;
		// Cost per second into a one-shot clip. Non-looping turn/stop clips must be entered at
		// their beginning; without this, equal-cost frames can be chosen mid-clip.
		FLOAT	OneShotEntry = 0.0f;
		// Penalty for choosing a frame whose detected foot-contact state differs from the query.
		FLOAT	Contact = 0.0f;
		FLOAT	Continuity = 0.1f;
		// Optional feature v2 weights. Defaults stay zero so legacy 21-channel recipes bake and
		// search exactly as before.
		FLOAT	Facing = 0.0f;
		FLOAT	History = 0.0f;
		FLOAT	Pose = 0.0f;
	};

	/*
	* One optional pose-similarity channel. InBoneName is resolved against the database
	* skeleton; the baked feature stores its heading-frame rotation relative to the turn bone.
	*/
	struct FMotionDatabasePoseBone
	{
	public:
		EString	BoneName;
		FLOAT	Weight = 1.0f;
	};

	enum class EMotionDatabaseSearchMode : UINT8
	{
		Auto = 0,
		Linear,
		KDTree,
		Count
	};
	const CHAR* GetMotionDatabaseSearchModeName(EMotionDatabaseSearchMode InMode);
	EMotionDatabaseSearchMode ParseMotionDatabaseSearchMode(const EString& InName);

	/*
	* A recipe problem surfaced by the editor panel. Structural problems are fatal (the database
	* would not bake); tuning problems are warnings and leave the recipe usable.
	*/
	struct FMotionDatabaseValidationIssue
	{
	public:
		EString	Field;
		EString	Message;
		BOOL32	bFatal = FALSE;
	};

	/*
	* Parsed Motion Matching database recipe. v1 keeps the recipe in the asset and builds the
	* frame/feature table when a MotionMatching graph node is configured; an offline baked
	* payload can be added later without changing the recipe fields.
	*/
	class EAnimMotionDatabase : public EObjectBase, public EResourceInterface
	{
		CLASS_VIRTUAL_NOCOPY_BODY(EAnimMotionDatabase)

	public:
		virtual BOOL32	IsResourceValid() const override;
		virtual BOOL32	InitResource() override;
		virtual void	ReleaseResource() override;

	public:
		void	Reset();
		BOOL32	IsValid() const;
		// Reports structural and tuning problems without changing whether the database can be
		// loaded. The graph node copies these into its debug snapshot for the demo panel.
		void	CollectValidationIssues(TArray<FMotionDatabaseValidationIssue>& OutIssues) const;

	public:
		EString							Name;
		EString							SkeletonName;
		FLOAT							SampleRate = 30.0f;
		EString							RootBone;
		TArray<EString>					FootBones;
		// Contact detection thresholds for baked clips: height above the clip's per-foot minimum
		// and maximum horizontal speed. Units are engine world units (cm). UpAxis is the
		// component-local up direction of the skeleton (default +Y; the Mannequin asset is -Z).
		FLOAT							FootContactHeight = 5.0f;
		FLOAT							FootContactSpeed = 25.0f;
		Vector3							FootContactUpAxis = Vector3::YVector();
		// Two orthonormal component-space axes used for the 2-D root velocity and future
		// trajectory features. They must be perpendicular to FootContactUpAxis. The default
		// X/Y plane matches the -Z-up Mannequin rigs; Y-up rigs (Goblin) use X/Z.
		Vector3							GroundAxisX = Vector3::XVector();
		Vector3							GroundAxisY = Vector3::YVector();
		// Axis used to sign the body-turn feature. Empty falls back to FootContactUpAxis;
		// rigs whose retargeted yaw bone rotates about the opposite axis can override it.
		Vector3							TurnUpAxis = Vector3::Zero();
		// v1 foot lock: IK end bones (usually foot_l/foot_r). Empty falls back to FootBones.
		TArray<EString>					FootLockBones;
		BOOL32							bFootLockEnabled = FALSE;
		FLOAT							FootLockWeight = 1.0f;
		FLOAT							FootLockBlendSeconds = 0.08f;
		// Pose-velocity inertialization for Motion Matching clip switches/seeks.
		BOOL32							bInertializationEnabled = FALSE;
		// Foot placement v2: ground query, pelvis correction and basic ankle roll.
		BOOL32							bFootPlacementEnabled = FALSE;
		FLOAT							FootGroundTraceDistance = 100.0f;
		FLOAT							FootGroundMaxStep = 15.0f;
		EString							PelvisBone = EString(PE_TEXT("pelvis"));
		// Bone whose component rotation carries the body's turn. Empty falls back to
		// PelvisBone; recipes with root-driven turns can name the motion root instead.
		EString							TurnBone;
		FLOAT							FootPlacementMaxPelvisOffset = 25.0f;
		FLOAT							FootRollWeight = 0.0f;
		TArray<FLOAT>					TrajectoryOffsets;
		// Optional feature v2 recipe inputs. Empty keeps the legacy 21-channel layout.
		TArray<FMotionDatabasePoseBone>	PoseBones;
		TArray<FLOAT>					PastOffsets;
		EMotionDatabaseSearchMode		SearchMode = EMotionDatabaseSearchMode::Auto;
		TArray<FMotionDatabaseClip>		Clips;
		FMotionDatabaseFeatureWeights	Weights;
		EString							SourceJson;
		// Optional offline baked payload bytes appended to the PAsset. Validated against the
		// runtime fingerprint before use; empty for recipe-only assets.
		TArray<UINT8>					BakedPayloadBytes;
	};

	// Parses a recipe JSON into a caller-owned resource. Shared by the asset manager and tests.
	EAnimMotionDatabase* BuildTransientMotionDatabase(const EString& InJsonText, EString& OutError);

}
