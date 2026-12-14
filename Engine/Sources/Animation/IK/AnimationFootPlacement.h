#pragma once

#include <CoreMinimal.h>
#include <Animation/Core/AnimationTypes.h>

namespace PigeonEngine
{

	class ESkeleton;
	struct FAnimRootMotionDelta;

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


	class ESkeleton;
	class FBoneContainer;
	class EAnimMotionDatabase;
	struct FAnimGraphExternalContext;
	struct FAnimPose;

	struct FFootPlacementContext
	{
	public:
		FAnimPose* Pose = nullptr;
		const ESkeleton* Skeleton = nullptr;
		const FBoneContainer* BoneContainer = nullptr;
		const EAnimMotionDatabase* Database = nullptr;
		const FAnimGraphExternalContext* External = nullptr;
		const INT32* FootBoneIndices = nullptr;
		UINT8 LastFootContactMask = 0u;
	};

	/*
	* Foot-lock and foot-placement solver state. Config is filled from the Motion Matching
	* recipe; the node drives UpdateLocks with the current pose/contact history and calls
	* ApplyToPose to write the correction back into the pose.
	*/
	class FFootPlacementSolver
	{
	public:
		void Reset();
		void UpdateLocks(const FFootPlacementContext& Context, FLOAT InDeltaSeconds
			, BOOL32 bInHistoryValid, FLOAT InRequestedWeight);
		void ApplyToPose(const FFootPlacementContext& Context);

		FMotionMatchingFootLockState	FootLocks[2];
		INT32						FootLockUpperBone[2] = { -1, -1 };
		INT32						FootLockLowerBone[2] = { -1, -1 };
		INT32						FootLockEndBone[2] = { -1, -1 };
		BOOL32						bFootLockEnabled = FALSE;
		FLOAT						FootLockWeightSetting = 0.0f;
		FLOAT						FootLockBlendSeconds = 0.0f;
		FLOAT						FootLockTargetErrors[2] = { 0.0f, 0.0f };
		BOOL32						bFootPlacementEnabled = FALSE;
		FLOAT						FootGroundMaxStep = 15.0f;
		FLOAT						FootPlacementMaxPelvisOffset = 25.0f;
		FLOAT						FootRollWeight = 0.0f;
		INT32						PelvisBoneIndex = -1;
		FLOAT						PelvisOffsetSmoothed = 0.0f;
		Vector3						FootRollBoneUpAxis[2] = { Vector3::YVector(), Vector3::YVector() };
	};

}
