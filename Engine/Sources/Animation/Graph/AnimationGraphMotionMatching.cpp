#include <Animation/Graph/AnimationGraphMotionMatching.h>

#include <Animation/Graph/AnimationGraphRuntime.h>
#include <Animation/Core/AnimationPoseMath.h>
#include <Development/EditorLogManager.h>

namespace PigeonEngine
{

	FMotionMatchingSeekDecision ResolveMotionMatchingSameClipSeek(FLOAT InCurrentTimeSeconds
		, FLOAT InFrameTimeSeconds, FLOAT InClipDurationSeconds, FLOAT InFrameDurationSeconds
		, FLOAT InSearchIntervalSeconds, BOOL32 bInBlending)
	{
		FMotionMatchingSeekDecision Decision;
		if (bInBlending != FALSE)
		{
			return Decision;
		}
		if ((InClipDurationSeconds <= 1.0e-5f) || (InFrameDurationSeconds <= 1.0e-5f)
			|| (InSearchIntervalSeconds <= 1.0e-5f) || (InCurrentTimeSeconds < 0.0f))
		{
			return Decision;
		}

		// Only forward seeks. A candidate behind the playhead is either already passed or belongs
		// to the next loop; letting playback reach it is smoother than rewinding.
		const FLOAT Delta = InFrameTimeSeconds - InCurrentTimeSeconds;
		if (Delta <= 0.0f)
		{
			return Decision;
		}

		// Ignore the frame the clip is already standing on (or half a sample around it). The upper
		// bound keeps a mismatched query from teleporting across the clip; the search interval sets
		// the normal correction budget and the cap covers unusually long intervals.
		const FLOAT Deadband = InFrameDurationSeconds * 0.5f;
		const FLOAT MaxAhead = EMath::Min(
			EMath::Max(InSearchIntervalSeconds * 1.5f, InFrameDurationSeconds * 2.0f), 0.25f);
		if ((Delta <= Deadband) || (Delta > MaxAhead))
		{
			return Decision;
		}

		Decision.bSeek = TRUE;
		Decision.AheadSeconds = Delta;
		return Decision;
	}

	BOOL32 ShouldSwitchMotionMatchingClip(FLOAT InBestCost
		, FLOAT InCurrentClipBestCost, BOOL32 bHasCurrentClipCandidate
		, BOOL32 bCurrentClipFinished)
	{
		if (bCurrentClipFinished != FALSE)
		{
			return TRUE;
		}
		if (bHasCurrentClipCandidate == FALSE)
		{
			return TRUE;
		}
		if (InCurrentClipBestCost <= 0.0f)
		{
			return (InBestCost < InCurrentClipBestCost) ? TRUE : FALSE;
		}
		// The threshold is deliberately conservative: on steady input the demo's WalkF/Idle
		// costs differ by only a few percent, while a genuinely wrong clip differs by much more.
		// A cooldown on top prevents search-cost noise from restarting the gait every interval.
		return (InBestCost < (InCurrentClipBestCost * 0.8f)) ? TRUE : FALSE;
	}

	BOOL32 ResolveFootLockChain(const ESkeleton& InSkeleton, INT32 InEndBoneIndex
		, INT32& OutUpperBoneIndex, INT32& OutLowerBoneIndex, INT32& OutEndBoneIndex)
	{
		OutUpperBoneIndex = -1;
		OutLowerBoneIndex = -1;
		OutEndBoneIndex = -1;
		const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
		if ((InEndBoneIndex < 0) || (InEndBoneIndex >= Bones.Num()))
		{
			return FALSE;
		}
		const INT32 LowerIndex = static_cast<INT32>(Bones[InEndBoneIndex].Parent);
		if ((LowerIndex < 0) || (LowerIndex >= Bones.Num()))
		{
			return FALSE;
		}
		const INT32 UpperIndex = static_cast<INT32>(Bones[LowerIndex].Parent);
		if ((UpperIndex < 0) || (UpperIndex >= Bones.Num()))
		{
			return FALSE;
		}
		OutUpperBoneIndex = UpperIndex;
		OutLowerBoneIndex = LowerIndex;
		OutEndBoneIndex = InEndBoneIndex;
		return TRUE;
	}

	void AdvanceFootLockTarget(Vector3& InOutTarget, const FAnimRootMotionDelta& InRootMotion)
	{
		if (InRootMotion.bHasDelta == FALSE)
		{
			return;
		}
		// The actor applies this delta after evaluation; move the component-local target the
		// opposite way so the foot stays planted in world space.
		const Vector3 Unrotated = InOutTarget - InRootMotion.DeltaPosition;
		InOutTarget = QuaternionTransformVector(Quaternion::Inverse(InRootMotion.DeltaRotation), Unrotated);
	}

	BOOL32 ResolveFootGroundHeight(FLOAT InReferenceHeight, FLOAT InGroundHeight
		, FLOAT InMaxStep, FLOAT& OutHeight)
	{
		OutHeight = InReferenceHeight;
		if ((!EMath::IsFinite(InReferenceHeight)) || (!EMath::IsFinite(InGroundHeight))
			|| (!EMath::IsFinite(InMaxStep)) || (InMaxStep < 0.0f))
		{
			return FALSE;
		}
		if (EMath::Abs(InGroundHeight - InReferenceHeight) > InMaxStep)
		{
			return FALSE;
		}
		OutHeight = InGroundHeight;
		return TRUE;
	}

	FLOAT ResolveFootPlacementPelvisOffset(FLOAT InDesiredOffset, FLOAT InMaxOffset)
	{
		if ((!EMath::IsFinite(InDesiredOffset)) || (!EMath::IsFinite(InMaxOffset))
			|| (InMaxOffset < 0.0f))
		{
			return 0.0f;
		}
		return EMath::Clamp(InDesiredOffset, -InMaxOffset, InMaxOffset);
	}

	Quaternion ResolveFootRollDelta(const Vector3& InFootUpAxis, const Vector3& InGroundNormal
		, FLOAT InMaxRollRadians)
	{
		const FLOAT UpLength = InFootUpAxis.Length();
		const FLOAT NormalLength = InGroundNormal.Length();
		if ((UpLength <= 1.0e-4f) || (NormalLength <= 1.0e-4f)
			|| (!EMath::IsFinite(UpLength)) || (!EMath::IsFinite(NormalLength))
			|| (!EMath::IsFinite(InMaxRollRadians)) || (InMaxRollRadians <= 0.0f))
		{
			return Quaternion::Identity();
		}
		const Vector3 FootUp = InFootUpAxis / UpLength;
		const Vector3 GroundNormal = InGroundNormal / NormalLength;
		Quaternion Delta = EAnimPoseMath::MakeShortestFromTo(FootUp, GroundNormal);
		const FLOAT RollAngle = ::acosf(EMath::Clamp(Vector3::Dot(FootUp, GroundNormal)
			, -1.0f, 1.0f));
		if (RollAngle > InMaxRollRadians)
		{
			Delta = Quaternion::SLerp(Quaternion::Identity(), Delta
				, InMaxRollRadians / RollAngle);
		}
		return Quaternion::Normalize(Delta);
	}


	BOOL32 FAnimNode_GraphMotionMatching::Configure(const EAnimGraphNode& InNode
		, const ESkeleton* InSkeleton, const EAnimMotionDatabase* InDatabase
		, const TArray<const ESkeletonAnimation*>& InAnimations
		, const FBoneContainer* InBoneContainer
		, const FAnimGraphExternalContext* InContext
		, const TSharedPtr<const FMotionDatabaseBakedData>& InSharedBakedData, EString& OutError)
	{
		Skeleton = InSkeleton;
		Database = InDatabase;
		BoneContainer = InBoneContainer;
		BoneContainerVersion = ((InBoneContainer) && (InBoneContainer->IsValid())
			? InBoneContainer->GetVersion() : 0u);
		ExternalContext = InContext;
		Animations = InAnimations;
		BlendTime = EMath::Max(InNode.BlendTime, 0.0f);
		SearchInterval = EMath::Max(InNode.SearchInterval, 0.01f);
		bDebugLog = InNode.bMotionMatchingDebugLog;
		CurrentBindingIndex = -1;
		PreviousBindingIndex = -1;
		CurrentFrameIndex = -1;
		bBlending = FALSE;
		BlendRemaining = 0.0f;
		ActiveBlendTime = 0.0f;
		SearchRemaining = 0.0f;
		bHasPreviousRoot = FALSE;
		RootMotionExtractor.Reset();
		bHasLastFootPositions = FALSE;
		bHasLastPoseFootPositions = FALSE;
		bHasMinPoseFootHeights = FALSE;
		LastPoseFootPositions.Empty();
		LastFootContactMask = 0u;
		FootContactSeconds[0] = 0.0f;
		FootContactSeconds[1] = 0.0f;
		FootSlideSpeeds[0] = 0.0f;
		FootSlideSpeeds[1] = 0.0f;
		ValidationIssues.Empty();
		Inertialization.Reset();
		bInertializationEnabled = FALSE;
		bFootPlacementEnabled = FALSE;
		PelvisBoneIndex = -1;
		PelvisOffsetSmoothed = 0.0f;
		bHasLastSampledPose = FALSE;
		LastSampledPose.SetNum(0);
		SampledPoseVelocity.SetNum(0);
		SampledPoseAngularVelocity.SetNum(0);
		InertializationExcludedBones.Empty();
		bLastSearchSeeked = FALSE;
		LastSeekAheadSeconds = 0.0f;
		SameClipSeekCount = 0;
		bLastSwitchSuppressed = FALSE;
		LastCurrentClipBestCost = 0.0f;
		ClipSwitchCooldownRemaining = 0.0f;
		bCommittedOneShot = FALSE;
		bPendingLandHandoff = FALSE;
		CommittedClipIndex = -1;
		CommittedRole = EMotionDatabaseClipRole::Auto;
		bForceSwitchAfterOneShot = FALSE;
		bLastRoleFallback = FALSE;
		bLastIntentJumpPressed = FALSE;
		bLastIntentLanded = FALSE;
		bLastIntentCrouched = FALSE;
		LastIntentGroundState = EMotionMatchingGroundState::Grounded;
		bHasPendingSeekRootMotion = FALSE;
		PendingSeekRootMotion = FAnimRootMotionDelta();
		CurrentPose = FAnimPose();
		PreviousPose = FAnimPose();
		BakedData.reset();
		OutError = EString();
		if ((!Skeleton) || (!Database) || (!Database->IsValid()))
		{
			OutError = EString("MotionMatching node is missing its skeleton or database.");
			return FALSE;
		}
		if (Animations.Num() != Database->Clips.Num())
		{
			OutError = EString("MotionMatching node animation list does not match the database clips.");
			return FALSE;
		}
		const USHORT* RootBone = Skeleton->GetBoneMapping().FindValueAsPtr(Database->RootBone);
		RootBoneIndex = (RootBone ? static_cast<INT32>(*RootBone) : -1);
		if (RootBoneIndex < 0)
		{
			OutError = EString("MotionMatching root bone is missing: ") + Database->RootBone;
			return FALSE;
		}
		FootBoneIndices[0] = -1;
		FootBoneIndices[1] = -1;
		for (INT32 FootIndex = 0; (FootIndex < 2) && (FootIndex < Database->FootBones.Num()); FootIndex++)
		{
			const USHORT* FootBone = Skeleton->GetBoneMapping().FindValueAsPtr(Database->FootBones[FootIndex]);
			FootBoneIndices[FootIndex] = (FootBone ? static_cast<INT32>(*FootBone) : -1);
		}
		Database->CollectValidationIssues(ValidationIssues);
		for (INT32 IssueIndex = 0; IssueIndex < ValidationIssues.Num(); IssueIndex++)
		{
			const FMotionDatabaseValidationIssue& Issue = ValidationIssues[IssueIndex];
			PE_LOG_WARN(EString("[MotionMatching] database '") + Database->Name
				+ EString("' ") + Issue.Field + EString(": ") + Issue.Message);
		}
		bFootLockEnabled = Database->bFootLockEnabled;
		FootLockWeightSetting = Database->FootLockWeight;
		FootLockBlendSeconds = Database->FootLockBlendSeconds;
		bInertializationEnabled = Database->bInertializationEnabled;
		bFootPlacementEnabled = Database->bFootPlacementEnabled;
		FootGroundTraceDistance = Database->FootGroundTraceDistance;
		FootGroundMaxStep = Database->FootGroundMaxStep;
		FootPlacementMaxPelvisOffset = Database->FootPlacementMaxPelvisOffset;
		FootRollWeight = Database->FootRollWeight;
		PelvisOffsetSmoothed = 0.0f;
		PelvisBoneIndex = -1;
		if (bFootPlacementEnabled != FALSE)
		{
			const USHORT* PelvisBone = Skeleton->GetBoneMapping().FindValueAsPtr(Database->PelvisBone);
			PelvisBoneIndex = (PelvisBone ? static_cast<INT32>(*PelvisBone) : -1);
			if (PelvisBoneIndex < 0)
			{
				PE_LOG_WARN(EString("[MotionMatching] foot placement pelvis bone is missing: ")
					+ Database->PelvisBone);
			}
		}
		const INT32 RootCompactIndex = ResolveCompactBoneIndex(RootBoneIndex);
		if (RootCompactIndex >= 0)
		{
			InertializationExcludedBones.Add(RootCompactIndex);
		}
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			FootLockUpperBone[FootIndex] = -1;
			FootLockLowerBone[FootIndex] = -1;
			FootLockEndBone[FootIndex] = -1;
			INT32 EndBoneIndex = -1;
			if (FootIndex < Database->FootLockBones.Num())
			{
				const USHORT* LockBone = Skeleton->GetBoneMapping().FindValueAsPtr(
					Database->FootLockBones[FootIndex]);
				EndBoneIndex = (LockBone ? static_cast<INT32>(*LockBone) : -1);
			}
			if (EndBoneIndex < 0)
			{
				EndBoneIndex = FootBoneIndices[FootIndex];
			}
			if (!ResolveFootLockChain(*Skeleton, EndBoneIndex, FootLockUpperBone[FootIndex]
				, FootLockLowerBone[FootIndex], FootLockEndBone[FootIndex]))
			{
				FootLockUpperBone[FootIndex] = -1;
				FootLockLowerBone[FootIndex] = -1;
				FootLockEndBone[FootIndex] = -1;
				if (bFootLockEnabled != FALSE)
				{
					PE_LOG_WARN(EString("[MotionMatching] foot lock chain is invalid for foot ")
						+ EString::FromInt(static_cast<UINT32>(FootIndex)));
				}
			}
		}
		ResetFootLockState();
		TArray<EBoneTransform> BindPose;
		BindPose.SetNum(Skeleton->GetBoneCount());
		for (INT32 BoneIndex = 0; BoneIndex < Skeleton->GetBoneCount(); BoneIndex++)
		{
			const EBoneData& Bone = Skeleton->GetBonePart()[BoneIndex];
			BindPose[BoneIndex] = EBoneTransform(Bone.DefaultPosition, Bone.DefaultRotation, Bone.DefaultScaling);
		}
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			FootRollBoneUpAxis[FootIndex] = Vector3::YVector();
			if (FootLockEndBone[FootIndex] >= 0)
			{
				const Quaternion BindRotation = EAnimPoseMath::GetBoneComponentRotation(*Skeleton, BindPose
					, FootLockEndBone[FootIndex]);
				FootRollBoneUpAxis[FootIndex] = Vector3::Normalize(QuaternionTransformVector(
					Quaternion::Inverse(BindRotation), Database->FootContactUpAxis));
			}
		}
		Bindings.SetNum(Database->Clips.Num());
		AnimationClipIndices.SetNum(Database->Clips.Num());
		for (INT32 ClipIndex = 0; ClipIndex < Database->Clips.Num(); ClipIndex++)
		{
			const ESkeletonAnimation* Animation = Animations[ClipIndex];
			if (!Animation)
			{
				OutError = EString("MotionMatching animation is missing: ")
					+ Database->Clips[ClipIndex].AnimationAssetName;
				return FALSE;
			}
			if (!Bindings[ClipIndex].Bind(Skeleton, Animation))
			{
				OutError = EString("MotionMatching animation could not bind: ")
					+ Database->Clips[ClipIndex].AnimationAssetName;
				return FALSE;
			}
			if (!Animation->GetAnimationClipMapping().FindValue(Database->Clips[ClipIndex].ClipName
				, AnimationClipIndices[ClipIndex]))
			{
				OutError = EString("MotionMatching clip is missing: ") + Database->Clips[ClipIndex].ClipName;
				return FALSE;
			}
		}
		if ((InSharedBakedData) && (InSharedBakedData->Frames.Num() > 0))
		{
			BakedData = InSharedBakedData;
			return TRUE;
		}
		TSharedPtr<FMotionDatabaseBakedData> LocalBakedData
			= EMemory::MakeShared<FMotionDatabaseBakedData>();
		if ((!LocalBakedData)
			|| (!FAnimMotionDatabaseBaker::Bake(*Database, *Skeleton, Animations, *LocalBakedData, OutError)))
		{
			return FALSE;
		}
		BakedData = LocalBakedData;
		return TRUE;
	}

	void FAnimNode_GraphMotionMatching::SetBoneContainer(const FBoneContainer* InBoneContainer)
	{
		const UINT32 NewVersion = ((InBoneContainer) && (InBoneContainer->IsValid())
			? InBoneContainer->GetVersion() : 0u);
		if ((BoneContainer == InBoneContainer) && (BoneContainerVersion == NewVersion))
		{
			return;
		}
		BoneContainer = InBoneContainer;
		BoneContainerVersion = NewVersion;
		bBlending = FALSE;
		BlendRemaining = 0.0f;
		ActiveBlendTime = 0.0f;
		bHasPreviousRoot = FALSE;
		RootMotionExtractor.Reset();
		bHasLastFootPositions = FALSE;
		bHasLastPoseFootPositions = FALSE;
		bHasMinPoseFootHeights = FALSE;
		LastPoseFootPositions.Empty();
		LastFootContactMask = 0u;
		FootContactSeconds[0] = 0.0f;
		FootContactSeconds[1] = 0.0f;
		FootSlideSpeeds[0] = 0.0f;
		FootSlideSpeeds[1] = 0.0f;
		ResetFootLockState();
		Inertialization.Reset();
		bHasLastSampledPose = FALSE;
		LastSampledPose.SetNum(0);
		SampledPoseVelocity.SetNum(0);
		SampledPoseAngularVelocity.SetNum(0);
		InertializationExcludedBones.Empty();
		const INT32 RootCompactIndex = ResolveCompactBoneIndex(RootBoneIndex);
		if (RootCompactIndex >= 0)
		{
			InertializationExcludedBones.Add(RootCompactIndex);
		}
		bLastSearchSeeked = FALSE;
		LastSeekAheadSeconds = 0.0f;
		bLastSwitchSuppressed = FALSE;
		LastCurrentClipBestCost = 0.0f;
		ClipSwitchCooldownRemaining = 0.0f;
		bCommittedOneShot = FALSE;
		bPendingLandHandoff = FALSE;
		CommittedClipIndex = -1;
		CommittedRole = EMotionDatabaseClipRole::Auto;
		bForceSwitchAfterOneShot = FALSE;
		bLastIntentJumpPressed = FALSE;
		bLastIntentLanded = FALSE;
		bLastIntentCrouched = FALSE;
		LastIntentGroundState = EMotionMatchingGroundState::Grounded;
		bHasPendingSeekRootMotion = FALSE;
		PendingSeekRootMotion = FAnimRootMotionDelta();
		CurrentPose = FAnimPose();
		PreviousPose = FAnimPose();
	}

	void FAnimNode_GraphMotionMatching::RunSearch()
	{
		if ((!BakedData) || (BakedData->Frames.Num() <= 0) || (bCommittedOneShot != FALSE))
		{
			return;
		}
		bLastSearchSeeked = FALSE;
		LastSeekAheadSeconds = 0.0f;
		bLastSwitchSuppressed = FALSE;
		LastCurrentClipBestCost = 0.0f;
		if ((!ExternalContext) || (!ExternalContext->MotionMatchingTrajectory) || (!Database))
		{
			return;
		}
		SearchSerial++;
		TArray<Vector3>& FootPositions = SearchFootPositions;
		TArray<Vector3>& FootVelocities = SearchFootVelocities;
		FootPositions.SetNum(2);
		FootVelocities.SetNum(2);
		// The baked foot features are expressed in the frame's facing space. Rotate the current
		// root-relative feet by the inverse pelvis/root heading so the query uses the same space.
		Quaternion HeadingInverse = Quaternion::Identity();
		const INT32 HeadingBoneIndex = ((PelvisBoneIndex >= 0) ? PelvisBoneIndex : RootBoneIndex);
		if ((CurrentPose.bValid != FALSE) && (HeadingBoneIndex >= 0) && (Skeleton))
		{
			if ((BoneContainer) && (BoneContainer->IsValid()))
			{
				const INT32 CompactHeading = ResolveCompactBoneIndex(HeadingBoneIndex);
				if ((CompactHeading >= 0) && (CompactHeading < CurrentPose.LocalTransforms.Num()))
				{
					HeadingInverse = Quaternion::Inverse(EAnimPoseMath::GetBoneComponentRotation(
						*BoneContainer, CurrentPose.LocalTransforms, CompactHeading));
				}
			}
			else if (HeadingBoneIndex < CurrentPose.LocalTransforms.Num())
			{
				HeadingInverse = Quaternion::Inverse(EAnimPoseMath::GetBoneComponentRotation(
					*Skeleton, CurrentPose.LocalTransforms, HeadingBoneIndex));
			}
		}
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			FootPositions[FootIndex] = Vector3::Zero();
			FootVelocities[FootIndex] = Vector3::Zero();
			if ((CurrentPose.bValid != FALSE) && (FootBoneIndices[FootIndex] >= 0)
				&& (bHasPreviousRoot != FALSE))
			{
				// UpdateRootMotion resets the pose root to bind after every update; the actual root
				// at the current playhead lives in PreviousRootTransform.
				const Vector3 Root = PreviousRootTransform.Position;
				const Vector3 Foot = GetPoseBonePosition(CurrentPose, FootBoneIndices[FootIndex]);
				FootPositions[FootIndex] = QuaternionTransformVector(HeadingInverse
					, Vector3(Foot.x - Root.x, Foot.y - Root.y, Foot.z - Root.z));
			}
			if ((bHasLastFootPositions != FALSE) && (FootIndex < LastFootVelocities.Num()))
			{
				FootVelocities[FootIndex] = QuaternionTransformVector(HeadingInverse
					, LastFootVelocities[FootIndex]);
			}
		}
		// Rebuild the trajectory with the database's authored offsets and an arc that matches
		// the requested yaw rate. The instance-level trajectory only carries the desired
		// velocity/yaw and default offsets because it has no database.
		Vector3 TrajectoryUpAxis = Database->TurnUpAxis;
		if (TrajectoryUpAxis.Length() <= 1.0e-4f)
		{
			TrajectoryUpAxis = Database->FootContactUpAxis;
		}
		if (TrajectoryUpAxis.Length() <= 1.0e-4f)
		{
			TrajectoryUpAxis = Vector3::YVector();
		}
		const FAnimTrajectory& InputTrajectory = *ExternalContext->MotionMatchingTrajectory;
		FAnimTrajectory& TrajectoryScratch = this->SearchTrajectory;
		BuildDesiredTrajectory(InputTrajectory.DesiredVelocity, TrajectoryScratch
			, InputTrajectory.DesiredYawRate, &Database->TrajectoryOffsets
			, Database->GroundAxisX, Database->GroundAxisY, TrajectoryUpAxis);
		FMotionSearchQuery& Query = SearchQuery;
		FAnimMotionDatabaseSearch::BuildQuery(TrajectoryScratch
			, FootPositions, FootVelocities, Query, Database->GroundAxisX, Database->GroundAxisY
			, BakedData.get());
		const FMotionMatchingIntent* Intent = ((ExternalContext->bMotionMatchingIntentValid != FALSE)
			? &ExternalContext->MotionMatchingIntent : nullptr);
		if (Intent)
		{
			Query.bFilterStance = ((Intent->GroundState == EMotionMatchingGroundState::Grounded)
				&& (Intent->bLanded == FALSE)) ? TRUE : FALSE;
			Query.DesiredStance = ((Intent->bCrouched != FALSE)
				? EMotionDatabaseStance::Crouching : EMotionDatabaseStance::Standing);
		}
		Query.CurrentClipIndex = CurrentBindingIndex;
		Query.CurrentTime = ((CurrentBindingIndex >= 0) ? CurrentPlayer.GetPositionSeconds() : 0.0f);
		Query.FootContactMask = LastFootContactMask;
		// BuildQuery already filled the raw desired speed; Features[0/1] are normalized.
		if ((CurrentBindingIndex >= 0) && (CurrentBindingIndex < BakedData->ClipStartSpeeds.Num())
			&& (CurrentBindingIndex < BakedData->ClipEndSpeeds.Num())
			&& (CurrentBindingIndex < Database->Clips.Num()))
		{
			const EMotionDatabaseClipRole CurrentRole = Database->Clips[CurrentBindingIndex].Role;
			const BOOL32 bOneShotRole = IsMotionDatabaseOneShotRole(CurrentRole);
			Query.CurrentClipSpeed = ((bOneShotRole != FALSE)
				? BakedData->ClipEndSpeeds[CurrentBindingIndex]
				: ((BakedData->ClipStartSpeeds[CurrentBindingIndex]
					+ BakedData->ClipEndSpeeds[CurrentBindingIndex]) * 0.5f));
		}
		Query.RoleMask = FAnimMotionDatabaseSearch::ResolveRoleMask(*BakedData, *Database, Query
			, CurrentBindingIndex, Intent);
		auto ResolveHandoffMask = [&]() -> UINT32
		{
			const FLOAT DesiredYawRate = ((Query.Features.Num() > 20) ? Query.Features[20] : 0.0f);
			if (bPendingLandHandoff != FALSE)
			{
				return MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Land);
			}
			if (Intent)
			{
				if (Intent->GroundState == EMotionMatchingGroundState::InAir)
				{
					return MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Fall);
				}
				if (Intent->bLanded != FALSE)
				{
					return MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Land);
				}
				// A stance toggle can arrive while a committed one-shot is still playing. The
				// handoff must route through the matching stance transition instead of jumping
				// straight to the loop, which would pop between stances.
				const EMotionDatabaseStance DesiredStance = ((Intent->bCrouched != FALSE)
					? EMotionDatabaseStance::Crouching : EMotionDatabaseStance::Standing);
				if ((CurrentBindingIndex >= 0) && (CurrentBindingIndex < Database->Clips.Num()))
				{
					const EMotionDatabaseStance CurrentStance = Database->Clips[CurrentBindingIndex].Stance;
					if ((CurrentStance != EMotionDatabaseStance::Any) && (CurrentStance != DesiredStance))
					{
						return MotionDatabaseClipRoleBit((DesiredStance == EMotionDatabaseStance::Crouching)
							? EMotionDatabaseClipRole::CrouchEnter : EMotionDatabaseClipRole::CrouchExit);
					}
				}
				return ((Intent->bCrouched != FALSE)
					? (MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Crouch)
						| MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Turn))
					: (MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Locomotion)
						| ((EMath::Abs(DesiredYawRate) > 1.0f)
							? MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Turn) : 0u)));
			}
			return MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Locomotion)
				| ((EMath::Abs(DesiredYawRate) > 1.0f)
					? MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Turn) : 0u);
		};
		if (bForceSwitchAfterOneShot != FALSE)
		{
			// A finished one-shot must hand off to a loop, not chain into another one-shot.
			Query.RoleMask = ResolveHandoffMask();
		}
		bLastRoleFallback = FALSE;
		FMotionSearchResult Result = FAnimMotionDatabaseSearch::FindBest(*BakedData, *Database, Query
			, ExternalContext->MotionMatchingWeightOverride);
		if ((Result.bFound == FALSE) && (Query.RoleMask != MotionDatabaseAllRoleMask))
		{
			// A preferred role family may have no clip for this speed/direction. Fall back to
			// the intent's locomotion family instead of all roles.
			Query.RoleMask = ResolveHandoffMask();
			bLastRoleFallback = TRUE;
			Result = FAnimMotionDatabaseSearch::FindBest(*BakedData, *Database, Query
				, ExternalContext->MotionMatchingWeightOverride);
		}
		LastSearchResult = Result;
		LastSearchMilliseconds = Result.SearchMilliseconds;
		if ((bDebugLog != FALSE) && (Result.bFound != FALSE) && ((SearchSerial % 10u) == 0u))
		{
			const FMotionDatabaseFrame& BestFrame = BakedData->Frames[Result.FrameIndex];
			const FLOAT LeftFootHeight = ((LastPoseFootPositions.Num() > 0)
				? Vector3::Dot(LastPoseFootPositions[0], Database->FootContactUpAxis) : 0.0f);
			const FLOAT RightFootHeight = ((LastPoseFootPositions.Num() > 1)
				? Vector3::Dot(LastPoseFootPositions[1], Database->FootContactUpAxis) : 0.0f);
			EString TopText;
			for (INT32 CandidateIndex = 0; CandidateIndex < Result.CandidateNum
				&& CandidateIndex < 3; CandidateIndex++)
			{
				const FMotionSearchCandidate& Candidate = Result.Candidates[CandidateIndex];
				if ((Candidate.FrameIndex >= 0) && (Candidate.FrameIndex < BakedData->Frames.Num()))
				{
					TopText += EString(" | ") + GetMotionDatabaseFrameClipName(*BakedData, Candidate.FrameIndex)
						+ EString(":") + EString::FromFloat(Candidate.Cost);
				}
			}
			const FLOAT GroundLeft = ((ExternalContext) && (ExternalContext->FootGround[0].bValid != FALSE))
				? Vector3::Dot(ExternalContext->FootGround[0].Position, Database->FootContactUpAxis) : -999.0f;
			const FLOAT GroundRight = ((ExternalContext) && (ExternalContext->FootGround[1].bValid != FALSE))
				? Vector3::Dot(ExternalContext->FootGround[1].Position, Database->FootContactUpAxis) : -999.0f;
			PE_LOG_LOG(EString("[MotionMatching] diag clip=") + GetMotionDatabaseFrameClipName(*BakedData, Result.FrameIndex)
				+ EString(" contact=") + EString::FromInt(static_cast<UINT32>(BestFrame.Contact.Mask))
				+ EString("/") + EString::FromInt(static_cast<UINT32>(LastFootContactMask))
				+ EString(" h=") + EString::FromFloat(LeftFootHeight)
				+ EString("/") + EString::FromFloat(RightFootHeight)
				+ EString(" min=") + EString::FromFloat(MinPoseFootHeights[0])
				+ EString("/") + EString::FromFloat(MinPoseFootHeights[1])
				+ EString(" slide=") + EString::FromFloat(FootSlideSpeeds[0])
				+ EString("/") + EString::FromFloat(FootSlideSpeeds[1])
				+ EString(" contactCost=") + EString::FromFloat(Result.ContactCost)
				+ EString(" footPos=") + EString::FromFloat(Result.FootPositionCost)
				+ EString(" footVel=") + EString::FromFloat(Result.FootVelocityCost)
				+ EString(" lock=") + EString::FromFloat(FootLocks[0].Weight)
				+ EString("/") + EString::FromFloat(FootLocks[1].Weight)
				+ EString(" lockErr=") + EString::FromFloat(FootLockTargetErrors[0])
				+ EString("/") + EString::FromFloat(FootLockTargetErrors[1])
				+ EString(" ground=") + EString::FromFloat(GroundLeft)
				+ EString("/") + EString::FromFloat(GroundRight)
				+ EString(" pelvis=") + EString::FromFloat(PelvisOffsetSmoothed)
				+ EString(" top") + TopText);
		}
		if (Result.bFound == FALSE)
		{
			return;
		}
		INT32 CandidateFrameIndex = Result.FrameIndex;
		const BOOL32 bForceSwitch = bForceSwitchAfterOneShot;
		if (bForceSwitch != FALSE)
		{
			ClipSwitchCooldownRemaining = 0.0f;
		}
		if ((CurrentBindingIndex >= 0) && (Result.bHasCurrentClipCandidate != FALSE))
		{
			LastCurrentClipBestCost = Result.CurrentClipCost;
			const FMotionDatabaseFrame& ResultFrame = BakedData->Frames[Result.FrameIndex];
			if ((ResultFrame.ClipIndex != CurrentBindingIndex) && (bForceSwitch == FALSE)
				&& ((ClipSwitchCooldownRemaining > 0.0f)
					|| (ShouldSwitchMotionMatchingClip(Result.Cost, Result.CurrentClipCost, TRUE) == FALSE)))
			{
				// The other clip is only marginally better, or the last switch is still cooling
				// down: keep the current gait and let the same-clip seek policy correct its phase.
				// Restarting the crossfade on noise was the source of the WalkF/Idle oscillation.
				CandidateFrameIndex = Result.CurrentClipFrameIndex;
				bLastSwitchSuppressed = TRUE;
			}
		}
		const FMotionDatabaseFrame& Frame = BakedData->Frames[CandidateFrameIndex];
		if ((CurrentBindingIndex >= 0) && (Frame.ClipIndex == CurrentBindingIndex))
		{
			if (bForceSwitch != FALSE)
			{
				return;
			}
			// Same clip: use the best frame to correct phase, but only forward and only inside a
			// bounded window. This keeps the current clip's footfall timing aligned with the
			// trajectory instead of waiting for another clip to win the search.
			FLOAT ClipDuration = CurrentPlayer.GetClipDurationSeconds();
			if ((ClipDuration <= 0.0f) && (CurrentBindingIndex < BakedData->ClipDurations.Num()))
			{
				ClipDuration = BakedData->ClipDurations[CurrentBindingIndex];
			}
			const FLOAT FrameDuration = 1.0f / EMath::Max(Database->SampleRate, 1.0f);
			const FMotionMatchingSeekDecision Decision = ResolveMotionMatchingSameClipSeek(
				CurrentPlayer.GetPositionSeconds(), Frame.Time, ClipDuration, FrameDuration
				, SearchInterval, bBlending);
			if (Decision.bSeek == FALSE)
			{
				return;
			}
			if (bHasPreviousRoot == FALSE)
			{
				// A bone-LOD container may omit the root. Without the previous sampled root
				// there is no honest delta to apply, so keep the old hold-in-clip behavior
				// rather than jumping without root motion.
				return;
			}
			const EBoneTransform SeekFromRoot = PreviousRootTransform;
			// Complete the correction before the next search; the author's BlendTime is intended for
			// clip switches and would otherwise restart on every interval.
			const FLOAT SeekBlendTime = EMath::Min(BlendTime
				, EMath::Max(SearchInterval * 0.75f, FrameDuration));
			SelectFrame(CandidateFrameIndex, Result, SeekBlendTime, &SeekFromRoot);
			bLastSearchSeeked = TRUE;
			LastSeekAheadSeconds = Decision.AheadSeconds;
			SameClipSeekCount++;
			if (bDebugLog != FALSE)
			{
				PE_LOG_LOG(EString("[MotionMatching] same-clip seek clip=") + GetMotionDatabaseFrameClipName(*BakedData, CandidateFrameIndex)
					+ EString(" ahead=") + EString::FromFloat(Decision.AheadSeconds)
					+ EString(" time=") + EString::FromFloat(Frame.Time)
					+ EString(" cost=") + EString::FromFloat(Result.Cost)
					+ EString(" searchMs=") + EString::FromFloat(Result.SearchMilliseconds));
			}
			return;
		}
		SelectFrame(Result.FrameIndex, Result);
		ClipSwitchCooldownRemaining = 0.35f;
		if (bDebugLog != FALSE)
		{
			PE_LOG_LOG(EString("[MotionMatching] clip=") + GetMotionDatabaseFrameClipName(*BakedData, CandidateFrameIndex)
				+ EString(" time=") + EString::FromFloat(Frame.Time)
				+ EString(" duration=") + EString::FromFloat(
					((Frame.ClipIndex < BakedData->ClipDurations.Num())
						? BakedData->ClipDurations[Frame.ClipIndex] : 0.0f))
				+ EString(" role=") + EString(GetMotionDatabaseClipRoleName(
					((Frame.ClipIndex < Database->Clips.Num()) ? Database->Clips[Frame.ClipIndex].Role
						: EMotionDatabaseClipRole::Auto)))
				+ EString(" crouch=") + EString::FromInt(
					((ExternalContext) && (ExternalContext->bMotionMatchingIntentValid != FALSE)
						&& (ExternalContext->MotionMatchingIntent.bCrouched != FALSE)) ? 1u : 0u)
				+ EString(" ground=") + EString::FromInt(
					((ExternalContext) && (ExternalContext->bMotionMatchingIntentValid != FALSE))
						? static_cast<INT32>(ExternalContext->MotionMatchingIntent.GroundState) : -1)
				+ EString(" fallback=") + EString::FromInt((bLastRoleFallback != FALSE) ? 1u : 0u)
				+ EString(" cost=") + EString::FromFloat(Result.Cost)
				+ EString(" root=") + EString::FromFloat(Result.RootCost)
				+ EString(" traj=") + EString::FromFloat(Result.TrajectoryCost)
				+ EString(" turn=") + EString::FromFloat(Result.TurnRateCost)
				+ EString(" entry=") + EString::FromFloat(Result.EntryCost)
				+ EString(" foot=") + EString::FromFloat(Result.FootCost)
				+ EString(" inert=") + EString::FromInt((Inertialization.IsActive() != FALSE) ? 1u : 0u)
				+ EString("/") + EString::FromFloat(Inertialization.GetAlpha())
				+ EString(" searchMs=") + EString::FromFloat(Result.SearchMilliseconds));
		}
	}

	void FAnimNode_GraphMotionMatching::SelectFrame(INT32 InFrameIndex, const FMotionSearchResult& InResult
		, FLOAT InBlendTime, const EBoneTransform* InSeekFromRoot)
	{
		(void)InResult;
		if ((InFrameIndex < 0) || (InFrameIndex >= BakedData->Frames.Num()))
		{
			return;
		}
		const FMotionDatabaseFrame& Frame = BakedData->Frames[InFrameIndex];
		if ((Frame.ClipIndex < 0) || (Frame.ClipIndex >= Animations.Num())
			|| (Frame.ClipIndex >= AnimationClipIndices.Num()) || (!Animations[Frame.ClipIndex]))
		{
			return;
		}
		const FLOAT EffectiveBlendTime = ((InBlendTime >= 0.0f) ? InBlendTime : BlendTime);
		if (EffectiveBlendTime <= 0.0f)
		{
			bBlending = FALSE;
			BlendRemaining = 0.0f;
			ActiveBlendTime = 0.0f;
		}
		if ((CurrentBindingIndex >= 0) && (CurrentPose.bValid != FALSE) && (EffectiveBlendTime > 0.0f))
		{
			PreviousPlayer = CurrentPlayer;
			PreviousBindingIndex = CurrentBindingIndex;
			PreviousPose = CurrentPose;
			bBlending = TRUE;
			ActiveBlendTime = EffectiveBlendTime;
			BlendRemaining = EffectiveBlendTime;
		}
		CurrentBindingIndex = Frame.ClipIndex;
		CurrentFrameIndex = InFrameIndex;
		const EMotionDatabaseClipRole SelectedRole = ((Frame.ClipIndex < Database->Clips.Num())
			? Database->Clips[Frame.ClipIndex].Role : EMotionDatabaseClipRole::Auto);
		if ((bPendingLandHandoff != FALSE) && (SelectedRole == EMotionDatabaseClipRole::Land))
		{
			bPendingLandHandoff = FALSE;
		}
		bCommittedOneShot = IsMotionDatabaseOneShotRole(SelectedRole);
		CommittedClipIndex = (bCommittedOneShot != FALSE) ? Frame.ClipIndex : -1;
		CommittedRole = (bCommittedOneShot != FALSE) ? SelectedRole : EMotionDatabaseClipRole::Auto;
		bForceSwitchAfterOneShot = FALSE;
		bHasPreviousRoot = FALSE;
		RootMotionExtractor.Reset();
		bHasLastFootPositions = FALSE;
		bHasLastPoseFootPositions = FALSE;
		bHasMinPoseFootHeights = FALSE;
		LastPoseFootPositions.Empty();
		LastFootContactMask = 0u;
		FootContactSeconds[0] = 0.0f;
		FootContactSeconds[1] = 0.0f;
		FootSlideSpeeds[0] = 0.0f;
		FootSlideSpeeds[1] = 0.0f;
		ResetFootLockState();
		Inertialization.Reset();
		bHasLastSampledPose = FALSE;
		const ESkeletonAnimationClip* Clip = Animations[Frame.ClipIndex]->GetAnimationClip(
			AnimationClipIndices[Frame.ClipIndex]);
		CurrentPlayer.SetClip(Clip, AnimationClipIndices[Frame.ClipIndex]);
		const BOOL32 bLoopClip = ((Frame.ClipIndex < Database->Clips.Num())
			&& (Database->Clips[Frame.ClipIndex].bLoop != FALSE)) ? TRUE : FALSE;
		CurrentPlayer.SetLoopMode((bLoopClip != FALSE) ? ANIMATION_LOOP_REPEAT : ANIMATION_LOOP_ONCE);
		CurrentPlayer.SetPlayRate(1.0f);
		CurrentPlayer.SetPositionSeconds(Frame.Time);
		CurrentPlayer.Play();
		SamplePose(CurrentPlayer, CurrentBindingIndex, CurrentPose);
		if ((bInertializationEnabled != FALSE) && (bBlending != FALSE) && (PreviousPose.bValid != FALSE))
		{
			Inertialization.Begin(PreviousPose, CurrentPose, SampledPoseVelocity, EffectiveBlendTime
				, &InertializationExcludedBones, &SampledPoseAngularVelocity);
			if (Inertialization.IsActive() != FALSE)
			{
				// The snapshot now owns the outgoing pose; stop the live previous player and its
				// notify weights instead of blending two timelines.
				bBlending = FALSE;
				BlendRemaining = 0.0f;
				ActiveBlendTime = 0.0f;
			}
		}
		EBoneTransform NewRoot;
		const BOOL32 bHasNewRoot = ((InSeekFromRoot != nullptr) ? TRUE : FALSE);
		if (bHasNewRoot != FALSE)
		{
			NewRoot = EBoneTransform(GetPoseBonePosition(CurrentPose, RootBoneIndex)
				, GetPoseBoneRotation(CurrentPose, RootBoneIndex), Vector3::One());
		}
		UpdateRootMotion();
		if ((InSeekFromRoot != nullptr) && (bHasNewRoot != FALSE))
		{
			// The seek skips the frames between the old and new playheads. Carry their root delta
			// into this frame so a root-motion-driven owner still travels the skipped distance.
			// Update advances the new player again after the search, so this stays pending until
			// that frame delta has been computed and the two can be combined.
			PendingSeekRootMotion.bHasDelta = TRUE;
			PendingSeekRootMotion.DeltaPosition = Vector3(NewRoot.Position.x - InSeekFromRoot->Position.x
				, NewRoot.Position.y - InSeekFromRoot->Position.y
				, NewRoot.Position.z - InSeekFromRoot->Position.z);
			PendingSeekRootMotion.DeltaRotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
				Quaternion::Inverse(InSeekFromRoot->Rotation), NewRoot.Rotation));
			bHasPendingSeekRootMotion = TRUE;
		}
	}

	void FAnimNode_GraphMotionMatching::SamplePose(EAnimationClipPlayer& InPlayer, INT32 InBindingIndex
		, FAnimPose& OutPose) const
	{
		if ((!Skeleton) || (InBindingIndex < 0) || (InBindingIndex >= Bindings.Num()))
		{
			OutPose.bValid = FALSE;
			return;
		}
		if ((BoneContainer) && (BoneContainer->IsValid()))
		{
			OutPose.ResetToDefault(*Skeleton, *BoneContainer);
			if (!InPlayer.Evaluate(Bindings[InBindingIndex], *BoneContainer, OutPose))
			{
				OutPose.bValid = FALSE;
			}
			return;
		}
		OutPose.ResetToDefault(*Skeleton);
		if (!InPlayer.Evaluate(Bindings[InBindingIndex], OutPose))
		{
			OutPose.bValid = FALSE;
		}
	}

	void FAnimNode_GraphMotionMatching::UpdateRootMotion()
	{
		if ((!Skeleton) || (!CurrentPose.bValid) || (RootBoneIndex < 0))
		{
			bHasPreviousRoot = FALSE;
			RootMotionExtractor.Reset();
			return;
		}
		const INT32 RootIndex = ResolveCompactBoneIndex(RootBoneIndex);
		if ((RootIndex < 0) || (RootIndex >= CurrentPose.LocalTransforms.Num()))
		{
			bHasPreviousRoot = FALSE;
			RootMotionExtractor.Reset();
			return;
		}
		auto ReadRootComponent = [this](const FAnimPose& InPose, Vector3& OutPosition
			, Quaternion& OutRotation) -> BOOL32
		{
			if ((BoneContainer) && (BoneContainer->IsValid()))
			{
				const INT32 CompactIndex = ResolveCompactBoneIndex(RootBoneIndex);
				if ((CompactIndex < 0) || (CompactIndex >= InPose.LocalTransforms.Num()))
				{
					return FALSE;
				}
				OutPosition = EAnimPoseMath::GetBoneComponentPosition(
					*BoneContainer, InPose.LocalTransforms, CompactIndex);
				OutRotation = EAnimPoseMath::GetBoneComponentRotation(
					*BoneContainer, InPose.LocalTransforms, CompactIndex);
				return TRUE;
			}
			if ((RootBoneIndex < 0) || (RootBoneIndex >= InPose.LocalTransforms.Num()))
			{
				return FALSE;
			}
			OutPosition = EAnimPoseMath::GetBoneComponentPosition(
				*Skeleton, InPose.LocalTransforms, RootBoneIndex);
			OutRotation = EAnimPoseMath::GetBoneComponentRotation(
				*Skeleton, InPose.LocalTransforms, RootBoneIndex);
			return TRUE;
		};

		const EBoneTransform CurrentLocal = CurrentPose.LocalTransforms[RootIndex];
		Vector3 CurrentComponentPosition = Vector3::Zero();
		Quaternion CurrentComponentRotation = Quaternion::Identity();
		if (ReadRootComponent(CurrentPose, CurrentComponentPosition, CurrentComponentRotation) == FALSE)
		{
			bHasPreviousRoot = FALSE;
			RootMotionExtractor.Reset();
			return;
		}

		// The pose root is locked below, so keep the actual sampled root separately for foot
		// history/search. It is component-space; the old local value was wrong for pelvis roots.
		PreviousRootTransform = EBoneTransform(CurrentComponentPosition, CurrentComponentRotation, Vector3::One());
		bHasPreviousRoot = TRUE;

		Vector3 LoopEndComponentPosition = CurrentComponentPosition;
		Quaternion LoopEndComponentRotation = CurrentComponentRotation;
		Vector3 LoopStartComponentPosition = CurrentComponentPosition;
		Quaternion LoopStartComponentRotation = CurrentComponentRotation;
		const BOOL32 bLooped = CurrentPlayer.HasLoopedLastAdvance();
		if (bLooped != FALSE)
		{
			auto SampleMotionBone = [&](EAnimationClipPlayer& InPlayer, Vector3& OutPosition
				, Quaternion& OutRotation) -> void
			{
				FAnimPose LoopPose;
				SamplePose(InPlayer, CurrentBindingIndex, LoopPose);
				if (LoopPose.bValid != FALSE)
				{
					ReadRootComponent(LoopPose, OutPosition, OutRotation);
				}
			};
			EAnimationClipPlayer EndPlayer = CurrentPlayer;
			EndPlayer.SetPositionSeconds(EMath::Max(EndPlayer.GetClipDurationSeconds() - 1.0e-4f, 0.0f));
			SampleMotionBone(EndPlayer, LoopEndComponentPosition, LoopEndComponentRotation);
			EAnimationClipPlayer StartPlayer = CurrentPlayer;
			StartPlayer.SetPositionSeconds(0.0f);
			SampleMotionBone(StartPlayer, LoopStartComponentPosition, LoopStartComponentRotation);
		}

		EBoneTransform LockedLocal;
		FAnimRootMotionDelta Delta;
		RootMotionExtractor.Advance(CurrentLocal, CurrentComponentPosition, CurrentComponentRotation
			, bLooped, LoopEndComponentPosition, LoopEndComponentRotation
			, LoopStartComponentPosition, LoopStartComponentRotation, LockedLocal, Delta);
		CurrentPose.LocalTransforms[RootIndex] = LockedLocal;
		CurrentPose.RootMotion = Delta;
	}

	void FAnimNode_GraphMotionMatching::ConsumePendingSeekRootMotion()
	{
		if (bHasPendingSeekRootMotion == FALSE)
		{
			return;
		}
		FAnimRootMotionDelta Combined;
		Combined.bHasDelta = TRUE;
		Combined.DeltaPosition = PendingSeekRootMotion.DeltaPosition;
		Combined.DeltaRotation = PendingSeekRootMotion.DeltaRotation;
		if (CurrentPose.RootMotion.bHasDelta != FALSE)
		{
			Combined.DeltaPosition = Vector3(Combined.DeltaPosition.x + CurrentPose.RootMotion.DeltaPosition.x
				, Combined.DeltaPosition.y + CurrentPose.RootMotion.DeltaPosition.y
				, Combined.DeltaPosition.z + CurrentPose.RootMotion.DeltaPosition.z);
			// Advance (new -> advanced) first, then the skipped interval (old -> new).
			Combined.DeltaRotation = Quaternion::MultiplyQuaternion(CurrentPose.RootMotion.DeltaRotation
				, Combined.DeltaRotation);
		}
		CurrentPose.RootMotion = Combined;
		bHasPendingSeekRootMotion = FALSE;
		PendingSeekRootMotion = FAnimRootMotionDelta();
	}

	Quaternion FAnimNode_GraphMotionMatching::GetPoseBoneRotation(const FAnimPose& InPose
		, INT32 InSkeletonIndex) const
	{
		if ((!Skeleton) || (InSkeletonIndex < 0))
		{
			return Quaternion::Identity();
		}
		if ((BoneContainer) && (BoneContainer->IsValid()))
		{
			const INT32 CompactIndex = BoneContainer->GetCompactBoneIndex(InSkeletonIndex);
			if ((CompactIndex < 0) || (CompactIndex >= InPose.LocalTransforms.Num()))
			{
				return Quaternion::Identity();
			}
			return EAnimPoseMath::GetBoneComponentRotation(
				*BoneContainer, InPose.LocalTransforms, CompactIndex);
		}
		if (InSkeletonIndex >= InPose.LocalTransforms.Num())
		{
			return Quaternion::Identity();
		}
		return EAnimPoseMath::GetBoneComponentRotation(*Skeleton, InPose.LocalTransforms, InSkeletonIndex);
	}

	void FAnimNode_GraphMotionMatching::UpdateFootHistory(FLOAT InDeltaSeconds)
	{
		if ((!CurrentPose.bValid) || (RootBoneIndex < 0) || (bHasPreviousRoot == FALSE))
		{
			bHasLastFootPositions = FALSE;
			bHasLastPoseFootPositions = FALSE;
			bHasMinPoseFootHeights = FALSE;
			LastFootContactMask = 0u;
			return;
		}
		const Vector3 Root = PreviousRootTransform.Position;
		LastFootPositions.SetNum(2);
		LastFootVelocities.SetNum(2);
		TArray<Vector3> PoseFootPositions;
		PoseFootPositions.SetNum(2);
		UINT8 ContactMask = 0u;
		const Vector3 RootDelta = ((CurrentPose.RootMotion.bHasDelta != FALSE)
			? CurrentPose.RootMotion.DeltaPosition : Vector3::Zero());
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			Vector3 Relative = Vector3::Zero();
			Vector3 PoseFoot = Vector3::Zero();
			if (FootBoneIndices[FootIndex] >= 0)
			{
				PoseFoot = GetPoseBonePosition(CurrentPose, FootBoneIndices[FootIndex]);
				// The pose root is reset to bind before this runs, so PoseFoot is already
				// root-relative. The search feature path keeps its existing convention.
				Relative = Vector3(PoseFoot.x - Root.x, PoseFoot.y - Root.y, PoseFoot.z - Root.z);
			}
			PoseFootPositions[FootIndex] = PoseFoot;
			LastFootVelocities[FootIndex] = Vector3::Zero();
			if ((bHasLastFootPositions != FALSE) && (FootIndex < LastFootPositions.Num())
				&& (InDeltaSeconds > 1.0e-5f))
			{
				const Vector3& Previous = LastFootPositions[FootIndex];
				LastFootVelocities[FootIndex] = Vector3((Relative.x - Previous.x) / InDeltaSeconds
					, (Relative.y - Previous.y) / InDeltaSeconds
					, (Relative.z - Previous.z) / InDeltaSeconds);
			}
			LastFootPositions[FootIndex] = Relative;

			BOOL32 bContact = FALSE;
			FLOAT InstantMotion = 0.0f;
			BOOL32 bHasFootMotion = FALSE;
			if ((FootBoneIndices[FootIndex] >= 0) && (Database != nullptr)
				&& (InDeltaSeconds > 1.0e-5f))
			{
				const Vector3 UpAxis = Database->FootContactUpAxis;
				const FLOAT FootHeight = Vector3::Dot(PoseFoot, UpAxis);
				if ((bHasLastPoseFootPositions != FALSE) && (FootIndex < LastPoseFootPositions.Num()))
				{
					const Vector3& Previous = LastPoseFootPositions[FootIndex];
					Vector3 FootDelta = PoseFoot - Previous;
					FootDelta = FootDelta - UpAxis * Vector3::Dot(FootDelta, UpAxis);
					// A planted foot should not move horizontally in world space. Root motion
					// moves the component, so add it back before measuring the residual motion.
					Vector3 RootHorizontal = RootDelta - UpAxis * Vector3::Dot(RootDelta, UpAxis);
					InstantMotion = (FootDelta + RootHorizontal).Length() / InDeltaSeconds;
					bHasFootMotion = TRUE;
				}
				// Track each foot's own low point instead of comparing with the bind pose: the
				// retargeted rig and root bob put left/right at different absolute heights.
				if (bHasMinPoseFootHeights == FALSE)
				{
					MinPoseFootHeights[FootIndex] = FootHeight;
				}
				else if (FootHeight < MinPoseFootHeights[FootIndex])
				{
					MinPoseFootHeights[FootIndex] = FootHeight;
				}
				else
				{
					MinPoseFootHeights[FootIndex] += (FootHeight - MinPoseFootHeights[FootIndex])
						* EMath::Clamp(InDeltaSeconds * 0.5f, 0.0f, 1.0f);
				}
				const BOOL32 bSlow = ((bHasFootMotion == FALSE)
					|| (InstantMotion <= Database->FootContactSpeed)) ? TRUE : FALSE;
				bContact = ((FootHeight <= MinPoseFootHeights[FootIndex] + Database->FootContactHeight)
					&& (bSlow != FALSE)) ? TRUE : FALSE;
			}
			if (bContact != FALSE)
			{
				ContactMask |= static_cast<UINT8>((FootIndex == 0) ? 1u : 2u);
				FootContactSeconds[FootIndex] += InDeltaSeconds;
			}
			else
			{
				FootContactSeconds[FootIndex] = 0.0f;
				FootSlideSpeeds[FootIndex] = 0.0f;
			}
		}
		LastPoseFootPositions = PoseFootPositions;
		bHasLastPoseFootPositions = TRUE;
		bHasMinPoseFootHeights = TRUE;
		LastFootContactMask = ContactMask;
		bHasLastFootPositions = TRUE;
	}

	FLOAT FAnimNode_GraphMotionMatching::ResolveFootLockWeightSetting() const
	{
		if ((ExternalContext != nullptr) && (ExternalContext->MotionMatchingFootLockWeightOverride >= 0.0f))
		{
			return EMath::Clamp(ExternalContext->MotionMatchingFootLockWeightOverride, 0.0f, 1.0f);
		}
		return EMath::Clamp(FootLockWeightSetting, 0.0f, 1.0f);
	}

	void FAnimNode_GraphMotionMatching::ResetFootLockState()
	{
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			FootLocks[FootIndex] = FMotionMatchingFootLockState();
			FootLockTargetErrors[FootIndex] = 0.0f;
		}
		LastLockedFootPositions.Empty();
		bHasLastLockedFootPositions = FALSE;
		PelvisOffsetSmoothed = 0.0f;
	}

	void FAnimNode_GraphMotionMatching::ResetFootTracking()
	{
		LastFootContactMask = 0u;
		FootContactSeconds[0] = 0.0f;
		FootContactSeconds[1] = 0.0f;
		FootSlideSpeeds[0] = 0.0f;
		FootSlideSpeeds[1] = 0.0f;
		bHasLastFootPositions = FALSE;
		LastFootPositions.Empty();
		LastFootVelocities.Empty();
		bHasLastPoseFootPositions = FALSE;
		LastPoseFootPositions.Empty();
		bHasMinPoseFootHeights = FALSE;
		ResetFootLockState();
	}

	void FAnimNode_GraphMotionMatching::UpdateFootLocks(FLOAT InDeltaSeconds, BOOL32 bInHistoryValid)
	{
		const FLOAT RequestedWeight = ResolveFootLockWeightSetting();
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			FMotionMatchingFootLockState& Lock = FootLocks[FootIndex];
			if (bInHistoryValid == FALSE)
			{
				// Contact is reported for both feet on the first frame after any history reset
				// (there is no previous pose to measure motion against). Do not latch a target
				// from that synthetic contact; wait for a real contact edge next frame.
				Lock = FMotionMatchingFootLockState();
				FootLockTargetErrors[FootIndex] = 0.0f;
				continue;
			}
			const BOOL32 bContact = ((LastFootContactMask & static_cast<UINT8>(1u << FootIndex)) != 0u)
				? TRUE : FALSE;
			BOOL32 bChainValid = ((FootLockUpperBone[FootIndex] >= 0)
				&& (FootLockLowerBone[FootIndex] >= 0) && (FootLockEndBone[FootIndex] >= 0)) ? TRUE : FALSE;
			if ((bChainValid != FALSE) && (BoneContainer) && (BoneContainer->IsValid()))
			{
				bChainValid = (((BoneContainer->GetCompactBoneIndex(FootLockUpperBone[FootIndex]) >= 0)
					&& (BoneContainer->GetCompactBoneIndex(FootLockLowerBone[FootIndex]) >= 0)
					&& (BoneContainer->GetCompactBoneIndex(FootLockEndBone[FootIndex]) >= 0)
					&& ((FootBoneIndices[FootIndex] < 0)
						|| (BoneContainer->GetCompactBoneIndex(FootBoneIndices[FootIndex]) >= 0)))
					? TRUE : FALSE);
			}
			if ((bFootLockEnabled == FALSE) || (bChainValid == FALSE))
			{
				Lock = FMotionMatchingFootLockState();
				FootLockTargetErrors[FootIndex] = 0.0f;
				continue;
			}
			const BOOL32 bRisingEdge = ((bContact != FALSE) && (Lock.bWasContact == FALSE)) ? TRUE : FALSE;
			if (bRisingEdge != FALSE)
			{
				// Rising contact edge: latch the contact bone (ball) and blend the lock in.
				Lock.bActive = TRUE;
				if (FootBoneIndices[FootIndex] >= 0)
				{
					Lock.TargetBall = GetPoseBonePosition(CurrentPose, FootBoneIndices[FootIndex]);
				}
				else
				{
					Lock.TargetBall = GetPoseBonePosition(CurrentPose, FootLockEndBone[FootIndex]);
				}
				Lock.TargetEnd = GetPoseBonePosition(CurrentPose, FootLockEndBone[FootIndex]);
				Lock.bGroundValid = FALSE;
				if ((ExternalContext != nullptr) && (ExternalContext->FootGround[FootIndex].bValid != FALSE))
				{
					const Vector3 UpAxis = Database->FootContactUpAxis;
					const FLOAT BallHeight = Vector3::Dot(Lock.TargetBall, UpAxis);
					const FLOAT GroundHeight = Vector3::Dot(ExternalContext->FootGround[FootIndex].Position, UpAxis);
					FLOAT PlacedHeight = BallHeight;
					if (ResolveFootGroundHeight(BallHeight, GroundHeight, FootGroundMaxStep, PlacedHeight))
					{
						const FLOAT HeightDelta = PlacedHeight - BallHeight;
						Lock.TargetBall += UpAxis * HeightDelta;
						Lock.TargetEnd += UpAxis * HeightDelta;
						Lock.bGroundValid = TRUE;
						Lock.GroundNormal = ExternalContext->FootGround[FootIndex].Normal;
					}
				}
			}
				else if ((bContact == FALSE) && (Lock.bActive != FALSE))
				{
					// The authored foot is lifting, but the lock target must keep following root
					// motion while its weight fades; freezing it in component space would drag
					// the foot backward through the world during the blend-out.
					AdvanceFootLockTarget(Lock.TargetBall, CurrentPose.RootMotion);
					if (FootBoneIndices[FootIndex] >= 0)
					{
						const Vector3 Ball = GetPoseBonePosition(CurrentPose, FootBoneIndices[FootIndex]);
						const Vector3 Foot = GetPoseBonePosition(CurrentPose, FootLockEndBone[FootIndex]);
						Lock.TargetEnd = Lock.TargetBall - (Ball - Foot);
					}
					else
					{
						Lock.TargetEnd = Lock.TargetBall;
					}
				}
				else if ((bContact != FALSE) && (Lock.bActive != FALSE))
				{
					AdvanceFootLockTarget(Lock.TargetBall, CurrentPose.RootMotion);
					Lock.bGroundValid = FALSE;
				if ((ExternalContext != nullptr) && (ExternalContext->FootGround[FootIndex].bValid != FALSE))
				{
					const Vector3 UpAxis = Database->FootContactUpAxis;
					const FLOAT TargetHeight = Vector3::Dot(Lock.TargetBall, UpAxis);
					const FLOAT GroundHeight = Vector3::Dot(ExternalContext->FootGround[FootIndex].Position, UpAxis);
					FLOAT PlacedHeight = TargetHeight;
					if (ResolveFootGroundHeight(TargetHeight, GroundHeight, FootGroundMaxStep, PlacedHeight))
					{
						Lock.TargetBall += UpAxis * (PlacedHeight - TargetHeight);
						Lock.bGroundValid = TRUE;
						Lock.GroundNormal = ExternalContext->FootGround[FootIndex].Normal;
					}
				}
				// The ball rotates slightly around the ankle with the authored foot pose. Subtract
				// the current offset so the IK target keeps the contact point planted, not the ankle.
				if (FootBoneIndices[FootIndex] >= 0)
				{
					const Vector3 Ball = GetPoseBonePosition(CurrentPose, FootBoneIndices[FootIndex]);
					const Vector3 Foot = GetPoseBonePosition(CurrentPose, FootLockEndBone[FootIndex]);
					Lock.TargetEnd = Lock.TargetBall - (Ball - Foot);
				}
				else
				{
					Lock.TargetEnd = Lock.TargetBall;
				}
			}
			Lock.bWasContact = bContact;
			if (Lock.bActive == FALSE)
			{
				Lock.Weight = 0.0f;
				continue;
			}
			const FLOAT TargetWeight = ((bContact != FALSE) ? RequestedWeight : 0.0f);
			if (FootLockBlendSeconds <= 1.0e-4f)
			{
				Lock.Weight = TargetWeight;
			}
			else
			{
				const FLOAT Step = InDeltaSeconds / FootLockBlendSeconds;
				Lock.Weight += EMath::Clamp(TargetWeight - Lock.Weight, -Step, Step);
			}
			if ((bContact == FALSE) && (Lock.Weight <= 1.0e-4f))
			{
				Lock = FMotionMatchingFootLockState();
				FootLockTargetErrors[FootIndex] = 0.0f;
			}
		}
		if ((bFootPlacementEnabled != FALSE) && (Database != nullptr))
		{
			const Vector3 UpAxis = Database->FootContactUpAxis;
			FLOAT DesiredOffset = 0.0f;
			INT32 ContactCount = 0;
			for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
			{
				const FMotionMatchingFootLockState& Lock = FootLocks[FootIndex];
				if ((Lock.bActive != FALSE) && (Lock.bGroundValid != FALSE) && (Lock.Weight > 1.0e-4f)
					&& (FootBoneIndices[FootIndex] >= 0))
				{
					const Vector3 Ball = GetPoseBonePosition(CurrentPose, FootBoneIndices[FootIndex]);
					DesiredOffset += Vector3::Dot(Lock.TargetBall - Ball, UpAxis);
					ContactCount += 1;
				}
			}
			if (ContactCount > 0)
			{
				DesiredOffset /= static_cast<FLOAT>(ContactCount);
				DesiredOffset = ResolveFootPlacementPelvisOffset(DesiredOffset
					, FootPlacementMaxPelvisOffset);
			}
			else
			{
				DesiredOffset = 0.0f;
			}
			PelvisOffsetSmoothed += (DesiredOffset - PelvisOffsetSmoothed)
				* EMath::Clamp(InDeltaSeconds * 10.0f, 0.0f, 1.0f);
		}
		else
		{
			PelvisOffsetSmoothed = 0.0f;
		}
	}

	void FAnimNode_GraphMotionMatching::ApplyFootLocksToPose()
	{
		if ((Skeleton == nullptr) || (CurrentPose.bValid == FALSE))
		{
			return;
		}
		FAnimEvaluateContext Context;
		Context.Skeleton = Skeleton;
		Context.BoneContainer = BoneContainer;
		if ((bFootPlacementEnabled != FALSE) && (Database != nullptr) && (PelvisBoneIndex >= 0)
			&& (EMath::Abs(PelvisOffsetSmoothed) > 1.0e-4f))
		{
			const INT32 PelvisLocal = ResolveCompactBoneIndex(PelvisBoneIndex);
			if ((PelvisLocal >= 0) && (PelvisLocal < CurrentPose.LocalTransforms.Num()))
			{
				const Vector3 ComponentDelta = Database->FootContactUpAxis * PelvisOffsetSmoothed;
				Matrix4x4 ParentMatrix = Matrix4x4::Identity();
				if ((BoneContainer) && (BoneContainer->IsValid()))
				{
					const INT32 ParentLocal = BoneContainer->GetCompactParentIndex(PelvisLocal);
					if (ParentLocal >= 0)
					{
						ParentMatrix = EAnimPoseMath::GetBoneComponentMatrix(*BoneContainer
							, CurrentPose.LocalTransforms, ParentLocal);
					}
				}
				else
				{
					const SHORT Parent = Skeleton->GetBonePart()[PelvisBoneIndex].Parent;
					if (Parent >= 0)
					{
						ParentMatrix = EAnimPoseMath::GetBoneComponentMatrix(*Skeleton
							, CurrentPose.LocalTransforms, static_cast<INT32>(Parent));
					}
				}
				// A zero-scale or otherwise singular parent would make XMMatrixInverse produce
				// NaN and poison the whole pose; fall back to an identity mapping.
				Vector4 Determinant = Vector4::Zero();
				const Matrix4x4 ParentInverse = InverseMatrix4x4(ParentMatrix, &Determinant);
				const BOOL32 bParentInvertible = ((EMath::IsFinite(Determinant.x))
					&& (EMath::Abs(Determinant.x) > 1.0e-8f)) ? TRUE : FALSE;
				const Vector4 LocalDelta = Matrix4x4TransformVector(
					(bParentInvertible != FALSE) ? ParentInverse : Matrix4x4::Identity()
					, Vector4(ComponentDelta.x, ComponentDelta.y, ComponentDelta.z, 0.0f));
				CurrentPose.LocalTransforms[PelvisLocal].Position += Vector3(LocalDelta.x
					, LocalDelta.y, LocalDelta.z);
			}
		}
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			const FMotionMatchingFootLockState& Lock = FootLocks[FootIndex];
			if ((Lock.Weight <= 1.0e-4f) || (FootLockUpperBone[FootIndex] < 0)
				|| (FootLockLowerBone[FootIndex] < 0) || (FootLockEndBone[FootIndex] < 0))
			{
				continue;
			}
			FTwoBoneIKSettings Settings;
			Settings.UpperBoneIndex = FootLockUpperBone[FootIndex];
			Settings.LowerBoneIndex = FootLockLowerBone[FootIndex];
			Settings.EndBoneIndex = FootLockEndBone[FootIndex];
			Settings.TargetLocation = Lock.TargetEnd;
			// The current knee is a stable bend-plane hint for a foot that is already near its
			// animated position; the solver projects it perpendicular to the target direction.
			Settings.PoleLocation = GetPoseBonePosition(CurrentPose, FootLockLowerBone[FootIndex]);
			Settings.bUsePole = TRUE;
			BOOL32 bSolved = ApplyTwoBoneIKToPose(Context, Settings, Lock.Weight, CurrentPose);
			// Align the ankle before the ball-offset solve: the second pass then sees the rolled
			// foot and can keep the contact point planted.
			if ((bSolved != FALSE) && (FootRollWeight > 1.0e-4f) && (Lock.bGroundValid != FALSE))
			{
				const INT32 EndLocal = ResolveCompactBoneIndex(FootLockEndBone[FootIndex]);
				if ((EndLocal >= 0) && (EndLocal < CurrentPose.LocalTransforms.Num()))
				{
					Quaternion ComponentRotation = Quaternion::Identity();
					if ((BoneContainer) && (BoneContainer->IsValid()))
					{
						ComponentRotation = EAnimPoseMath::GetBoneComponentRotation(*BoneContainer
							, CurrentPose.LocalTransforms, EndLocal);
					}
					else
					{
						ComponentRotation = EAnimPoseMath::GetBoneComponentRotation(*Skeleton
							, CurrentPose.LocalTransforms, FootLockEndBone[FootIndex]);
					}
					const Vector3 CurrentUp = QuaternionTransformVector(ComponentRotation
						, FootRollBoneUpAxis[FootIndex]);
					constexpr FLOAT MaxRollRadians = 0.5235988f; // 30 degrees
					const Quaternion Delta = ResolveFootRollDelta(CurrentUp, Lock.GroundNormal
						, MaxRollRadians);
					const Vector3 Pivot = GetPoseBonePosition(CurrentPose, FootLockEndBone[FootIndex]);
					Quaternion RolledLocal = Quaternion::Identity();
					if ((BoneContainer) && (BoneContainer->IsValid()))
					{
						RolledLocal = EAnimPoseMath::ApplyComponentDeltaToLocal(*BoneContainer
							, CurrentPose.LocalTransforms, EndLocal, Pivot, Delta);
					}
					else
					{
						RolledLocal = EAnimPoseMath::ApplyComponentDeltaToLocal(*Skeleton
							, CurrentPose.LocalTransforms, FootLockEndBone[FootIndex], Pivot, Delta);
					}
					const FLOAT RollWeight = FootRollWeight * Lock.Weight;
					const Quaternion Original = CurrentPose.LocalTransforms[EndLocal].Rotation;
					CurrentPose.LocalTransforms[EndLocal].Rotation = Quaternion::Normalize(
						Quaternion::SLerp(Original, RolledLocal, RollWeight));
				}
			}
			// Rotating the ankle changes the ball offset; one more solve keeps the contact point
			// (ball) closer to the latched target instead of only the ankle.
			if ((bSolved != FALSE) && (FootBoneIndices[FootIndex] >= 0))
			{
				const Vector3 Ball = GetPoseBonePosition(CurrentPose, FootBoneIndices[FootIndex]);
				const Vector3 Foot = GetPoseBonePosition(CurrentPose, FootLockEndBone[FootIndex]);
				Settings.TargetLocation = Lock.TargetBall - (Ball - Foot);
				Settings.PoleLocation = GetPoseBonePosition(CurrentPose, FootLockLowerBone[FootIndex]);
				Settings.bUsePole = TRUE;
			Settings.bUsePole = TRUE;
				bSolved = ApplyTwoBoneIKToPose(Context, Settings, Lock.Weight, CurrentPose);
			}
			if (bSolved != FALSE)
			{
				const INT32 ContactBone = ((FootBoneIndices[FootIndex] >= 0)
					? FootBoneIndices[FootIndex] : FootLockEndBone[FootIndex]);
				FootLockTargetErrors[FootIndex] = Vector3::Distance(
					GetPoseBonePosition(CurrentPose, ContactBone), Lock.TargetBall);
			}
		}
	}

	void FAnimNode_GraphMotionMatching::UpdateFootSlideMetric(FLOAT InDeltaSeconds)
	{
		if ((Database == nullptr) || (InDeltaSeconds <= 1.0e-5f))
		{
			return;
		}
		TArray<Vector3> LockedPositions;
		LockedPositions.SetNum(2);
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			Vector3 FootPosition = Vector3::Zero();
			if (FootBoneIndices[FootIndex] >= 0)
			{
				FootPosition = GetPoseBonePosition(CurrentPose, FootBoneIndices[FootIndex]);
			}
			LockedPositions[FootIndex] = FootPosition;
			const BOOL32 bContact = ((LastFootContactMask & static_cast<UINT8>(1u << FootIndex)) != 0u)
				? TRUE : FALSE;
			if ((bContact == FALSE) || (bHasLastLockedFootPositions == FALSE)
				|| (FootIndex >= LastLockedFootPositions.Num()))
			{
				FootSlideSpeeds[FootIndex] = 0.0f;
				continue;
			}
			// The foot is world-stationary when it follows the same inverse-root-motion transform
			// used for its lock target; rotation is part of that transform, not just translation.
			Vector3 ExpectedPosition = LastLockedFootPositions[FootIndex];
			AdvanceFootLockTarget(ExpectedPosition, CurrentPose.RootMotion);
			const FLOAT InstantSlide = Vector3::Distance(FootPosition, ExpectedPosition) / InDeltaSeconds;
			FootSlideSpeeds[FootIndex] += (InstantSlide - FootSlideSpeeds[FootIndex])
				* EMath::Clamp(InDeltaSeconds * 10.0f, 0.0f, 1.0f);
		}
		LastLockedFootPositions = LockedPositions;
		bHasLastLockedFootPositions = TRUE;
	}

	FLOAT FAnimNode_GraphMotionMatching::GetBlendAlpha() const
	{
		if ((bBlending == FALSE) || (ActiveBlendTime <= 0.0f))
		{
			return 1.0f;
		}
		return EMath::Clamp(1.0f - (BlendRemaining / ActiveBlendTime), 0.0f, 1.0f);
	}

	INT32 FAnimNode_GraphMotionMatching::ResolveCompactBoneIndex(INT32 InSkeletonIndex) const
	{
		if ((BoneContainer) && (BoneContainer->IsValid()))
		{
			return BoneContainer->GetCompactBoneIndex(InSkeletonIndex);
		}
		return InSkeletonIndex;
	}

	BOOL32 FAnimNode_GraphMotionMatching::GetPoseBoneLocalTransform(const FAnimPose& InPose
		, INT32 InSkeletonIndex, EBoneTransform& OutTransform) const
	{
		if ((!Skeleton) || (InSkeletonIndex < 0))
		{
			return FALSE;
		}
		const INT32 ResolvedIndex = ResolveCompactBoneIndex(InSkeletonIndex);
		if ((ResolvedIndex < 0) || (ResolvedIndex >= InPose.LocalTransforms.Num()))
		{
			return FALSE;
		}
		OutTransform = InPose.LocalTransforms[ResolvedIndex];
		return TRUE;
	}

	Vector3 FAnimNode_GraphMotionMatching::GetPoseBonePosition(const FAnimPose& InPose
		, INT32 InSkeletonIndex) const
	{
		if ((!Skeleton) || (InSkeletonIndex < 0))
		{
			return Vector3::Zero();
		}
		if ((BoneContainer) && (BoneContainer->IsValid()))
		{
			const INT32 CompactIndex = BoneContainer->GetCompactBoneIndex(InSkeletonIndex);
			if ((CompactIndex < 0) || (CompactIndex >= InPose.LocalTransforms.Num()))
			{
				return Vector3::Zero();
			}
			return EAnimPoseMath::GetBoneComponentPosition(*BoneContainer, InPose.LocalTransforms, CompactIndex);
		}
		if (InSkeletonIndex >= InPose.LocalTransforms.Num())
		{
			return Vector3::Zero();
		}
		return EAnimPoseMath::GetBoneComponentPosition(*Skeleton, InPose.LocalTransforms, InSkeletonIndex);
	}

	void FAnimNode_GraphMotionMatching::Update(const FAnimUpdateContext& InContext)
	{
		LastUpdateDelta = InContext.DeltaSeconds;
		if ((bCommittedOneShot != FALSE) && (CurrentPlayer.HasFinished() != FALSE))
		{
			if (bDebugLog != FALSE)
			{
				PE_LOG_LOG(EString("[MotionMatching] one-shot finished clip=")
					+ ((CommittedClipIndex >= 0) && (CommittedClipIndex < Database->Clips.Num())
						? Database->Clips[CommittedClipIndex].ClipName : EString())
					+ EString(" role=") + EString(GetMotionDatabaseClipRoleName(CommittedRole))
					+ EString(" time=") + EString::FromFloat(CurrentPlayer.GetPositionSeconds()));
			}
			// The authored start/stop/transition finished. Force the next search to hand off to
			// a loop clip even if hysteresis would otherwise keep the final held frame.
			bCommittedOneShot = FALSE;
			CommittedClipIndex = -1;
			CommittedRole = EMotionDatabaseClipRole::Auto;
			bForceSwitchAfterOneShot = TRUE;
			SearchRemaining = 0.0f;
		}
		ClipSwitchCooldownRemaining = EMath::Max(ClipSwitchCooldownRemaining - InContext.DeltaSeconds, 0.0f);
		if ((ExternalContext) && (ExternalContext->bMotionMatchingIntentValid != FALSE))
		{
			const FMotionMatchingIntent& Intent = ExternalContext->MotionMatchingIntent;
			const BOOL32 bIntentEdge = ((Intent.bJumpPressed != FALSE) && (bLastIntentJumpPressed == FALSE))
				|| ((Intent.bLanded != FALSE) && (bLastIntentLanded == FALSE))
				|| (Intent.bCrouched != bLastIntentCrouched)
				|| (Intent.GroundState != LastIntentGroundState);
			if (bIntentEdge != FALSE)
			{
				// Stance/air/landing changes are gameplay edges; do not wait for SearchInterval.
				SearchRemaining = 0.0f;
				ClipSwitchCooldownRemaining = 0.0f;
				bLastSwitchSuppressed = FALSE;
			}
			if ((bCommittedOneShot != FALSE) && (Intent.bLanded != FALSE))
			{
				// Landing can happen while the Jump one-shot is still playing; remember it so
				// the commit handoff goes to Land instead of straight back to locomotion.
				bPendingLandHandoff = TRUE;
			}
			bLastIntentJumpPressed = Intent.bJumpPressed;
			bLastIntentLanded = Intent.bLanded;
			bLastIntentCrouched = Intent.bCrouched;
			LastIntentGroundState = Intent.GroundState;
		}
		SearchRemaining -= InContext.DeltaSeconds;
		if (SearchRemaining <= 0.0f)
		{
			if (bCommittedOneShot != FALSE)
			{
				SearchRemaining = SearchInterval;
			}
			else
			{
				RunSearch();
				SearchRemaining = SearchInterval;
			}
		}
		if (CurrentBindingIndex >= 0)
		{
			CurrentPlayer.Advance(InContext.DeltaSeconds);
			SamplePose(CurrentPlayer, CurrentBindingIndex, CurrentPose);
		}
		if (bBlending != FALSE)
		{
			PreviousPlayer.Advance(InContext.DeltaSeconds);
			SamplePose(PreviousPlayer, PreviousBindingIndex, PreviousPose);
			BlendRemaining -= InContext.DeltaSeconds;
			if (BlendRemaining <= 0.0f)
			{
				bBlending = FALSE;
				BlendRemaining = 0.0f;
				ActiveBlendTime = 0.0f;
			}
		}
		if (Inertialization.IsActive() != FALSE)
		{
			// Bake before foot lock so IK sees the final transition pose; the root bone is
			// excluded, so root motion stays authoritative.
			Inertialization.Apply(CurrentPose, InertializedPoseScratch);
			CurrentPose.CopyFrom(InertializedPoseScratch);
		}
		UpdateRootMotion();
		ConsumePendingSeekRootMotion();
		if (CurrentPlayer.HasLoopedLastAdvance() != FALSE)
		{
			// Root motion is intentionally suppressed across the loop seam; a lock target from
			// the previous pass would pull the foot in the wrong direction.
			ResetFootTracking();
			Inertialization.Reset();
			bHasLastSampledPose = FALSE;
		}
		const BOOL32 bHadFootHistory = bHasLastPoseFootPositions;
		const BOOL32 bAirborneIntent = ((ExternalContext)
			&& (ExternalContext->bMotionMatchingIntentValid != FALSE)
			&& (ExternalContext->MotionMatchingIntent.GroundState == EMotionMatchingGroundState::InAir))
			? TRUE : FALSE;
		if (bAirborneIntent != FALSE)
		{
			// Foot lock/placement are ground constraints; holding them through a jump pulls
			// the feet to the last contact and corrupts the airborne pose.
			ResetFootLockState();
			ResetFootTracking();
		}
		else
		{
			UpdateFootHistory(InContext.DeltaSeconds);
			UpdateFootLocks(InContext.DeltaSeconds, bHadFootHistory);
			ApplyFootLocksToPose();
			UpdateFootSlideMetric(InContext.DeltaSeconds);
		}
		if (bInertializationEnabled != FALSE)
		{
			if ((bHasLastSampledPose != FALSE) && (InContext.DeltaSeconds > 1.0e-5f)
				&& (LastSampledPose.Num() == CurrentPose.LocalTransforms.Num()))
			{
				EAnimPoseMath::ComputePoseVelocity(LastSampledPose, CurrentPose.LocalTransforms
					, InContext.DeltaSeconds, SampledPoseVelocity, SampledPoseAngularVelocity);
			}
			else
			{
				SampledPoseVelocity.SetNum(0);
				SampledPoseAngularVelocity.SetNum(0);
			}
			LastSampledPose.SetNum(CurrentPose.LocalTransforms.Num());
			for (INT32 BoneIndex = 0; BoneIndex < CurrentPose.LocalTransforms.Num(); BoneIndex++)
			{
				LastSampledPose[BoneIndex] = CurrentPose.LocalTransforms[BoneIndex];
			}
			bHasLastSampledPose = TRUE;
			Inertialization.Advance(InContext.DeltaSeconds);
		}
	}

	void FAnimNode_GraphMotionMatching::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		if (CurrentPose.bValid == FALSE)
		{
			if (Skeleton)
			{
				if ((InContext.BoneContainer) && (InContext.BoneContainer->IsValid()))
				{
					OutPose.ResetToDefault(*Skeleton, *InContext.BoneContainer);
				}
				else
				{
					OutPose.ResetToDefault(*Skeleton);
				}
			}
			else
			{
				OutPose.Reset(0);
			}
			return;
		}
		if ((bBlending != FALSE) && (PreviousPose.bValid != FALSE)
			&& (PreviousPose.LocalTransforms.Num() == CurrentPose.LocalTransforms.Num()))
		{
			const FLOAT Alpha = GetBlendAlpha();
			OutPose.LocalTransforms.SetNum(CurrentPose.LocalTransforms.Num());
			for (INT32 BoneIndex = 0; BoneIndex < CurrentPose.LocalTransforms.Num(); BoneIndex++)
			{
				const EBoneTransform& Previous = PreviousPose.LocalTransforms[BoneIndex];
				const EBoneTransform& Current = CurrentPose.LocalTransforms[BoneIndex];
				EBoneTransform& Out = OutPose.LocalTransforms[BoneIndex];
				Out.Position = Vector3::Lerp(Previous.Position, Current.Position, Alpha);
				Out.Rotation = Quaternion::SLerp(Previous.Rotation, Current.Rotation, Alpha);
				Out.Scaling = Vector3::Lerp(Previous.Scaling, Current.Scaling, Alpha);
			}
			EAnimCurveMath::Blend(PreviousPose.Curves, CurrentPose.Curves, Alpha, OutPose.Curves);
			OutPose.RootMotion = CurrentPose.RootMotion;
			OutPose.bValid = TRUE;
			return;
		}
		OutPose.CopyFrom(CurrentPose);
	}

	void FAnimNode_GraphMotionMatching::Pause()
	{
		CurrentPlayer.Pause();
		PreviousPlayer.Pause();
	}

	void FAnimNode_GraphMotionMatching::Resume()
	{
		CurrentPlayer.Play();
		PreviousPlayer.Play();
	}

	void FAnimNode_GraphMotionMatching::Stop()
	{
		CurrentPlayer.Reset();
		PreviousPlayer.Reset();
		CurrentPose.bValid = FALSE;
		PreviousPose.bValid = FALSE;
		bBlending = FALSE;
		BlendRemaining = 0.0f;
		ActiveBlendTime = 0.0f;
		CurrentFrameIndex = -1;
		bHasPreviousRoot = FALSE;
		RootMotionExtractor.Reset();
		bHasLastFootPositions = FALSE;
		ResetFootTracking();
		Inertialization.Reset();
		bHasLastSampledPose = FALSE;
		LastSampledPose.SetNum(0);
		SampledPoseVelocity.SetNum(0);
		SampledPoseAngularVelocity.SetNum(0);
		bLastSearchSeeked = FALSE;
		LastSeekAheadSeconds = 0.0f;
		bLastSwitchSuppressed = FALSE;
		LastCurrentClipBestCost = 0.0f;
		ClipSwitchCooldownRemaining = 0.0f;
		bCommittedOneShot = FALSE;
		CommittedClipIndex = -1;
		CommittedRole = EMotionDatabaseClipRole::Auto;
		bForceSwitchAfterOneShot = FALSE;
		bHasPendingSeekRootMotion = FALSE;
		PendingSeekRootMotion = FAnimRootMotionDelta();
	}

	void FAnimNode_GraphMotionMatching::SetPlayRate(FLOAT InPlayRate)
	{
		CurrentPlayer.SetPlayRate(InPlayRate);
	}

	void FAnimNode_GraphMotionMatching::SetPositionSeconds(FLOAT InPositionSeconds)
	{
		CurrentPlayer.SetPositionSeconds(InPositionSeconds);
		bCommittedOneShot = FALSE;
		CommittedClipIndex = -1;
		CommittedRole = EMotionDatabaseClipRole::Auto;
		bForceSwitchAfterOneShot = FALSE;
		bHasPreviousRoot = FALSE;
		RootMotionExtractor.Reset();
		ResetFootTracking();
		Inertialization.Reset();
		bHasLastSampledPose = FALSE;
		LastSampledPose.SetNum(0);
		SampledPoseVelocity.SetNum(0);
		SampledPoseAngularVelocity.SetNum(0);
		bHasPendingSeekRootMotion = FALSE;
		PendingSeekRootMotion = FAnimRootMotionDelta();
	}

	BOOL32 FAnimNode_GraphMotionMatching::IsPlaying() const
	{
		return CurrentPlayer.IsPlaying();
	}

	void FAnimNode_GraphMotionMatching::GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const
	{
		if ((CurrentPlayer.GetClip()) && (CurrentPlayer.IsPlaying()))
		{
			OutPlayers.Add(&CurrentPlayer);
		}
		if (((bBlending != FALSE) || (Inertialization.IsActive() != FALSE))
			&& (PreviousPlayer.GetClip()) && (PreviousPlayer.IsPlaying()))
		{
			OutPlayers.Add(&PreviousPlayer);
		}
	}

	void FAnimNode_GraphMotionMatching::CollectNotifyPlayers(FLOAT InWeight
		, TArray<FAnimNotifyPlayerRef>& OutPlayers) const
	{
		const FLOAT Alpha = GetBlendAlpha();
		const FLOAT CurrentWeight = ((bBlending != FALSE) ? Alpha : 1.0f);
		if ((CurrentPlayer.GetClip()) && (CurrentPlayer.IsPlaying()) && (CurrentWeight > 1.0e-4f))
		{
			FAnimNotifyPlayerRef Ref;
			Ref.Player = &CurrentPlayer;
			Ref.Weight = InWeight * CurrentWeight;
			Ref.bDominant = TRUE;
			OutPlayers.Add(Ref);
		}
		FLOAT PreviousWeight = 0.0f;
		if (bBlending != FALSE)
		{
			PreviousWeight = 1.0f - Alpha;
		}
		else if (Inertialization.IsActive() != FALSE)
		{
			// The snapshot owns the outgoing pose, but the frozen player keeps its state
			// windows alive with a decaying weight until the transition ends.
			PreviousWeight = 1.0f - Inertialization.GetAlpha();
		}
		if ((PreviousWeight > 1.0e-4f) && (PreviousPlayer.GetClip()) && (PreviousPlayer.IsPlaying()))
		{
			FAnimNotifyPlayerRef Ref;
			Ref.Player = &PreviousPlayer;
			Ref.Weight = InWeight * PreviousWeight;
			Ref.bDominant = FALSE;
			OutPlayers.Add(Ref);
		}
	}

	void FAnimNode_GraphMotionMatching::DistributeNotifyWeight(FLOAT InWeight
		, TArray<FLOAT>& InOutPoseWeights) const
	{
		(void)InWeight;
		(void)InOutPoseWeights;
	}

	const EString& FAnimNode_GraphMotionMatching::GetCurrentClipName() const
	{
		static const EString Empty;
		return ((Database) && (CurrentBindingIndex >= 0) && (CurrentBindingIndex < Database->Clips.Num()))
			? Database->Clips[CurrentBindingIndex].ClipName : Empty;
	}

	FLOAT FAnimNode_GraphMotionMatching::GetLastSearchMilliseconds() const
	{
		return LastSearchMilliseconds;
	}

	INT32 FAnimNode_GraphMotionMatching::GetCurrentFrameIndex() const
	{
		return CurrentFrameIndex;
	}

	BOOL32 FAnimNode_GraphMotionMatching::WantsFootGroundSamples() const
	{
		return ((bFootPlacementEnabled != FALSE)
			&& ((FootBoneIndices[0] >= 0) || (FootBoneIndices[1] >= 0))) ? TRUE : FALSE;
	}

	INT32 FAnimNode_GraphMotionMatching::GetFootBoneIndex(INT32 InFootIndex) const
	{
		if ((InFootIndex < 0) || (InFootIndex >= 2))
		{
			return -1;
		}
		return FootBoneIndices[InFootIndex];
	}

	FLOAT FAnimNode_GraphMotionMatching::GetFootGroundTraceDistance() const
	{
		return FootGroundTraceDistance;
	}

	BOOL32 FAnimNode_GraphMotionMatching::GetDebugSnapshot(FMotionMatchingDebugSnapshot& OutSnapshot) const
	{
		OutSnapshot = FMotionMatchingDebugSnapshot();
		if ((Database == nullptr) || (!BakedData))
		{
			return FALSE;
		}

		OutSnapshot.bNodePresent = TRUE;
		OutSnapshot.SearchSerial = SearchSerial;
		OutSnapshot.TimeToNextSearchSeconds = EMath::Max(SearchRemaining, 0.0f);
		OutSnapshot.DatabaseClipNum = Database->Clips.Num();
		OutSnapshot.DatabaseFrameNum = BakedData->Frames.Num();
		OutSnapshot.bSearchResultValid = LastSearchResult.bFound;
		OutSnapshot.Cost = LastSearchResult.Cost;
		OutSnapshot.RootCost = LastSearchResult.RootCost;
		OutSnapshot.TrajectoryCost = LastSearchResult.TrajectoryCost;
		OutSnapshot.FootCost = LastSearchResult.FootCost;
		OutSnapshot.FootPositionCost = LastSearchResult.FootPositionCost;
		OutSnapshot.FootVelocityCost = LastSearchResult.FootVelocityCost;
		OutSnapshot.TurnRateCost = LastSearchResult.TurnRateCost;
		OutSnapshot.EntryCost = LastSearchResult.EntryCost;
		OutSnapshot.ContactCost = LastSearchResult.ContactCost;
		OutSnapshot.ContinuityCost = EMath::Max(LastSearchResult.Cost
			- (LastSearchResult.RootCost + LastSearchResult.TrajectoryCost + LastSearchResult.FootCost
				+ LastSearchResult.TurnRateCost + LastSearchResult.EntryCost), 0.0f);
		OutSnapshot.CurrentFootContactMask = LastFootContactMask;
		OutSnapshot.CurrentFootContactSeconds[0] = FootContactSeconds[0];
		OutSnapshot.CurrentFootContactSeconds[1] = FootContactSeconds[1];
		OutSnapshot.LeftFootSlideSpeed = FootSlideSpeeds[0];
		OutSnapshot.RightFootSlideSpeed = FootSlideSpeeds[1];
		OutSnapshot.bFootLockEnabled = bFootLockEnabled;
		OutSnapshot.bFootLockOverridden = ((ExternalContext != nullptr)
			&& (ExternalContext->MotionMatchingFootLockWeightOverride >= 0.0f)) ? TRUE : FALSE;
		OutSnapshot.FootLockWeightSetting = ResolveFootLockWeightSetting();
		OutSnapshot.FootLockWeight[0] = FootLocks[0].Weight;
		OutSnapshot.FootLockWeight[1] = FootLocks[1].Weight;
		OutSnapshot.FootLockTargetError[0] = FootLockTargetErrors[0];
		OutSnapshot.FootLockTargetError[1] = FootLockTargetErrors[1];
		OutSnapshot.bInertializationEnabled = bInertializationEnabled;
		OutSnapshot.bInertializationActive = Inertialization.IsActive();
		OutSnapshot.InertializationAlpha = Inertialization.GetAlpha();
		OutSnapshot.bFootPlacementEnabled = bFootPlacementEnabled;
		OutSnapshot.FootPlacementPelvisOffset = PelvisOffsetSmoothed;
		OutSnapshot.FootRollWeightSetting = FootRollWeight;
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			if (ExternalContext != nullptr)
			{
				OutSnapshot.FootGround[FootIndex] = ExternalContext->FootGround[FootIndex];
			}
		}
		if ((ExternalContext != nullptr) && (ExternalContext->MotionMatchingWeightOverride != nullptr))
		{
			OutSnapshot.ActiveWeights = *(ExternalContext->MotionMatchingWeightOverride);
			OutSnapshot.bWeightsOverridden = TRUE;
		}
		else
		{
			OutSnapshot.ActiveWeights = Database->Weights;
		}
		OutSnapshot.DatabaseName = Database->Name;
		OutSnapshot.DatabaseSkeletonName = Database->SkeletonName;
		OutSnapshot.DatabaseRootBone = Database->RootBone;
		OutSnapshot.DatabaseSampleRate = Database->SampleRate;
		OutSnapshot.DatabaseFootContactHeight = Database->FootContactHeight;
		OutSnapshot.DatabaseFootContactSpeed = Database->FootContactSpeed;
		OutSnapshot.DatabaseFootContactUpAxis = Database->FootContactUpAxis;
		OutSnapshot.DatabaseFootBones = Database->FootBones;
		OutSnapshot.ValidationIssues = ValidationIssues;
		OutSnapshot.DatabaseClipNames.Empty();
		for (INT32 ClipIndex = 0; ClipIndex < Database->Clips.Num(); ClipIndex++)
		{
			OutSnapshot.DatabaseClipNames.Add(Database->Clips[ClipIndex].ClipName);
		}
		OutSnapshot.TopCandidates.Empty();
		for (INT32 CandidateIndex = 0; CandidateIndex < LastSearchResult.CandidateNum
			&& CandidateIndex < FMotionSearchResult::MaxCandidateNum; CandidateIndex++)
		{
			const FMotionSearchCandidate& Candidate = LastSearchResult.Candidates[CandidateIndex];
			if ((Candidate.FrameIndex < 0) || (Candidate.FrameIndex >= BakedData->Frames.Num()))
			{
				continue;
			}
			const FMotionDatabaseFrame& CandidateFrame = BakedData->Frames[Candidate.FrameIndex];
			FMotionMatchingCandidateSnapshot CandidateSnapshot;
			CandidateSnapshot.FrameIndex = Candidate.FrameIndex;
			CandidateSnapshot.ClipName = GetMotionDatabaseFrameClipName(*BakedData, Candidate.FrameIndex);
			CandidateSnapshot.Time = CandidateFrame.Time;
			CandidateSnapshot.Cost = Candidate.Cost;
			CandidateSnapshot.RootCost = Candidate.RootCost;
			CandidateSnapshot.TrajectoryCost = Candidate.TrajectoryCost;
			CandidateSnapshot.FootPositionCost = Candidate.FootPositionCost;
			CandidateSnapshot.FootVelocityCost = Candidate.FootVelocityCost;
			CandidateSnapshot.TurnRateCost = Candidate.TurnRateCost;
			CandidateSnapshot.ContactCost = Candidate.ContactCost;
			CandidateSnapshot.ContinuityCost = Candidate.ContinuityCost;
			CandidateSnapshot.FootContactMask = CandidateFrame.Contact.Mask;
			CandidateSnapshot.FootContactPhase[0] = CandidateFrame.Contact.Phase[0];
			CandidateSnapshot.FootContactPhase[1] = CandidateFrame.Contact.Phase[1];
			OutSnapshot.TopCandidates.Add(CandidateSnapshot);
		}
		OutSnapshot.SearchMilliseconds = LastSearchMilliseconds;
		OutSnapshot.SearchInterval = SearchInterval;
		OutSnapshot.bFrameSeeked = bLastSearchSeeked;
		OutSnapshot.FrameSeekAheadSeconds = LastSeekAheadSeconds;
		OutSnapshot.SameClipSeekCount = SameClipSeekCount;
		OutSnapshot.bSwitchSuppressed = bLastSwitchSuppressed;
		OutSnapshot.CurrentClipBestCost = LastCurrentClipBestCost;
		OutSnapshot.bCommittedOneShot = bCommittedOneShot;
		OutSnapshot.CommittedClipIndex = CommittedClipIndex;
		OutSnapshot.CommittedRole = CommittedRole;
		if ((CommittedClipIndex >= 0) && (CommittedClipIndex < Database->Clips.Num()))
		{
			OutSnapshot.CommittedClipName = Database->Clips[CommittedClipIndex].ClipName;
		}
		OutSnapshot.bRoleFallback = bLastRoleFallback;
		if ((CurrentBindingIndex >= 0) && (CurrentBindingIndex < BakedData->ClipStartSpeeds.Num())
			&& (CurrentBindingIndex < BakedData->ClipEndSpeeds.Num()))
		{
			OutSnapshot.CurrentClipSpeed = (BakedData->ClipStartSpeeds[CurrentBindingIndex]
				+ BakedData->ClipEndSpeeds[CurrentBindingIndex]) * 0.5f;
		}
		if ((LastSearchResult.bFound != FALSE)
			&& (LastSearchResult.FrameIndex >= 0) && (LastSearchResult.FrameIndex < BakedData->Frames.Num()))
		{
			const FMotionDatabaseFrame& ResultFrame = BakedData->Frames[LastSearchResult.FrameIndex];
			OutSnapshot.ResultFrameIndex = LastSearchResult.FrameIndex;
			OutSnapshot.ResultClipName = GetMotionDatabaseFrameClipName(*BakedData, LastSearchResult.FrameIndex);
			OutSnapshot.ResultFrameTime = ResultFrame.Time;
		}

		if ((ExternalContext != nullptr) && (ExternalContext->MotionMatchingTrajectory != nullptr))
		{
			const FAnimTrajectory& Trajectory = *(ExternalContext->MotionMatchingTrajectory);
			OutSnapshot.bTrajectoryValid = (Trajectory.Samples.Num() > 0) ? TRUE : FALSE;
			OutSnapshot.TrajectoryVersion = Trajectory.Version;
			OutSnapshot.DesiredVelocityX = Trajectory.DesiredVelocity.x;
			OutSnapshot.DesiredVelocityY = Trajectory.DesiredVelocity.y;
			OutSnapshot.DesiredYawRate = Trajectory.DesiredYawRate;
			OutSnapshot.DesiredSpeed = EMath::Sqrt(Trajectory.DesiredVelocity.x * Trajectory.DesiredVelocity.x
				+ Trajectory.DesiredVelocity.y * Trajectory.DesiredVelocity.y);
			OutSnapshot.TrajectorySampleNum = Trajectory.Samples.Num();
		}

		if (CurrentBindingIndex < 0)
		{
			// The node exists and has baked data, but no search has selected a clip yet.
			return TRUE;
		}

		OutSnapshot.bValid = TRUE;
		OutSnapshot.CurrentClipName = GetCurrentClipName();
		OutSnapshot.CurrentClipIndex = CurrentBindingIndex;
		OutSnapshot.CurrentFrameIndex = CurrentFrameIndex;
		OutSnapshot.CurrentTimeSeconds = CurrentPlayer.GetPositionSeconds();
		OutSnapshot.CurrentClipDurationSeconds = CurrentPlayer.GetClipDurationSeconds();
		OutSnapshot.bBlending = bBlending;
		OutSnapshot.BlendAlpha = (bBlending != FALSE) ? GetBlendAlpha() : 0.0f;
		return TRUE;
	}


}
