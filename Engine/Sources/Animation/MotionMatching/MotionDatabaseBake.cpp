#include <Animation/MotionMatching/MotionDatabaseBake.h>

#include <Animation/Core/AnimationBakeHash.h>
#include <Animation/Core/AnimationRootMotion.h>
#include <Animation/MotionMatching/MotionDatabase.h>
#include <Animation/Core/AnimationPoseMath.h>
#include <Animation/Runtime/AnimationClipPlayer.h>
#include <Animation/Core/SkeletonBinding.h>
#include <Animation/Core/AnimationPose.h>
#include <Development/EditorLogManager.h>

#include <AnimationAsset/AnimationAsset.h>
#include <Base/Timer/Timer.h>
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
			// Row-vector composition: the delta from InFrom to InTo is Inverse(From) * To.
			// To * Inverse(From) is the column-vector order and flips the axis frame when the
			// body carries pitch/roll.
			Quaternion Delta = Quaternion::Normalize(
				Quaternion::MultiplyQuaternion(Quaternion::Inverse(InFrom), InTo));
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
		// Callers may pass an unnormalized authored axis; height thresholds and the
		// horizontal-projection below would silently scale with it.
		if ((!EMath::IsFinite(InUpAxis.x)) || (!EMath::IsFinite(InUpAxis.y))
			|| (!EMath::IsFinite(InUpAxis.z)) || (InUpAxis.Length() <= 1.0e-5f))
		{
			return;
		}
		const Vector3 UpAxis = Vector3::Normalize(InUpAxis);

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
				MinHeight = EMath::Min(MinHeight, Vector3::Dot(Positions[FrameIndex], UpAxis));
			}
			const FLOAT HeightLimit = MinHeight + EMath::Max(InHeightThreshold, 0.0f);
			const UINT8 FootBit = static_cast<UINT8>((FootIndex == 0) ? 1u : 2u);
			if (Positions.Num() == 1)
			{
				// A single-frame clip is a static pose; there is no speed signal, so the
				// height test alone decides contact.
				if (Vector3::Dot(Positions[0], UpAxis) <= HeightLimit)
				{
					OutContacts[0].Mask |= FootBit;
					OutContacts[0].Phase[FootIndex] = 0.5f;
				}
				continue;
			}
			TArray<BOOL32> ContactCandidate;
			ContactCandidate.SetNum(Positions.Num());
			for (INT32 FrameIndex = 0; FrameIndex < Positions.Num(); FrameIndex++)
			{
				ContactCandidate[FrameIndex] = FALSE;
				if (Vector3::Dot(Positions[FrameIndex], UpAxis) > HeightLimit)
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
				Delta = Delta - UpAxis * Vector3::Dot(Delta, UpAxis);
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
		UINT64 Hash = EAnimationBakeHash::OffsetBasis;
		EAnimationBakeHash::HashString(Hash, InDatabase.SourceJson);
		EAnimationBakeHash::HashString(Hash, InDatabase.Name);
		EAnimationBakeHash::HashString(Hash, InDatabase.SkeletonName);
		EAnimationBakeHash::HashString(Hash, InDatabase.RootBone);
		EAnimationBakeHash::HashFloat(Hash, InDatabase.SampleRate);
		EAnimationBakeHash::HashString(Hash, InDatabase.PelvisBone);
		EAnimationBakeHash::HashString(Hash, InDatabase.TurnBone);
		EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InDatabase.FootBones.Num()));
		for (INT32 BoneIndex = 0; BoneIndex < InDatabase.FootBones.Num(); BoneIndex++)
		{
			EAnimationBakeHash::HashString(Hash, InDatabase.FootBones[BoneIndex]);
		}
		EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InDatabase.FootLockBones.Num()));
		for (INT32 BoneIndex = 0; BoneIndex < InDatabase.FootLockBones.Num(); BoneIndex++)
		{
			EAnimationBakeHash::HashString(Hash, InDatabase.FootLockBones[BoneIndex]);
		}
		EAnimationBakeHash::HashFloat(Hash, InDatabase.FootContactHeight);
		EAnimationBakeHash::HashFloat(Hash, InDatabase.FootContactSpeed);
		EAnimationBakeHash::HashVector3(Hash, InDatabase.FootContactUpAxis);
		EAnimationBakeHash::HashVector3(Hash, InDatabase.GroundAxisX);
		EAnimationBakeHash::HashVector3(Hash, InDatabase.GroundAxisY);
		EAnimationBakeHash::HashVector3(Hash, InDatabase.TurnUpAxis);
		EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InDatabase.bFootLockEnabled));
		EAnimationBakeHash::HashFloat(Hash, InDatabase.FootLockWeight);
		EAnimationBakeHash::HashFloat(Hash, InDatabase.FootLockBlendSeconds);
		EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InDatabase.bInertializationEnabled));
		EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InDatabase.bFootPlacementEnabled));
		EAnimationBakeHash::HashFloat(Hash, InDatabase.FootGroundTraceDistance);
		EAnimationBakeHash::HashFloat(Hash, InDatabase.FootGroundMaxStep);
		EAnimationBakeHash::HashFloat(Hash, InDatabase.FootPlacementMaxPelvisOffset);
		EAnimationBakeHash::HashFloat(Hash, InDatabase.FootRollWeight);
		EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InDatabase.TrajectoryOffsets.Num()));
		for (INT32 OffsetIndex = 0; OffsetIndex < InDatabase.TrajectoryOffsets.Num(); OffsetIndex++)
		{
			EAnimationBakeHash::HashFloat(Hash, InDatabase.TrajectoryOffsets[OffsetIndex]);
		}
		EAnimationBakeHash::HashFloat(Hash, InDatabase.Weights.RootVelocity);
		EAnimationBakeHash::HashFloat(Hash, InDatabase.Weights.Trajectory);
		EAnimationBakeHash::HashFloat(Hash, InDatabase.Weights.FootPosition);
		EAnimationBakeHash::HashFloat(Hash, InDatabase.Weights.FootVelocity);
		EAnimationBakeHash::HashFloat(Hash, InDatabase.Weights.TurnRate);
		EAnimationBakeHash::HashFloat(Hash, InDatabase.Weights.OneShotEntry);
		EAnimationBakeHash::HashFloat(Hash, InDatabase.Weights.Contact);
		EAnimationBakeHash::HashFloat(Hash, InDatabase.Weights.Continuity);
		// Full skeleton/clip content rather than resource addresses: the cache then survives a
		// reload of unchanged assets and still invalidates on any authored key change.
		EAnimationBakeHash::HashSkeletonBakeInput(Hash, InSkeleton);
		EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InAnimations.Num()));
		for (INT32 ClipIndex = 0; ClipIndex < InAnimations.Num(); ClipIndex++)
		{
			const ESkeletonAnimation* Animation = InAnimations[ClipIndex];
			EAnimationBakeHash::HashU32(Hash, (Animation ? 1u : 0u));
			if ((!Animation) || (ClipIndex >= InDatabase.Clips.Num()))
			{
				continue;
			}
			const FMotionDatabaseClip& DatabaseClip = InDatabase.Clips[ClipIndex];
			EAnimationBakeHash::HashString(Hash, DatabaseClip.AnimationAssetName);
			EAnimationBakeHash::HashString(Hash, DatabaseClip.ClipName);
			EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(DatabaseClip.bLoop));
			EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(DatabaseClip.Role));
			EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(DatabaseClip.Stance));
			EAnimationBakeHash::HashString(Hash, Animation->GetAnimationName());
			EAnimationBakeHash::HashString(Hash, Animation->GetSkeletonName());
			const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(DatabaseClip.ClipName);
			EAnimationBakeHash::HashU32(Hash, (Clip ? 1u : 0u));
			if (Clip)
			{
				EAnimationBakeHash::HashAnimationClipBakeInput(Hash, *Clip);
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
		const UINT64 BakeStartTicks = EBaseTimer::GetClockTicks();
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

		// The frame/feature/block tables are rebuilt from scratch; sizing them once avoids the
		// per-8-element reallocations of Add during the bake.
		INT32 ExpectedFrameNum = 0;
		for (INT32 DatabaseClipIndex = 0; DatabaseClipIndex < InDatabase.Clips.Num(); DatabaseClipIndex++)
		{
			const FMotionDatabaseClip& DatabaseClip = InDatabase.Clips[DatabaseClipIndex];
			const ESkeletonAnimation* Animation = InAnimations[DatabaseClipIndex];
			if (!Animation)
			{
				continue;
			}
			const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(DatabaseClip.ClipName);
			if (!Clip)
			{
				continue;
			}
			const FLOAT DurationSeconds = ((Clip->TicksPerSecond > 0.0f)
				? (Clip->Duration / Clip->TicksPerSecond) : Clip->Duration);
			const FLOAT Duration = EMath::Max(DurationSeconds, 1.0f / SampleRate);
			ExpectedFrameNum += EMath::Max(1, static_cast<INT32>(Duration * SampleRate));
		}
		OutData.Frames.Reserve(ExpectedFrameNum);
		OutData.Features.Reserve(ExpectedFrameNum * FeatureNum);
		OutData.ClipInfos.Reserve(InDatabase.Clips.Num());
		OutData.ClipDurations.Reserve(InDatabase.Clips.Num());
		OutData.ClipStartSpeeds.Reserve(InDatabase.Clips.Num());
		OutData.ClipEndSpeeds.Reserve(InDatabase.Clips.Num());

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
			FMotionDatabaseClipInfo ClipInfo;
			ClipInfo.AnimationAssetName = DatabaseClip.AnimationAssetName;
			ClipInfo.ClipName = DatabaseClip.ClipName;
			ClipInfo.ClipId = Clip->ClipId;
			OutData.ClipInfos.Add(ClipInfo);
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
			// A missing foot bone keeps an empty array: filling it with the root would
			// manufacture a planted foot at the root and a false contact mask.
			FootPositions[0].SetNum((FootBoneIndices[0] >= 0) ? FrameNum : 0);
			FootPositions[1].SetNum((FootBoneIndices[1] >= 0) ? FrameNum : 0);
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
					if (FootBoneIndices[FootIndex] >= 0)
					{
						FootPositions[FootIndex][FrameIndex] = EAnimPoseMath::GetBoneComponentPosition(
							InSkeleton, Pose.LocalTransforms, FootBoneIndices[FootIndex]);
					}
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
			// near the end). Summing per-frame signed deltas avoids the single-delta 180-degree
			// hemisphere flip and the 360-degree wrap-to-zero case.
			FLOAT ClipTurnRate = 0.0f;
			if (FrameNum > 1)
			{
				FLOAT TotalYawDegrees = 0.0f;
				for (INT32 FrameIndex = 1; FrameIndex < FrameNum; FrameIndex++)
				{
					TotalYawDegrees += ResolveYawRate(BodyRotations[FrameIndex - 1]
						, BodyRotations[FrameIndex], TurnUpAxis, 1.0f);
				}
				ClipTurnRate = TotalYawDegrees / Duration;
			}
			// Loop future samples extrapolate with the clip's opening root velocity. Locomotion
			// loops are authored at a steady speed, so this keeps their tail from looking like a
			// decelerating stop when the requested offset crosses the seam.
			Vector3 LoopRootDelta = Vector3::Zero();
			if ((DatabaseClip.bLoop != FALSE) && (FrameNum > 1))
			{
				LoopRootDelta = Vector3(RootPositions[1].x - RootPositions[0].x
					, RootPositions[1].y - RootPositions[0].y
					, RootPositions[1].z - RootPositions[0].z);
			}
			for (INT32 FrameIndex = 0; FrameIndex < FrameNum; FrameIndex++)
			{
				FMotionDatabaseFrame Frame;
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
				// Baked features live in the current frame's ground-plane facing space. Use the
				// body's yaw twist around the turn up axis (not full pitch/roll) so a bobbing
				// gait does not rotate the query frame off the ground plane.
				const Quaternion FrameHeadingInverse = Quaternion::Inverse(
					EAnimRootMotion::ExtractYawTwist(BodyRotations[FrameIndex], TurnUpAxis));
				auto ToHeadingLocal = [&FrameHeadingInverse](const Vector3& InVector) -> Vector3
				{
					return QuaternionTransformVector(FrameHeadingInverse, InVector);
				};
				const Vector3 RootDeltaLocal = ToHeadingLocal(RootDelta);
				Feature[0] = Vector3::Dot(RootDeltaLocal, GroundAxisX) * SampleRate;
				Feature[1] = Vector3::Dot(RootDeltaLocal, GroundAxisY) * SampleRate;
				Feature[20] = ClipTurnRate;
				for (INT32 OffsetIndex = 0; (OffsetIndex < 3) && (OffsetIndex < InDatabase.TrajectoryOffsets.Num()); OffsetIndex++)
				{
					const INT32 OffsetFrames = EMath::Max(1, static_cast<INT32>(
						InDatabase.TrajectoryOffsets[OffsetIndex] * SampleRate + 0.5f));
					const INT32 FutureFrame = FrameIndex + OffsetFrames;
					Vector3 FutureRoot = RootPositions[FrameNum - 1];
					if (FutureFrame < FrameNum)
					{
						FutureRoot = RootPositions[FutureFrame];
					}
					else if (DatabaseClip.bLoop != FALSE)
					{
						const INT32 ExtraFrames = FutureFrame - (FrameNum - 1);
						FutureRoot = RootPositions[FrameNum - 1] + (LoopRootDelta * static_cast<FLOAT>(ExtraFrames));
					}
					const Vector3 FutureDelta = ToHeadingLocal(FutureRoot - Root);
					Feature[2 + OffsetIndex * 2 + 0] = Vector3::Dot(FutureDelta, GroundAxisX);
					Feature[2 + OffsetIndex * 2 + 1] = Vector3::Dot(FutureDelta, GroundAxisY);
				}
				for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
				{
					if ((FootBoneIndices[FootIndex] < 0) || (FootPositions[FootIndex].Num() != FrameNum))
					{
						continue;
					}
					const Vector3 Foot = FootPositions[FootIndex][FrameIndex];
					const Vector3 FootNext = FootPositions[FootIndex][NextFrame];
					const Vector3 FootPrevious = FootPositions[FootIndex][PreviousFrame];
					const Vector3 Relative = ToHeadingLocal(Vector3(Foot.x - Root.x, Foot.y - Root.y, Foot.z - Root.z));
					const Vector3 RelativeNext = ToHeadingLocal(Vector3(FootNext.x - RootNext.x
						, FootNext.y - RootNext.y, FootNext.z - RootNext.z));
					const Vector3 RelativePrevious = ToHeadingLocal(Vector3(FootPrevious.x - RootPrevious.x
						, FootPrevious.y - RootPrevious.y, FootPrevious.z - RootPrevious.z));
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
		// Normalize each channel after the raw clip speeds were captured: cm, cm/s and deg/s
		// otherwise mix in one squared cost and the largest unit always dominates.
		OutData.FeatureMean.SetNum(FeatureNum);
		OutData.FeatureInvStdDev.SetNum(FeatureNum);
		const INT32 SampleNum = OutData.Frames.Num();
		for (INT32 FeatureIndex = 0; FeatureIndex < FeatureNum; FeatureIndex++)
		{
			FLOAT Mean = 0.0f;
			for (INT32 FrameIndex = 0; FrameIndex < SampleNum; FrameIndex++)
			{
				Mean += OutData.Features[static_cast<INT32>(OutData.Frames[FrameIndex].FeatureOffset) + FeatureIndex];
			}
			Mean = ((SampleNum > 0) ? (Mean / static_cast<FLOAT>(SampleNum)) : 0.0f);
			FLOAT Variance = 0.0f;
			for (INT32 FrameIndex = 0; FrameIndex < SampleNum; FrameIndex++)
			{
				const FLOAT Delta = OutData.Features[static_cast<INT32>(OutData.Frames[FrameIndex].FeatureOffset)
					+ FeatureIndex] - Mean;
				Variance += Delta * Delta;
			}
			Variance = ((SampleNum > 0) ? (Variance / static_cast<FLOAT>(SampleNum)) : 0.0f);
			const FLOAT StdDev = EMath::Sqrt(Variance);
			OutData.FeatureMean[FeatureIndex] = (EMath::IsFinite(Mean) ? Mean : 0.0f);
			OutData.FeatureInvStdDev[FeatureIndex] = ((EMath::IsFinite(StdDev) && (StdDev > 1.0e-3f))
				? (1.0f / StdDev) : 1000.0f);
		}
		for (INT32 FrameIndex = 0; FrameIndex < SampleNum; FrameIndex++)
		{
			FLOAT* Feature = OutData.Features.GetData() + OutData.Frames[FrameIndex].FeatureOffset;
			for (INT32 FeatureIndex = 0; FeatureIndex < FeatureNum; FeatureIndex++)
			{
				Feature[FeatureIndex] = (Feature[FeatureIndex] - OutData.FeatureMean[FeatureIndex])
					* OutData.FeatureInvStdDev[FeatureIndex];
			}
		}
		OutData.bFeaturesNormalized = TRUE;

		// Build role/stance buckets and per-block feature bounds after normalization so the
		// lower bound compares the same values the query carries.
		const INT32 RoleCount = static_cast<INT32>(EMotionDatabaseClipRole::Count);
		const INT32 StanceCount = static_cast<INT32>(EMotionDatabaseStance::Count);
		OutData.Buckets.SetNum(RoleCount * StanceCount);
		for (INT32 RoleIndex = 0; RoleIndex < RoleCount; RoleIndex++)
		{
			for (INT32 StanceIndex = 0; StanceIndex < StanceCount; StanceIndex++)
			{
				FMotionDatabaseBucket& Bucket = OutData.Buckets[RoleIndex * StanceCount + StanceIndex];
				Bucket.Role = static_cast<EMotionDatabaseClipRole>(RoleIndex);
				Bucket.Stance = static_cast<EMotionDatabaseStance>(StanceIndex);
			}
		}
		for (INT32 FrameIndex = 0; FrameIndex < OutData.Frames.Num(); FrameIndex++)
		{
			const INT32 FrameClipIndex = OutData.Frames[FrameIndex].ClipIndex;
			if ((FrameClipIndex < 0) || (FrameClipIndex >= InDatabase.Clips.Num()))
			{
				continue;
			}
			const EMotionDatabaseClipRole Role = InDatabase.Clips[FrameClipIndex].Role;
			const EMotionDatabaseStance Stance = InDatabase.Clips[FrameClipIndex].Stance;
			const INT32 RoleIndex = EMath::Clamp(static_cast<INT32>(Role), 0, RoleCount - 1);
			const INT32 StanceIndex = EMath::Clamp(static_cast<INT32>(Stance), 0, StanceCount - 1);
			OutData.Buckets[RoleIndex * StanceCount + StanceIndex].FrameIndices.Add(FrameIndex);
		}
		for (INT32 BucketIndex = 0; BucketIndex < OutData.Buckets.Num(); BucketIndex++)
		{
			FMotionDatabaseBucket& Bucket = OutData.Buckets[BucketIndex];
			for (INT32 Base = 0; Base < Bucket.FrameIndices.Num(); Base += MotionDatabaseFeatureBlockSize)
			{
				FMotionDatabaseFeatureBlock Block;
				Block.FirstFrame = Base;
				Block.FrameCount = EMath::Min(MotionDatabaseFeatureBlockSize
					, Bucket.FrameIndices.Num() - Base);
				for (INT32 FeatureIndex = 0; FeatureIndex < FeatureNum; FeatureIndex++)
				{
					Block.Min[FeatureIndex] = FLT_MAX;
					Block.Max[FeatureIndex] = -FLT_MAX;
				}
				for (INT32 BlockFrame = 0; BlockFrame < Block.FrameCount; BlockFrame++)
				{
					const FMotionDatabaseFrame& Frame = OutData.Frames[Bucket.FrameIndices[Base + BlockFrame]];
					const FLOAT* Feature = OutData.Features.GetData() + Frame.FeatureOffset;
					for (INT32 FeatureIndex = 0; FeatureIndex < FeatureNum; FeatureIndex++)
					{
						Block.Min[FeatureIndex] = EMath::Min(Block.Min[FeatureIndex], Feature[FeatureIndex]);
						Block.Max[FeatureIndex] = EMath::Max(Block.Max[FeatureIndex], Feature[FeatureIndex]);
					}
				}
				Bucket.Blocks.Add(Block);
			}
		}
		OutData.BakeMilliseconds = static_cast<FLOAT>(
			EBaseTimer::TicksToSeconds(EBaseTimer::GetClockTicks() - BakeStartTicks) * 1000.0);
		return (OutData.Frames.Num() > 0) ? TRUE : FALSE;
	}

	void FAnimMotionDatabaseSearch::BuildQuery(const FAnimTrajectory& InTrajectory
		, const TArray<Vector3>& InFootPositionsRelativeRoot
		, const TArray<Vector3>& InFootVelocities
		, FMotionSearchQuery& OutQuery
		, const Vector3& InGroundAxisX
		, const Vector3& InGroundAxisY
		, const FMotionDatabaseBakedData* InBakedData)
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
		OutQuery.Features[MotionDatabaseFeatureRootVelocityXIndex] = Vector3::Dot(InTrajectory.DesiredVelocity, AxisX);
		OutQuery.Features[MotionDatabaseFeatureRootVelocityYIndex] = Vector3::Dot(InTrajectory.DesiredVelocity, AxisY);
		OutQuery.Features[MotionDatabaseFeatureYawRateDegreesIndex] = EMath::RadiansToDegrees(InTrajectory.DesiredYawRate);
		for (INT32 SampleIndex = 0; (SampleIndex < 3) && (SampleIndex < InTrajectory.Samples.Num()); SampleIndex++)
		{
			OutQuery.Features[MotionDatabaseFeatureTrajectoryBaseIndex + SampleIndex * 2 + 0] = Vector3::Dot(
				InTrajectory.Samples[SampleIndex].Position, AxisX);
			OutQuery.Features[MotionDatabaseFeatureTrajectoryBaseIndex + SampleIndex * 2 + 1] = Vector3::Dot(
				InTrajectory.Samples[SampleIndex].Position, AxisY);
		}
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			if (FootIndex < InFootPositionsRelativeRoot.Num())
			{
				const Vector3& Position = InFootPositionsRelativeRoot[FootIndex];
				OutQuery.Features[MotionDatabaseFeatureFootPositionBaseIndex + FootIndex * 3 + 0] = Position.x;
				OutQuery.Features[MotionDatabaseFeatureFootPositionBaseIndex + FootIndex * 3 + 1] = Position.y;
				OutQuery.Features[MotionDatabaseFeatureFootPositionBaseIndex + FootIndex * 3 + 2] = Position.z;
			}
			if (FootIndex < InFootVelocities.Num())
			{
				const Vector3& Velocity = InFootVelocities[FootIndex];
				OutQuery.Features[MotionDatabaseFeatureFootVelocityBaseIndex + FootIndex * 3 + 0] = Velocity.x;
				OutQuery.Features[MotionDatabaseFeatureFootVelocityBaseIndex + FootIndex * 3 + 1] = Velocity.y;
				OutQuery.Features[MotionDatabaseFeatureFootVelocityBaseIndex + FootIndex * 3 + 2] = Velocity.z;
			}
		}
		// Raw policy inputs stay in physical units; Features[] below become normalized scores.
		OutQuery.DesiredSpeed = EMath::Sqrt((InTrajectory.DesiredVelocity.x * InTrajectory.DesiredVelocity.x)
			+ (InTrajectory.DesiredVelocity.y * InTrajectory.DesiredVelocity.y)
			+ (InTrajectory.DesiredVelocity.z * InTrajectory.DesiredVelocity.z));
		OutQuery.DesiredYawRateDegrees = EMath::RadiansToDegrees(InTrajectory.DesiredYawRate);
		if ((InBakedData) && (InBakedData->bFeaturesNormalized != FALSE)
			&& (InBakedData->FeatureMean.Num() == MotionDatabaseFeatureNum)
			&& (InBakedData->FeatureInvStdDev.Num() == MotionDatabaseFeatureNum))
		{
			for (INT32 FeatureIndex = 0; FeatureIndex < MotionDatabaseFeatureNum; FeatureIndex++)
			{
				OutQuery.Features[FeatureIndex] = (OutQuery.Features[FeatureIndex]
					- InBakedData->FeatureMean[FeatureIndex]) * InBakedData->FeatureInvStdDev[FeatureIndex];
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
		const BOOL32 bOneShotClip = IsMotionDatabaseOneShotClip(InDatabase.Clips[InCurrentClipIndex]);
		const FLOAT CurrentSpeed = ((bOneShotClip != FALSE)
			? EndSpeed : ((StartSpeed + EndSpeed) * 0.5f));
		const FLOAT DesiredSpeed = InQuery.DesiredSpeed;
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
				const FLOAT DesiredYawRate = InQuery.DesiredYawRateDegrees;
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
		const FLOAT DesiredYawRate = InQuery.DesiredYawRateDegrees;
		return MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Locomotion)
			| ((EMath::Abs(DesiredYawRate) > 1.0f)
				? MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Turn) : 0u);
	}

	FMotionSearchResult FAnimMotionDatabaseSearch::FindBest(const FMotionDatabaseBakedData& InData
		, const EAnimMotionDatabase& InDatabase, const FMotionSearchQuery& InQuery
		, const FMotionDatabaseFeatureWeights* InWeightsOverride)
	{
#if ENGINE_EDITOR_ONLY || ENGINE_DEBUG_MODE
		const UINT64 StartTicks = EBaseTimer::GetClockTicks();
#endif
		FMotionSearchResult Result;
		if ((InData.FeatureNum != MotionDatabaseFeatureNum) || (InQuery.Features.Num() != InData.FeatureNum)
			|| (InData.Frames.Num() <= 0))
		{
			return Result;
		}
		// Every cost weight is a penalty; negative or non-finite values would silently reward
		// bad matches, so clamp the whole set once.
		FMotionDatabaseFeatureWeights Weights = ((InWeightsOverride != nullptr)
			? *InWeightsOverride : InDatabase.Weights);
		Weights.RootVelocity = EMath::Max((EMath::IsFinite(Weights.RootVelocity) ? Weights.RootVelocity : 0.0f), 0.0f);
		Weights.Trajectory = EMath::Max((EMath::IsFinite(Weights.Trajectory) ? Weights.Trajectory : 0.0f), 0.0f);
		Weights.FootPosition = EMath::Max((EMath::IsFinite(Weights.FootPosition) ? Weights.FootPosition : 0.0f), 0.0f);
		Weights.FootVelocity = EMath::Max((EMath::IsFinite(Weights.FootVelocity) ? Weights.FootVelocity : 0.0f), 0.0f);
		Weights.TurnRate = EMath::Max((EMath::IsFinite(Weights.TurnRate) ? Weights.TurnRate : 0.0f), 0.0f);
		Weights.OneShotEntry = EMath::Max((EMath::IsFinite(Weights.OneShotEntry) ? Weights.OneShotEntry : 0.0f), 0.0f);
		Weights.Contact = EMath::Max((EMath::IsFinite(Weights.Contact) ? Weights.Contact : 0.0f), 0.0f);
		Weights.Continuity = EMath::Max((EMath::IsFinite(Weights.Continuity) ? Weights.Continuity : 0.0f), 0.0f);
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
		auto EvaluateFrame = [&](INT32 FrameIndex) -> void
		{
			const FMotionDatabaseFrame& Frame = InData.Frames[FrameIndex];
			if ((Frame.FeatureOffset + InData.FeatureNum) > static_cast<UINT32>(InData.Features.Num()))
			{
				return;
			}
			EMotionDatabaseClipRole FrameRole = EMotionDatabaseClipRole::Auto;
			EMotionDatabaseStance FrameStance = EMotionDatabaseStance::Any;
			BOOL32 bLoopClip = FALSE;
			if ((Frame.ClipIndex >= 0) && (Frame.ClipIndex < InDatabase.Clips.Num()))
			{
				FrameRole = InDatabase.Clips[Frame.ClipIndex].Role;
				FrameStance = InDatabase.Clips[Frame.ClipIndex].Stance;
				bLoopClip = (InDatabase.Clips[Frame.ClipIndex].bLoop != FALSE) ? TRUE : FALSE;
			}
			if ((InQuery.bExcludeCurrentClip != FALSE) && (Frame.ClipIndex == InQuery.CurrentClipIndex))
			{
				return;
			}
			if ((InQuery.bRequireLoopingClip != FALSE) && (bLoopClip == FALSE))
			{
				return;
			}
			if ((InQuery.bFilterStance != FALSE) && (FrameStance != EMotionDatabaseStance::Any)
				&& (FrameStance != InQuery.DesiredStance))
			{
				return;
			}
			if ((InQuery.RoleMask & MotionDatabaseClipRoleBit(FrameRole)) == 0u)
			{
				return;
			}
			const BOOL32 bOneShotRole = IsMotionDatabaseOneShotRole(FrameRole);
			if (bOneShotRole != FALSE)
			{
				// Start/Stop/Transition are authored from their first pose. A soft entry cost is
				// not enough: a mid-clip frame can otherwise win and the committed playback ends
				// before the authored transition completes.
				const FLOAT EntryWindow = 1.25f / EMath::Max(InDatabase.SampleRate, 1.0f);
				if (Frame.Time > EntryWindow)
				{
					return;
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
					return;
				}
				if ((FrameRole == EMotionDatabaseClipRole::Stop)
					&& (InQuery.CurrentClipSpeed > 0.0f)
					&& (EMath::Abs(ClipStartSpeed - InQuery.CurrentClipSpeed) > MaxSpeedDistance))
				{
					return;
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
					return;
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
			const FLOAT EntryCost = ((bLoopClip == FALSE)
				? Frame.Time * Weights.OneShotEntry : 0.0f);
			// Continuity: staying in the current clip is cheap near the next playhead; switching
			// clips pays a fixed penalty. The old code charged the fixed term to the switch and
			// a growing term to staying, which made every frame switch clips.
			FLOAT ContinuityCost = 0.0f;
			if (Frame.ClipIndex == InQuery.CurrentClipIndex)
			{
				const FLOAT TimeDelta = Frame.Time - InQuery.CurrentTime;
				ContinuityCost = TimeDelta * TimeDelta * Weights.Continuity;
			}
			else if (InQuery.CurrentClipIndex >= 0)
			{
				ContinuityCost = Weights.Continuity * 0.25f;
			}
			// Additive contact penalty: only feet the query expects to be planted but the baked
			// frame swings are charged. This keeps idle (two contacts) compatible with a
			// single-support walk frame.
			UINT8 MissingContact = static_cast<UINT8>(InQuery.FootContactMask & (~Frame.Contact.Mask));
			FLOAT ContactCost = 0.0f;
			while (MissingContact != 0u)
			{
				ContactCost += Weights.Contact;
				MissingContact = static_cast<UINT8>(MissingContact & (MissingContact - 1u));
			}
			const FLOAT BaseCost = RootCost + TrajectoryCost + FootPositionCost + FootVelocityCost
				+ TurnRateCost + EntryCost + ContinuityCost;
			const FLOAT Cost = BaseCost + ContactCost;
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
		};
		// Current-clip frames are evaluated first so the block lower bound can be compared with
		// the exact best stay-in-clip cost. The main pass skips them to avoid duplicates.
		if (InQuery.CurrentClipIndex >= 0)
		{
			for (INT32 FrameIndex = 0; FrameIndex < InData.Frames.Num(); FrameIndex++)
			{
				if ((InQuery.CurrentClipIndex >= 0)
					&& (InData.Frames[FrameIndex].ClipIndex == InQuery.CurrentClipIndex))
				{
					EvaluateFrame(FrameIndex);
				}
			}
		}
		auto GetFeatureWeight = [&Weights](INT32 FeatureIndex) -> FLOAT
		{
			if (FeatureIndex < 2)
			{
				return Weights.RootVelocity;
			}
			if (FeatureIndex < 8)
			{
				return Weights.Trajectory;
			}
			if (FeatureIndex < 14)
			{
				return Weights.FootPosition;
			}
			if (FeatureIndex < 20)
			{
				return Weights.FootVelocity;
			}
			return Weights.TurnRate;
		};
		if (InData.Buckets.Num() > 0)
		{
			for (INT32 BucketIndex = 0; BucketIndex < InData.Buckets.Num(); BucketIndex++)
			{
				const FMotionDatabaseBucket& Bucket = InData.Buckets[BucketIndex];
				if ((InQuery.RoleMask & MotionDatabaseClipRoleBit(Bucket.Role)) == 0u)
				{
					continue;
				}
				if ((InQuery.bFilterStance != FALSE) && (Bucket.Stance != EMotionDatabaseStance::Any)
					&& (Bucket.Stance != InQuery.DesiredStance))
				{
					continue;
				}
				FLOAT PruneThreshold = ((Result.CandidateNum >= FMotionSearchResult::MaxCandidateNum)
					? Result.Candidates[FMotionSearchResult::MaxCandidateNum - 1].Cost : FLT_MAX);
				if (InQuery.CurrentClipIndex >= 0)
				{
					// A block may improve either the top-N list or the stay-in-clip candidate;
					// skip it only when it cannot do both.
					PruneThreshold = EMath::Max(PruneThreshold, BestCurrentClipCost);
				}
				for (INT32 BlockIndex = 0; BlockIndex < Bucket.Blocks.Num(); BlockIndex++)
				{
					const FMotionDatabaseFeatureBlock& Block = Bucket.Blocks[BlockIndex];
					FLOAT LowerBound = 0.0f;
					for (INT32 FeatureIndex = 0; FeatureIndex < InData.FeatureNum; FeatureIndex++)
					{
						const FLOAT ChannelWeight = GetFeatureWeight(FeatureIndex);
						if (ChannelWeight <= 0.0f)
						{
							continue;
						}
						const FLOAT QueryValue = InQuery.Features[FeatureIndex];
						FLOAT Delta = 0.0f;
						if (QueryValue < Block.Min[FeatureIndex])
						{
							Delta = Block.Min[FeatureIndex] - QueryValue;
						}
						else if (QueryValue > Block.Max[FeatureIndex])
						{
							Delta = QueryValue - Block.Max[FeatureIndex];
						}
						LowerBound += ChannelWeight * Delta * Delta;
						if (LowerBound >= PruneThreshold)
						{
							break;
						}
					}
					if (LowerBound >= PruneThreshold)
					{
						continue;
					}
					for (INT32 BlockFrame = 0; BlockFrame < Block.FrameCount; BlockFrame++)
					{
						const INT32 FrameIndex = Bucket.FrameIndices[Block.FirstFrame + BlockFrame];
						if ((InQuery.CurrentClipIndex >= 0)
							&& (InData.Frames[FrameIndex].ClipIndex == InQuery.CurrentClipIndex))
						{
							continue;
						}
						EvaluateFrame(FrameIndex);
					}
				}
			}
		}
		else
		{
			for (INT32 FrameIndex = 0; FrameIndex < InData.Frames.Num(); FrameIndex++)
			{
				if ((InQuery.CurrentClipIndex >= 0)
					&& (InData.Frames[FrameIndex].ClipIndex == InQuery.CurrentClipIndex))
				{
					continue;
				}
				EvaluateFrame(FrameIndex);
			}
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
			Result.ContinuityCost = Best.ContinuityCost;
			Result.FootCost = Best.FootPositionCost + Best.FootVelocityCost + Best.ContactCost;
		}
#if ENGINE_EDITOR_ONLY || ENGINE_DEBUG_MODE
		const UINT64 EndTicks = EBaseTimer::GetClockTicks();
		Result.SearchMilliseconds = static_cast<FLOAT>(
			EBaseTimer::TicksToSeconds(EndTicks - StartTicks) * 1000.0);
#else
		// Shipping builds do not consume the diagnostic timing; avoid two clock reads per search.
		Result.SearchMilliseconds = 0.0f;
#endif
		return Result;
	}

}
