#include <Animation/MotionMatching/MotionDatabase.h>

#include <RapidJson/Headers/JsonObject.h>

namespace PigeonEngine
{

	namespace
	{
		const CHAR* const MotionDatabaseClipRoleNames[] =
		{
			"Auto", "Locomotion", "Start", "Stop", "Transition", "Turn", "Crouch"
			, "Jump", "Fall", "Land", "CrouchEnter", "CrouchExit"
		};
		const CHAR* const MotionDatabaseStanceNames[] =
		{
			"Any", "Standing", "Crouching"
		};
		const CHAR* const MotionDatabaseSearchModeNames[] =
		{
			"Auto", "Linear", "KDTree"
		};

		struct FJsonObjectArrayGuard
		{
		public:
			explicit FJsonObjectArrayGuard(TArray<CJsonObject*>& InObjects) : Objects(InObjects) {}
			~FJsonObjectArrayGuard()
			{
				for (INT32 Index = 0; Index < Objects.Num(); Index++)
				{
					delete Objects[Index];
				}
				Objects.Empty();
			}
		private:
			TArray<CJsonObject*>& Objects;
		};
	}

	const CHAR* GetMotionDatabaseClipRoleName(EMotionDatabaseClipRole InRole)
	{
		const INT32 RoleIndex = static_cast<INT32>(InRole);
		if ((RoleIndex < 0) || (RoleIndex >= static_cast<INT32>(EMotionDatabaseClipRole::Count)))
		{
			return MotionDatabaseClipRoleNames[0];
		}
		return MotionDatabaseClipRoleNames[RoleIndex];
	}

	EMotionDatabaseClipRole ParseMotionDatabaseClipRole(const EString& InName)
	{
		for (INT32 RoleIndex = 0; RoleIndex < static_cast<INT32>(EMotionDatabaseClipRole::Count); RoleIndex++)
		{
			if (InName == EString(MotionDatabaseClipRoleNames[RoleIndex]))
			{
				return static_cast<EMotionDatabaseClipRole>(RoleIndex);
			}
		}
		return EMotionDatabaseClipRole::Auto;
	}

	BOOL32 IsMotionDatabaseOneShotRole(EMotionDatabaseClipRole InRole)
	{
		switch (InRole)
		{
		case EMotionDatabaseClipRole::Start:
		case EMotionDatabaseClipRole::Stop:
		case EMotionDatabaseClipRole::Transition:
		case EMotionDatabaseClipRole::Turn:
		case EMotionDatabaseClipRole::Jump:
		case EMotionDatabaseClipRole::Land:
		case EMotionDatabaseClipRole::CrouchEnter:
		case EMotionDatabaseClipRole::CrouchExit:
			return TRUE;
		default:
			return FALSE;
		}
	}

	BOOL32 IsMotionDatabaseOneShotClip(const FMotionDatabaseClip& InClip)
	{
		return ((IsMotionDatabaseOneShotRole(InClip.Role) != FALSE) || (InClip.bLoop == FALSE))
			? TRUE : FALSE;
	}

	const CHAR* GetMotionDatabaseStanceName(EMotionDatabaseStance InStance)
	{
		const INT32 StanceIndex = static_cast<INT32>(InStance);
		if ((StanceIndex < 0) || (StanceIndex >= static_cast<INT32>(EMotionDatabaseStance::Count)))
		{
			return MotionDatabaseStanceNames[0];
		}
		return MotionDatabaseStanceNames[StanceIndex];
	}

	EMotionDatabaseStance ParseMotionDatabaseStance(const EString& InName)
	{
		for (INT32 StanceIndex = 0; StanceIndex < static_cast<INT32>(EMotionDatabaseStance::Count); StanceIndex++)
		{
			if (InName == EString(MotionDatabaseStanceNames[StanceIndex]))
			{
				return static_cast<EMotionDatabaseStance>(StanceIndex);
			}
		}
		return EMotionDatabaseStance::Any;
	}

	const CHAR* GetMotionDatabaseSearchModeName(EMotionDatabaseSearchMode InMode)
	{
		const INT32 ModeIndex = static_cast<INT32>(InMode);
		if ((ModeIndex < 0) || (ModeIndex >= static_cast<INT32>(EMotionDatabaseSearchMode::Count)))
		{
			return MotionDatabaseSearchModeNames[0];
		}
		return MotionDatabaseSearchModeNames[ModeIndex];
	}

	EMotionDatabaseSearchMode ParseMotionDatabaseSearchMode(const EString& InName)
	{
		for (INT32 ModeIndex = 0; ModeIndex < static_cast<INT32>(EMotionDatabaseSearchMode::Count); ModeIndex++)
		{
			if (InName == EString(MotionDatabaseSearchModeNames[ModeIndex]))
			{
				return static_cast<EMotionDatabaseSearchMode>(ModeIndex);
			}
		}
		return EMotionDatabaseSearchMode::Auto;
	}

	EAnimMotionDatabase::EAnimMotionDatabase()
	{
		Reset();
	}

	EAnimMotionDatabase::~EAnimMotionDatabase()
	{
	}

	void EAnimMotionDatabase::Reset()
	{
		Name = EString();
		SkeletonName = EString();
		SampleRate = 30.0f;
		RootBone = EString(PE_TEXT("root"));
		FootBones.Empty();
		FootContactHeight = 5.0f;
		FootContactSpeed = 25.0f;
		FootContactUpAxis = Vector3::YVector();
		GroundAxisX = Vector3::XVector();
		// Ground axes must be perpendicular to the default +Y up axis. The old +Y default
		// made a fresh recipe fail its own ground-plane validation.
		GroundAxisY = Vector3::ZVector();
		TurnUpAxis = Vector3::Zero();
		FootLockBones.Empty();
		bFootLockEnabled = FALSE;
		FootLockWeight = 1.0f;
		FootLockBlendSeconds = 0.08f;
		bInertializationEnabled = FALSE;
		bFootPlacementEnabled = FALSE;
		FootGroundTraceDistance = 100.0f;
		FootGroundMaxStep = 15.0f;
		PelvisBone = EString(PE_TEXT("pelvis"));
		TurnBone = EString();
		FootPlacementMaxPelvisOffset = 25.0f;
		FootRollWeight = 0.0f;
		TrajectoryOffsets.Empty();
		PoseBones.Empty();
		PastOffsets.Empty();
		SearchMode = EMotionDatabaseSearchMode::Auto;
		Clips.Empty();
		Weights = FMotionDatabaseFeatureWeights();
		SourceJson = EString();
		BakedPayloadBytes.Empty();
	}

	BOOL32 EAnimMotionDatabase::IsResourceValid() const
	{
		return IsValid();
	}

	BOOL32 EAnimMotionDatabase::InitResource()
	{
		return IsValid();
	}

	void EAnimMotionDatabase::ReleaseResource()
	{
		Reset();
	}

	BOOL32 EAnimMotionDatabase::IsValid() const
	{
		auto IsFiniteVector = [](const Vector3& InValue) -> BOOL32
		{
			return ((EMath::IsFinite(InValue.x)) && (EMath::IsFinite(InValue.y))
				&& (EMath::IsFinite(InValue.z))) ? TRUE : FALSE;
		};
		auto IsFiniteWeight = [](FLOAT InValue) -> BOOL32
		{
			// Negative weights are a tuning problem reported by CollectValidationIssues and
			// clamped by the search; only non-finite values make the recipe unusable.
			return EMath::IsFinite(InValue);
		};
		if ((SkeletonName.Length() <= 0u) || (Clips.Num() <= 0) || (!EMath::IsFinite(SampleRate))
			|| (SampleRate <= 0.0f) || (TrajectoryOffsets.Num() != 3) || (FootBones.Num() > 2)
			|| (RootBone.Length() <= 0u))
		{
			return FALSE;
		}
		for (INT32 OffsetIndex = 0; OffsetIndex < TrajectoryOffsets.Num(); OffsetIndex++)
		{
			if ((!EMath::IsFinite(TrajectoryOffsets[OffsetIndex]))
				|| (TrajectoryOffsets[OffsetIndex] <= 0.0f)
				|| ((OffsetIndex > 0) && (TrajectoryOffsets[OffsetIndex] <= TrajectoryOffsets[OffsetIndex - 1])))
			{
				return FALSE;
			}
		}
		if ((!EMath::IsFinite(FootContactHeight)) || (FootContactHeight < 0.0f)
			|| (!EMath::IsFinite(FootContactSpeed)) || (FootContactSpeed < 0.0f)
			|| (!EMath::IsFinite(FootLockWeight)) || (!EMath::IsFinite(FootLockBlendSeconds))
			|| (FootLockBlendSeconds < 0.0f) || (!EMath::IsFinite(FootGroundTraceDistance))
			|| (FootGroundTraceDistance <= 0.0f) || (!EMath::IsFinite(FootGroundMaxStep))
			|| (FootGroundMaxStep < 0.0f) || (!EMath::IsFinite(FootPlacementMaxPelvisOffset))
			|| (FootPlacementMaxPelvisOffset < 0.0f) || (!EMath::IsFinite(FootRollWeight)))
		{
			return FALSE;
		}
		if ((!IsFiniteVector(FootContactUpAxis)) || (FootContactUpAxis.Length() <= 1.0e-4f)
			|| (!IsFiniteVector(GroundAxisX)) || (GroundAxisX.Length() <= 1.0e-4f)
			|| (!IsFiniteVector(GroundAxisY)) || (GroundAxisY.Length() <= 1.0e-4f)
			|| (!IsFiniteVector(TurnUpAxis)))
		{
			return FALSE;
		}
		if ((!IsFiniteWeight(Weights.RootVelocity)) || (!IsFiniteWeight(Weights.Trajectory))
			|| (!IsFiniteWeight(Weights.FootPosition)) || (!IsFiniteWeight(Weights.FootVelocity))
			|| (!IsFiniteWeight(Weights.TurnRate)) || (!IsFiniteWeight(Weights.OneShotEntry))
			|| (!IsFiniteWeight(Weights.Contact)) || (!IsFiniteWeight(Weights.Continuity))
			|| (!IsFiniteWeight(Weights.Facing)) || (!IsFiniteWeight(Weights.History))
			|| (!IsFiniteWeight(Weights.Pose)))
		{
			return FALSE;
		}
		if (static_cast<UINT32>(SearchMode) >= static_cast<UINT32>(EMotionDatabaseSearchMode::Count))
		{
			return FALSE;
		}
		for (INT32 OffsetIndex = 0; OffsetIndex < PastOffsets.Num(); OffsetIndex++)
		{
			if ((!EMath::IsFinite(PastOffsets[OffsetIndex])) || (PastOffsets[OffsetIndex] <= 0.0f)
				|| ((OffsetIndex > 0) && (PastOffsets[OffsetIndex] <= PastOffsets[OffsetIndex - 1])))
			{
				return FALSE;
			}
		}
		for (INT32 PoseIndex = 0; PoseIndex < PoseBones.Num(); PoseIndex++)
		{
			if ((PoseBones[PoseIndex].BoneName.Length() <= 0u)
				|| (!EMath::IsFinite(PoseBones[PoseIndex].Weight)) || (PoseBones[PoseIndex].Weight < 0.0f))
			{
				return FALSE;
			}
		}
		for (INT32 ClipIndex = 0; ClipIndex < Clips.Num(); ClipIndex++)
		{
			if ((Clips[ClipIndex].AnimationAssetName.Length() <= 0u)
				|| (Clips[ClipIndex].ClipName.Length() <= 0u)
				|| (static_cast<UINT32>(Clips[ClipIndex].Role) >= static_cast<UINT32>(EMotionDatabaseClipRole::Count))
				|| (static_cast<UINT32>(Clips[ClipIndex].Stance) >= static_cast<UINT32>(EMotionDatabaseStance::Count)))
			{
				return FALSE;
			}
		}
		return TRUE;
	}

	void EAnimMotionDatabase::CollectValidationIssues(TArray<FMotionDatabaseValidationIssue>& OutIssues) const
	{
		OutIssues.Empty();
		auto AddIssue = [&OutIssues](const EString& InField, const EString& InMessage, BOOL32 bInFatal) -> void
		{
			FMotionDatabaseValidationIssue Issue;
			Issue.Field = InField;
			Issue.Message = InMessage;
			Issue.bFatal = bInFatal;
			OutIssues.Add(Issue);
		};
		auto AddWeightIssue = [&AddIssue](const EString& InField, FLOAT InValue) -> void
		{
			if ((!EMath::IsFinite(InValue)) || (InValue < 0.0f))
			{
				AddIssue(InField, EString(PE_TEXT("weight must be finite and non-negative")), FALSE);
			}
		};

		if (SkeletonName.Length() <= 0u)
		{
			AddIssue(EString(PE_TEXT("Skeleton")), EString(PE_TEXT("skeleton name is empty")), TRUE);
		}
		if (RootBone.Length() <= 0u)
		{
			AddIssue(EString(PE_TEXT("RootBone")), EString(PE_TEXT("root bone name is empty")), TRUE);
		}
		if ((!EMath::IsFinite(SampleRate)) || (SampleRate <= 0.0f))
		{
			AddIssue(EString(PE_TEXT("SampleRate")), EString(PE_TEXT("sample rate must be positive")), TRUE);
		}
		else if (SampleRate > 240.0f)
		{
			AddIssue(EString(PE_TEXT("SampleRate")), EString(PE_TEXT("sample rate is unusually high")), FALSE);
		}
		if (TrajectoryOffsets.Num() != 3)
		{
			AddIssue(EString(PE_TEXT("TrajectoryOffsets")), EString(PE_TEXT("exactly three offsets are required")), TRUE);
		}
		for (INT32 OffsetIndex = 0; OffsetIndex < TrajectoryOffsets.Num(); OffsetIndex++)
		{
			if ((!EMath::IsFinite(TrajectoryOffsets[OffsetIndex]))
				|| (TrajectoryOffsets[OffsetIndex] <= 0.0f)
				|| ((OffsetIndex > 0) && (TrajectoryOffsets[OffsetIndex] <= TrajectoryOffsets[OffsetIndex - 1])))
			{
				AddIssue(EString(PE_TEXT("TrajectoryOffsets[")) + EString::FromInt(static_cast<UINT32>(OffsetIndex))
					+ EString(PE_TEXT("]")), EString(PE_TEXT("must be positive and strictly increasing")), TRUE);
			}
		}
		if (Clips.Num() <= 0)
		{
			AddIssue(EString(PE_TEXT("Clips")), EString(PE_TEXT("at least one clip is required")), TRUE);
		}
		if (FootBones.Num() > 2)
		{
			AddIssue(EString(PE_TEXT("FootBones")), EString(PE_TEXT("at most two foot bones are supported")), TRUE);
		}
		else if (FootBones.Num() <= 0)
		{
			AddIssue(EString(PE_TEXT("FootBones")), EString(PE_TEXT("no foot bones; foot features stay zero")), FALSE);
		}
		for (INT32 FootIndex = 0; FootIndex < FootBones.Num(); FootIndex++)
		{
			if (FootBones[FootIndex].Length() <= 0u)
			{
				AddIssue(EString(PE_TEXT("FootBones[")) + EString::FromInt(static_cast<UINT32>(FootIndex))
					+ EString(PE_TEXT("]")), EString(PE_TEXT("is empty")), FALSE);
			}
		}
		for (INT32 ClipIndex = 0; ClipIndex < Clips.Num(); ClipIndex++)
		{
			const FMotionDatabaseClip& Clip = Clips[ClipIndex];
			if ((Clip.AnimationAssetName.Length() <= 0u) || (Clip.ClipName.Length() <= 0u))
			{
				AddIssue(EString(PE_TEXT("Clips[")) + EString::FromInt(static_cast<UINT32>(ClipIndex))
					+ EString(PE_TEXT("]")), EString(PE_TEXT("has an empty animation or clip name")), TRUE);
				continue;
			}
			const BOOL32 bRoleNeedsOneShot = IsMotionDatabaseOneShotRole(Clip.Role);
			if ((bRoleNeedsOneShot != FALSE) && (Clip.bLoop != FALSE))
			{
				AddIssue(EString(PE_TEXT("Clips[")) + EString::FromInt(static_cast<UINT32>(ClipIndex))
					+ EString(PE_TEXT("].Role")), EString(PE_TEXT("role '"))
					+ EString(GetMotionDatabaseClipRoleName(Clip.Role))
					+ EString(PE_TEXT("' requires Loop=false")), FALSE);
			}
			const BOOL32 bRoleNeedsLoop = ((Clip.Role == EMotionDatabaseClipRole::Fall)
				|| (Clip.Role == EMotionDatabaseClipRole::Crouch)) ? TRUE : FALSE;
			if ((bRoleNeedsLoop != FALSE) && (Clip.bLoop == FALSE))
			{
				AddIssue(EString(PE_TEXT("Clips[")) + EString::FromInt(static_cast<UINT32>(ClipIndex))
					+ EString(PE_TEXT("].Role")), EString(PE_TEXT("role '"))
					+ EString(GetMotionDatabaseClipRoleName(Clip.Role))
					+ EString(PE_TEXT("' requires Loop=true")), FALSE);
			}
			for (INT32 PreviousIndex = 0; PreviousIndex < ClipIndex; PreviousIndex++)
			{
				if ((Clips[PreviousIndex].AnimationAssetName == Clip.AnimationAssetName)
					&& (Clips[PreviousIndex].ClipName == Clip.ClipName))
				{
					AddIssue(EString(PE_TEXT("Clips[")) + EString::FromInt(static_cast<UINT32>(ClipIndex))
						+ EString(PE_TEXT("]")), EString(PE_TEXT("duplicates an earlier clip")), FALSE);
					break;
				}
			}
		}

		AddWeightIssue(EString(PE_TEXT("Weights.RootVelocity")), Weights.RootVelocity);
		AddWeightIssue(EString(PE_TEXT("Weights.Trajectory")), Weights.Trajectory);
		AddWeightIssue(EString(PE_TEXT("Weights.FootPosition")), Weights.FootPosition);
		AddWeightIssue(EString(PE_TEXT("Weights.FootVelocity")), Weights.FootVelocity);
		AddWeightIssue(EString(PE_TEXT("Weights.TurnRate")), Weights.TurnRate);
		AddWeightIssue(EString(PE_TEXT("Weights.OneShotEntry")), Weights.OneShotEntry);
		AddWeightIssue(EString(PE_TEXT("Weights.Contact")), Weights.Contact);
		AddWeightIssue(EString(PE_TEXT("Weights.Continuity")), Weights.Continuity);
		AddWeightIssue(EString(PE_TEXT("Weights.Facing")), Weights.Facing);
		AddWeightIssue(EString(PE_TEXT("Weights.History")), Weights.History);
		AddWeightIssue(EString(PE_TEXT("Weights.Pose")), Weights.Pose);
		if (static_cast<UINT32>(SearchMode) >= static_cast<UINT32>(EMotionDatabaseSearchMode::Count))
		{
			AddIssue(EString(PE_TEXT("SearchMode")), EString(PE_TEXT("search mode is not Auto/Linear/KDTree")), TRUE);
		}
		for (INT32 OffsetIndex = 0; OffsetIndex < PastOffsets.Num(); OffsetIndex++)
		{
			if ((!EMath::IsFinite(PastOffsets[OffsetIndex])) || (PastOffsets[OffsetIndex] <= 0.0f)
				|| ((OffsetIndex > 0) && (PastOffsets[OffsetIndex] <= PastOffsets[OffsetIndex - 1])))
			{
				AddIssue(EString(PE_TEXT("PastOffsets[")) + EString::FromInt(static_cast<UINT32>(OffsetIndex))
					+ EString(PE_TEXT("]")), EString(PE_TEXT("must be positive and strictly increasing")), TRUE);
			}
		}
		for (INT32 PoseIndex = 0; PoseIndex < PoseBones.Num(); PoseIndex++)
		{
			if (PoseBones[PoseIndex].BoneName.Length() <= 0u)
			{
				AddIssue(EString(PE_TEXT("PoseBones[")) + EString::FromInt(static_cast<UINT32>(PoseIndex))
					+ EString(PE_TEXT("].BoneName")), EString(PE_TEXT("is empty")), TRUE);
			}
			if ((!EMath::IsFinite(PoseBones[PoseIndex].Weight)) || (PoseBones[PoseIndex].Weight < 0.0f))
			{
				AddIssue(EString(PE_TEXT("PoseBones[")) + EString::FromInt(static_cast<UINT32>(PoseIndex))
					+ EString(PE_TEXT("].Weight")), EString(PE_TEXT("weight must be finite and non-negative")), FALSE);
			}
		}
		if ((!EMath::IsFinite(FootContactHeight)) || (FootContactHeight < 0.0f))
		{
			AddIssue(EString(PE_TEXT("FootContactHeight")), EString(PE_TEXT("contact height must be finite and non-negative")), FALSE);
		}
		if ((!EMath::IsFinite(FootContactSpeed)) || (FootContactSpeed < 0.0f))
		{
			AddIssue(EString(PE_TEXT("FootContactSpeed")), EString(PE_TEXT("contact speed must be finite and non-negative")), FALSE);
		}
		if ((!EMath::IsFinite(FootContactUpAxis.x)) || (!EMath::IsFinite(FootContactUpAxis.y))
			|| (!EMath::IsFinite(FootContactUpAxis.z)) || (FootContactUpAxis.Length() <= 1.0e-4f))
		{
			AddIssue(EString(PE_TEXT("FootContactUpAxis")), EString(PE_TEXT("contact up axis must be a finite non-zero vector")), FALSE);
		}
		if ((!EMath::IsFinite(GroundAxisX.x)) || (!EMath::IsFinite(GroundAxisX.y))
			|| (!EMath::IsFinite(GroundAxisX.z)) || (GroundAxisX.Length() <= 1.0e-4f))
		{
			AddIssue(EString(PE_TEXT("GroundAxisX")), EString(PE_TEXT("ground X axis must be a finite non-zero vector")), FALSE);
		}
		if ((!EMath::IsFinite(GroundAxisY.x)) || (!EMath::IsFinite(GroundAxisY.y))
			|| (!EMath::IsFinite(GroundAxisY.z)) || (GroundAxisY.Length() <= 1.0e-4f))
		{
			AddIssue(EString(PE_TEXT("GroundAxisY")), EString(PE_TEXT("ground Y axis must be a finite non-zero vector")), FALSE);
		}
		if ((GroundAxisX.Length() > 1.0e-4f) && (GroundAxisY.Length() > 1.0e-4f))
		{
			const Vector3 NormalizedX = Vector3::Normalize(GroundAxisX);
			const Vector3 NormalizedY = Vector3::Normalize(GroundAxisY);
			if (EMath::Abs(Vector3::Dot(NormalizedX, NormalizedY)) > 1.0e-3f)
			{
				AddIssue(EString(PE_TEXT("GroundAxisX/Y")), EString(PE_TEXT("ground axes must be perpendicular")), FALSE);
			}
			const Vector3 Up = ((FootContactUpAxis.Length() > 1.0e-4f)
				? Vector3::Normalize(FootContactUpAxis) : Vector3::YVector());
			if ((EMath::Abs(Vector3::Dot(NormalizedX, Up)) > 1.0e-3f)
				|| (EMath::Abs(Vector3::Dot(NormalizedY, Up)) > 1.0e-3f))
			{
				AddIssue(EString(PE_TEXT("GroundAxisX/Y")), EString(PE_TEXT("ground axes must be perpendicular to FootContactUpAxis")), FALSE);
			}
		}
		if ((TurnUpAxis.Length() > 1.0e-4f)
			&& ((!EMath::IsFinite(TurnUpAxis.x)) || (!EMath::IsFinite(TurnUpAxis.y))
				|| (!EMath::IsFinite(TurnUpAxis.z))))
		{
			AddIssue(EString(PE_TEXT("TurnUpAxis")), EString(PE_TEXT("turn up axis must be finite")), FALSE);
		}
		if ((!EMath::IsFinite(FootLockWeight)) || (FootLockWeight < 0.0f) || (FootLockWeight > 1.0f))
		{
			AddIssue(EString(PE_TEXT("FootLockWeight")), EString(PE_TEXT("foot lock weight must be in [0, 1]")), FALSE);
		}
		if ((!EMath::IsFinite(FootLockBlendSeconds)) || (FootLockBlendSeconds < 0.0f))
		{
			AddIssue(EString(PE_TEXT("FootLockBlendSeconds")), EString(PE_TEXT("foot lock blend must be finite and non-negative")), FALSE);
		}
		if (FootLockBones.Num() > 2)
		{
			AddIssue(EString(PE_TEXT("FootLockBones")), EString(PE_TEXT("at most two foot lock bones are supported")), FALSE);
		}
		for (INT32 FootIndex = 0; FootIndex < FootLockBones.Num(); FootIndex++)
		{
			if (FootLockBones[FootIndex].Length() <= 0u)
			{
				AddIssue(EString(PE_TEXT("FootLockBones[")) + EString::FromInt(static_cast<UINT32>(FootIndex))
					+ EString(PE_TEXT("]")), EString(PE_TEXT("is empty")), FALSE);
			}
		}
		if ((bFootLockEnabled != FALSE) && (FootBones.Num() <= 0))
		{
			AddIssue(EString(PE_TEXT("FootLockEnabled")), EString(PE_TEXT("foot lock requires foot contact bones")), FALSE);
		}
		if (bFootPlacementEnabled != FALSE)
		{
			if (bFootLockEnabled == FALSE)
			{
				AddIssue(EString(PE_TEXT("FootPlacementEnabled")), EString(PE_TEXT("foot placement requires foot lock")), FALSE);
			}
			if (FootBones.Num() <= 0)
			{
				AddIssue(EString(PE_TEXT("FootPlacementEnabled")), EString(PE_TEXT("foot placement requires foot contact bones")), FALSE);
			}
			if ((!EMath::IsFinite(FootGroundTraceDistance)) || (FootGroundTraceDistance <= 0.0f))
			{
				AddIssue(EString(PE_TEXT("FootGroundTraceDistance")), EString(PE_TEXT("trace distance must be positive")), FALSE);
			}
			if ((!EMath::IsFinite(FootGroundMaxStep)) || (FootGroundMaxStep < 0.0f))
			{
				AddIssue(EString(PE_TEXT("FootGroundMaxStep")), EString(PE_TEXT("max step must be non-negative")), FALSE);
			}
			if ((!EMath::IsFinite(FootPlacementMaxPelvisOffset)) || (FootPlacementMaxPelvisOffset < 0.0f))
			{
				AddIssue(EString(PE_TEXT("FootPlacementMaxPelvisOffset")), EString(PE_TEXT("pelvis offset must be non-negative")), FALSE);
			}
			if ((!EMath::IsFinite(FootRollWeight)) || (FootRollWeight < 0.0f) || (FootRollWeight > 1.0f))
			{
				AddIssue(EString(PE_TEXT("FootRollWeight")), EString(PE_TEXT("foot roll weight must be in [0, 1]")), FALSE);
			}
			if (PelvisBone.Length() <= 0u)
			{
				AddIssue(EString(PE_TEXT("PelvisBone")), EString(PE_TEXT("pelvis bone name is empty")), FALSE);
			}
		}
		if (((Weights.FootPosition > 0.0f) || (Weights.FootVelocity > 0.0f) || (Weights.Contact > 0.0f))
			&& (FootBones.Num() <= 0))
		{
			AddIssue(EString(PE_TEXT("Weights")), EString(PE_TEXT("foot or contact weight is enabled without foot bones")), FALSE);
		}
	}

	EAnimMotionDatabase* BuildTransientMotionDatabase(const EString& InJsonText, EString& OutError)
	{
		OutError = EString();
		if (InJsonText.Length() <= 0u)
		{
			OutError = EString("Motion database JSON is empty.");
			return nullptr;
		}
		CJsonObject Root(*InJsonText);
		if (!Root.IsValid())
		{
			OutError = EString("Motion database JSON is not a valid object.");
			return nullptr;
		}

		EAnimMotionDatabase* Database = new EAnimMotionDatabase();
		Database->SourceJson = InJsonText;
		Root.GetStringField(PE_TEXT("Name"), Database->Name);
		Root.GetStringField(PE_TEXT("Skeleton"), Database->SkeletonName);
		Root.GetStringField(PE_TEXT("RootBone"), Database->RootBone);
		if (Database->RootBone.Length() <= 0u)
		{
			Database->RootBone = EString(PE_TEXT("root"));
		}
		FLOAT SampleRate = 30.0f;
		if (Root.GetFloatField(PE_TEXT("SampleRate"), SampleRate))
		{
			Database->SampleRate = SampleRate;
		}

		TArray<EString> FootBones;
		if (Root.GetStringArrayField(PE_TEXT("FootBones"), FootBones))
		{
			// An explicit empty array means "this rig has no foot bones" (foot features stay
			// zero); only a missing key gets the authored default names.
			Database->FootBones = FootBones;
		}
		else
		{
			Database->FootBones.Add(EString(PE_TEXT("foot_l")));
			Database->FootBones.Add(EString(PE_TEXT("foot_r")));
		}
		FLOAT FootContactHeight = Database->FootContactHeight;
		if (Root.GetFloatField(PE_TEXT("FootContactHeight"), FootContactHeight))
		{
			Database->FootContactHeight = EMath::Max(FootContactHeight, 0.0f);
		}
		FLOAT FootContactSpeed = Database->FootContactSpeed;
		if (Root.GetFloatField(PE_TEXT("FootContactSpeed"), FootContactSpeed))
		{
			Database->FootContactSpeed = EMath::Max(FootContactSpeed, 0.0f);
		}
		TArray<FLOAT> FootContactUpAxis;
		if (Root.GetFloatArrayField(PE_TEXT("FootContactUpAxis"), FootContactUpAxis)
			&& (FootContactUpAxis.Num() == 3))
		{
			const Vector3 Axis(FootContactUpAxis[0], FootContactUpAxis[1], FootContactUpAxis[2]);
			if (Axis.Length() > 1.0e-4f)
			{
				Database->FootContactUpAxis = Vector3::Normalize(Axis);
			}
		}
		TArray<FLOAT> GroundAxisX;
		if (Root.GetFloatArrayField(PE_TEXT("GroundAxisX"), GroundAxisX)
			&& (GroundAxisX.Num() == 3))
		{
			const Vector3 Axis(GroundAxisX[0], GroundAxisX[1], GroundAxisX[2]);
			if (Axis.Length() > 1.0e-4f)
			{
				Database->GroundAxisX = Vector3::Normalize(Axis);
			}
		}
		TArray<FLOAT> GroundAxisY;
		if (Root.GetFloatArrayField(PE_TEXT("GroundAxisY"), GroundAxisY)
			&& (GroundAxisY.Num() == 3))
		{
			const Vector3 Axis(GroundAxisY[0], GroundAxisY[1], GroundAxisY[2]);
			if (Axis.Length() > 1.0e-4f)
			{
				Database->GroundAxisY = Vector3::Normalize(Axis);
			}
		}
		TArray<FLOAT> TurnUpAxis;
		if (Root.GetFloatArrayField(PE_TEXT("TurnUpAxis"), TurnUpAxis)
			&& (TurnUpAxis.Num() == 3))
		{
			const Vector3 Axis(TurnUpAxis[0], TurnUpAxis[1], TurnUpAxis[2]);
			if (Axis.Length() > 1.0e-4f)
			{
				Database->TurnUpAxis = Vector3::Normalize(Axis);
			}
		}
		TArray<EString> FootLockBones;
		if (Root.GetStringArrayField(PE_TEXT("FootLockBones"), FootLockBones))
		{
			Database->FootLockBones = FootLockBones;
		}
		Root.GetBoolField(PE_TEXT("FootLockEnabled"), Database->bFootLockEnabled);
		FLOAT FootLockWeight = Database->FootLockWeight;
		if (Root.GetFloatField(PE_TEXT("FootLockWeight"), FootLockWeight))
		{
			Database->FootLockWeight = EMath::Clamp(FootLockWeight, 0.0f, 1.0f);
		}
		FLOAT FootLockBlendSeconds = Database->FootLockBlendSeconds;
		if (Root.GetFloatField(PE_TEXT("FootLockBlendSeconds"), FootLockBlendSeconds))
		{
			Database->FootLockBlendSeconds = EMath::Max(FootLockBlendSeconds, 0.0f);
		}
		Root.GetBoolField(PE_TEXT("Inertialization"), Database->bInertializationEnabled);
		Root.GetBoolField(PE_TEXT("FootPlacementEnabled"), Database->bFootPlacementEnabled);
		FLOAT FootGroundTraceDistance = Database->FootGroundTraceDistance;
		if (Root.GetFloatField(PE_TEXT("FootGroundTraceDistance"), FootGroundTraceDistance))
		{
			Database->FootGroundTraceDistance = EMath::Max(FootGroundTraceDistance, 1.0f);
		}
		FLOAT FootGroundMaxStep = Database->FootGroundMaxStep;
		if (Root.GetFloatField(PE_TEXT("FootGroundMaxStep"), FootGroundMaxStep))
		{
			Database->FootGroundMaxStep = EMath::Max(FootGroundMaxStep, 0.0f);
		}
		Root.GetStringField(PE_TEXT("PelvisBone"), Database->PelvisBone);
		if (Database->PelvisBone.Length() <= 0u)
		{
			Database->PelvisBone = EString(PE_TEXT("pelvis"));
		}
		Root.GetStringField(PE_TEXT("TurnBone"), Database->TurnBone);
		FLOAT FootPlacementMaxPelvisOffset = Database->FootPlacementMaxPelvisOffset;
		if (Root.GetFloatField(PE_TEXT("FootPlacementMaxPelvisOffset"), FootPlacementMaxPelvisOffset))
		{
			Database->FootPlacementMaxPelvisOffset = EMath::Max(FootPlacementMaxPelvisOffset, 0.0f);
		}
		FLOAT FootRollWeight = Database->FootRollWeight;
		if (Root.GetFloatField(PE_TEXT("FootRollWeight"), FootRollWeight))
		{
			Database->FootRollWeight = EMath::Clamp(FootRollWeight, 0.0f, 1.0f);
		}

		TArray<FLOAT> Offsets;
		if (Root.GetFloatArrayField(PE_TEXT("TrajectoryOffsets"), Offsets))
		{
			// Keep an explicit empty/wrong-length array so IsValid rejects the recipe instead
			// of silently replacing authored data with defaults.
			Database->TrajectoryOffsets = Offsets;
		}
		else
		{
			Database->TrajectoryOffsets.Add(0.2f);
			Database->TrajectoryOffsets.Add(0.4f);
			Database->TrajectoryOffsets.Add(0.6f);
		}

		CJsonObject WeightsObject;
		if (Root.GetObjectField(PE_TEXT("Weights"), WeightsObject))
		{
			WeightsObject.GetFloatField(PE_TEXT("RootVelocity"), Database->Weights.RootVelocity);
			WeightsObject.GetFloatField(PE_TEXT("Trajectory"), Database->Weights.Trajectory);
			WeightsObject.GetFloatField(PE_TEXT("FootPosition"), Database->Weights.FootPosition);
			WeightsObject.GetFloatField(PE_TEXT("FootVelocity"), Database->Weights.FootVelocity);
			WeightsObject.GetFloatField(PE_TEXT("TurnRate"), Database->Weights.TurnRate);
			WeightsObject.GetFloatField(PE_TEXT("OneShotEntry"), Database->Weights.OneShotEntry);
			WeightsObject.GetFloatField(PE_TEXT("Contact"), Database->Weights.Contact);
			WeightsObject.GetFloatField(PE_TEXT("Continuity"), Database->Weights.Continuity);
			WeightsObject.GetFloatField(PE_TEXT("Facing"), Database->Weights.Facing);
			WeightsObject.GetFloatField(PE_TEXT("History"), Database->Weights.History);
			WeightsObject.GetFloatField(PE_TEXT("Pose"), Database->Weights.Pose);
		}

		TArray<FLOAT> PastOffsets;
		if (Root.GetFloatArrayField(PE_TEXT("PastOffsets"), PastOffsets))
		{
			Database->PastOffsets = PastOffsets;
		}
		TArray<CJsonObject*> PoseBoneObjects;
		if (Root.GetObjectArrayField(PE_TEXT("PoseBones"), PoseBoneObjects))
		{
			FJsonObjectArrayGuard PoseBoneGuard(PoseBoneObjects);
			for (INT32 PoseIndex = 0; PoseIndex < PoseBoneObjects.Num(); PoseIndex++)
			{
				CJsonObject* PoseObject = PoseBoneObjects[PoseIndex];
				if (!PoseObject)
				{
					continue;
				}
				FMotionDatabasePoseBone PoseBone;
				PoseObject->GetStringField(PE_TEXT("Bone"), PoseBone.BoneName);
				PoseBone.Weight = 1.0f;
				PoseObject->GetFloatField(PE_TEXT("Weight"), PoseBone.Weight);
				Database->PoseBones.Add(PoseBone);
			}
		}
		else
		{
			TArray<EString> PoseBoneNames;
			if (Root.GetStringArrayField(PE_TEXT("PoseBones"), PoseBoneNames))
			{
				for (INT32 PoseIndex = 0; PoseIndex < PoseBoneNames.Num(); PoseIndex++)
				{
					FMotionDatabasePoseBone PoseBone;
					PoseBone.BoneName = PoseBoneNames[PoseIndex];
					Database->PoseBones.Add(PoseBone);
				}
			}
		}
		EString SearchModeName;
		if (Root.GetStringField(PE_TEXT("SearchMode"), SearchModeName))
		{
			Database->SearchMode = ParseMotionDatabaseSearchMode(SearchModeName);
		}

		TArray<CJsonObject*> ClipObjects;
		if (!Root.GetObjectArrayField(PE_TEXT("Clips"), ClipObjects))
		{
			OutError = EString("Motion database JSON has no clips array.");
			delete Database;
			return nullptr;
		}
		FJsonObjectArrayGuard ClipGuard(ClipObjects);
		for (INT32 ClipIndex = 0; ClipIndex < ClipObjects.Num(); ClipIndex++)
		{
			CJsonObject* ClipObject = ClipObjects[ClipIndex];
			if (!ClipObject)
			{
				continue;
			}
			FMotionDatabaseClip Clip;
			ClipObject->GetStringField(PE_TEXT("Animation"), Clip.AnimationAssetName);
			ClipObject->GetStringField(PE_TEXT("Clip"), Clip.ClipName);
			ClipObject->GetBoolField(PE_TEXT("Loop"), Clip.bLoop);
			EString RoleName;
			ClipObject->GetStringField(PE_TEXT("Role"), RoleName);
			Clip.Role = ParseMotionDatabaseClipRole(RoleName);
			EString StanceName;
			ClipObject->GetStringField(PE_TEXT("Stance"), StanceName);
			Clip.Stance = ParseMotionDatabaseStance(StanceName);
			if ((Clip.ClipName.Length() <= 0u) && (Clip.AnimationAssetName.Length() > 0u))
			{
				Clip.ClipName = Clip.AnimationAssetName;
			}
			Database->Clips.Add(Clip);
		}

		if (!Database->IsValid())
		{
			OutError = EString("Motion database recipe is invalid: skeleton, clips, sample rate, bones or trajectory offsets.");
			delete Database;
			return nullptr;
		}
		return Database;
	}

}
