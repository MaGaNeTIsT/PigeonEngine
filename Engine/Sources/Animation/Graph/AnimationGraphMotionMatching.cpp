#include <Animation/Graph/AnimationGraphMotionMatching.h>
#include <Animation/IK/AnimationFootPlacement.h>

#include <AnimationAsset/AnimationAsset.h>

#include <Animation/Graph/AnimationGraphRuntime.h>
#include <Animation/Core/AnimationPoseMath.h>
#include <Development/EditorLogManager.h>

namespace PigeonEngine
{
	// Tuning defaults for clip switching and same-clip correction. They stay conservative
	// so small steady-state cost differences do not restart a gait every search interval.
	constexpr FLOAT MotionMatchingSameClipSeekDeadbandFrameScale = 0.5f;
	constexpr FLOAT MotionMatchingSameClipSeekIntervalScale = 1.5f;
	constexpr FLOAT MotionMatchingSameClipSeekFrameScale = 2.0f;
	constexpr FLOAT MotionMatchingSameClipSeekMaxAheadSeconds = 0.25f;
	constexpr FLOAT MotionMatchingClipSwitchCostRatio = 0.8f;
	constexpr FLOAT MotionMatchingClipSwitchCooldownSeconds = 0.35f;
	constexpr UINT32 MotionMatchingDebugLogSearchInterval = 10u;
	// Foot contact comparison and diagnostic smoothing rates are authored defaults for the
	// contact heuristic, independent of display frame rate.
	constexpr FLOAT MotionMatchingFootMinHeightRelaxRate = 0.5f;
	constexpr FLOAT MotionMatchingFootSlideSmoothingRate = 10.0f;

	FMotionMatchingSeekDecision ResolveMotionMatchingSameClipSeek(FLOAT InCurrentTimeSeconds
		, FLOAT InFrameTimeSeconds, FLOAT InClipDurationSeconds, FLOAT InFrameDurationSeconds
		, FLOAT InSearchIntervalSeconds, BOOL32 InIsBlending)
	{
		FMotionMatchingSeekDecision Decision;
		if (InIsBlending != FALSE)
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
		const FLOAT Deadband = InFrameDurationSeconds * MotionMatchingSameClipSeekDeadbandFrameScale;
		const FLOAT MaxAhead = EMath::Min(
			EMath::Max(InSearchIntervalSeconds * MotionMatchingSameClipSeekIntervalScale
				, InFrameDurationSeconds * MotionMatchingSameClipSeekFrameScale)
			, MotionMatchingSameClipSeekMaxAheadSeconds);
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
		return (InBestCost < (InCurrentClipBestCost * MotionMatchingClipSwitchCostRatio)) ? TRUE : FALSE;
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
		DatabaseAssetName = InNode.MotionDatabaseName;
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
		LastStateUpdateSerial = 0xFFFFFFFFu;
		UpdateSerial = 0u;
		SearchPose = FAnimPose();
		bLastRootMotionEnabled = FALSE;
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
		FootPlacement.bFootPlacementEnabled = FALSE;
		FootPlacement.PelvisBoneIndex = -1;
		FootPlacement.PelvisOffsetSmoothed = 0.0f;
		bHasLastSampledPose = FALSE;
		LastSampledPose.SetNum(0);
		SampledPoseVelocity.SetNum(0);
		SampledPoseAngularVelocity.SetNum(0);
		InertializationExcludedBones.SetNum(0);
		SearchPose = FAnimPose();
		bHasLastFootPositions = FALSE;
		LastFootPositions.SetNum(0);
		SearchFootPositions.SetNum(0);
		SearchFootVelocities.SetNum(0);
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
		CurrentPose = FAnimPose();
		PreviousPose = FAnimPose();
		BakedData.reset();
		OutError = EString();
		if ((!Skeleton) || (!Database) || (!Database->IsValid()))
		{
			OutError = EString(PE_TEXT("MotionMatching node is missing its skeleton or database."));
			return FALSE;
		}
		if (Animations.Num() != Database->Clips.Num())
		{
			OutError = EString(PE_TEXT("MotionMatching node animation list does not match the database clips."));
			return FALSE;
		}
		const USHORT* RootBone = Skeleton->GetBoneMapping().FindValueAsPtr(Database->RootBone);
		RootBoneIndex = (RootBone ? static_cast<INT32>(*RootBone) : -1);
		if (RootBoneIndex < 0)
		{
			OutError = EString(PE_TEXT("MotionMatching root bone is missing: ")) + Database->RootBone;
			return FALSE;
		}
		const EString& TurnBoneName = ((Database->TurnBone.Length() > 0u)
			? Database->TurnBone : Database->PelvisBone);
		const USHORT* TurnBone = Skeleton->GetBoneMapping().FindValueAsPtr(TurnBoneName);
		TurnBoneIndex = (TurnBone ? static_cast<INT32>(*TurnBone) : RootBoneIndex);
		TurnUpAxis = ((Database->TurnUpAxis.Length() > 1.0e-4f)
			? Vector3::Normalize(Database->TurnUpAxis)
			: ((Database->FootContactUpAxis.Length() > 1.0e-4f)
				? Vector3::Normalize(Database->FootContactUpAxis)
				: Vector3::YVector()));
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
			PE_LOG_WARN(EString(PE_TEXT("[MotionMatching] database '")) + Database->Name
				+ EString(PE_TEXT("' ")) + Issue.Field + EString(PE_TEXT(": ")) + Issue.Message);
		}
		FootPlacement.bFootLockEnabled = Database->bFootLockEnabled;
		FootPlacement.FootLockWeightSetting = Database->FootLockWeight;
		FootPlacement.FootLockBlendSeconds = Database->FootLockBlendSeconds;
		bInertializationEnabled = Database->bInertializationEnabled;
		FootPlacement.bFootPlacementEnabled = Database->bFootPlacementEnabled;
		FootGroundTraceDistance = Database->FootGroundTraceDistance;
		FootPlacement.FootGroundMaxStep = Database->FootGroundMaxStep;
		FootPlacement.FootPlacementMaxPelvisOffset = Database->FootPlacementMaxPelvisOffset;
		FootPlacement.FootRollWeight = Database->FootRollWeight;
		FootPlacement.PelvisOffsetSmoothed = 0.0f;
		FootPlacement.PelvisBoneIndex = -1;
		if (FootPlacement.bFootPlacementEnabled != FALSE)
		{
			const USHORT* PelvisBone = Skeleton->GetBoneMapping().FindValueAsPtr(Database->PelvisBone);
			FootPlacement.PelvisBoneIndex = (PelvisBone ? static_cast<INT32>(*PelvisBone) : -1);
			if (FootPlacement.PelvisBoneIndex < 0)
			{
				PE_LOG_WARN(EString(PE_TEXT("[MotionMatching] foot placement pelvis bone is missing: "))
					+ Database->PelvisBone);
			}
		}
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			FootPlacement.FootLockUpperBone[FootIndex] = -1;
			FootPlacement.FootLockLowerBone[FootIndex] = -1;
			FootPlacement.FootLockEndBone[FootIndex] = -1;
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
			if (!ResolveFootLockChain(*Skeleton, EndBoneIndex, FootPlacement.FootLockUpperBone[FootIndex]
				, FootPlacement.FootLockLowerBone[FootIndex], FootPlacement.FootLockEndBone[FootIndex]))
			{
				FootPlacement.FootLockUpperBone[FootIndex] = -1;
				FootPlacement.FootLockLowerBone[FootIndex] = -1;
				FootPlacement.FootLockEndBone[FootIndex] = -1;
				if (FootPlacement.bFootLockEnabled != FALSE)
				{
					PE_LOG_WARN(EString(PE_TEXT("[MotionMatching] foot lock chain is invalid for foot "))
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
			FootPlacement.FootRollBoneUpAxis[FootIndex] = Vector3::YVector();
			if (FootPlacement.FootLockEndBone[FootIndex] >= 0)
			{
				const Quaternion BindRotation = EAnimPoseMath::GetBoneComponentRotation(*Skeleton, BindPose
					, FootPlacement.FootLockEndBone[FootIndex]);
				FootPlacement.FootRollBoneUpAxis[FootIndex] = Vector3::Normalize(QuaternionTransformVector(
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
				OutError = EString(PE_TEXT("MotionMatching animation is missing: "))
					+ Database->Clips[ClipIndex].AnimationAssetName;
				return FALSE;
			}
			if (!Bindings[ClipIndex].Bind(Skeleton, Animation))
			{
				OutError = EString(PE_TEXT("MotionMatching animation could not bind: "))
					+ Database->Clips[ClipIndex].AnimationAssetName;
				return FALSE;
			}
			if (!Animation->GetAnimationClipMapping().FindValue(Database->Clips[ClipIndex].ClipName
				, AnimationClipIndices[ClipIndex]))
			{
				OutError = EString(PE_TEXT("MotionMatching clip is missing: ")) + Database->Clips[ClipIndex].ClipName;
				return FALSE;
			}
			const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(AnimationClipIndices[ClipIndex]);
			if ((Clip) && (Clip->RootMotion.IsEnabled() != FALSE))
			{
				const USHORT* SourceBone = Skeleton->GetBoneMapping().FindValueAsPtr(
					Clip->RootMotion.SourceBoneName);
				if ((!SourceBone) || (static_cast<INT32>(*SourceBone) != RootBoneIndex))
				{
					OutError = EString(PE_TEXT("MotionMatching clip root-motion source bone mismatch: "))
						+ Database->Clips[ClipIndex].ClipName + EString(PE_TEXT(" source="))
						+ Clip->RootMotion.SourceBoneName + EString(PE_TEXT(" databaseRoot="))
						+ Database->RootBone;
					return FALSE;
				}
			}
		}
		RebuildInertializationExcludedBones();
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

	BOOL32 FAnimNode_GraphMotionMatching::RefreshMotionDatabaseAssets(FAnimGraphRuntime& InRuntime
		, UINT32 InCatalogVersion)
	{
		(void)InCatalogVersion;
		if ((!Skeleton) || (!Database) || (DatabaseAssetName.Length() <= 0u))
		{
			return FALSE;
		}
		const EMotionDatabaseAsset* NewAsset = nullptr;
		EString Error;
		if ((!InRuntime.AcquireRefreshedMotionDatabaseAsset(DatabaseAssetName, NewAsset, Error))
			|| (!NewAsset) || (!NewAsset->GetStoragedResource()))
		{
			PE_LOG_WARN(EString(PE_TEXT("[MotionMatching] database refresh skipped: ")) + Error);
			return FALSE;
		}
		const EAnimMotionDatabase* NewDatabase = NewAsset->GetStoragedResource();
		if (NewDatabase == Database)
		{
			return FALSE;
		}
		if (!NewDatabase->IsValid())
		{
			PE_LOG_WARN(EString(PE_TEXT("[MotionMatching] database refresh rejected an invalid recipe: "))
				+ DatabaseAssetName);
			return FALSE;
		}
		const USHORT* NewRootBone = Skeleton->GetBoneMapping().FindValueAsPtr(NewDatabase->RootBone);
		const INT32 NewRootBoneIndex = (NewRootBone ? static_cast<INT32>(*NewRootBone) : -1);
		if (NewRootBoneIndex < 0)
		{
			PE_LOG_WARN(EString(PE_TEXT("[MotionMatching] database refresh missing root bone: "))
				+ NewDatabase->RootBone);
			return FALSE;
		}
		TArray<const ESkeletonAnimation*> NewAnimations;
		TArray<ESkeletonBinding> NewBindings;
		TArray<INT32> NewAnimationClipIndices;
		NewAnimations.SetNum(NewDatabase->Clips.Num());
		NewBindings.SetNum(NewDatabase->Clips.Num());
		NewAnimationClipIndices.SetNum(NewDatabase->Clips.Num());
		for (INT32 ClipIndex = 0; ClipIndex < NewDatabase->Clips.Num(); ClipIndex++)
		{
			const FMotionDatabaseClip& RecipeClip = NewDatabase->Clips[ClipIndex];
			const ESkeletonAnimation* Animation = nullptr;
			if ((!InRuntime.AcquireRefreshedAnimationResource(RecipeClip.AnimationAssetName, Animation, Error))
				|| (!Animation))
			{
				PE_LOG_WARN(EString(PE_TEXT("[MotionMatching] database refresh skipped: ")) + Error);
				return FALSE;
			}
			INT32 ClipMappingIndex = -1;
			if (!Animation->GetAnimationClipMapping().FindValue(RecipeClip.ClipName, ClipMappingIndex))
			{
				PE_LOG_WARN(EString(PE_TEXT("[MotionMatching] database refresh missing clip: "))
					+ RecipeClip.ClipName);
				return FALSE;
			}
			if (!NewBindings[ClipIndex].Bind(Skeleton, Animation))
			{
				PE_LOG_WARN(EString(PE_TEXT("[MotionMatching] database refresh could not bind: "))
					+ RecipeClip.AnimationAssetName);
				return FALSE;
			}
			const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(ClipMappingIndex);
			if ((Clip) && (Clip->RootMotion.IsEnabled() != FALSE))
			{
				const USHORT* SourceBone = Skeleton->GetBoneMapping().FindValueAsPtr(
					Clip->RootMotion.SourceBoneName);
				if ((!SourceBone) || (static_cast<INT32>(*SourceBone) != NewRootBoneIndex))
				{
					PE_LOG_WARN(EString(PE_TEXT("[MotionMatching] database refresh root-motion bone mismatch: "))
						+ RecipeClip.ClipName);
					return FALSE;
				}
			}
			NewAnimations[ClipIndex] = Animation;
			NewAnimationClipIndices[ClipIndex] = ClipMappingIndex;
		}
		TSharedPtr<const FMotionDatabaseBakedData> NewBakedData;
		BOOL32 bBakedNow = FALSE;
		FLOAT BakeMilliseconds = 0.0f;
		if ((!NewAsset->AcquireBakedData(*Skeleton, NewAnimations, NewBakedData, bBakedNow
				, BakeMilliseconds, Error))
			|| (!NewBakedData) || (NewBakedData->Frames.Num() <= 0))
		{
			PE_LOG_WARN(EString(PE_TEXT("[MotionMatching] database refresh bake failed: ")) + Error);
			return FALSE;
		}

		// Capture the live playback state before swapping recipe resources. A clip that still
		// exists in the new recipe keeps its time/rate; a removed clip resets to a new segment.
		const ESkeletonAnimationClip* OldCurrentClip = CurrentPlayer.GetClip();
		const UINT64 OldClipId = (OldCurrentClip ? OldCurrentClip->ClipId : 0u);
		const EString OldClipName = ((CurrentBindingIndex >= 0)
			&& (CurrentBindingIndex < Database->Clips.Num()))
			? Database->Clips[CurrentBindingIndex].ClipName
			: ((OldCurrentClip) ? OldCurrentClip->ClipName : EString());
		const FLOAT OldPosition = CurrentPlayer.GetPositionSeconds();
		const FLOAT OldPlayRate = CurrentPlayer.GetPlayRate();
		const INT32 OldDirection = CurrentPlayer.GetPlayDirection();
		const BOOL32 bOldPlaying = CurrentPlayer.IsPlaying();
		const BOOL32 bOldCommittedOneShot = bCommittedOneShot;

		Database = NewDatabase;
		Animations = NewAnimations;
		Bindings = NewBindings;
		AnimationClipIndices = NewAnimationClipIndices;
		BakedData = NewBakedData;
		RootBoneIndex = NewRootBoneIndex;
		const EString& NewTurnBoneName = ((NewDatabase->TurnBone.Length() > 0u)
			? NewDatabase->TurnBone : NewDatabase->PelvisBone);
		const USHORT* NewTurnBone = Skeleton->GetBoneMapping().FindValueAsPtr(NewTurnBoneName);
		TurnBoneIndex = (NewTurnBone ? static_cast<INT32>(*NewTurnBone) : RootBoneIndex);
		TurnUpAxis = ((NewDatabase->TurnUpAxis.Length() > 1.0e-4f)
			? Vector3::Normalize(NewDatabase->TurnUpAxis)
			: ((NewDatabase->FootContactUpAxis.Length() > 1.0e-4f)
				? Vector3::Normalize(NewDatabase->FootContactUpAxis) : Vector3::YVector()));
		FootBoneIndices[0] = -1;
		FootBoneIndices[1] = -1;
		for (INT32 FootIndex = 0; (FootIndex < 2) && (FootIndex < NewDatabase->FootBones.Num()); FootIndex++)
		{
			const USHORT* FootBone = Skeleton->GetBoneMapping().FindValueAsPtr(NewDatabase->FootBones[FootIndex]);
			FootBoneIndices[FootIndex] = (FootBone ? static_cast<INT32>(*FootBone) : -1);
		}
		ValidationIssues.Empty();
		NewDatabase->CollectValidationIssues(ValidationIssues);
		for (INT32 IssueIndex = 0; IssueIndex < ValidationIssues.Num(); IssueIndex++)
		{
			const FMotionDatabaseValidationIssue& Issue = ValidationIssues[IssueIndex];
			PE_LOG_WARN(EString(PE_TEXT("[MotionMatching] database '")) + NewDatabase->Name
				+ EString(PE_TEXT("' ")) + Issue.Field + EString(PE_TEXT(": ")) + Issue.Message);
		}
		FootPlacement.bFootLockEnabled = NewDatabase->bFootLockEnabled;
		FootPlacement.FootLockWeightSetting = NewDatabase->FootLockWeight;
		FootPlacement.FootLockBlendSeconds = NewDatabase->FootLockBlendSeconds;
		bInertializationEnabled = NewDatabase->bInertializationEnabled;
		FootPlacement.bFootPlacementEnabled = NewDatabase->bFootPlacementEnabled;
		FootGroundTraceDistance = NewDatabase->FootGroundTraceDistance;
		FootPlacement.FootGroundMaxStep = NewDatabase->FootGroundMaxStep;
		FootPlacement.FootPlacementMaxPelvisOffset = NewDatabase->FootPlacementMaxPelvisOffset;
		FootPlacement.FootRollWeight = NewDatabase->FootRollWeight;
		FootPlacement.PelvisOffsetSmoothed = 0.0f;
		FootPlacement.PelvisBoneIndex = -1;
		if (FootPlacement.bFootPlacementEnabled != FALSE)
		{
			const USHORT* PelvisBone = Skeleton->GetBoneMapping().FindValueAsPtr(NewDatabase->PelvisBone);
			FootPlacement.PelvisBoneIndex = (PelvisBone ? static_cast<INT32>(*PelvisBone) : -1);
		}
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			FootPlacement.FootLockUpperBone[FootIndex] = -1;
			FootPlacement.FootLockLowerBone[FootIndex] = -1;
			FootPlacement.FootLockEndBone[FootIndex] = -1;
			INT32 EndBoneIndex = -1;
			if (FootIndex < NewDatabase->FootLockBones.Num())
			{
				const USHORT* LockBone = Skeleton->GetBoneMapping().FindValueAsPtr(
					NewDatabase->FootLockBones[FootIndex]);
				EndBoneIndex = (LockBone ? static_cast<INT32>(*LockBone) : -1);
			}
			if (EndBoneIndex < 0)
			{
				EndBoneIndex = FootBoneIndices[FootIndex];
			}
			(void)ResolveFootLockChain(*Skeleton, EndBoneIndex, FootPlacement.FootLockUpperBone[FootIndex]
				, FootPlacement.FootLockLowerBone[FootIndex], FootPlacement.FootLockEndBone[FootIndex]);
		}
		TArray<EBoneTransform> BindPose;
		BindPose.SetNum(Skeleton->GetBoneCount());
		for (INT32 BoneIndex = 0; BoneIndex < Skeleton->GetBoneCount(); BoneIndex++)
		{
			const EBoneData& Bone = Skeleton->GetBonePart()[BoneIndex];
			BindPose[BoneIndex] = EBoneTransform(Bone.DefaultPosition, Bone.DefaultRotation, Bone.DefaultScaling);
		}
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			FootPlacement.FootRollBoneUpAxis[FootIndex] = Vector3::YVector();
			if (FootPlacement.FootLockEndBone[FootIndex] >= 0)
			{
				const Quaternion BindRotation = EAnimPoseMath::GetBoneComponentRotation(*Skeleton, BindPose
					, FootPlacement.FootLockEndBone[FootIndex]);
				FootPlacement.FootRollBoneUpAxis[FootIndex] = Vector3::Normalize(QuaternionTransformVector(
					Quaternion::Inverse(BindRotation), NewDatabase->FootContactUpAxis));
			}
		}

		// Drop all search/pose caches derived from the old recipe.
		CurrentPlayer.Reset();
		PreviousPlayer.Reset();
		CurrentBindingIndex = -1;
		PreviousBindingIndex = -1;
		CurrentFrameIndex = -1;
		bBlending = FALSE;
		BlendRemaining = 0.0f;
		ActiveBlendTime = 0.0f;
		CurrentPose = FAnimPose();
		PreviousPose = FAnimPose();
		SearchPose = FAnimPose();
		LastSearchResult = FMotionSearchResult();
		LastSearchMilliseconds = 0.0f;
		LastFootPositions.SetNum(0);
		bHasLastFootPositions = FALSE;
		LastPoseFootPositions.SetNum(0);
		bHasLastPoseFootPositions = FALSE;
		bHasMinPoseFootHeights = FALSE;
		LastFootContactMask = 0u;
		FootContactSeconds[0] = 0.0f;
		FootContactSeconds[1] = 0.0f;
		FootSlideSpeeds[0] = 0.0f;
		FootSlideSpeeds[1] = 0.0f;
		SearchHistoryTimes.SetNum(0);
		SearchHistoryRootPositions.SetNum(0);
		ResetFootTracking();
		ResetFootLockState();
		Inertialization.Reset();
		bHasLastSampledPose = FALSE;
		LastSampledPose.SetNum(0);
		SampledPoseVelocity.SetNum(0);
		SampledPoseAngularVelocity.SetNum(0);
		bHasPreviousPoseRebase = FALSE;
		bHasMotionReferenceDelta = FALSE;
		MotionReferenceDelta = FAnimRootMotionDelta();
		PreviousPoseRebaseTransform = Matrix4x4::Identity();
		LastStateUpdateSerial = 0xFFFFFFFFu;
		SearchRemaining = 0.0f;
		bLastSearchSeeked = FALSE;
		LastSeekAheadSeconds = 0.0f;
		bLastSwitchSuppressed = FALSE;
		LastCurrentClipBestCost = 0.0f;
		ClipSwitchCooldownRemaining = 0.0f;
		bPendingLandHandoff = FALSE;
		bForceSwitchAfterOneShot = FALSE;
		bLastIntentJumpPressed = FALSE;
		bLastIntentLanded = FALSE;
		bLastIntentCrouched = FALSE;
		LastIntentGroundState = EMotionMatchingGroundState::Grounded;
		bCommittedOneShot = FALSE;
		CommittedClipIndex = -1;
		CommittedRole = EMotionDatabaseClipRole::Auto;

		INT32 ResolvedClipIndex = -1;
		if (OldClipName.Length() > 0u)
		{
			for (INT32 ClipIndex = 0; ClipIndex < NewDatabase->Clips.Num(); ClipIndex++)
			{
				if (NewDatabase->Clips[ClipIndex].ClipName != OldClipName)
				{
					continue;
				}
				const ESkeletonAnimationClip* Candidate = NewAnimations[ClipIndex]->GetAnimationClip(
					NewAnimationClipIndices[ClipIndex]);
				if ((ResolvedClipIndex < 0) || ((OldClipId != 0u) && (Candidate)
					&& (Candidate->ClipId == OldClipId)))
				{
					ResolvedClipIndex = ClipIndex;
					if ((OldClipId != 0u) && (Candidate) && (Candidate->ClipId == OldClipId))
					{
						break;
					}
				}
			}
		}
		if (ResolvedClipIndex < 0)
		{
			for (INT32 ClipIndex = 0; ClipIndex < NewDatabase->Clips.Num(); ClipIndex++)
			{
				const ESkeletonAnimationClip* Candidate = NewAnimations[ClipIndex]->GetAnimationClip(
					NewAnimationClipIndices[ClipIndex]);
				if ((OldClipId != 0u) && (Candidate) && (Candidate->ClipId == OldClipId))
				{
					ResolvedClipIndex = ClipIndex;
					break;
				}
			}
		}
		if (ResolvedClipIndex >= 0)
		{
			// Same clip id/name survived the recipe change: preserve time, rate and play state.
			CurrentBindingIndex = ResolvedClipIndex;
			CurrentPlayer.SetClip(NewAnimations[ResolvedClipIndex]->GetAnimationClip(
				NewAnimationClipIndices[ResolvedClipIndex]), NewAnimationClipIndices[ResolvedClipIndex]);
			const BOOL32 bLoopClip = (NewDatabase->Clips[ResolvedClipIndex].bLoop != FALSE) ? TRUE : FALSE;
			CurrentPlayer.SetLoopMode((bLoopClip != FALSE) ? EAnimationLoopMode::ANIMATION_LOOP_REPEAT
				: EAnimationLoopMode::ANIMATION_LOOP_ONCE);
			CurrentPlayer.SetPlayRate(OldPlayRate);
			CurrentPlayer.SetPlayDirection(OldDirection);
			CurrentPlayer.SetPositionSeconds(OldPosition);
			if (bOldPlaying != FALSE)
			{
				CurrentPlayer.Play();
			}
			else
			{
				CurrentPlayer.Pause();
			}
			bCommittedOneShot = ((bOldCommittedOneShot != FALSE)
				&& (IsMotionDatabaseOneShotClip(NewDatabase->Clips[ResolvedClipIndex]) != FALSE)) ? TRUE : FALSE;
			CommittedClipIndex = (bCommittedOneShot != FALSE) ? ResolvedClipIndex : -1;
			CommittedRole = (bCommittedOneShot != FALSE)
				? NewDatabase->Clips[ResolvedClipIndex].Role : EMotionDatabaseClipRole::Auto;
		}
		else if (NewDatabase->Clips.Num() > 0)
		{
			// The old clip was removed: start a fresh current segment from a looping clip.
			INT32 ResetIndex = 0;
			for (INT32 ClipIndex = 0; ClipIndex < NewDatabase->Clips.Num(); ClipIndex++)
			{
				if (NewDatabase->Clips[ClipIndex].bLoop != FALSE)
				{
					ResetIndex = ClipIndex;
					break;
				}
			}
			CurrentBindingIndex = ResetIndex;
			CurrentPlayer.SetClip(NewAnimations[ResetIndex]->GetAnimationClip(
				NewAnimationClipIndices[ResetIndex]), NewAnimationClipIndices[ResetIndex]);
			CurrentPlayer.SetLoopMode((NewDatabase->Clips[ResetIndex].bLoop != FALSE)
				? EAnimationLoopMode::ANIMATION_LOOP_REPEAT : EAnimationLoopMode::ANIMATION_LOOP_ONCE);
			CurrentPlayer.SetPlayRate(1.0f);
			CurrentPlayer.SetPositionSeconds(0.0f);
			CurrentPlayer.Play();
			CurrentFrameIndex = 0;
			bCommittedOneShot = IsMotionDatabaseOneShotClip(NewDatabase->Clips[ResetIndex]);
			CommittedClipIndex = (bCommittedOneShot != FALSE) ? ResetIndex : -1;
			CommittedRole = (bCommittedOneShot != FALSE)
				? NewDatabase->Clips[ResetIndex].Role : EMotionDatabaseClipRole::Auto;
		}
		RebuildInertializationExcludedBones();
		PE_LOG_LOG(EString(PE_TEXT("[MotionMatching] refreshed database '")) + DatabaseAssetName
			+ EString(PE_TEXT("' clips=")) + ToString(NewDatabase->Clips.Num())
			+ EString(PE_TEXT(" frames=")) + ToString(NewBakedData->Frames.Num())
			+ EString(PE_TEXT(" preserved=")) + ToString((ResolvedClipIndex >= 0) ? 1 : 0));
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
		RebuildInertializationExcludedBones();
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
		if (FootPositions.Num() != 2)
		{
			FootPositions.SetNum(2);
			FootPositions[0] = Vector3::Zero();
			FootPositions[1] = Vector3::Zero();
		}
		if (FootVelocities.Num() != 2)
		{
			FootVelocities.SetNum(2);
			FootVelocities[0] = Vector3::Zero();
			FootVelocities[1] = Vector3::Zero();
		}
		// Rebuild the trajectory with the database's authored offsets and an arc that matches
		// the requested yaw rate. The instance-level trajectory only carries the desired
		// velocity/yaw and default offsets because it has no database.
		const FAnimTrajectory& InputTrajectory = *ExternalContext->MotionMatchingTrajectory;
		FAnimTrajectory& TrajectoryScratch = this->SearchTrajectory;
		BuildDesiredTrajectory(InputTrajectory.DesiredVelocity, TrajectoryScratch
			, InputTrajectory.DesiredYawRate, &Database->TrajectoryOffsets
			, Database->GroundAxisX, Database->GroundAxisY, TurnUpAxis);
		TrajectoryScratch.DesiredFacingYawDegrees = InputTrajectory.DesiredFacingYawDegrees;
		TrajectoryScratch.bHasDesiredFacingYaw = InputTrajectory.bHasDesiredFacingYaw;
		// Bake rotates root/trajectory/foot features from component space into the yaw-twist
		// facing frame; apply the same frame transform to every runtime query feature.
		const Quaternion HeadingInverse = Quaternion::Inverse(EAnimRootMotion::ExtractYawTwist(
			GetPoseBoneRotation(SearchPose, TurnBoneIndex), TurnUpAxis));
		TrajectoryScratch.DesiredVelocity = QuaternionTransformVector(HeadingInverse
			, TrajectoryScratch.DesiredVelocity);
		for (INT32 SampleIndex = 0; SampleIndex < TrajectoryScratch.Samples.Num(); SampleIndex++)
		{
			TrajectoryScratch.Samples[SampleIndex].Position = QuaternionTransformVector(HeadingInverse
				, TrajectoryScratch.Samples[SampleIndex].Position);
		}
		SearchPastRootPositions.SetNum(0);
		if ((BakedData->HistoryOffsets.Num() > 0) && (SearchHistoryTimes.Num() > 0))
		{
			SearchPastRootPositions.SetNum(BakedData->HistoryOffsets.Num());
			const FLOAT CurrentHistoryTime = CurrentPlayer.GetPositionSeconds();
			for (INT32 OffsetIndex = 0; OffsetIndex < BakedData->HistoryOffsets.Num(); OffsetIndex++)
			{
				const FLOAT TargetTime = CurrentHistoryTime - BakedData->HistoryOffsets[OffsetIndex];
				if (TargetTime <= SearchHistoryTimes[0])
				{
					if (SearchHistoryTimes.Num() >= 2)
					{
						const FLOAT Interval = SearchHistoryTimes[1] - SearchHistoryTimes[0];
						const Vector3 Velocity = ((Interval > 1.0e-5f)
							? ((SearchHistoryRootPositions[1] - SearchHistoryRootPositions[0]) / Interval)
							: Vector3::Zero());
						SearchPastRootPositions[OffsetIndex] = SearchHistoryRootPositions[0]
							+ Velocity * (TargetTime - SearchHistoryTimes[0]);
					}
					else
					{
						SearchPastRootPositions[OffsetIndex] = SearchHistoryRootPositions[0];
					}
					continue;
				}
				const INT32 LastIndex = SearchHistoryTimes.Num() - 1;
				if (TargetTime >= SearchHistoryTimes[LastIndex])
				{
					SearchPastRootPositions[OffsetIndex] = SearchHistoryRootPositions[LastIndex];
					continue;
				}
				INT32 SampleIndex = 0;
				while ((SampleIndex + 1 < SearchHistoryTimes.Num())
					&& (SearchHistoryTimes[SampleIndex + 1] < TargetTime))
				{
					SampleIndex++;
				}
				const FLOAT Interval = SearchHistoryTimes[SampleIndex + 1] - SearchHistoryTimes[SampleIndex];
				const FLOAT Alpha = ((Interval > 1.0e-5f)
					? EMath::Clamp((TargetTime - SearchHistoryTimes[SampleIndex]) / Interval, 0.0f, 1.0f) : 0.0f);
				SearchPastRootPositions[OffsetIndex] = Vector3::Lerp(SearchHistoryRootPositions[SampleIndex]
					, SearchHistoryRootPositions[SampleIndex + 1], Alpha);
			}
		}
		FMotionSearchQuery& Query = SearchQuery;
		FAnimMotionDatabaseSearch::BuildQuery(TrajectoryScratch
			, FootPositions, FootVelocities, Query, Database->GroundAxisX, Database->GroundAxisY
			, BakedData.get(), &SearchPastRootPositions, &SearchPose, Skeleton, BoneContainer);		const FMotionMatchingIntent* Intent = ((ExternalContext->bMotionMatchingIntentValid != FALSE)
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
			const BOOL32 bOneShotClip = IsMotionDatabaseOneShotClip(Database->Clips[CurrentBindingIndex]);
			Query.CurrentClipSpeed = ((bOneShotClip != FALSE)
				? BakedData->ClipEndSpeeds[CurrentBindingIndex]
				: ((BakedData->ClipStartSpeeds[CurrentBindingIndex]
					+ BakedData->ClipEndSpeeds[CurrentBindingIndex]) * 0.5f));
		}
		Query.RoleMask = FAnimMotionDatabaseSearch::ResolveRoleMask(*BakedData, *Database, Query
			, CurrentBindingIndex, Intent);
		auto ResolveHandoffMask = [&]() -> UINT32
		{
			const FLOAT DesiredYawRate = Query.DesiredYawRateDegrees;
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
		BOOL32 bHandoff = (bForceSwitchAfterOneShot != FALSE) ? TRUE : FALSE;
		if (bHandoff != FALSE)
		{
			// A finished one-shot must hand off to a looping clip instead of re-picking itself
			// or chaining another one-shot.
			Query.RoleMask = ResolveHandoffMask();
		}
		Query.bRequireLoopingClip = bHandoff;
		Query.bExcludeCurrentClip = bHandoff;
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
		if ((Result.bFound == FALSE) && (bHandoff != FALSE))
		{
			// A database without any loop has no valid handoff target. Do not leave the node
			// wedged in a forced-switch state; fall back to the ordinary search.
			Query.bRequireLoopingClip = FALSE;
			Query.bExcludeCurrentClip = FALSE;
			bForceSwitchAfterOneShot = FALSE;
			bHandoff = FALSE;
			Result = FAnimMotionDatabaseSearch::FindBest(*BakedData, *Database, Query
				, ExternalContext->MotionMatchingWeightOverride);
		}
		LastSearchResult = Result;
		LastSearchMilliseconds = Result.SearchMilliseconds;
		if ((bDebugLog != FALSE) && (Result.bFound != FALSE)
			&& ((SearchSerial % MotionMatchingDebugLogSearchInterval) == 0u))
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
					TopText += EString(PE_TEXT(" | ")) + GetMotionDatabaseFrameClipName(*BakedData, Candidate.FrameIndex)
						+ EString(PE_TEXT(":")) + EString::FromFloat(Candidate.Cost);
				}
			}
			const FLOAT GroundLeft = ((ExternalContext) && (ExternalContext->FootGround[0].bValid != FALSE))
				? Vector3::Dot(ExternalContext->FootGround[0].Position, Database->FootContactUpAxis) : -999.0f;
			const FLOAT GroundRight = ((ExternalContext) && (ExternalContext->FootGround[1].bValid != FALSE))
				? Vector3::Dot(ExternalContext->FootGround[1].Position, Database->FootContactUpAxis) : -999.0f;
			PE_LOG_LOG(EString(PE_TEXT("[MotionMatching] diag clip=")) + GetMotionDatabaseFrameClipName(*BakedData, Result.FrameIndex)
				+ EString(PE_TEXT(" contact=")) + EString::FromInt(static_cast<UINT32>(BestFrame.Contact.Mask))
				+ EString(PE_TEXT("/")) + EString::FromInt(static_cast<UINT32>(LastFootContactMask))
				+ EString(PE_TEXT(" h=")) + EString::FromFloat(LeftFootHeight)
				+ EString(PE_TEXT("/")) + EString::FromFloat(RightFootHeight)
				+ EString(PE_TEXT(" min=")) + EString::FromFloat(MinPoseFootHeights[0])
				+ EString(PE_TEXT("/")) + EString::FromFloat(MinPoseFootHeights[1])
				+ EString(PE_TEXT(" slide=")) + EString::FromFloat(FootSlideSpeeds[0])
				+ EString(PE_TEXT("/")) + EString::FromFloat(FootSlideSpeeds[1])
				+ EString(PE_TEXT(" contactCost=")) + EString::FromFloat(Result.ContactCost)
				+ EString(PE_TEXT(" footPos=")) + EString::FromFloat(Result.FootPositionCost)
				+ EString(PE_TEXT(" footVel=")) + EString::FromFloat(Result.FootVelocityCost)
				+ EString(PE_TEXT(" lock=")) + EString::FromFloat(FootPlacement.FootLocks[0].Weight)
				+ EString(PE_TEXT("/")) + EString::FromFloat(FootPlacement.FootLocks[1].Weight)
				+ EString(PE_TEXT(" lockErr=")) + EString::FromFloat(FootPlacement.FootLockTargetErrors[0])
				+ EString(PE_TEXT("/")) + EString::FromFloat(FootPlacement.FootLockTargetErrors[1])
				+ EString(PE_TEXT(" ground=")) + EString::FromFloat(GroundLeft)
				+ EString(PE_TEXT("/")) + EString::FromFloat(GroundRight)
				+ EString(PE_TEXT(" pelvis=")) + EString::FromFloat(FootPlacement.PelvisOffsetSmoothed)
				+ EString(PE_TEXT(" top")) + TopText);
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
		if (bForceSwitch != FALSE)
		{
			INT32 RefinedFrameIndex = CandidateFrameIndex;
			if (FindHandoffFrameForPose(CandidateFrameIndex, RefinedFrameIndex))
			{
				CandidateFrameIndex = RefinedFrameIndex;
				Result.FrameIndex = RefinedFrameIndex;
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
			// Complete the correction before the next search; the author's BlendTime is intended for
			// clip switches and would otherwise restart on every interval.
			const FLOAT SeekBlendTime = EMath::Min(BlendTime
				, EMath::Max(SearchInterval * 0.75f, FrameDuration));
			SelectFrame(CandidateFrameIndex, Result, SeekBlendTime);
			bLastSearchSeeked = TRUE;
			LastSeekAheadSeconds = Decision.AheadSeconds;
			SameClipSeekCount++;
			if (bDebugLog != FALSE)
			{
				PE_LOG_LOG(EString(PE_TEXT("[MotionMatching] same-clip seek clip=")) + GetMotionDatabaseFrameClipName(*BakedData, CandidateFrameIndex)
					+ EString(PE_TEXT(" ahead=")) + EString::FromFloat(Decision.AheadSeconds)
					+ EString(PE_TEXT(" time=")) + EString::FromFloat(Frame.Time)
					+ EString(PE_TEXT(" cost=")) + EString::FromFloat(Result.Cost)
					+ EString(PE_TEXT(" searchMs=")) + EString::FromFloat(Result.SearchMilliseconds));
			}
			return;
		}
		SelectFrame(Result.FrameIndex, Result);
		ClipSwitchCooldownRemaining = MotionMatchingClipSwitchCooldownSeconds;
		if (bDebugLog != FALSE)
		{
			PE_LOG_LOG(EString(PE_TEXT("[MotionMatching] clip=")) + GetMotionDatabaseFrameClipName(*BakedData, CandidateFrameIndex)
				+ EString(PE_TEXT(" time=")) + EString::FromFloat(Frame.Time)
				+ EString(PE_TEXT(" duration=")) + EString::FromFloat(
					((Frame.ClipIndex < BakedData->ClipDurations.Num())
						? BakedData->ClipDurations[Frame.ClipIndex] : 0.0f))
				+ EString(PE_TEXT(" role=")) + EString(GetMotionDatabaseClipRoleName(
					((Frame.ClipIndex < Database->Clips.Num()) ? Database->Clips[Frame.ClipIndex].Role
						: EMotionDatabaseClipRole::Auto)))
				+ EString(PE_TEXT(" crouch=")) + EString::FromInt(
					((ExternalContext) && (ExternalContext->bMotionMatchingIntentValid != FALSE)
						&& (ExternalContext->MotionMatchingIntent.bCrouched != FALSE)) ? 1u : 0u)
				+ EString(PE_TEXT(" ground=")) + EString::FromInt(
					((ExternalContext) && (ExternalContext->bMotionMatchingIntentValid != FALSE))
						? static_cast<INT32>(ExternalContext->MotionMatchingIntent.GroundState) : -1)
				+ EString(PE_TEXT(" fallback=")) + EString::FromInt((bLastRoleFallback != FALSE) ? 1u : 0u)
				+ EString(PE_TEXT(" cost=")) + EString::FromFloat(Result.Cost)
				+ EString(PE_TEXT(" root=")) + EString::FromFloat(Result.RootCost)
				+ EString(PE_TEXT(" traj=")) + EString::FromFloat(Result.TrajectoryCost)
				+ EString(PE_TEXT(" turn=")) + EString::FromFloat(Result.TurnRateCost)
				+ EString(PE_TEXT(" entry=")) + EString::FromFloat(Result.EntryCost)
				+ EString(PE_TEXT(" foot=")) + EString::FromFloat(Result.FootCost)
				+ EString(PE_TEXT(" inert=")) + EString::FromInt((Inertialization.IsActive() != FALSE) ? 1u : 0u)
				+ EString(PE_TEXT("/")) + EString::FromFloat(Inertialization.GetAlpha())
				+ EString(PE_TEXT(" searchMs=")) + EString::FromFloat(Result.SearchMilliseconds));
		}
	}

		void FAnimNode_GraphMotionMatching::SelectFrame(INT32 InFrameIndex, const FMotionSearchResult& InResult
		, FLOAT InBlendTime)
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
		const BOOL32 bHasPreviousPose = ((CurrentBindingIndex >= 0) && (CurrentPose.bValid != FALSE)) ? TRUE : FALSE;
		const BOOL32 bClipChanged = ((bHasPreviousPose != FALSE)
			&& (CurrentBindingIndex != Frame.ClipIndex)) ? TRUE : FALSE;
		if (EffectiveBlendTime <= 0.0f)
		{
			bBlending = FALSE;
			BlendRemaining = 0.0f;
			ActiveBlendTime = 0.0f;
		}
		if (bHasPreviousPose != FALSE)
		{
			PreviousBindingIndex = CurrentBindingIndex;
			PreviousPose = CurrentPose;
			if (EffectiveBlendTime > 0.0f)
			{
				PreviousPlayer = CurrentPlayer;
				bBlending = TRUE;
				ActiveBlendTime = EffectiveBlendTime;
				BlendRemaining = EffectiveBlendTime;
			}
		}
		CurrentBindingIndex = Frame.ClipIndex;
		CurrentFrameIndex = InFrameIndex;
		const EMotionDatabaseClipRole SelectedRole = ((Frame.ClipIndex < Database->Clips.Num())
			? Database->Clips[Frame.ClipIndex].Role : EMotionDatabaseClipRole::Auto);
		if ((bPendingLandHandoff != FALSE) && (SelectedRole == EMotionDatabaseClipRole::Land))
		{
			bPendingLandHandoff = FALSE;
		}
		bCommittedOneShot = IsMotionDatabaseOneShotClip(Database->Clips[Frame.ClipIndex]);
		CommittedClipIndex = (bCommittedOneShot != FALSE) ? Frame.ClipIndex : -1;
		CommittedRole = (bCommittedOneShot != FALSE) ? SelectedRole : EMotionDatabaseClipRole::Auto;
		bForceSwitchAfterOneShot = FALSE;
		ResetFootTracking();
		Inertialization.Reset();
		bHasLastSampledPose = FALSE;
		LastSampledPose.SetNum(0);
		bHasPreviousPoseRebase = FALSE;
		bHasMotionReferenceDelta = FALSE;
		const ESkeletonAnimationClip* Clip = Animations[Frame.ClipIndex]->GetAnimationClip(
			AnimationClipIndices[Frame.ClipIndex]);
		CurrentPlayer.SetClip(Clip, AnimationClipIndices[Frame.ClipIndex]);
		const BOOL32 bLoopClip = ((Frame.ClipIndex < Database->Clips.Num())
			&& (Database->Clips[Frame.ClipIndex].bLoop != FALSE)) ? TRUE : FALSE;
		CurrentPlayer.SetLoopMode((bLoopClip != FALSE) ? EAnimationLoopMode::ANIMATION_LOOP_REPEAT
			: EAnimationLoopMode::ANIMATION_LOOP_ONCE);
		CurrentPlayer.SetPlayRate(1.0f);
		// An explicit clip switch / phase seek is not gameplay time travel: the new clip starts
		// with a reference reset and zero root-motion delta for this frame.
		CurrentPlayer.SetPositionSeconds(Frame.Time);
		CurrentPlayer.Play();
		LastFootPositions.Empty();
		bHasLastFootPositions = FALSE;
		SearchFootPositions.SetNum(2);
		SearchFootVelocities.SetNum(2);
		SearchFootPositions[0] = Vector3::Zero();
		SearchFootPositions[1] = Vector3::Zero();
		SearchFootVelocities[0] = Vector3::Zero();
		SearchFootVelocities[1] = Vector3::Zero();
		SearchPose = FAnimPose();
		SamplePoseSnapshot(CurrentPlayer, CurrentBindingIndex, CurrentPose, bLastRootMotionEnabled);
		CurrentPose.RootMotion = FAnimRootMotionDelta();
		if ((bClipChanged != FALSE) && (bLastRootMotionEnabled != FALSE) && (Skeleton)
			&& (RootBoneIndex >= 0) && (PreviousPose.bValid != FALSE) && (CurrentPose.bValid != FALSE))
		{
			// Root-relative poses are anchored to each clip's own start reference. When two clips
			// use different references, transfer horizontal/yaw through one root-motion delta and
			// rebase the outgoing pose so the rendered character stays put while the actor root
			// moves under it.
			FAnimRootMotionDelta AlignmentDelta;
			Matrix4x4 RebaseTransform = Matrix4x4::Identity();
			if (EAnimRootMotion::ComputeClipSwitchRootAlignment(*Skeleton, BoneContainer
				, PreviousPose, CurrentPose, RootBoneIndex, TurnUpAxis, AlignmentDelta, RebaseTransform))
			{
				PreviousPoseRebaseTransform = RebaseTransform;
				bHasPreviousPoseRebase = TRUE;
				EAnimRootMotion::ApplyPoseComponentTransform(*Skeleton, BoneContainer
					, PreviousPose, PreviousPoseRebaseTransform);
				MotionReferenceDelta = AlignmentDelta;
				MotionReferenceDeltaUpdateSerial = UpdateSerial;
				MotionReferenceDeltaAppliedSerial = 0xFFFFFFFFu;
				bHasMotionReferenceDelta = TRUE;
			}
		}
		RebuildInertializationExcludedBones();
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
		// Begin() copied the outgoing velocity. Clear it here so the new clip's velocity starts
		// fresh on the next Evaluate while the transition still preserves all source momentum.
		SampledPoseVelocity.SetNum(0);
		SampledPoseAngularVelocity.SetNum(0);
	}

	void FAnimNode_GraphMotionMatching::SamplePose(const EAnimationClipPlayer& InPlayer
		, INT32 InBindingIndex, FAnimPose& OutPose, BOOL32 bInApplyRootMotion) const
	{
		if ((!Skeleton) || (InBindingIndex < 0) || (InBindingIndex >= Bindings.Num()))
		{
			OutPose.bValid = FALSE;
			return;
		}
		if ((BoneContainer) && (BoneContainer->IsValid()))
		{
			OutPose.ResetToDefault(*Skeleton, *BoneContainer);
			if (!InPlayer.Evaluate(Bindings[InBindingIndex], *BoneContainer, OutPose, bInApplyRootMotion))
			{
				OutPose.bValid = FALSE;
			}
			return;
		}
		OutPose.ResetToDefault(*Skeleton);
		if (!InPlayer.Evaluate(Bindings[InBindingIndex], OutPose, bInApplyRootMotion))
		{
			OutPose.bValid = FALSE;
		}
	}

	void FAnimNode_GraphMotionMatching::SamplePoseSnapshot(const EAnimationClipPlayer& InPlayer
		, INT32 InBindingIndex, FAnimPose& OutPose, BOOL32 bInApplyRootMotion) const
	{
		SamplePose(InPlayer, InBindingIndex, OutPose, FALSE);
		if ((OutPose.bValid == FALSE) || (bInApplyRootMotion == FALSE) || (!Skeleton)
			|| (InBindingIndex < 0) || (InBindingIndex >= Bindings.Num()))
		{
			return;
		}
		const ESkeletonAnimationClip* Clip = InPlayer.GetClip();
		if ((Clip) && (Clip->RootMotion.IsEnabled() != FALSE)
			&& (InBindingIndex < AnimationClipIndices.Num()))
		{
			const BOOL32 bRelative = EAnimRootMotion::MakePoseRootRelative(Bindings[InBindingIndex]
				, AnimationClipIndices[InBindingIndex], *Clip, Skeleton, BoneContainer, OutPose);
			(void)bRelative;
		}
		OutPose.RootMotion = FAnimRootMotionDelta();
	}

	BOOL32 FAnimNode_GraphMotionMatching::FindHandoffFrameForPose(INT32 InResultFrameIndex
		, INT32& OutFrameIndex) const
	{
		OutFrameIndex = InResultFrameIndex;
		if ((!BakedData) || (InResultFrameIndex < 0) || (InResultFrameIndex >= BakedData->Frames.Num())
			|| (CurrentPose.bValid == FALSE) || (!Skeleton))
		{
			return FALSE;
		}
		const INT32 TargetClipIndex = BakedData->Frames[InResultFrameIndex].ClipIndex;
		if ((TargetClipIndex < 0) || (TargetClipIndex >= Animations.Num())
			|| (TargetClipIndex >= AnimationClipIndices.Num()) || (!Animations[TargetClipIndex]))
		{
			return FALSE;
		}
		const ESkeletonAnimationClip* TargetClip = Animations[TargetClipIndex]->GetAnimationClip(
			AnimationClipIndices[TargetClipIndex]);
		if (!TargetClip)
		{
			return FALSE;
		}
		const INT32 RootPoseIndex = ResolveCompactBoneIndex(RootBoneIndex);
		EAnimationClipPlayer ProbePlayer;
		FAnimPose ProbePose;
		FLOAT BestScore = 1.0e30f;
		BOOL32 bFound = FALSE;
		for (INT32 FrameIndex = 0; FrameIndex < BakedData->Frames.Num(); FrameIndex++)
		{
			const FMotionDatabaseFrame& ProbeFrame = BakedData->Frames[FrameIndex];
			if (ProbeFrame.ClipIndex != TargetClipIndex)
			{
				continue;
			}
			ProbePlayer.SetClip(TargetClip, AnimationClipIndices[TargetClipIndex]);
			ProbePlayer.SetLoopMode(ANIMATION_LOOP_REPEAT);
			ProbePlayer.SetPositionSeconds(ProbeFrame.Time);
			SamplePoseSnapshot(ProbePlayer, TargetClipIndex, ProbePose, bLastRootMotionEnabled);
			if ((ProbePose.bValid == FALSE)
				|| (ProbePose.LocalTransforms.Num() != CurrentPose.LocalTransforms.Num()))
			{
				continue;
			}
			FLOAT Score = 0.0f;
			for (INT32 BoneIndex = 0; BoneIndex < ProbePose.LocalTransforms.Num(); BoneIndex++)
			{
				if (BoneIndex == RootPoseIndex)
				{
					continue;
				}
				const EBoneTransform& Previous = CurrentPose.LocalTransforms[BoneIndex];
				const EBoneTransform& Probe = ProbePose.LocalTransforms[BoneIndex];
				const FLOAT PositionScore = Vector3::DistanceSquare(Previous.Position, Probe.Position);
				const FLOAT ScalingScore = Vector3::DistanceSquare(Previous.Scaling, Probe.Scaling);
				const Quaternion Delta = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
					Quaternion::Inverse(Probe.Rotation), Previous.Rotation));
				const FLOAT Angle = 2.0f * EMath::ACos(
					EMath::Clamp(EMath::Abs(Delta.w), 0.0f, 1.0f));
				Score += PositionScore + ScalingScore + (Angle * Angle);
			}
			if (Score < BestScore)
			{
				BestScore = Score;
				OutFrameIndex = FrameIndex;
				bFound = TRUE;
			}
		}
		return bFound;
	}

	void FAnimNode_GraphMotionMatching::SampleSearchPose(FLOAT InDeltaSeconds)
	{
		SearchFootPositions.SetNum(2);
		SearchFootVelocities.SetNum(2);
		SearchFootPositions[0] = Vector3::Zero();
		SearchFootPositions[1] = Vector3::Zero();
		SearchFootVelocities[0] = Vector3::Zero();
		SearchFootVelocities[1] = Vector3::Zero();
		if ((CurrentBindingIndex < 0) || (CurrentBindingIndex >= Bindings.Num()) || (RootBoneIndex < 0))
		{
			bHasLastFootPositions = FALSE;
			LastFootPositions.Empty();
			return;
		}
		SamplePose(CurrentPlayer, CurrentBindingIndex, SearchPose, FALSE);
		if ((SearchPose.bValid == FALSE) || (RootBoneIndex >= Skeleton->GetBoneCount()))
		{
			bHasLastFootPositions = FALSE;
			LastFootPositions.Empty();
			return;
		}
		TArray<Vector3> PreviousRaw;
		PreviousRaw.SetNum(2);
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			PreviousRaw[FootIndex] = ((FootIndex < LastFootPositions.Num())
				? LastFootPositions[FootIndex] : Vector3::Zero());
		}
		const Vector3 Root = GetPoseBonePosition(SearchPose, RootBoneIndex);
		const FLOAT HistoryTime = CurrentPlayer.GetPositionSeconds();
		if ((SearchHistoryTimes.Num() > 0)
			&& (HistoryTime + 1.0e-4f < SearchHistoryTimes[SearchHistoryTimes.Num() - 1]))
		{
			SearchHistoryTimes.Empty();
			SearchHistoryRootPositions.Empty();
		}
		if ((SearchHistoryTimes.Num() <= 0)
			|| (HistoryTime > SearchHistoryTimes[SearchHistoryTimes.Num() - 1] + 1.0e-5f))
		{
			SearchHistoryTimes.Add(HistoryTime);
			SearchHistoryRootPositions.Add(Root);
			if (SearchHistoryTimes.Num() > 128)
			{
				SearchHistoryTimes.RemoveAt(0);
				SearchHistoryRootPositions.RemoveAt(0);
			}
		}
		else if (SearchHistoryRootPositions.Num() > 0)
		{
			SearchHistoryRootPositions[SearchHistoryRootPositions.Num() - 1] = Root;
		}
		const Quaternion HeadingInverse = Quaternion::Inverse(EAnimRootMotion::ExtractYawTwist(
			GetPoseBoneRotation(SearchPose, TurnBoneIndex), TurnUpAxis));
		LastFootPositions.SetNum(2);
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			Vector3 RawRelative = Vector3::Zero();
			if (FootBoneIndices[FootIndex] >= 0)
			{
				const Vector3 Foot = GetPoseBonePosition(SearchPose, FootBoneIndices[FootIndex]);
				RawRelative = Foot - Root;
			}
			const Vector3 Feature = QuaternionTransformVector(HeadingInverse, RawRelative);
			const Vector3 PreviousFeature = QuaternionTransformVector(HeadingInverse, PreviousRaw[FootIndex]);
			SearchFootPositions[FootIndex] = Feature;
			SearchFootVelocities[FootIndex] = ((bHasLastFootPositions != FALSE) && (InDeltaSeconds > 1.0e-5f))
				? ((Feature - PreviousFeature) / InDeltaSeconds) : Vector3::Zero();
			LastFootPositions[FootIndex] = RawRelative;
		}
		bHasLastFootPositions = TRUE;
	}

	void FAnimNode_GraphMotionMatching::RebuildInertializationExcludedBones() const
	{
		// Root motion is carried by FAnimPose.RootMotion, not by pose bone transforms. The
		// outgoing pose is rebased onto the skeleton root at clip switches, so excluding that
		// root (or a non-root motion source bone) from the inertialized offset discarded the
		// rebase and slid the character back by the reference offset. Blend the complete pose.
		InertializationExcludedBones.SetNum(0);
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

		void FAnimNode_GraphMotionMatching::UpdateFootHistory(FLOAT InDeltaSeconds) const
	{
		if (!CurrentPose.bValid)
		{
			bHasLastPoseFootPositions = FALSE;
			bHasMinPoseFootHeights = FALSE;
			LastFootContactMask = 0u;
			return;
		}
		TArray<Vector3> PoseFootPositions;
		PoseFootPositions.SetNum(2);
		UINT8 ContactMask = 0u;
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			Vector3 PoseFoot = Vector3::Zero();
			if (FootBoneIndices[FootIndex] >= 0)
			{
				PoseFoot = GetPoseBonePosition(CurrentPose, FootBoneIndices[FootIndex]);
			}
			PoseFootPositions[FootIndex] = PoseFoot;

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
					// A planted foot should stay world-stationary. Apply the interval root motion
					// inverse (translation and rotation lever arm) to the previous local position
					// before measuring the residual horizontal motion.
					Vector3 Expected = LastPoseFootPositions[FootIndex];
					AdvanceFootLockTarget(Expected, CurrentPose.RootMotion);
					Vector3 FootDelta = PoseFoot - Expected;
					FootDelta = FootDelta - UpAxis * Vector3::Dot(FootDelta, UpAxis);
					InstantMotion = FootDelta.Length() / InDeltaSeconds;
					bHasFootMotion = TRUE;
				}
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
						* EMath::Clamp(InDeltaSeconds * MotionMatchingFootMinHeightRelaxRate, 0.0f, 1.0f);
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
	}

FLOAT FAnimNode_GraphMotionMatching::ResolveFootLockWeightSetting() const
	{
		if ((ExternalContext != nullptr) && (ExternalContext->MotionMatchingFootLockWeightOverride >= 0.0f))
		{
			return EMath::Clamp(ExternalContext->MotionMatchingFootLockWeightOverride, 0.0f, 1.0f);
		}
		return EMath::Clamp(FootPlacement.FootLockWeightSetting, 0.0f, 1.0f);
	}

	void FAnimNode_GraphMotionMatching::ResetFootLockState() const
	{
		FootPlacement.Reset();
		LastLockedFootPositions.Empty();
		bHasLastLockedFootPositions = FALSE;
	}

	void FAnimNode_GraphMotionMatching::UpdateFootLocks(FLOAT InDeltaSeconds, BOOL32 InIsHistoryValid) const
	{
		FFootPlacementContext Context;
		Context.Pose = &CurrentPose;
		Context.Skeleton = Skeleton;
		Context.BoneContainer = BoneContainer;
		Context.Database = Database;
		Context.External = ExternalContext;
		Context.FootBoneIndices = FootBoneIndices;
		Context.LastFootContactMask = LastFootContactMask;
		FootPlacement.UpdateLocks(Context, InDeltaSeconds, InIsHistoryValid, ResolveFootLockWeightSetting());
	}

	void FAnimNode_GraphMotionMatching::ApplyFootLocksToPose() const
	{
		FFootPlacementContext Context;
		Context.Pose = &CurrentPose;
		Context.Skeleton = Skeleton;
		Context.BoneContainer = BoneContainer;
		Context.Database = Database;
		Context.External = ExternalContext;
		Context.FootBoneIndices = FootBoneIndices;
		FootPlacement.ApplyToPose(Context);
	}

	void FAnimNode_GraphMotionMatching::ResetFootTracking() const
	{
		LastFootContactMask = 0u;
		FootContactSeconds[0] = 0.0f;
		FootContactSeconds[1] = 0.0f;
		FootSlideSpeeds[0] = 0.0f;
		FootSlideSpeeds[1] = 0.0f;
		LastFootPositions.Empty();
		bHasLastPoseFootPositions = FALSE;
		LastPoseFootPositions.Empty();
		bHasMinPoseFootHeights = FALSE;
		SearchHistoryTimes.Empty();
		SearchHistoryRootPositions.Empty();
		SearchPastRootPositions.Empty();
		ResetFootLockState();
	}

	void FAnimNode_GraphMotionMatching::UpdateFootSlideMetric(FLOAT InDeltaSeconds) const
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
				* EMath::Clamp(InDeltaSeconds * MotionMatchingFootSlideSmoothingRate, 0.0f, 1.0f);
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
		UpdateSerial++;
		if ((bCommittedOneShot != FALSE) && (CurrentPlayer.HasFinished() != FALSE))
		{
			if (bDebugLog != FALSE)
			{
				PE_LOG_LOG(EString(PE_TEXT("[MotionMatching] one-shot finished clip="))
					+ ((CommittedClipIndex >= 0) && (CommittedClipIndex < Database->Clips.Num())
						? Database->Clips[CommittedClipIndex].ClipName : EString())
					+ EString(PE_TEXT(" role=")) + EString(GetMotionDatabaseClipRoleName(CommittedRole))
					+ EString(PE_TEXT(" time=")) + EString::FromFloat(CurrentPlayer.GetPositionSeconds()));
			}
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
				SearchRemaining = 0.0f;
				ClipSwitchCooldownRemaining = 0.0f;
				bLastSwitchSuppressed = FALSE;
			}
			if ((bCommittedOneShot != FALSE) && (Intent.bLanded != FALSE))
			{
				bPendingLandHandoff = TRUE;
			}
			bLastIntentJumpPressed = Intent.bJumpPressed;
			bLastIntentLanded = Intent.bLanded;
			bLastIntentCrouched = Intent.bCrouched;
			LastIntentGroundState = Intent.GroundState;
		}
		if (CurrentBindingIndex >= 0)
		{
			CurrentPlayer.Advance(InContext.DeltaSeconds);
		}
		if (bBlending != FALSE)
		{
			PreviousPlayer.Advance(InContext.DeltaSeconds);
			BlendRemaining -= InContext.DeltaSeconds;
			if (BlendRemaining <= 0.0f)
			{
				bBlending = FALSE;
				BlendRemaining = 0.0f;
				ActiveBlendTime = 0.0f;
			}
		}
		if ((CurrentBindingIndex >= 0) && (CurrentPlayer.HasLoopedLastAdvance() != FALSE))
		{
			LastFootPositions.Empty();
			bHasLastFootPositions = FALSE;
			ResetFootTracking();
			Inertialization.Reset();
			bHasLastSampledPose = FALSE;
		}
		SampleSearchPose(InContext.DeltaSeconds);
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
	}

	void FAnimNode_GraphMotionMatching::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		const BOOL32 bApplyRootMotion = InContext.bRootMotionEnabled;
		bLastRootMotionEnabled = bApplyRootMotion;
		if (CurrentBindingIndex >= 0)
		{
			SamplePose(CurrentPlayer, CurrentBindingIndex, CurrentPose, bApplyRootMotion);
		}
		if (bBlending != FALSE)
		{
			SamplePose(PreviousPlayer, PreviousBindingIndex, PreviousPose, bApplyRootMotion);
			if ((bHasPreviousPoseRebase != FALSE) && (PreviousPose.bValid != FALSE) && (Skeleton))
			{
				EAnimRootMotion::ApplyPoseComponentTransform(*Skeleton, BoneContainer
					, PreviousPose, PreviousPoseRebaseTransform);
			}
		}
		if (Inertialization.IsActive() != FALSE)
		{
			Inertialization.Apply(CurrentPose, InertializedPoseScratch);
			CurrentPose.CopyFrom(InertializedPoseScratch);
		}
		const BOOL32 bAirborneIntent = ((ExternalContext)
			&& (ExternalContext->bMotionMatchingIntentValid != FALSE)
			&& (ExternalContext->MotionMatchingIntent.GroundState == EMotionMatchingGroundState::InAir))
			? TRUE : FALSE;
		const BOOL32 bAdvanceState = (LastStateUpdateSerial != UpdateSerial);
		if (bAdvanceState != FALSE)
		{
			LastStateUpdateSerial = UpdateSerial;
			if (bAirborneIntent != FALSE)
			{
				ResetFootLockState();
				ResetFootTracking();
			}
			else
			{
				const BOOL32 bHadFootHistory = bHasLastPoseFootPositions;
				UpdateFootHistory(LastUpdateDelta);
				UpdateFootLocks(LastUpdateDelta, bHadFootHistory);
				UpdateFootSlideMetric(LastUpdateDelta);
			}
			if (bInertializationEnabled != FALSE)
			{
				if ((bHasLastSampledPose != FALSE) && (LastUpdateDelta > 1.0e-5f)
					&& (LastSampledPose.Num() == CurrentPose.LocalTransforms.Num()))
				{
					EAnimPoseMath::ComputePoseVelocity(LastSampledPose, CurrentPose.LocalTransforms
						, LastUpdateDelta, SampledPoseVelocity, SampledPoseAngularVelocity);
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
				Inertialization.Advance(LastUpdateDelta);
			}
		}
		if ((bAirborneIntent == FALSE) && CurrentPose.bValid)
		{
			ApplyFootLocksToPose();
		}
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
			EAnimRootMotion::BlendPoseRootMotion(PreviousPose.RootMotion, CurrentPose.RootMotion
				, Alpha, OutPose.RootMotion);
			OutPose.bValid = TRUE;
		}
		else
		{
			OutPose.CopyFrom(CurrentPose);
		}
		if ((bApplyRootMotion != FALSE) && (bHasMotionReferenceDelta != FALSE)
			&& (MotionReferenceDeltaUpdateSerial == UpdateSerial)
			&& (MotionReferenceDeltaAppliedSerial != UpdateSerial) && (OutPose.bValid != FALSE))
		{
			const FAnimRootMotionDelta Composed = EAnimRootMotion::ComposeDeltas(
				MotionReferenceDelta, OutPose.RootMotion);
			OutPose.RootMotion = Composed;
			MotionReferenceDeltaAppliedSerial = UpdateSerial;
		}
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

	const ESkeletonAnimationClip* FAnimNode_GraphMotionMatching::GetRootMotionClip() const
	{
		if ((CurrentBindingIndex < 0) || (CurrentBindingIndex >= Animations.Num())
			|| (CurrentBindingIndex >= AnimationClipIndices.Num()) || (!Animations[CurrentBindingIndex]))
		{
			return nullptr;
		}
		return Animations[CurrentBindingIndex]->GetAnimationClip(AnimationClipIndices[CurrentBindingIndex]);
	}

	void FAnimNode_GraphMotionMatching::Stop()
	{
		CurrentPlayer.Reset();
		PreviousPlayer.Reset();
		CurrentPose.bValid = FALSE;
		PreviousPose.bValid = FALSE;
		SearchPose = FAnimPose();
		LastFootPositions.Empty();
		bHasLastFootPositions = FALSE;
		LastStateUpdateSerial = 0xFFFFFFFFu;
		bBlending = FALSE;
		BlendRemaining = 0.0f;
		ActiveBlendTime = 0.0f;
		CurrentFrameIndex = -1;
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
		bHasPreviousPoseRebase = FALSE;
		bHasMotionReferenceDelta = FALSE;
		MotionReferenceDelta = FAnimRootMotionDelta();
		PreviousPoseRebaseTransform = Matrix4x4::Identity();
	}

	void FAnimNode_GraphMotionMatching::SetPlayRate(FLOAT InPlayRate)
	{
		CurrentPlayer.SetPlayRate(InPlayRate);
	}

	void FAnimNode_GraphMotionMatching::SetPositionSeconds(FLOAT InPositionSeconds)
	{
		CurrentPlayer.SetPositionSeconds(InPositionSeconds);
		CurrentPose.RootMotion = FAnimRootMotionDelta();
		SearchPose = FAnimPose();
		SearchFootPositions.SetNum(0);
		SearchFootVelocities.SetNum(0);
		LastFootPositions.Empty();
		bHasLastFootPositions = FALSE;
		LastStateUpdateSerial = 0xFFFFFFFFu;
		bCommittedOneShot = FALSE;
		CommittedClipIndex = -1;
		CommittedRole = EMotionDatabaseClipRole::Auto;
		bForceSwitchAfterOneShot = FALSE;
		ResetFootTracking();
		Inertialization.Reset();
		bHasLastSampledPose = FALSE;
		LastSampledPose.SetNum(0);
		SampledPoseVelocity.SetNum(0);
		SampledPoseAngularVelocity.SetNum(0);
		bHasPreviousPoseRebase = FALSE;
		bHasMotionReferenceDelta = FALSE;
		MotionReferenceDelta = FAnimRootMotionDelta();
		PreviousPoseRebaseTransform = Matrix4x4::Identity();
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
		return ((FootPlacement.bFootPlacementEnabled != FALSE)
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
		OutSnapshot.bFootLockEnabled = FootPlacement.bFootLockEnabled;
		OutSnapshot.bFootLockOverridden = ((ExternalContext != nullptr)
			&& (ExternalContext->MotionMatchingFootLockWeightOverride >= 0.0f)) ? TRUE : FALSE;
		OutSnapshot.FootLockWeightSetting = ResolveFootLockWeightSetting();
		OutSnapshot.FootLockWeight[0] = FootPlacement.FootLocks[0].Weight;
		OutSnapshot.FootLockWeight[1] = FootPlacement.FootLocks[1].Weight;
		OutSnapshot.FootLockTargetError[0] = FootPlacement.FootLockTargetErrors[0];
		OutSnapshot.FootLockTargetError[1] = FootPlacement.FootLockTargetErrors[1];
		OutSnapshot.bInertializationEnabled = bInertializationEnabled;
		OutSnapshot.bInertializationActive = Inertialization.IsActive();
		OutSnapshot.InertializationAlpha = Inertialization.GetAlpha();
		OutSnapshot.bFootPlacementEnabled = FootPlacement.bFootPlacementEnabled;
		OutSnapshot.FootPlacementPelvisOffset = FootPlacement.PelvisOffsetSmoothed;
		OutSnapshot.FootRollWeightSetting = FootPlacement.FootRollWeight;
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
