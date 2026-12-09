#include <Animation/MotionMatching/MotionDatabaseBake.h>

#include <Animation/Core/AnimationBakeHash.h>
#include <Animation/MotionMatching/MotionDatabase.h>
#include <Animation/Core/AnimationPoseMath.h>
#include <Animation/Runtime/AnimationClipPlayer.h>
#include <Animation/Core/SkeletonBinding.h>
#include <Animation/Core/AnimationPose.h>
#include <Development/EditorLogManager.h>

#include <AnimationAsset/AnimationAsset.h>
#include <chrono>
#include <cstddef>
#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{

	namespace
	{
		INT32 ClampFrameIndex(INT32 InIndex, INT32 InFrameNum)
		{
			if (InFrameNum <= 0)
			{
				return 0;
			}
			return EMath::Clamp(InIndex, 0, InFrameNum - 1);
		}

		INT32 FindBoneIndex(const ESkeleton& InSkeleton, const EString& InName)
		{
			if (InName.Length() <= 0u)
			{
				return -1;
			}
			const USHORT* BoneIndex = InSkeleton.GetBoneMapping().FindValueAsPtr(InName);
			return (BoneIndex ? static_cast<INT32>(*BoneIndex) : -1);
		}

		FLOAT ResolveYawRate(const Quaternion& InFrom, const Quaternion& InTo
			, const Vector3& InUpAxis, FLOAT InSampleRate)
		{
			Quaternion Delta = Quaternion::Normalize(
				Quaternion::MultiplyQuaternion(InTo, Quaternion::Inverse(InFrom)));
			// q and -q describe the same rotation; without a hemisphere guard atan2 sees the
			// opposite signed short arc (a right turn can report as a large left turn).
			if (Delta.w < 0.0f)
			{
				Delta = Quaternion(-Delta.x, -Delta.y, -Delta.z, -Delta.w);
			}
			const FLOAT SinHalf = (Delta.x * InUpAxis.x) + (Delta.y * InUpAxis.y)
				+ (Delta.z * InUpAxis.z);
			// Degrees/second keeps the yaw cost on the same scale as the cm/s root features.
			return EMath::RadiansToDegrees(
				(2.0f * EMath::Atan2(SinHalf, Delta.w)) * InSampleRate);
		}
	}

	void ClassifyFootContacts(const TArray<Vector3>& InLeftFootPositions
		, const TArray<Vector3>& InRightFootPositions
		, const Vector3& InUpAxis, FLOAT InSampleRate
		, FLOAT InHeightThreshold, FLOAT InSpeedThreshold
		, TArray<FMotionDatabaseFootContact>& OutContacts)
	{
		const INT32 FrameNum = EMath::Max(InLeftFootPositions.Num(), InRightFootPositions.Num());
		OutContacts.SetNum(FrameNum);
		for (INT32 FrameIndex = 0; FrameIndex < FrameNum; FrameIndex++)
		{
			OutContacts[FrameIndex] = FMotionDatabaseFootContact();
		}
		if ((FrameNum <= 0) || (InSampleRate <= 0.0f))
		{
			return;
		}

		const INT32 MinContactFrames = EMath::Max(2, static_cast<INT32>(0.05f * InSampleRate + 0.5f));
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			const TArray<Vector3>& Positions = ((FootIndex == 0) ? InLeftFootPositions : InRightFootPositions);
			if (Positions.Num() <= 0)
			{
				continue;
			}
			FLOAT MinHeight = FLT_MAX;
			for (INT32 FrameIndex = 0; FrameIndex < Positions.Num(); FrameIndex++)
			{
				MinHeight = EMath::Min(MinHeight, Vector3::Dot(Positions[FrameIndex], InUpAxis));
			}
			const FLOAT HeightLimit = MinHeight + EMath::Max(InHeightThreshold, 0.0f);
			TArray<BOOL32> ContactCandidate;
			ContactCandidate.SetNum(Positions.Num());
			for (INT32 FrameIndex = 0; FrameIndex < Positions.Num(); FrameIndex++)
			{
				ContactCandidate[FrameIndex] = FALSE;
				if (Vector3::Dot(Positions[FrameIndex], InUpAxis) > HeightLimit)
				{
					continue;
				}
				const INT32 PreviousFrame = EMath::Max(FrameIndex - 1, 0);
				const INT32 NextFrame = EMath::Min(FrameIndex + 1, Positions.Num() - 1);
				const FLOAT StepSeconds = static_cast<FLOAT>(NextFrame - PreviousFrame) / InSampleRate;
				if (StepSeconds <= 1.0e-6f)
				{
					continue;
				}
				// Root-motion clips are the supported case: a planted foot stays still in world
				// space, so speed in the plane perpendicular to UpAxis is the reliable stance
				// signal. In-place clips move the foot backward under a fixed root and
				// intentionally report no contact here.
				Vector3 Delta = Positions[NextFrame] - Positions[PreviousFrame];
				Delta = Delta - InUpAxis * Vector3::Dot(Delta, InUpAxis);
				const FLOAT HorizontalSpeed = Delta.Length() / StepSeconds;
				ContactCandidate[FrameIndex] = (HorizontalSpeed <= EMath::Max(InSpeedThreshold, 0.0f)) ? TRUE : FALSE;
			}

			INT32 RunStart = 0;
			while (RunStart < ContactCandidate.Num())
			{
				while ((RunStart < ContactCandidate.Num()) && (ContactCandidate[RunStart] == FALSE))
				{
					RunStart++;
				}
				INT32 RunEnd = RunStart;
				while ((RunEnd < ContactCandidate.Num()) && (ContactCandidate[RunEnd] != FALSE))
				{
					RunEnd++;
				}
				const INT32 RunLength = RunEnd - RunStart;
				if (RunLength >= MinContactFrames)
				{
					const UINT8 FootBit = static_cast<UINT8>((FootIndex == 0) ? 1u : 2u);
					for (INT32 FrameIndex = RunStart; FrameIndex < RunEnd; FrameIndex++)
					{
						OutContacts[FrameIndex].Mask |= FootBit;
						const FLOAT Phase = ((RunLength > 1)
							? (static_cast<FLOAT>(FrameIndex - RunStart) / static_cast<FLOAT>(RunLength - 1))
							: 0.5f);
						OutContacts[FrameIndex].Phase[FootIndex] = EMath::Clamp(Phase, 0.0f, 1.0f);
					}
				}
				RunStart = RunEnd;
			}
		}
	}

	UINT64 ComputeMotionDatabaseBakeFingerprint(const EAnimMotionDatabase& InDatabase
		, const ESkeleton& InSkeleton, const TArray<const ESkeletonAnimation*>& InAnimations)
	{
		using namespace EAnimationBakeHash;
		UINT64 Hash = OffsetBasis;
		HashString(Hash, InDatabase.SourceJson);
		HashString(Hash, InDatabase.Name);
		HashString(Hash, InDatabase.SkeletonName);
		HashString(Hash, InDatabase.RootBone);
		HashFloat(Hash, InDatabase.SampleRate);
		HashU64(Hash, static_cast<UINT64>(reinterpret_cast<size_t>(&InSkeleton)));
		HashU32(Hash, static_cast<UINT32>(InSkeleton.GetBoneCount()));
		HashU32(Hash, static_cast<UINT32>(InAnimations.Num()));
		for (INT32 ClipIndex = 0; ClipIndex < InAnimations.Num(); ClipIndex++)
		{
			const ESkeletonAnimation* Animation = InAnimations[ClipIndex];
			HashU64(Hash, static_cast<UINT64>(reinterpret_cast<size_t>(Animation)));
			if (ClipIndex < InDatabase.Clips.Num())
			{
				const FMotionDatabaseClip& DatabaseClip = InDatabase.Clips[ClipIndex];
				HashString(Hash, DatabaseClip.AnimationAssetName);
				HashString(Hash, DatabaseClip.ClipName);
				if (Animation)
				{
					HashString(Hash, Animation->GetAnimationName());
					const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(DatabaseClip.ClipName);
					HashU32(Hash, (Clip ? 1u : 0u));
					if (Clip)
					{
						HashU64(Hash, Clip->ClipId);
						HashFloat(Hash, Clip->Duration);
						HashFloat(Hash, Clip->TicksPerSecond);
						HashU32(Hash, static_cast<UINT32>(Clip->AnimationCurves.Num()));
					}
				}
			}
		}
		return Hash;
	}

	BOOL32 FAnimMotionDatabaseBaker::Bake(const EAnimMotionDatabase& InDatabase, const ESkeleton& InSkeleton
		, const TArray<const ESkeletonAnimation*>& InAnimations
		, FMotionDatabaseBakedData& OutData, EString& OutError)
	{
		OutData = FMotionDatabaseBakedData();
		OutError = EString();
		const std::chrono::steady_clock::time_point BakeStart = std::chrono::steady_clock::now();
		if ((!InDatabase.IsValid()) || (InAnimations.Num() != InDatabase.Clips.Num()))
		{
			OutError = EString("Motion database bake input is invalid.");
			return FALSE;
		}
		const INT32 RootBoneIndex = FindBoneIndex(InSkeleton, InDatabase.RootBone);
		if (RootBoneIndex < 0)
		{
			OutError = EString("Motion database root bone is missing: ") + InDatabase.RootBone;
			return FALSE;
		}
		INT32 FootBoneIndices[2] = { -1, -1 };
		for (INT32 FootIndex = 0; (FootIndex < 2) && (FootIndex < InDatabase.FootBones.Num()); FootIndex++)
		{
			FootBoneIndices[FootIndex] = FindBoneIndex(InSkeleton, InDatabase.FootBones[FootIndex]);
		}
		// Body yaw rate drives turn selection. A recipe can name the bone that carries the turn
		// (root for root-driven pivots); otherwise the pelvis is used, with root as the fallback.
		const EString& TurnBoneName = ((InDatabase.TurnBone.Length() > 0u)
			? InDatabase.TurnBone : InDatabase.PelvisBone);
		INT32 TurnBoneIndex = FindBoneIndex(InSkeleton, TurnBoneName);
		if (TurnBoneIndex < 0)
		{
			TurnBoneIndex = RootBoneIndex;
		}
		Vector3 TurnUpAxis = InDatabase.TurnUpAxis;
		if (TurnUpAxis.Length() <= 1.0e-4f)
		{
			TurnUpAxis = InDatabase.FootContactUpAxis;
		}
		if (TurnUpAxis.Length() <= 1.0e-4f)
		{
			TurnUpAxis = Vector3::YVector();
		}
		else
		{
			TurnUpAxis = Vector3::Normalize(TurnUpAxis);
		}
		const Vector3 GroundAxisX = ((InDatabase.GroundAxisX.Length() > 1.0e-4f)
			? Vector3::Normalize(InDatabase.GroundAxisX) : Vector3::XVector());
		const Vector3 GroundAxisY = ((InDatabase.GroundAxisY.Length() > 1.0e-4f)
			? Vector3::Normalize(InDatabase.GroundAxisY) : Vector3::YVector());
		if ((FootBoneIndices[0] < 0) && (FootBoneIndices[1] < 0))
		{
			PE_LOG_WARN(EString("Motion database '") + InDatabase.Name
				+ EString("' has no matching foot bones; foot features stay zero."));
		}

		const FLOAT SampleRate = EMath::Max(InDatabase.SampleRate, 1.0f);
		const INT32 FeatureNum = MotionDatabaseFeatureNum;
		OutData.FeatureNum = FeatureNum;

		for (INT32 DatabaseClipIndex = 0; DatabaseClipIndex < InDatabase.Clips.Num(); DatabaseClipIndex++)
		{
			const FMotionDatabaseClip& DatabaseClip = InDatabase.Clips[DatabaseClipIndex];
			const ESkeletonAnimation* Animation = InAnimations[DatabaseClipIndex];
			if (!Animation)
			{
				OutError = EString("Motion database animation is not loaded: ") + DatabaseClip.AnimationAssetName;
				return FALSE;
			}
			const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(DatabaseClip.ClipName);
			if (!Clip)
			{
				OutError = EString("Motion database clip is missing: ") + DatabaseClip.ClipName;
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&InSkeleton, Animation))
			{
				OutError = EString("Motion database clip could not bind: ") + DatabaseClip.ClipName;
				return FALSE;
			}
			INT32 ClipIndex = -1;
			if (!Animation->GetAnimationClipMapping().FindValue(DatabaseClip.ClipName, ClipIndex))
			{
				OutError = EString("Motion database clip index is missing: ") + DatabaseClip.ClipName;
				return FALSE;
			}
			EAnimationClipPlayer Player;
			Player.SetClip(Clip, ClipIndex);
			Player.SetLoopMode(ANIMATION_LOOP_REPEAT);
			Player.Play();

			const FLOAT DurationSeconds = ((Clip->TicksPerSecond > 0.0f)
				? (Clip->Duration / Clip->TicksPerSecond) : Clip->Duration);
			const FLOAT Duration = EMath::Max(DurationSeconds, 1.0f / SampleRate);
			const INT32 FrameNum = EMath::Max(1, static_cast<INT32>(Duration * SampleRate));
			TArray<Vector3> RootPositions;
			TArray<Vector3> FootPositions[2];
			TArray<Quaternion> BodyRotations;
			RootPositions.SetNum(FrameNum);
			FootPositions[0].SetNum(FrameNum);
			FootPositions[1].SetNum(FrameNum);
			BodyRotations.SetNum(FrameNum);
			FAnimPose Pose;
			for (INT32 FrameIndex = 0; FrameIndex < FrameNum; FrameIndex++)
			{
				const FLOAT Time = static_cast<FLOAT>(FrameIndex) / SampleRate;
				Player.SetPositionSeconds(Time);
				Pose.ResetToDefault(InSkeleton);
				if (!Player.Evaluate(Binding, Pose))
				{
					OutError = EString("Motion database sampling failed: ") + DatabaseClip.ClipName;
					return FALSE;
				}
				RootPositions[FrameIndex] = EAnimPoseMath::GetBoneComponentPosition(
					InSkeleton, Pose.LocalTransforms, RootBoneIndex);
				BodyRotations[FrameIndex] = EAnimPoseMath::GetBoneComponentRotation(
					InSkeleton, Pose.LocalTransforms, TurnBoneIndex);
				for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
				{
					FootPositions[FootIndex][FrameIndex] = ((FootBoneIndices[FootIndex] >= 0)
						? EAnimPoseMath::GetBoneComponentPosition(InSkeleton, Pose.LocalTransforms
							, FootBoneIndices[FootIndex]) : RootPositions[FrameIndex]);
				}
			}
			TArray<FMotionDatabaseFootContact> Contacts;
			ClassifyFootContacts(FootPositions[0], FootPositions[1]
				, InDatabase.FootContactUpAxis, SampleRate
				, InDatabase.FootContactHeight, InDatabase.FootContactSpeed, Contacts);

			const UINT32 ClipFeatureBase = static_cast<UINT32>(OutData.Features.Num());
			const INT32 ClipFrameBase = OutData.Frames.Num();
			OutData.Features.SetNum(static_cast<INT32>(ClipFeatureBase)
				+ FrameNum * FeatureNum);
			OutData.ClipDurations.Add(Duration);
			// A whole-clip average identifies the clip's turning intent even when the authored
			// rotation happens late in the clip (directional run turns start almost straight and pivot
			// near the end). Per-frame yaw would make their first frames look like a forward loop.
			const FLOAT ClipTurnRate = ((FrameNum > 1)
				? ResolveYawRate(BodyRotations[0], BodyRotations[FrameNum - 1], TurnUpAxis
					, SampleRate / static_cast<FLOAT>(FrameNum - 1))
				: 0.0f);
			for (INT32 FrameIndex = 0; FrameIndex < FrameNum; FrameIndex++)
			{
				FMotionDatabaseFrame Frame;
				Frame.AnimationAssetName = DatabaseClip.AnimationAssetName;
				Frame.ClipName = DatabaseClip.ClipName;
				Frame.ClipId = Clip->ClipId;
				Frame.ClipIndex = DatabaseClipIndex;
				Frame.Time = static_cast<FLOAT>(FrameIndex) / SampleRate;
				Frame.FeatureOffset = ClipFeatureBase + static_cast<UINT32>(FrameIndex * FeatureNum);
				if (FrameIndex < Contacts.Num())
				{
					Frame.Contact = Contacts[FrameIndex];
				}
				OutData.Frames.Add(Frame);

				// Root motion clips are not cyclic: wrapping the last frame to frame 0 turns the
				// final root velocity/future offsets into a large negative discontinuity. At the
				// seam, repeat the previous root/foot delta instead of zeroing it; a zero-velocity
				// final frame would otherwise beat Idle for a zero input query.
				const BOOL32 bHasNextFrame = ((FrameIndex + 1) < FrameNum) ? TRUE : FALSE;
				const INT32 NextFrame = ClampFrameIndex(FrameIndex + 1, FrameNum);
				const INT32 PreviousFrame = ClampFrameIndex(FrameIndex - 1, FrameNum);
				FLOAT* Feature = OutData.Features.GetData() + Frame.FeatureOffset;
				for (INT32 FeatureIndex = 0; FeatureIndex < FeatureNum; FeatureIndex++)
				{
					Feature[FeatureIndex] = 0.0f;
				}
				const Vector3 Root = RootPositions[FrameIndex];
				const Vector3 RootNext = RootPositions[NextFrame];
				const Vector3 RootPrevious = RootPositions[PreviousFrame];
				const Vector3 RootDelta = ((bHasNextFrame != FALSE)
					? Vector3(RootNext.x - Root.x, RootNext.y - Root.y, RootNext.z - Root.z)
					: Vector3(Root.x - RootPrevious.x, Root.y - RootPrevious.y, Root.z - RootPrevious.z));
				Feature[0] = Vector3::Dot(RootDelta, GroundAxisX) * SampleRate;
				Feature[1] = Vector3::Dot(RootDelta, GroundAxisY) * SampleRate;
				Feature[20] = ClipTurnRate;
				for (INT32 OffsetIndex = 0; (OffsetIndex < 3) && (OffsetIndex < InDatabase.TrajectoryOffsets.Num()); OffsetIndex++)
				{
					const INT32 FutureFrame = ClampFrameIndex(FrameIndex
						+ EMath::Max(1, static_cast<INT32>(InDatabase.TrajectoryOffsets[OffsetIndex] * SampleRate))
						, FrameNum);
					const Vector3 FutureRoot = RootPositions[FutureFrame];
					const Vector3 FutureDelta(FutureRoot.x - Root.x, FutureRoot.y - Root.y, FutureRoot.z - Root.z);
					Feature[2 + OffsetIndex * 2 + 0] = Vector3::Dot(FutureDelta, GroundAxisX);
					Feature[2 + OffsetIndex * 2 + 1] = Vector3::Dot(FutureDelta, GroundAxisY);
				}
				for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
				{
					const Vector3 Foot = FootPositions[FootIndex][FrameIndex];
					const Vector3 FootNext = FootPositions[FootIndex][NextFrame];
					const Vector3 FootPrevious = FootPositions[FootIndex][PreviousFrame];
					const Vector3 Relative = Vector3(Foot.x - Root.x, Foot.y - Root.y, Foot.z - Root.z);
					const Vector3 RelativeNext = Vector3(FootNext.x - RootNext.x
						, FootNext.y - RootNext.y, FootNext.z - RootNext.z);
					const Vector3 RelativePrevious = Vector3(FootPrevious.x - RootPrevious.x
						, FootPrevious.y - RootPrevious.y, FootPrevious.z - RootPrevious.z);
					Feature[8 + FootIndex * 3 + 0] = Relative.x;
					Feature[8 + FootIndex * 3 + 1] = Relative.y;
					Feature[8 + FootIndex * 3 + 2] = Relative.z;
					// The runtime query derives foot velocity from root-relative positions. Bake the
					// same quantity here; differentiating absolute component positions would add
					// the root's linear velocity to every foot.
					const Vector3 FootDelta = ((bHasNextFrame != FALSE)
						? Vector3(RelativeNext.x - Relative.x, RelativeNext.y - Relative.y, RelativeNext.z - Relative.z)
						: Vector3(Relative.x - RelativePrevious.x, Relative.y - RelativePrevious.y, Relative.z - RelativePrevious.z));
					Feature[14 + FootIndex * 3 + 0] = FootDelta.x * SampleRate;
					Feature[14 + FootIndex * 3 + 1] = FootDelta.y * SampleRate;
					Feature[14 + FootIndex * 3 + 2] = FootDelta.z * SampleRate;
				}
			}
			const FMotionDatabaseFrame& FirstFrame = OutData.Frames[ClipFrameBase];
			const FMotionDatabaseFrame& LastFrame = OutData.Frames[OutData.Frames.Num() - 1];
			const FLOAT StartSpeed = EMath::Sqrt(
				OutData.Features[static_cast<INT32>(FirstFrame.FeatureOffset) + 0]
				* OutData.Features[static_cast<INT32>(FirstFrame.FeatureOffset) + 0]
				+ OutData.Features[static_cast<INT32>(FirstFrame.FeatureOffset) + 1]
				* OutData.Features[static_cast<INT32>(FirstFrame.FeatureOffset) + 1]);
			const FLOAT EndSpeed = EMath::Sqrt(
				OutData.Features[static_cast<INT32>(LastFrame.FeatureOffset) + 0]
				* OutData.Features[static_cast<INT32>(LastFrame.FeatureOffset) + 0]
				+ OutData.Features[static_cast<INT32>(LastFrame.FeatureOffset) + 1]
				* OutData.Features[static_cast<INT32>(LastFrame.FeatureOffset) + 1]);
			OutData.ClipStartSpeeds.Add(StartSpeed);
			OutData.ClipEndSpeeds.Add(EndSpeed);
			OutData.MaxClipSpeed = EMath::Max(OutData.MaxClipSpeed, EMath::Max(StartSpeed, EndSpeed));
			(void)ClipFrameBase;
		}
		OutData.BakeMilliseconds = std::chrono::duration<FLOAT, std::milli>(
			std::chrono::steady_clock::now() - BakeStart).count();
		return (OutData.Frames.Num() > 0) ? TRUE : FALSE;
	}

	void FAnimMotionDatabaseSearch::BuildQuery(const FAnimTrajectory& InTrajectory
		, const TArray<Vector3>& InFootPositionsRelativeRoot
		, const TArray<Vector3>& InFootVelocities
		, FMotionSearchQuery& OutQuery
		, const Vector3& InGroundAxisX
		, const Vector3& InGroundAxisY)
	{
		OutQuery.Features.SetNum(MotionDatabaseFeatureNum);
		for (INT32 FeatureIndex = 0; FeatureIndex < MotionDatabaseFeatureNum; FeatureIndex++)
		{
			OutQuery.Features[FeatureIndex] = 0.0f;
		}
		const Vector3 AxisX = ((InGroundAxisX.Length() > 1.0e-4f)
			? Vector3::Normalize(InGroundAxisX) : Vector3::XVector());
		const Vector3 AxisY = ((InGroundAxisY.Length() > 1.0e-4f)
			? Vector3::Normalize(InGroundAxisY) : Vector3::YVector());
		OutQuery.Features[0] = Vector3::Dot(InTrajectory.DesiredVelocity, AxisX);
		OutQuery.Features[1] = Vector3::Dot(InTrajectory.DesiredVelocity, AxisY);
		OutQuery.Features[20] = EMath::RadiansToDegrees(InTrajectory.DesiredYawRate);
		for (INT32 SampleIndex = 0; (SampleIndex < 3) && (SampleIndex < InTrajectory.Samples.Num()); SampleIndex++)
		{
			OutQuery.Features[2 + SampleIndex * 2 + 0] = Vector3::Dot(
				InTrajectory.Samples[SampleIndex].Position, AxisX);
			OutQuery.Features[2 + SampleIndex * 2 + 1] = Vector3::Dot(
				InTrajectory.Samples[SampleIndex].Position, AxisY);
		}
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			if (FootIndex < InFootPositionsRelativeRoot.Num())
			{
				const Vector3& Position = InFootPositionsRelativeRoot[FootIndex];
				OutQuery.Features[8 + FootIndex * 3 + 0] = Position.x;
				OutQuery.Features[8 + FootIndex * 3 + 1] = Position.y;
				OutQuery.Features[8 + FootIndex * 3 + 2] = Position.z;
			}
			if (FootIndex < InFootVelocities.Num())
			{
				const Vector3& Velocity = InFootVelocities[FootIndex];
				OutQuery.Features[14 + FootIndex * 3 + 0] = Velocity.x;
				OutQuery.Features[14 + FootIndex * 3 + 1] = Velocity.y;
				OutQuery.Features[14 + FootIndex * 3 + 2] = Velocity.z;
			}
		}
	}

	UINT32 FAnimMotionDatabaseSearch::ResolveRoleMask(const FMotionDatabaseBakedData& InData
		, const EAnimMotionDatabase& InDatabase, const FMotionSearchQuery& InQuery
		, INT32 InCurrentClipIndex, const FMotionMatchingIntent* InIntent)
	{
		const UINT32 AllMask = MotionDatabaseAllRoleMask;
		if ((InCurrentClipIndex < 0) || (InCurrentClipIndex >= InDatabase.Clips.Num())
			|| (InCurrentClipIndex >= InData.ClipStartSpeeds.Num())
			|| (InCurrentClipIndex >= InData.ClipEndSpeeds.Num())
			|| (InQuery.Features.Num() < 2))
		{
			return AllMask;
		}
		const EMotionDatabaseClipRole CurrentRole = InDatabase.Clips[InCurrentClipIndex].Role;
		if (CurrentRole == EMotionDatabaseClipRole::Auto)
		{
			return AllMask;
		}
		const FLOAT MaxClipSpeed = InData.MaxClipSpeed;
		if (MaxClipSpeed <= 1.0e-4f)
		{
			return AllMask;
		}

		const FLOAT StartSpeed = InData.ClipStartSpeeds[InCurrentClipIndex];
		const FLOAT EndSpeed = InData.ClipEndSpeeds[InCurrentClipIndex];
		const BOOL32 bOneShotRole = ((CurrentRole == EMotionDatabaseClipRole::Start)
			|| (CurrentRole == EMotionDatabaseClipRole::Stop)
			|| (CurrentRole == EMotionDatabaseClipRole::Transition)) ? TRUE : FALSE;
		const FLOAT CurrentSpeed = ((bOneShotRole != FALSE)
			? EndSpeed : ((StartSpeed + EndSpeed) * 0.5f));
		const FLOAT DesiredSpeed = EMath::Sqrt(InQuery.Features[0] * InQuery.Features[0]
			+ InQuery.Features[1] * InQuery.Features[1]);
		// Relative thresholds keep walk/run/sprint scales valid across skeletons.
		const FLOAT LowSpeed = MaxClipSpeed * 0.10f;
		const FLOAT TransitionDelta = MaxClipSpeed * 0.20f;

		if (InIntent)
		{
			if (InIntent->GroundState == EMotionMatchingGroundState::InAir)
			{
				if (InIntent->bJumpPressed != FALSE)
				{
					return MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Jump);
				}
				return MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Fall);
			}
			if (InIntent->bLanded != FALSE)
			{
				return MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Land);
			}
			const EMotionDatabaseStance DesiredStance = ((InIntent->bCrouched != FALSE)
				? EMotionDatabaseStance::Crouching : EMotionDatabaseStance::Standing);
			const EMotionDatabaseStance CurrentStance = InDatabase.Clips[InCurrentClipIndex].Stance;
			if ((CurrentStance != EMotionDatabaseStance::Any) && (CurrentStance != DesiredStance))
			{
				return MotionDatabaseClipRoleBit((DesiredStance == EMotionDatabaseStance::Crouching)
					? EMotionDatabaseClipRole::CrouchEnter : EMotionDatabaseClipRole::CrouchExit);
			}
			if (InIntent->bCrouched != FALSE)
			{
				if ((CurrentSpeed <= LowSpeed) && (DesiredSpeed > LowSpeed))
				{
					return MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Start);
				}
				if ((CurrentSpeed > LowSpeed) && (DesiredSpeed <= LowSpeed))
				{
					return MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Stop);
				}
				if ((CurrentSpeed > LowSpeed) && (DesiredSpeed > LowSpeed)
					&& (EMath::Abs(DesiredSpeed - CurrentSpeed) > TransitionDelta))
				{
					return MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Transition);
				}
				const FLOAT DesiredYawRate = ((InQuery.Features.Num() > 20) ? InQuery.Features[20] : 0.0f);
				return MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Crouch)
					| ((EMath::Abs(DesiredYawRate) > 1.0f)
						? MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Turn) : 0u);
			}
		}

		if ((CurrentSpeed <= LowSpeed) && (DesiredSpeed > LowSpeed))
		{
			return MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Start);
		}
		if ((CurrentSpeed > LowSpeed) && (DesiredSpeed <= LowSpeed))
		{
			return MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Stop);
		}
		if ((CurrentSpeed > LowSpeed) && (DesiredSpeed > LowSpeed)
			&& (EMath::Abs(DesiredSpeed - CurrentSpeed) > TransitionDelta))
		{
			return MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Transition);
		}
		const FLOAT DesiredYawRate = ((InQuery.Features.Num() > 20) ? InQuery.Features[20] : 0.0f);
		return MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Locomotion)
			| ((EMath::Abs(DesiredYawRate) > 1.0f)
				? MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Turn) : 0u);
	}

	FMotionSearchResult FAnimMotionDatabaseSearch::FindBest(const FMotionDatabaseBakedData& InData
		, const EAnimMotionDatabase& InDatabase, const FMotionSearchQuery& InQuery
		, const FMotionDatabaseFeatureWeights* InWeightsOverride)
	{
		const auto StartTime = std::chrono::steady_clock::now();
		FMotionSearchResult Result;
		if ((InData.FeatureNum != MotionDatabaseFeatureNum) || (InQuery.Features.Num() != InData.FeatureNum)
			|| (InData.Frames.Num() <= 0))
		{
			return Result;
		}
		const FMotionDatabaseFeatureWeights& Weights = ((InWeightsOverride != nullptr)
			? *InWeightsOverride : InDatabase.Weights);
		auto InsertCandidate = [&Result](const FMotionSearchCandidate& InCandidate) -> void
		{
			INT32 InsertIndex = -1;
			if (Result.CandidateNum < FMotionSearchResult::MaxCandidateNum)
			{
				InsertIndex = Result.CandidateNum;
				Result.CandidateNum += 1;
			}
			else if (InCandidate.Cost < Result.Candidates[FMotionSearchResult::MaxCandidateNum - 1].Cost)
			{
				InsertIndex = FMotionSearchResult::MaxCandidateNum - 1;
			}
			if (InsertIndex < 0)
			{
				return;
			}
			Result.Candidates[InsertIndex] = InCandidate;
			while ((InsertIndex > 0)
				&& (Result.Candidates[InsertIndex].Cost < Result.Candidates[InsertIndex - 1].Cost))
			{
				const FMotionSearchCandidate Swap = Result.Candidates[InsertIndex - 1];
				Result.Candidates[InsertIndex - 1] = Result.Candidates[InsertIndex];
				Result.Candidates[InsertIndex] = Swap;
				InsertIndex -= 1;
			}
		};

		FLOAT BestCurrentClipCost = FLT_MAX;
		for (INT32 FrameIndex = 0; FrameIndex < InData.Frames.Num(); FrameIndex++)
		{
			const FMotionDatabaseFrame& Frame = InData.Frames[FrameIndex];
			if ((Frame.FeatureOffset + InData.FeatureNum) > static_cast<UINT32>(InData.Features.Num()))
			{
				continue;
			}
			EMotionDatabaseClipRole FrameRole = EMotionDatabaseClipRole::Auto;
			EMotionDatabaseStance FrameStance = EMotionDatabaseStance::Any;
			if ((Frame.ClipIndex >= 0) && (Frame.ClipIndex < InDatabase.Clips.Num()))
			{
				FrameRole = InDatabase.Clips[Frame.ClipIndex].Role;
				FrameStance = InDatabase.Clips[Frame.ClipIndex].Stance;
			}
			if ((InQuery.bFilterStance != FALSE) && (FrameStance != EMotionDatabaseStance::Any)
				&& (FrameStance != InQuery.DesiredStance))
			{
				continue;
			}
			if ((InQuery.RoleMask & MotionDatabaseClipRoleBit(FrameRole)) == 0u)
			{
				continue;
			}
			const BOOL32 bOneShotRole = ((FrameRole == EMotionDatabaseClipRole::Start)
				|| (FrameRole == EMotionDatabaseClipRole::Stop)
				|| (FrameRole == EMotionDatabaseClipRole::Transition)
				|| (FrameRole == EMotionDatabaseClipRole::Jump)
				|| (FrameRole == EMotionDatabaseClipRole::Land)
				|| (FrameRole == EMotionDatabaseClipRole::CrouchEnter)
				|| (FrameRole == EMotionDatabaseClipRole::CrouchExit)) ? TRUE : FALSE;
			if (bOneShotRole != FALSE)
			{
				// Start/Stop/Transition are authored from their first pose. A soft entry cost is
				// not enough: a mid-clip frame can otherwise win and the committed playback ends
				// before the authored transition completes.
				const FLOAT EntryWindow = 1.25f / EMath::Max(InDatabase.SampleRate, 1.0f);
				if (Frame.Time > EntryWindow)
				{
					continue;
				}
			}
			if (((FrameRole == EMotionDatabaseClipRole::Start)
					|| (FrameRole == EMotionDatabaseClipRole::Stop))
				&& (Frame.ClipIndex >= 0)
				&& (Frame.ClipIndex < InData.ClipStartSpeeds.Num())
				&& (Frame.ClipIndex < InData.ClipEndSpeeds.Num()))
			{
				const FLOAT ClipStartSpeed = InData.ClipStartSpeeds[Frame.ClipIndex];
				const FLOAT ClipEndSpeed = InData.ClipEndSpeeds[Frame.ClipIndex];
				const FLOAT MaxSpeedDistance = EMath::Max(InData.MaxClipSpeed * 0.25f, 1.0f);
				if ((FrameRole == EMotionDatabaseClipRole::Start)
					&& (InQuery.DesiredSpeed > 0.0f)
					&& (EMath::Abs(ClipEndSpeed - InQuery.DesiredSpeed) > MaxSpeedDistance))
				{
					continue;
				}
				if ((FrameRole == EMotionDatabaseClipRole::Stop)
					&& (InQuery.CurrentClipSpeed > 0.0f)
					&& (EMath::Abs(ClipStartSpeed - InQuery.CurrentClipSpeed) > MaxSpeedDistance))
				{
					continue;
				}
			}
			if ((FrameRole == EMotionDatabaseClipRole::Transition)
				&& (InQuery.CurrentClipSpeed > 0.0f) && (InQuery.DesiredSpeed > 0.0f)
				&& (Frame.ClipIndex >= 0)
				&& (Frame.ClipIndex < InData.ClipStartSpeeds.Num())
				&& (Frame.ClipIndex < InData.ClipEndSpeeds.Num()))
			{
				const FLOAT ClipStartSpeed = InData.ClipStartSpeeds[Frame.ClipIndex];
				const FLOAT ClipEndSpeed = InData.ClipEndSpeeds[Frame.ClipIndex];
				const FLOAT QueryDelta = InQuery.DesiredSpeed - InQuery.CurrentClipSpeed;
				const FLOAT ClipDelta = ClipEndSpeed - ClipStartSpeed;
				const FLOAT MaxStartDistance = EMath::Max(InData.MaxClipSpeed * 0.25f, 1.0f);
				const FLOAT MaxEndDistance = EMath::Max(InData.MaxClipSpeed * 0.30f, 1.0f);
				if (((QueryDelta * ClipDelta) <= 0.0f)
					|| (EMath::Abs(ClipStartSpeed - InQuery.CurrentClipSpeed) > MaxStartDistance)
					|| (EMath::Abs(ClipEndSpeed - InQuery.DesiredSpeed) > MaxEndDistance))
				{
					continue;
				}
			}
			const FLOAT* Feature = InData.Features.GetData() + Frame.FeatureOffset;
			const FLOAT* Query = InQuery.Features.GetData();
			FLOAT RootCost = 0.0f;
			for (INT32 Index = 0; Index < 2; Index++)
			{
				const FLOAT Delta = Query[Index] - Feature[Index];
				RootCost += Delta * Delta;
			}
			RootCost *= Weights.RootVelocity;
			FLOAT TrajectoryCost = 0.0f;
			for (INT32 Index = 2; Index < 8; Index++)
			{
				const FLOAT Delta = Query[Index] - Feature[Index];
				TrajectoryCost += Delta * Delta;
			}
			TrajectoryCost *= Weights.Trajectory;
			FLOAT FootPositionCost = 0.0f;
			for (INT32 Index = 8; Index < 14; Index++)
			{
				const FLOAT Delta = Query[Index] - Feature[Index];
				FootPositionCost += Delta * Delta;
			}
			FootPositionCost *= Weights.FootPosition;
			FLOAT FootVelocityCost = 0.0f;
			for (INT32 Index = 14; Index < 20; Index++)
			{
				const FLOAT Delta = Query[Index] - Feature[Index];
				FootVelocityCost += Delta * Delta;
			}
			FootVelocityCost *= Weights.FootVelocity;
			const FLOAT TurnRateDelta = Query[20] - Feature[20];
			const FLOAT TurnRateCost = TurnRateDelta * TurnRateDelta * Weights.TurnRate;
			const BOOL32 bLoopClip = ((Frame.ClipIndex >= 0)
				&& (Frame.ClipIndex < InDatabase.Clips.Num())
				&& (InDatabase.Clips[Frame.ClipIndex].bLoop != FALSE)) ? TRUE : FALSE;
			const FLOAT EntryCost = ((bLoopClip == FALSE)
				? Frame.Time * Weights.OneShotEntry : 0.0f);
			FLOAT ContinuityCost = 0.0f;
			if (Frame.ClipIndex == InQuery.CurrentClipIndex)
			{
				const FLOAT TimeDelta = Frame.Time - InQuery.CurrentTime;
				ContinuityCost = TimeDelta * TimeDelta * Weights.Continuity;
			}
			else
			{
				ContinuityCost = Weights.Continuity * 0.01f;
			}
			const FLOAT BaseCost = RootCost + TrajectoryCost + FootPositionCost + FootVelocityCost
				+ TurnRateCost + EntryCost + ContinuityCost;
			// While moving, prefer frames with at least one planted foot. Comparing the exact
			// mask would lock an idle character (two contacts) out of single-support walk clips,
			// so the query mask is diagnostic input only.
			const FLOAT DesiredSpeedSq = (InQuery.Features[0] * InQuery.Features[0])
				+ (InQuery.Features[1] * InQuery.Features[1]);
			const FLOAT ContactMultiplier = ((DesiredSpeedSq > 1.0f) && (Frame.Contact.Mask == 0u))
				? (1.0f + EMath::Max(Weights.Contact, 0.0f)) : 1.0f;
			const FLOAT Cost = BaseCost * ContactMultiplier;
			const FLOAT ContactCost = Cost - BaseCost;
			if ((Frame.ClipIndex == InQuery.CurrentClipIndex) && (Cost < BestCurrentClipCost))
			{
				BestCurrentClipCost = Cost;
				Result.bHasCurrentClipCandidate = TRUE;
				Result.CurrentClipFrameIndex = FrameIndex;
				Result.CurrentClipCost = Cost;
			}
			FMotionSearchCandidate Candidate;
			Candidate.FrameIndex = FrameIndex;
			Candidate.Cost = Cost;
			Candidate.RootCost = RootCost;
			Candidate.TrajectoryCost = TrajectoryCost;
			Candidate.FootPositionCost = FootPositionCost;
			Candidate.FootVelocityCost = FootVelocityCost;
			Candidate.TurnRateCost = TurnRateCost;
			Candidate.EntryCost = EntryCost;
			Candidate.ContactCost = ContactCost;
			Candidate.ContinuityCost = ContinuityCost;
			InsertCandidate(Candidate);
		}
		if (Result.CandidateNum > 0)
		{
			const FMotionSearchCandidate& Best = Result.Candidates[0];
			Result.bFound = TRUE;
			Result.FrameIndex = Best.FrameIndex;
			Result.Cost = Best.Cost;
			Result.RootCost = Best.RootCost;
			Result.TrajectoryCost = Best.TrajectoryCost;
			Result.FootPositionCost = Best.FootPositionCost;
			Result.FootVelocityCost = Best.FootVelocityCost;
			Result.TurnRateCost = Best.TurnRateCost;
			Result.EntryCost = Best.EntryCost;
			Result.ContactCost = Best.ContactCost;
			Result.FootCost = Best.FootPositionCost + Best.FootVelocityCost + Best.ContactCost;
		}
		const auto EndTime = std::chrono::steady_clock::now();
		Result.SearchMilliseconds = std::chrono::duration<FLOAT, std::milli>(EndTime - StartTime).count();
		return Result;
	}

}
