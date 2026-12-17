#include <Animation/Graph/AnimationGraphBlendSpace.h>
#include <Animation/Core/AnimationRootMotion.h>

#include <AnimationAsset/AnimationAsset.h>
#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{
	namespace
	{
		// Half the L1 distance between normalized sample-weight vectors needed to start a
		// BlendSpace transient. 0.5 is a full endpoint switch; smaller edits stay linear.
		constexpr FLOAT GBlendSpaceInertiaWeightDelta = 0.5f;
		constexpr FLOAT GBlendSpaceActiveWeight = 1.0e-5f;
		// Delaunay construction is O(N^2) per sample and only runs on binding; very large
		// sample sets keep the previous inverse-distance path.
		constexpr INT32 GBlendSpaceTriangulationMaxSamples = 32;
		constexpr FLOAT GBlendSpaceTriangulationEpsilon = 1.0e-6f;

		FLOAT TriangleCross(const Vector2& InA, const Vector2& InB, const Vector2& InC)
		{
			return ((InB.x - InA.x) * (InC.y - InA.y))
				- ((InB.y - InA.y) * (InC.x - InA.x));
		}

		BOOL32 CircumcircleContains(const Vector2& InA, const Vector2& InB, const Vector2& InC
			, const Vector2& InPoint)
		{
			const FLOAT Bx = InB.x - InA.x;
			const FLOAT By = InB.y - InA.y;
			const FLOAT Cx = InC.x - InA.x;
			const FLOAT Cy = InC.y - InA.y;
			const FLOAT D = 2.0f * ((Bx * Cy) - (By * Cx));
			if (EMath::Abs(D) <= GBlendSpaceTriangulationEpsilon)
			{
				return FALSE;
			}
			const FLOAT B2 = (Bx * Bx) + (By * By);
			const FLOAT C2 = (Cx * Cx) + (Cy * Cy);
			const FLOAT CenterX = ((Cy * B2) - (By * C2)) / D;
			const FLOAT CenterY = ((Bx * C2) - (Cx * B2)) / D;
			const FLOAT DeltaX = (InPoint.x - InA.x) - CenterX;
			const FLOAT DeltaY = (InPoint.y - InA.y) - CenterY;
			const FLOAT RadiusSquared = (CenterX * CenterX) + (CenterY * CenterY);
			// Include points on the circumcircle so regular grids (co-circular corners) get a
			// deterministic, non-overlapping diagonal instead of keeping all four triangles.
			const FLOAT Tolerance = 1.0e-4f * EMath::Max(1.0f, RadiusSquared);
			return (((DeltaX * DeltaX) + (DeltaY * DeltaY)) <= (RadiusSquared + Tolerance)) ? TRUE : FALSE;
		}

		// A named float curve on the clip acts as a marker list: its key times are the
		// contacts/events the blend space aligns on. Values are ignored.
		BOOL32 GetSyncMarkerTimes(const ESkeletonAnimationClip* InClip, const EName& InCurveName
			, FLOAT InDuration, TArray<FLOAT>& OutTimes)
		{
			OutTimes.Empty();
			if ((!InClip) || (InCurveName.IsValid() == FALSE) || (InDuration <= 0.0f))
			{
				return FALSE;
			}
			const EFloatAnimationCurve* SyncCurve = nullptr;
			for (INT32 CurveIndex = 0; CurveIndex < InClip->FloatCurves.Num(); CurveIndex++)
			{
				if (InClip->FloatCurves[CurveIndex].Name == InCurveName)
				{
					SyncCurve = &InClip->FloatCurves[CurveIndex];
					break;
				}
			}
			if ((!SyncCurve) || (SyncCurve->Keys.Num() < 2))
			{
				return FALSE;
			}
			const FLOAT TicksPerSecond = ((InClip->TicksPerSecond > 1.0e-3f)
				? InClip->TicksPerSecond : EEngineSettings::ENGINE_ANIMATION_DEFAULT_TICKS_PER_SECOND);
			if (TicksPerSecond <= 0.0f)
			{
				return FALSE;
			}
			for (INT32 KeyIndex = 0; KeyIndex < SyncCurve->Keys.Num(); KeyIndex++)
			{
				const FLOAT TimeSeconds = SyncCurve->Keys[KeyIndex].Time / TicksPerSecond;
				if ((TimeSeconds >= 0.0f) && (TimeSeconds <= InDuration))
				{
					OutTimes.Add(TimeSeconds);
				}
			}
			if (OutTimes.Num() < 2)
			{
				OutTimes.Empty();
				return FALSE;
			}
			OutTimes.Sort([](const FLOAT& InA, const FLOAT& InB) -> BOOL32
				{
					return ((InA < InB) ? TRUE : FALSE);
				});
			return TRUE;
		}
	}

	BOOL32 FAnimNode_BlendSpace::SetBlendSpace(const EAnimBlendSpace* InBlendSpace, const ESkeleton* InSkeleton
		, const TArray<const ESkeletonAnimation*>& InSampleAnimations)
	{
		Clear();
		if ((!InBlendSpace) || (!InSkeleton) || (!InBlendSpace->IsValid()))
		{
			return FALSE;
		}
		if (InSampleAnimations.Num() != InBlendSpace->Samples.Num())
		{
			return FALSE;
		}

		BlendSpace = InBlendSpace;
		Skeleton = InSkeleton;
		bSyncPhases = InBlendSpace->bSyncPhases;
		RebuildInertializationExcludedBones();
		// A zero position is the usual neutral sample, but it must still fall inside the
		// authored axes; otherwise the first evaluation would use an out-of-range position.
		SampleX = InBlendSpace->ClampAxisX(0.0f);
		SampleY = (InBlendSpace->Is2D() ? InBlendSpace->ClampAxisY(0.0f) : 0.0f);

		const INT32 SampleNum = InBlendSpace->Samples.Num();
		RuntimeSamples.SetNum(SampleNum);
		SamplePoses.SetNum(SampleNum);
		Weights.SetNum(SampleNum);
		for (INT32 SampleIndex = 0; SampleIndex < SampleNum; SampleIndex++)
		{
			Weights[SampleIndex] = 0.0f;
			if ((BoneContainer) && (BoneContainer->IsValid()))
			{
				SamplePoses[SampleIndex].ResetToDefault(*InSkeleton, *BoneContainer);
			}
			else
			{
				SamplePoses[SampleIndex].ResetToDefault(*InSkeleton);
			}

			const EAnimBlendSpaceSample& Sample = InBlendSpace->Samples[SampleIndex];
			const ESkeletonAnimation* Animation = InSampleAnimations[SampleIndex];
			FRuntimeSample& RuntimeSample = RuntimeSamples[SampleIndex];
			RuntimeSample.Animation = Animation;
			if ((!Animation) || (Sample.ClipName.Length() <= 0u))
			{
				continue;
			}

			INT32 ClipIndex = -1;
			if (!Animation->GetAnimationClipMapping().FindValue(Sample.ClipName, ClipIndex))
			{
				continue;
			}
			const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(ClipIndex);
			if (!Clip)
			{
				continue;
			}
			if (!RuntimeSample.Binding.Bind(InSkeleton, Animation))
			{
				continue;
			}
			RuntimeSample.Binding.SetBoneLODDepth(BoneLODDepth);

			RuntimeSample.ClipIndex = ClipIndex;
			RuntimeSample.Player.SetClip(Clip, ClipIndex);
			RuntimeSample.Player.SetLoopMode(LoopMode);
			RuntimeSample.Player.SetPlayRate(PlayRate);
			RuntimeSample.Player.Play();
		}

		// Cache sync marker times once per binding. The per-frame sync pass then does no
		// clip-curve scans, string compares or sorting.
		SyncCurveNames.Empty();
		for (INT32 GroupIndex = 0; GroupIndex < InBlendSpace->SyncCurveNames.Num(); GroupIndex++)
		{
			const EName& CurveName = InBlendSpace->SyncCurveNames[GroupIndex];
			if ((CurveName.IsValid() != FALSE) && (SyncCurveNames.Find(CurveName) < 0))
			{
				SyncCurveNames.Add(CurveName);
			}
		}
		if ((InBlendSpace->SyncCurveName.IsValid() != FALSE)
			&& (SyncCurveNames.Find(InBlendSpace->SyncCurveName) < 0))
		{
			SyncCurveNames.Add(InBlendSpace->SyncCurveName);
		}
		const INT32 CurveNum = SyncCurveNames.Num();
		SampleSyncMarkers.Empty();
		if (CurveNum > 0)
		{
			SampleSyncMarkers.SetNum(SampleNum * CurveNum);
			for (INT32 SampleIndex = 0; SampleIndex < SampleNum; SampleIndex++)
			{
				const FRuntimeSample& RuntimeSample = RuntimeSamples[SampleIndex];
				const ESkeletonAnimationClip* Clip = (RuntimeSample.Player.GetClip());
				const FLOAT Duration = RuntimeSample.Player.GetClipDurationSeconds();
				for (INT32 CurveIndex = 0; CurveIndex < CurveNum; CurveIndex++)
				{
					TArray<FLOAT>& Markers = SampleSyncMarkers[SampleIndex * CurveNum + CurveIndex];
					Markers.Empty();
					if (Clip)
					{
						GetSyncMarkerTimes(Clip, SyncCurveNames[CurveIndex], Duration, Markers);
					}
				}
			}
		}

		BuildTriangulation();
		RebuildInertializationExcludedBones();
		ComputeWeights();
		bWeightsDirty = FALSE;
		return HasUsableSamples();
	}

	void FAnimNode_BlendSpace::Clear()
	{
		BlendSpace = nullptr;
		Skeleton = nullptr;
		RuntimeSamples.Empty();
		SamplePoses.Empty();
		Weights.Empty();
		BoundaryEdges.Empty();
		SyncCurveNames.Empty();
		SampleSyncMarkers.Empty();
		bWeightsDirty = TRUE;
		SampleX = 0.0f;
		SampleY = 0.0f;
		PlayRate = 1.0f;
		LoopMode = ANIMATION_LOOP_REPEAT;
		bSyncPhases = TRUE;
		ResetTriangulation();
		ResetInertialization();
		ResetRootMotionReferenceState();
	}

	BOOL32 FAnimNode_BlendSpace::HasBlendSpace() const
	{
		return ((BlendSpace != nullptr) ? TRUE : FALSE);
	}

	BOOL32 FAnimNode_BlendSpace::HasUsableSamples() const
	{
		for (INT32 SampleIndex = 0; SampleIndex < RuntimeSamples.Num(); SampleIndex++)
		{
			if (IsSampleUsable(SampleIndex))
			{
				return TRUE;
			}
		}
		return FALSE;
	}

	const EAnimBlendSpace* FAnimNode_BlendSpace::GetBlendSpace() const
	{
		return BlendSpace;
	}

	void FAnimNode_BlendSpace::SetSamplePosition(FLOAT InX, FLOAT InY)
	{
		const FLOAT NewX = (BlendSpace ? BlendSpace->ClampAxisX(InX) : InX);
		const FLOAT NewY = (BlendSpace ? (BlendSpace->Is2D() ? BlendSpace->ClampAxisY(InY) : 0.0f) : InY);
		if ((NewX != SampleX) || (NewY != SampleY))
		{
			SampleX = NewX;
			SampleY = NewY;
			ComputeWeights();
			bWeightsDirty = FALSE;
		}
	}

	FLOAT FAnimNode_BlendSpace::GetSamplePositionX() const
	{
		return SampleX;
	}

	FLOAT FAnimNode_BlendSpace::GetSamplePositionY() const
	{
		return SampleY;
	}

	void FAnimNode_BlendSpace::SetBoneLODDepth(INT32 InDepth)
	{
		BoneLODDepth = EMath::Max(InDepth, 0);
		for (INT32 SampleIndex = 0; SampleIndex < RuntimeSamples.Num(); SampleIndex++)
		{
			if (RuntimeSamples[SampleIndex].Animation)
			{
				RuntimeSamples[SampleIndex].Binding.SetBoneLODDepth(BoneLODDepth);
			}
		}
	}

	INT32 FAnimNode_BlendSpace::GetBoneLODDepth() const
	{
		return BoneLODDepth;
	}

	void FAnimNode_BlendSpace::SetBoneContainer(const FBoneContainer* InBoneContainer)
	{
		BoneContainer = ((InBoneContainer) && (InBoneContainer->IsValid())) ? InBoneContainer : nullptr;
		// Sample poses are sized by the previous container. Invalidate them so a paused graph
		// cannot blend a stale dense pose with the new compact output.
		for (INT32 SampleIndex = 0; SampleIndex < SamplePoses.Num(); SampleIndex++)
		{
			FAnimPose& SamplePose = SamplePoses[SampleIndex];
			if (Skeleton && BoneContainer)
			{
				SamplePose.ResetToDefault(*Skeleton, *BoneContainer);
			}
			else
			{
				SamplePose.Reset(0);
			}
			SamplePose.bValid = FALSE;
		}
		RebuildInertializationExcludedBones();
		ResetInertialization();
	}

	void FAnimNode_BlendSpace::SetSyncPhasesEnabled(BOOL32 InIsEnabled)
	{
		bSyncPhases = ((InIsEnabled != FALSE) ? TRUE : FALSE);
	}

	BOOL32 FAnimNode_BlendSpace::IsSyncPhasesEnabled() const
	{
		return bSyncPhases;
	}

	void FAnimNode_BlendSpace::SetPlayRate(FLOAT InPlayRate)
	{
		PlayRate = InPlayRate;
		for (INT32 SampleIndex = 0; SampleIndex < RuntimeSamples.Num(); SampleIndex++)
		{
			RuntimeSamples[SampleIndex].Player.SetPlayRate(InPlayRate);
		}
	}

	FLOAT FAnimNode_BlendSpace::GetPlayRate() const
	{
		return PlayRate;
	}

	void FAnimNode_BlendSpace::SetLoopMode(EAnimationLoopMode InLoopMode)
	{
		LoopMode = InLoopMode;
		for (INT32 SampleIndex = 0; SampleIndex < RuntimeSamples.Num(); SampleIndex++)
		{
			RuntimeSamples[SampleIndex].Player.SetLoopMode(InLoopMode);
		}
	}

	EAnimationLoopMode FAnimNode_BlendSpace::GetLoopMode() const
	{
		return LoopMode;
	}

	void FAnimNode_BlendSpace::SetPositionSeconds(FLOAT InPositionSeconds)
	{
		const EAnimationClipPlayer* ReferencePlayer = GetDominantPlayer();
		FLOAT ReferenceDuration = (ReferencePlayer ? ReferencePlayer->GetClipDurationSeconds() : 0.0f);
		if (ReferenceDuration <= 0.0f)
		{
			for (INT32 SampleIndex = 0; SampleIndex < RuntimeSamples.Num(); SampleIndex++)
			{
				if (IsSampleUsable(SampleIndex))
				{
					ReferenceDuration = RuntimeSamples[SampleIndex].Player.GetClipDurationSeconds();
					if (ReferenceDuration > 0.0f)
					{
						break;
					}
				}
			}
		}
		const FLOAT Phase = ((ReferenceDuration > 0.0f)
			? EMath::Clamp(InPositionSeconds / ReferenceDuration, 0.0f, 1.0f) : 0.0f);
		for (INT32 SampleIndex = 0; SampleIndex < RuntimeSamples.Num(); SampleIndex++)
		{
			if (!IsSampleUsable(SampleIndex))
			{
				continue;
			}
			EAnimationClipPlayer& SamplePlayer = RuntimeSamples[SampleIndex].Player;
			const FLOAT SampleDuration = SamplePlayer.GetClipDurationSeconds();
			SamplePlayer.SetPositionSeconds(Phase * SampleDuration);
		}
		ResetInertialization();
		ResetRootMotionReferenceState();
	}

	FLOAT FAnimNode_BlendSpace::GetPositionSeconds() const
	{
		const EAnimationClipPlayer* Player = GetDominantPlayer();
		return (Player ? Player->GetPositionSeconds() : 0.0f);
	}

	void FAnimNode_BlendSpace::Pause()
	{
		for (INT32 SampleIndex = 0; SampleIndex < RuntimeSamples.Num(); SampleIndex++)
		{
			RuntimeSamples[SampleIndex].Player.Pause();
		}
	}

	void FAnimNode_BlendSpace::Resume()
	{
		for (INT32 SampleIndex = 0; SampleIndex < RuntimeSamples.Num(); SampleIndex++)
		{
			if (IsSampleUsable(SampleIndex))
			{
				RuntimeSamples[SampleIndex].Player.Play();
			}
		}
	}

	void FAnimNode_BlendSpace::Stop()
	{
		Pause();
		SetPositionSeconds(0.0f);
		ResetRootMotionReferenceState();
	}

	BOOL32 FAnimNode_BlendSpace::IsPlaying() const
	{
		for (INT32 SampleIndex = 0; SampleIndex < RuntimeSamples.Num(); SampleIndex++)
		{
			if ((IsSampleUsable(SampleIndex)) && (RuntimeSamples[SampleIndex].Player.IsPlaying()))
			{
				return TRUE;
			}
		}
		return FALSE;
	}

	const ESkeletonAnimationClip* FAnimNode_BlendSpace::GetDominantClip() const
	{
		const EAnimationClipPlayer* Player = GetDominantPlayer();
		return (Player ? Player->GetClip() : nullptr);
	}

	const EAnimationClipPlayer* FAnimNode_BlendSpace::GetDominantPlayer() const
	{
		INT32 DominantIndex = -1;
		FLOAT DominantWeight = 0.0f;
		for (INT32 SampleIndex = 0; SampleIndex < RuntimeSamples.Num(); SampleIndex++)
		{
			if ((!IsSampleUsable(SampleIndex)) || (SampleIndex >= Weights.Num()))
			{
				continue;
			}
			if (Weights[SampleIndex] > DominantWeight)
			{
				DominantWeight = Weights[SampleIndex];
				DominantIndex = SampleIndex;
			}
		}
		return ((DominantIndex >= 0) ? (&RuntimeSamples[DominantIndex].Player) : nullptr);
	}

	void FAnimNode_BlendSpace::SetInertialization(BOOL32 InIsEnabled, FLOAT InBlendTime)
	{
		bInertializationEnabled = ((InIsEnabled != FALSE) ? TRUE : FALSE);
		InertializationBlendTime = EMath::Max(InBlendTime, 0.0f);
		ResetInertialization();
	}

	void FAnimNode_BlendSpace::SetPreviousOutputPose(const FAnimPose* InPose)
	{
		PreviousOutputPose = InPose;
	}

	BOOL32 FAnimNode_BlendSpace::IsInertializing() const
	{
		return Inertialization.IsActive();
	}

	FLOAT FAnimNode_BlendSpace::GetInertializationAlpha() const
	{
		return Inertialization.GetAlpha();
	}

	void FAnimNode_BlendSpace::ResetInertialization()
	{
		Inertialization.Reset();
		LastWeights.Empty();
		PreviousOutputPose = nullptr;
	}

	void FAnimNode_BlendSpace::ResetRootMotionReferenceState()
	{
		bDominantChangePending = FALSE;
		PendingOldDominantIndex = -1;
		PendingNewDominantIndex = -1;
		PendingAlignmentUpdateSerial = 0xFFFFFFFFFFFFFFFFull;
		AlignmentComputedUpdateSerial = 0xFFFFFFFFFFFFFFFFull;
		AlignmentDelta = FAnimRootMotionDelta();
		PreviousOutputRebaseTransform = Matrix4x4::Identity();
		bHasPreviousOutputRebase = FALSE;
		LastOutputPoseScratch.bValid = FALSE;
		LastOutputPoseScratch.LocalTransforms.SetNum(0);
		LastDominantSampleIndex = -1;
	}

	void FAnimNode_BlendSpace::AppendRootMotionExcludedBones(const ESkeleton* InSkeleton
		, const FBoneContainer* InBoneContainer, TArray<INT32>& InOutPoseIndices) const
	{
		const ESkeleton* UsedSkeleton = (InSkeleton ? InSkeleton : Skeleton);
		if (!UsedSkeleton)
		{
			return;
		}
		EAnimRootMotion::AppendSkeletonRootBoneIndices(UsedSkeleton
			, (InBoneContainer ? InBoneContainer : BoneContainer), InOutPoseIndices);
	}

	void FAnimNode_BlendSpace::RebuildInertializationExcludedBones()
	{
		InertializationExcludedBones.Empty();
		if (!Skeleton)
		{
			return;
		}
		for (INT32 BoneIndex = 0; BoneIndex < Skeleton->GetBoneCount(); BoneIndex++)
		{
			if (Skeleton->GetBonePart()[BoneIndex].Parent >= 0)
			{
				continue;
			}
			INT32 ExcludedPoseIndex = BoneIndex;
			if (BoneContainer)
			{
				ExcludedPoseIndex = BoneContainer->GetCompactBoneIndex(BoneIndex);
			}
			if (ExcludedPoseIndex >= 0)
			{
				InertializationExcludedBones.Add(ExcludedPoseIndex);
			}
		}
		AppendRootMotionExcludedBones(Skeleton, BoneContainer, InertializationExcludedBones);
	}

	void FAnimNode_BlendSpace::Update(const FAnimUpdateContext& InContext)
	{
		UpdateSerial += 1u;
		bHasPreviousOutputRebase = FALSE;
		AlignmentDelta = FAnimRootMotionDelta();
		if ((!BlendSpace) || (!Skeleton))
		{
			PreviousOutputPose = nullptr;
			return;
		}

		// Clocks, weights and phase alignment stay on the game thread; sample resampling and
		// pose building run in const Evaluate.
		Inertialization.Advance(InContext.DeltaSeconds);
		if (bWeightsDirty != FALSE)
		{
			ComputeWeights();
			bWeightsDirty = FALSE;
		}
		if (InContext.bRootMotionEnabled != FALSE)
		{
			INT32 NewDominantIndex = -1;
			FLOAT BestWeight = 0.0f;
			for (INT32 SampleIndex = 0; SampleIndex < RuntimeSamples.Num(); SampleIndex++)
			{
				if ((!IsSampleUsable(SampleIndex)) || (SampleIndex >= Weights.Num()))
				{
					continue;
				}
				if (Weights[SampleIndex] > BestWeight)
				{
					BestWeight = Weights[SampleIndex];
					NewDominantIndex = SampleIndex;
				}
			}
			if ((LastDominantSampleIndex >= 0) && (NewDominantIndex >= 0)
				&& (NewDominantIndex != LastDominantSampleIndex))
			{
				bDominantChangePending = TRUE;
				PendingOldDominantIndex = LastDominantSampleIndex;
				PendingNewDominantIndex = NewDominantIndex;
				PendingAlignmentUpdateSerial = UpdateSerial;
			}
			LastDominantSampleIndex = NewDominantIndex;
		}
		else
		{
			LastDominantSampleIndex = -1;
		}
		for (INT32 SampleIndex = 0; SampleIndex < RuntimeSamples.Num(); SampleIndex++)
		{
			if ((IsSampleUsable(SampleIndex)) && (RuntimeSamples[SampleIndex].Player.IsPlaying()))
			{
				RuntimeSamples[SampleIndex].Player.Advance(InContext.DeltaSeconds);
			}
		}
		SynchronizePhases();
	}

	void FAnimNode_BlendSpace::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		const FBoneContainer* Container = ((InContext.BoneContainer) && (InContext.BoneContainer->IsValid())
			? InContext.BoneContainer : BoneContainer);
		if ((Container) && (!Container->IsValid()))
		{
			Container = nullptr;
		}
		if ((!BlendSpace) || (!Skeleton))
		{
			OutPose.Reset(0);
			return;
		}
		if (bWeightsDirty != FALSE)
		{
			ComputeWeights();
			bWeightsDirty = FALSE;
		}
		SamplePlayers(InContext.bRootMotionEnabled);
		INT32 ReferenceSampleIndex = -1;
		if (InContext.bRootMotionEnabled != FALSE)
		{
			FLOAT BestWeight = 0.0f;
			for (INT32 SampleIndex = 0; SampleIndex < RuntimeSamples.Num(); SampleIndex++)
			{
				if ((!IsSampleUsable(SampleIndex)) || (SampleIndex >= Weights.Num())
					|| (Weights[SampleIndex] <= 1.0e-5f))
				{
					continue;
				}
				if (Weights[SampleIndex] > BestWeight)
				{
					BestWeight = Weights[SampleIndex];
					ReferenceSampleIndex = SampleIndex;
				}
			}
			if ((ReferenceSampleIndex >= 0) && (ReferenceSampleIndex < SamplePoses.Num())
				&& (SamplePoses[ReferenceSampleIndex].bValid != FALSE))
			{
				if ((bDominantChangePending != FALSE)
					&& (PendingAlignmentUpdateSerial == UpdateSerial)
					&& (AlignmentComputedUpdateSerial != UpdateSerial))
				{
					AlignmentComputedUpdateSerial = UpdateSerial;
					AlignmentDelta = FAnimRootMotionDelta();
					PreviousOutputRebaseTransform = Matrix4x4::Identity();
					bHasPreviousOutputRebase = FALSE;
					const INT32 NewIndex = ((PendingNewDominantIndex >= 0)
						&& (PendingNewDominantIndex < RuntimeSamples.Num()))
						? PendingNewDominantIndex : ReferenceSampleIndex;
					const ESkeletonAnimationClip* OldClip = ((PendingOldDominantIndex >= 0)
						&& (PendingOldDominantIndex < RuntimeSamples.Num()))
						? RuntimeSamples[PendingOldDominantIndex].Player.GetClip() : nullptr;
					const ESkeletonAnimationClip* NewClip = ((NewIndex >= 0) && (NewIndex < RuntimeSamples.Num()))
						? RuntimeSamples[NewIndex].Player.GetClip() : nullptr;
					const FAnimPose* PreviousPose = PreviousOutputPose;
					if ((!PreviousPose) && (LastOutputPoseScratch.bValid != FALSE))
					{
						PreviousPose = &LastOutputPoseScratch;
					}
					const FAnimPose* NewPose = ((NewIndex >= 0) && (NewIndex < SamplePoses.Num())
						&& (SamplePoses[NewIndex].bValid != FALSE))
						? &SamplePoses[NewIndex] : &SamplePoses[ReferenceSampleIndex];
					if ((PreviousPose) && (PreviousPose->bValid != FALSE) && (OldClip) && (NewClip))
					{
						FAnimRootMotionDelta Delta;
						Matrix4x4 RebaseTransform = Matrix4x4::Identity();
						if (EAnimRootMotion::ComputeClipSwitchRootAlignmentForClips(*Skeleton
							, Container, OldClip, NewClip, *PreviousPose, *NewPose, Delta
							, RebaseTransform, TRUE))
						{
							AlignmentDelta = Delta;
							PreviousOutputRebaseTransform = RebaseTransform;
							bHasPreviousOutputRebase = TRUE;
						}
					}
					bDominantChangePending = FALSE;
				}
				const ESkeletonAnimationClip* ReferenceClip =
					RuntimeSamples[ReferenceSampleIndex].Player.GetClip();
				if (ReferenceClip)
				{
					for (INT32 SampleIndex = 0; SampleIndex < RuntimeSamples.Num(); SampleIndex++)
					{
						if ((SampleIndex == ReferenceSampleIndex) || (!IsSampleUsable(SampleIndex))
							|| (SampleIndex >= Weights.Num()) || (Weights[SampleIndex] <= 1.0e-5f)
							|| (SampleIndex >= SamplePoses.Num())
							|| (SamplePoses[SampleIndex].bValid == FALSE))
						{
							continue;
						}
						const ESkeletonAnimationClip* SampleClip =
							RuntimeSamples[SampleIndex].Player.GetClip();
						if (!SampleClip)
						{
							continue;
						}
						FAnimRootMotionDelta SampleDelta;
						Matrix4x4 RebaseTransform = Matrix4x4::Identity();
						if (EAnimRootMotion::ComputeClipSwitchRootAlignmentForClips(*Skeleton
							, Container, SampleClip, ReferenceClip, SamplePoses[SampleIndex]
							, SamplePoses[ReferenceSampleIndex], SampleDelta, RebaseTransform, FALSE))
						{
							EAnimRootMotion::ApplyPoseComponentTransform(*Skeleton, Container
								, SamplePoses[SampleIndex], RebaseTransform);
						}
					}
				}
			}
		}
		const FAnimPose* PreviousOutput = PreviousOutputPose;
		FAnimPose RebasedPreviousOutputScratch;
		if ((PreviousOutput) && (bHasPreviousOutputRebase != FALSE) && (Skeleton))
		{
			RebasedPreviousOutputScratch.CopyFrom(*PreviousOutput);
			EAnimRootMotion::ApplyPoseComponentTransform(*Skeleton, Container
				, RebasedPreviousOutputScratch, PreviousOutputRebaseTransform);
			PreviousOutput = &RebasedPreviousOutputScratch;
		}
		if ((bInertializationEnabled != FALSE) && (PreviousOutput)
			&& (PreviousOutput->bValid != FALSE) && (PreviousOutput->LocalTransforms.Num() > 0)
			&& (LastWeights.Num() == Weights.Num()) && (InertializationBlendTime > 0.0f))
		{
			FLOAT WeightDelta = 0.0f;
			for (INT32 WeightIndex = 0; WeightIndex < Weights.Num(); WeightIndex++)
			{
				WeightDelta += EMath::Abs(Weights[WeightIndex] - LastWeights[WeightIndex]);
			}
			WeightDelta *= 0.5f;
			if (WeightDelta > GBlendSpaceInertiaWeightDelta)
			{
				FAnimPose TargetPose;
				BlendSamples(Container, TargetPose);
				if ((TargetPose.bValid != FALSE) && (TargetPose.LocalTransforms.Num() > 0))
				{
					const TArray<INT32>* ExcludedBones = &InertializationExcludedBones;
					TArray<INT32> FilteredExcludedBones;
					if ((InContext.bRootMotionEnabled != FALSE) && (Skeleton))
					{
						FilteredExcludedBones = InertializationExcludedBones;
						EAnimRootMotion::RemoveSkeletonRootBoneIndices(*Skeleton, Container
							, FilteredExcludedBones);
						ExcludedBones = ((FilteredExcludedBones.Num() > 0)
							? &FilteredExcludedBones : nullptr);
					}
					Inertialization.Begin(*PreviousOutput, TargetPose, TArray<EBoneTransform>()
						, InertializationBlendTime, ExcludedBones);
				}
			}
		}
		LastWeights.SetNum(Weights.Num());
		for (INT32 WeightIndex = 0; WeightIndex < Weights.Num(); WeightIndex++)
		{
			LastWeights[WeightIndex] = Weights[WeightIndex];
		}
		PreviousOutputPose = nullptr;
		if (Inertialization.IsActive())
		{
			// Only a transition needs the target pose as a separate buffer.
			FAnimPose TargetPose;
			BlendSamples(Container, TargetPose);
			Inertialization.Apply(TargetPose, OutPose);
			OutPose.RootMotion = TargetPose.RootMotion;
		}
		else
		{
			// Steady state blends straight into the caller's pose, avoiding a full-pose
			// temporary and the CopyFrom that used to follow it.
			BlendSamples(Container, OutPose);
		}
		if ((InContext.bRootMotionEnabled != FALSE)
			&& (AlignmentComputedUpdateSerial == UpdateSerial))
		{
			OutPose.RootMotion = EAnimRootMotion::ComposeDeltas(AlignmentDelta, OutPose.RootMotion);
		}
		if (InContext.bRootMotionEnabled != FALSE)
		{
			LastOutputPoseScratch.CopyFrom(OutPose);
		}
		else
		{
			LastOutputPoseScratch.bValid = FALSE;
		}
	}

	void FAnimNode_BlendSpace::BlendSamples(const FBoneContainer* InContainer, FAnimPose& OutPose) const
	{
		if (!Skeleton)
		{
			OutPose.Reset(0);
			return;
		}
		if (InContainer)
		{
			OutPose.ResetToDefault(*Skeleton, *InContainer);
		}
		else
		{
			OutPose.ResetToDefault(*Skeleton);
		}
		FAnimRootMotionDelta BlendedRootMotion;
		FLOAT RootMotionWeight = 0.0f;
		EAnimRootMotion::ResetWeightedBlend(BlendedRootMotion, RootMotionWeight);
		OutPose.RootMotion = FAnimRootMotionDelta();
		OutPose.bValid = TRUE;

		FLOAT TotalWeight = 0.0f;
		for (INT32 SampleIndex = 0; SampleIndex < RuntimeSamples.Num(); SampleIndex++)
		{
			if ((!IsSampleUsable(SampleIndex)) || (SampleIndex >= Weights.Num()) || (SampleIndex >= SamplePoses.Num()))
			{
				continue;
			}
			const FLOAT Weight = Weights[SampleIndex];
			if (Weight <= GBlendSpaceActiveWeight)
			{
				continue;
			}
			const FAnimPose& SamplePose = SamplePoses[SampleIndex];
			if ((!SamplePose.bValid) || (SamplePose.LocalTransforms.Num() <= 0))
			{
				continue;
			}

			EAnimCurveMath::Accumulate(OutPose.Curves, SamplePose.Curves, Weight);
			const INT32 BoneNum = EMath::Min(OutPose.LocalTransforms.Num(), SamplePose.LocalTransforms.Num());
			if (TotalWeight <= 0.0f)
			{
				for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
				{
					OutPose.LocalTransforms[BoneIndex] = SamplePose.LocalTransforms[BoneIndex];
				}
				TotalWeight = Weight;
				EAnimRootMotion::AddWeightedDelta(BlendedRootMotion, RootMotionWeight
					, SamplePose.RootMotion, Weight);
				continue;
			}

			const FLOAT NewTotalWeight = TotalWeight + Weight;
			const FLOAT Alpha = (NewTotalWeight > 0.0f) ? (Weight / NewTotalWeight) : 0.0f;
			for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
			{
				const EBoneTransform& SampleTransform = SamplePose.LocalTransforms[BoneIndex];
				EBoneTransform& OutTransform = OutPose.LocalTransforms[BoneIndex];
				OutTransform.Position = Vector3::Lerp(OutTransform.Position, SampleTransform.Position, Alpha);
				OutTransform.Rotation = Quaternion::SLerp(OutTransform.Rotation, SampleTransform.Rotation, Alpha);
				OutTransform.Scaling = Vector3::Lerp(OutTransform.Scaling, SampleTransform.Scaling, Alpha);
			}
			EAnimRootMotion::AddWeightedDelta(BlendedRootMotion, RootMotionWeight
				, SamplePose.RootMotion, Weight);
			TotalWeight = NewTotalWeight;
		}
		OutPose.RootMotion = BlendedRootMotion;
		if ((TotalWeight > GBlendSpaceActiveWeight) && (EMath::Abs(TotalWeight - 1.0f) > GBlendSpaceActiveWeight))
		{
			const FLOAT InverseWeight = 1.0f / TotalWeight;
			for (INT32 CurveIndex = 0; CurveIndex < OutPose.Curves.Num(); CurveIndex++)
			{
				OutPose.Curves[CurveIndex].Value *= InverseWeight;
			}
		}
	}

	INT32 FAnimNode_BlendSpace::GetSampleNum() const
	{
		return RuntimeSamples.Num();
	}

	FLOAT FAnimNode_BlendSpace::GetSampleWeight(INT32 InSampleIndex) const
	{
		return (((InSampleIndex >= 0) && (InSampleIndex < Weights.Num())) ? Weights[InSampleIndex] : 0.0f);
	}

	const EAnimationClipPlayer* FAnimNode_BlendSpace::GetSamplePlayer(INT32 InSampleIndex) const
	{
		return (((InSampleIndex >= 0) && (InSampleIndex < RuntimeSamples.Num()))
			? (&RuntimeSamples[InSampleIndex].Player) : nullptr);
	}

	BOOL32 FAnimNode_BlendSpace::IsSampleUsable(INT32 InSampleIndex) const
	{
		if ((InSampleIndex < 0) || (InSampleIndex >= RuntimeSamples.Num()))
		{
			return FALSE;
		}
		const FRuntimeSample& RuntimeSample = RuntimeSamples[InSampleIndex];
		return (((RuntimeSample.ClipIndex >= 0) && (RuntimeSample.Binding.IsValid())
			&& (RuntimeSample.Player.GetClip() != nullptr)) ? TRUE : FALSE);
	}

	void FAnimNode_BlendSpace::ResetTriangulation()
	{
		Triangles.Empty();
		BoundaryEdges.Empty();
	}

	void FAnimNode_BlendSpace::BuildTriangulation()
	{
		ResetTriangulation();
		if ((!BlendSpace) || (!BlendSpace->Is2D()))
		{
			return;
		}
		TArray<INT32> UsableSamples;
		for (INT32 SampleIndex = 0; SampleIndex < RuntimeSamples.Num(); SampleIndex++)
		{
			if (IsSampleUsable(SampleIndex))
			{
				UsableSamples.Add(SampleIndex);
			}
		}
		const INT32 SampleNum = UsableSamples.Num();
		if ((SampleNum < 3) || (SampleNum > GBlendSpaceTriangulationMaxSamples))
		{
			return;
		}

		TArray<Vector2> Points;
		TArray<INT32> PointToSample;
		Points.SetNum(SampleNum + 3);
		PointToSample.SetNum(SampleNum + 3);
		FLOAT MinX = BlendSpace->Samples[UsableSamples[0]].X;
		FLOAT MaxX = MinX;
		FLOAT MinY = BlendSpace->Samples[UsableSamples[0]].Y;
		FLOAT MaxY = MinY;
		for (INT32 PointIndex = 0; PointIndex < SampleNum; PointIndex++)
		{
			const INT32 SampleIndex = UsableSamples[PointIndex];
			const FLOAT PointX = BlendSpace->Samples[SampleIndex].X;
			const FLOAT PointY = BlendSpace->Samples[SampleIndex].Y;
			Points[PointIndex] = Vector2(PointX, PointY);
			PointToSample[PointIndex] = SampleIndex;
			MinX = EMath::Min(MinX, PointX);
			MaxX = EMath::Max(MaxX, PointX);
			MinY = EMath::Min(MinY, PointY);
			MaxY = EMath::Max(MaxY, PointY);
		}
		const FLOAT Span = EMath::Max(EMath::Max(MaxX - MinX, MaxY - MinY), 1.0f);
		const FLOAT CenterX = (MinX + MaxX) * 0.5f;
		const FLOAT CenterY = (MinY + MaxY) * 0.5f;
		Points[SampleNum] = Vector2(CenterX - (20.0f * Span), CenterY - Span);
		Points[SampleNum + 1] = Vector2(CenterX, CenterY + (20.0f * Span));
		Points[SampleNum + 2] = Vector2(CenterX + (20.0f * Span), CenterY - Span);
		for (INT32 PointIndex = SampleNum; PointIndex < (SampleNum + 3); PointIndex++)
		{
			PointToSample[PointIndex] = -1;
		}

		auto OrientTriangle = [&Points](FBlendSpaceTriangle& InOutTriangle) -> void
		{
			if (TriangleCross(Points[InOutTriangle.A], Points[InOutTriangle.B]
				, Points[InOutTriangle.C]) < 0.0f)
			{
				const INT32 Temp = InOutTriangle.B;
				InOutTriangle.B = InOutTriangle.C;
				InOutTriangle.C = Temp;
			}
		};

		FBlendSpaceTriangle Super;
		Super.A = SampleNum;
		Super.B = SampleNum + 1;
		Super.C = SampleNum + 2;
		OrientTriangle(Super);
		TArray<FBlendSpaceTriangle> LocalTriangles;
		LocalTriangles.Add(Super);

		struct FTriEdge
		{
			INT32 A = -1;
			INT32 B = -1;
		};
		for (INT32 PointIndex = 0; PointIndex < SampleNum; PointIndex++)
		{
			TArray<FBlendSpaceTriangle> KeptTriangles;
			TArray<FTriEdge> Edges;
			for (INT32 TriangleIndex = 0; TriangleIndex < LocalTriangles.Num(); TriangleIndex++)
			{
				const FBlendSpaceTriangle& Triangle = LocalTriangles[TriangleIndex];
				if (CircumcircleContains(Points[Triangle.A], Points[Triangle.B], Points[Triangle.C]
					, Points[PointIndex]) == FALSE)
				{
					KeptTriangles.Add(Triangle);
					continue;
				}
				const INT32 EdgePairs[3][2] =
				{
					{ Triangle.A, Triangle.B },
					{ Triangle.B, Triangle.C },
					{ Triangle.C, Triangle.A }
				};
				for (INT32 EdgeIndex = 0; EdgeIndex < 3; EdgeIndex++)
				{
					FTriEdge Edge;
					Edge.A = EMath::Min(EdgePairs[EdgeIndex][0], EdgePairs[EdgeIndex][1]);
					Edge.B = EMath::Max(EdgePairs[EdgeIndex][0], EdgePairs[EdgeIndex][1]);
					Edges.Add(Edge);
				}
			}
			for (INT32 EdgeIndex = 0; EdgeIndex < Edges.Num(); EdgeIndex++)
			{
				INT32 MatchCount = 0;
				for (INT32 OtherIndex = 0; OtherIndex < Edges.Num(); OtherIndex++)
				{
					if ((Edges[EdgeIndex].A == Edges[OtherIndex].A)
						&& (Edges[EdgeIndex].B == Edges[OtherIndex].B))
					{
						MatchCount++;
					}
				}
				if (MatchCount != 1)
				{
					continue;
				}
				FBlendSpaceTriangle NewTriangle;
				NewTriangle.A = Edges[EdgeIndex].A;
				NewTriangle.B = Edges[EdgeIndex].B;
				NewTriangle.C = PointIndex;
				OrientTriangle(NewTriangle);
				if (EMath::Abs(TriangleCross(Points[NewTriangle.A], Points[NewTriangle.B]
					, Points[NewTriangle.C])) > GBlendSpaceTriangulationEpsilon)
				{
					KeptTriangles.Add(NewTriangle);
				}
			}
			LocalTriangles = KeptTriangles;
		}

		for (INT32 TriangleIndex = 0; TriangleIndex < LocalTriangles.Num(); TriangleIndex++)
		{
			const FBlendSpaceTriangle& Triangle = LocalTriangles[TriangleIndex];
			if ((Triangle.A >= SampleNum) || (Triangle.B >= SampleNum) || (Triangle.C >= SampleNum))
			{
				continue;
			}
			FBlendSpaceTriangle SampleTriangle;
			SampleTriangle.A = PointToSample[Triangle.A];
			SampleTriangle.B = PointToSample[Triangle.B];
			SampleTriangle.C = PointToSample[Triangle.C];
			if ((SampleTriangle.A >= 0) && (SampleTriangle.B >= 0) && (SampleTriangle.C >= 0))
			{
				Triangles.Add(SampleTriangle);
			}
		}

		// Cache the convex-hull boundary edges. An edge shared by two triangles is interior;
		// exactly one occurrence marks the hull. Outside queries then only project onto this
		// short list instead of rebuilding/counting every edge per frame.
		BoundaryEdges.Empty();
		TArray<FBoundaryEdge> AllEdges;
		AllEdges.Reserve(Triangles.Num() * 3);
		for (INT32 TriangleIndex = 0; TriangleIndex < Triangles.Num(); TriangleIndex++)
		{
			const FBlendSpaceTriangle& Triangle = Triangles[TriangleIndex];
			const INT32 Pairs[3][2] = { { Triangle.A, Triangle.B }, { Triangle.B, Triangle.C }, { Triangle.C, Triangle.A } };
			for (INT32 EdgeIndex = 0; EdgeIndex < 3; EdgeIndex++)
			{
				FBoundaryEdge Edge;
				Edge.A = EMath::Min(Pairs[EdgeIndex][0], Pairs[EdgeIndex][1]);
				Edge.B = EMath::Max(Pairs[EdgeIndex][0], Pairs[EdgeIndex][1]);
				AllEdges.Add(Edge);
			}
		}
		for (INT32 EdgeIndex = 0; EdgeIndex < AllEdges.Num(); EdgeIndex++)
		{
			INT32 MatchCount = 0;
			for (INT32 OtherIndex = 0; OtherIndex < AllEdges.Num(); OtherIndex++)
			{
				if ((AllEdges[EdgeIndex].A == AllEdges[OtherIndex].A)
					&& (AllEdges[EdgeIndex].B == AllEdges[OtherIndex].B))
				{
					MatchCount++;
				}
			}
			if (MatchCount == 1)
			{
				BoundaryEdges.Add(AllEdges[EdgeIndex]);
			}
		}
	}

	BOOL32 FAnimNode_BlendSpace::ComputeTriangulationWeights(FLOAT InX, FLOAT InY) const
	{
		for (INT32 TriangleIndex = 0; TriangleIndex < Triangles.Num(); TriangleIndex++)
		{
			const FBlendSpaceTriangle& Triangle = Triangles[TriangleIndex];
			if ((Triangle.A < 0) || (Triangle.A >= BlendSpace->Samples.Num())
				|| (Triangle.B < 0) || (Triangle.B >= BlendSpace->Samples.Num())
				|| (Triangle.C < 0) || (Triangle.C >= BlendSpace->Samples.Num()))
			{
				continue;
			}
			const FLOAT Ax = BlendSpace->Samples[Triangle.A].X;
			const FLOAT Ay = BlendSpace->Samples[Triangle.A].Y;
			const FLOAT Bx = BlendSpace->Samples[Triangle.B].X;
			const FLOAT By = BlendSpace->Samples[Triangle.B].Y;
			const FLOAT Cx = BlendSpace->Samples[Triangle.C].X;
			const FLOAT Cy = BlendSpace->Samples[Triangle.C].Y;
			const FLOAT Denominator = ((By - Cy) * (Ax - Cx)) + ((Cx - Bx) * (Ay - Cy));
			if (EMath::Abs(Denominator) <= GBlendSpaceTriangulationEpsilon)
			{
				continue;
			}
			FLOAT WeightA = (((By - Cy) * (InX - Cx)) + ((Cx - Bx) * (InY - Cy))) / Denominator;
			FLOAT WeightB = (((Cy - Ay) * (InX - Cx)) + ((Ax - Cx) * (InY - Cy))) / Denominator;
			FLOAT WeightC = 1.0f - WeightA - WeightB;
			const FLOAT Tolerance = -1.0e-5f;
			if ((WeightA < Tolerance) || (WeightB < Tolerance) || (WeightC < Tolerance))
			{
				continue;
			}
			WeightA = EMath::Max(WeightA, 0.0f);
			WeightB = EMath::Max(WeightB, 0.0f);
			WeightC = EMath::Max(WeightC, 0.0f);
			const FLOAT WeightSum = WeightA + WeightB + WeightC;
			if (WeightSum <= GBlendSpaceActiveWeight)
			{
				continue;
			}
			Weights[Triangle.A] = WeightA / WeightSum;
			Weights[Triangle.B] = WeightB / WeightSum;
			Weights[Triangle.C] = WeightC / WeightSum;
			return TRUE;
		}
		return FALSE;
	}

	void FAnimNode_BlendSpace::ComputeWeights() const
	{
		for (INT32 SampleIndex = 0; SampleIndex < Weights.Num(); SampleIndex++)
		{
			Weights[SampleIndex] = 0.0f;
		}
		if (!BlendSpace)
		{
			return;
		}

		INT32 UsableNum = 0;
		INT32 OnlyUsableIndex = -1;
		for (INT32 SampleIndex = 0; SampleIndex < RuntimeSamples.Num(); SampleIndex++)
		{
			if (IsSampleUsable(SampleIndex))
			{
				UsableNum++;
				OnlyUsableIndex = SampleIndex;
			}
		}
		if (UsableNum <= 0)
		{
			return;
		}
		if (UsableNum == 1)
		{
			Weights[OnlyUsableIndex] = 1.0f;
			return;
		}

		const FLOAT PositionX = BlendSpace->ClampAxisX(EMath::IsFinite(SampleX) ? SampleX : 0.0f);
		const FLOAT PositionY = (BlendSpace->Is2D()
			? BlendSpace->ClampAxisY(EMath::IsFinite(SampleY) ? SampleY : 0.0f) : 0.0f);

		if (!BlendSpace->Is2D())
		{
			INT32 LeftIndex = -1;
			INT32 RightIndex = -1;
			for (INT32 SampleIndex = 0; SampleIndex < RuntimeSamples.Num(); SampleIndex++)
			{
				if (!IsSampleUsable(SampleIndex))
				{
					continue;
				}
				const FLOAT SamplePositionX = BlendSpace->Samples[SampleIndex].X;
				if (!EMath::IsFinite(SamplePositionX))
				{
					continue;
				}
				if (SamplePositionX <= PositionX)
				{
					if ((LeftIndex < 0) || (SamplePositionX > BlendSpace->Samples[LeftIndex].X))
					{
						LeftIndex = SampleIndex;
					}
				}
				if (SamplePositionX >= PositionX)
				{
					if ((RightIndex < 0) || (SamplePositionX < BlendSpace->Samples[RightIndex].X))
					{
						RightIndex = SampleIndex;
					}
				}
			}
			if ((LeftIndex < 0) && (RightIndex < 0))
			{
				return;
			}
			if (LeftIndex < 0)
			{
				Weights[RightIndex] = 1.0f;
				return;
			}
			if (RightIndex < 0)
			{
				Weights[LeftIndex] = 1.0f;
				return;
			}
			if (LeftIndex == RightIndex)
			{
				Weights[LeftIndex] = 1.0f;
				return;
			}

			const FLOAT LeftX = BlendSpace->Samples[LeftIndex].X;
			const FLOAT RightX = BlendSpace->Samples[RightIndex].X;
			const FLOAT Span = RightX - LeftX;
			if (Span <= 1.0e-6f)
			{
				Weights[LeftIndex] = 1.0f;
				return;
			}
			const FLOAT Alpha = EMath::Clamp((PositionX - LeftX) / Span, 0.0f, 1.0f);
			Weights[LeftIndex] = 1.0f - Alpha;
			Weights[RightIndex] = Alpha;
			return;
		}

		if ((Triangles.Num() > 0) && (ComputeTriangulationWeights(PositionX, PositionY) != FALSE))
		{
			return;
		}
		// Outside the hull: project to the nearest boundary edge for a continuous result.
		// Global IDW only remains for degenerate sample sets with no triangulation.
		if ((Triangles.Num() > 0) && (ComputeBoundaryEdgeWeights(PositionX, PositionY) != FALSE))
		{
			return;
		}

		FLOAT TotalWeight = 0.0f;
		for (INT32 SampleIndex = 0; SampleIndex < RuntimeSamples.Num(); SampleIndex++)
		{
			if (!IsSampleUsable(SampleIndex))
			{
				continue;
			}
			const FLOAT DeltaX = PositionX - BlendSpace->Samples[SampleIndex].X;
			const FLOAT DeltaY = PositionY - BlendSpace->Samples[SampleIndex].Y;
			const FLOAT DistanceSquared = (DeltaX * DeltaX) + (DeltaY * DeltaY);
			if (DistanceSquared <= 1.0e-8f)
			{
				for (INT32 ResetIndex = 0; ResetIndex < Weights.Num(); ResetIndex++)
				{
					Weights[ResetIndex] = 0.0f;
				}
				Weights[SampleIndex] = 1.0f;
				return;
			}
			const FLOAT Weight = 1.0f / (DistanceSquared + 1.0e-6f);
			Weights[SampleIndex] = Weight;
			TotalWeight += Weight;
		}
		if (TotalWeight <= 0.0f)
		{
			return;
		}
		for (INT32 SampleIndex = 0; SampleIndex < Weights.Num(); SampleIndex++)
		{
			Weights[SampleIndex] /= TotalWeight;
		}
	}

	BOOL32 FAnimNode_BlendSpace::ComputeBoundaryEdgeWeights(FLOAT InX, FLOAT InY) const
	{
		if ((!BlendSpace) || (Triangles.Num() <= 0) || (Weights.Num() <= 0))
		{
			return FALSE;
		}
		FLOAT BestDistanceSq = FLT_MAX;
		FLOAT BestAlpha = 0.0f;
		INT32 BestA = -1;
		INT32 BestB = -1;
		for (INT32 EdgeIndex = 0; EdgeIndex < BoundaryEdges.Num(); EdgeIndex++)
		{
			const INT32 SampleA = BoundaryEdges[EdgeIndex].A;
			const INT32 SampleB = BoundaryEdges[EdgeIndex].B;
			if ((SampleA < 0) || (SampleA >= BlendSpace->Samples.Num())
				|| (SampleB < 0) || (SampleB >= BlendSpace->Samples.Num()))
			{
				continue;
			}
			const Vector2 PointA(BlendSpace->Samples[SampleA].X, BlendSpace->Samples[SampleA].Y);
			const Vector2 PointB(BlendSpace->Samples[SampleB].X, BlendSpace->Samples[SampleB].Y);
			const Vector2 Edge = PointB - PointA;
			const FLOAT LengthSq = (Edge.x * Edge.x) + (Edge.y * Edge.y);
			const FLOAT Alpha = ((LengthSq > 1.0e-8f)
				? EMath::Clamp((((InX - PointA.x) * Edge.x) + ((InY - PointA.y) * Edge.y)) / LengthSq, 0.0f, 1.0f)
				: 0.0f);
			const Vector2 Projected(PointA.x + (Edge.x * Alpha), PointA.y + (Edge.y * Alpha));
			const FLOAT DeltaX = InX - Projected.x;
			const FLOAT DeltaY = InY - Projected.y;
			const FLOAT DistanceSq = (DeltaX * DeltaX) + (DeltaY * DeltaY);
			if (DistanceSq < BestDistanceSq)
			{
				BestDistanceSq = DistanceSq;
				BestAlpha = Alpha;
				BestA = SampleA;
				BestB = SampleB;
			}
		}
		if (BestA < 0)
		{
			return FALSE;
		}
		for (INT32 ResetIndex = 0; ResetIndex < Weights.Num(); ResetIndex++)
		{
			Weights[ResetIndex] = 0.0f;
		}
		if (BestA == BestB)
		{
			Weights[BestA] = 1.0f;
		}
		else
		{
			Weights[BestA] = 1.0f - BestAlpha;
			Weights[BestB] = BestAlpha;
		}
		return TRUE;
	}

	void FAnimNode_BlendSpace::SynchronizePhases()
	{
		if ((!bSyncPhases) || (!IsPlaying()) || (!BlendSpace))
		{
			return;
		}

		INT32 LeaderIndex = -1;
		FLOAT LeaderWeight = 0.0f;
		for (INT32 SampleIndex = 0; SampleIndex < RuntimeSamples.Num(); SampleIndex++)
		{
			if ((!IsSampleUsable(SampleIndex)) || (SampleIndex >= Weights.Num()))
			{
				continue;
			}
			if ((Weights[SampleIndex] > LeaderWeight)
				&& (RuntimeSamples[SampleIndex].Player.GetClipDurationSeconds() > 0.0f))
			{
				LeaderWeight = Weights[SampleIndex];
				LeaderIndex = SampleIndex;
			}
		}
		if (LeaderIndex < 0)
		{
			return;
		}

		const EAnimationClipPlayer& LeaderPlayer = RuntimeSamples[LeaderIndex].Player;
		const INT32 LeaderDirection = LeaderPlayer.GetPlayDirection();
		const FLOAT LeaderDuration = LeaderPlayer.GetClipDurationSeconds();
		if (LeaderDuration <= 0.0f)
		{
			return;
		}

		FLOAT LeaderPosition = LeaderPlayer.GetPositionSeconds();
		if (LoopMode == ANIMATION_LOOP_REPEAT)
		{
			LeaderPosition = EMath::FMod(LeaderPosition, LeaderDuration);
			if (LeaderPosition < 0.0f)
			{
				LeaderPosition += LeaderDuration;
			}
		}
		else
		{
			LeaderPosition = EMath::Clamp(LeaderPosition, 0.0f, LeaderDuration);
		}

		// Use the precomputed marker lists. The first sync-curve group that has markers on the
		// leader wins; the single SyncCurveName is the final group in the cache.
		const INT32 CurveNum = SyncCurveNames.Num();
		INT32 ActiveCurveIndex = -1;
		if (CurveNum > 0)
		{
			const INT32 LeaderBase = LeaderIndex * CurveNum;
			for (INT32 CurveIndex = 0; CurveIndex < CurveNum; CurveIndex++)
			{
				const INT32 MarkerIndex = LeaderBase + CurveIndex;
				if ((MarkerIndex >= 0) && (MarkerIndex < SampleSyncMarkers.Num())
					&& (SampleSyncMarkers[MarkerIndex].Num() >= 2))
				{
					ActiveCurveIndex = CurveIndex;
					break;
				}
			}
		}
		const TArray<FLOAT>* LeaderMarkers = nullptr;
		if ((ActiveCurveIndex >= 0) && ((LeaderIndex * CurveNum + ActiveCurveIndex) < SampleSyncMarkers.Num()))
		{
			LeaderMarkers = &SampleSyncMarkers[LeaderIndex * CurveNum + ActiveCurveIndex];
		}
		const BOOL32 bMarkerSync = ((LeaderMarkers) && (LeaderMarkers->Num() >= 2)) ? TRUE : FALSE;
		FLOAT MarkerAlpha = 0.0f;
		INT32 LeaderMarkerIndex = -1;
		if (bMarkerSync != FALSE)
		{
			const INT32 MarkerNum = LeaderMarkers->Num();
			FLOAT PrevTime = (*LeaderMarkers)[0];
			FLOAT NextTime = (*LeaderMarkers)[0];
			LeaderMarkerIndex = 0;
			if (LeaderPosition < (*LeaderMarkers)[0])
			{
				LeaderMarkerIndex = MarkerNum - 1;
				PrevTime = (*LeaderMarkers)[LeaderMarkerIndex] - LeaderDuration;
				NextTime = (*LeaderMarkers)[0];
			}
			else
			{
				for (INT32 MarkerIndex = 1; MarkerIndex < MarkerNum; MarkerIndex++)
				{
					if ((*LeaderMarkers)[MarkerIndex] > LeaderPosition)
					{
						break;
					}
					LeaderMarkerIndex = MarkerIndex;
					PrevTime = (*LeaderMarkers)[MarkerIndex];
				}
				if (LeaderMarkerIndex == (MarkerNum - 1))
				{
					NextTime = (*LeaderMarkers)[0] + LeaderDuration;
				}
				else
				{
					NextTime = (*LeaderMarkers)[LeaderMarkerIndex + 1];
				}
			}
			if (NextTime - PrevTime > 1.0e-5f)
			{
				MarkerAlpha = EMath::Clamp((LeaderPosition - PrevTime) / (NextTime - PrevTime), 0.0f, 1.0f);
			}
		}

		FLOAT NormalizedPhase = LeaderPosition / LeaderDuration;
		if (LoopMode == ANIMATION_LOOP_REPEAT)
		{
			NormalizedPhase = EMath::FMod(NormalizedPhase, 1.0f);
			if (NormalizedPhase < 0.0f)
			{
				NormalizedPhase += 1.0f;
			}
		}
		else
		{
			NormalizedPhase = EMath::Clamp(NormalizedPhase, 0.0f, 1.0f);
		}

		for (INT32 SampleIndex = 0; SampleIndex < RuntimeSamples.Num(); SampleIndex++)
		{
			if ((SampleIndex == LeaderIndex) || (!IsSampleUsable(SampleIndex))
				|| (SampleIndex >= Weights.Num()) || (Weights[SampleIndex] <= 1.0e-5f))
			{
				continue;
			}
			EAnimationClipPlayer& Follower = RuntimeSamples[SampleIndex].Player;
			const FLOAT Duration = Follower.GetClipDurationSeconds();
			if (Duration <= 0.0f)
			{
				continue;
			}

			const TArray<FLOAT>* FollowerMarkers = nullptr;
			if ((ActiveCurveIndex >= 0) && (CurveNum > 0))
			{
				const INT32 FollowerIndex = SampleIndex * CurveNum + ActiveCurveIndex;
				if ((FollowerIndex >= 0) && (FollowerIndex < SampleSyncMarkers.Num())
					&& (SampleSyncMarkers[FollowerIndex].Num() >= 2))
				{
					FollowerMarkers = &SampleSyncMarkers[FollowerIndex];
				}
			}
			if ((bMarkerSync != FALSE) && (FollowerMarkers)
				&& (FollowerMarkers->Num() == LeaderMarkers->Num()))
			{
				const INT32 FollowerNum = FollowerMarkers->Num();
				const INT32 FollowerPrev = ((LeaderMarkerIndex >= 0) ? LeaderMarkerIndex : 0);
				const INT32 FollowerNext = ((FollowerPrev + 1) % FollowerNum);
				FLOAT PrevTime = (*FollowerMarkers)[FollowerPrev];
				FLOAT NextTime = (*FollowerMarkers)[FollowerNext];
				if (NextTime <= PrevTime)
				{
					NextTime += Duration;
				}
				FLOAT NewPosition = PrevTime + (MarkerAlpha * (NextTime - PrevTime));
				if (LoopMode == ANIMATION_LOOP_REPEAT)
				{
					NewPosition = EMath::FMod(NewPosition, Duration);
					if (NewPosition < 0.0f)
					{
						NewPosition += Duration;
					}
				}
				else
				{
					NewPosition = EMath::Clamp(NewPosition, 0.0f, Duration);
				}
				Follower.SetPositionSecondsPreservingAdvanceSegments(NewPosition);
				if (LoopMode == EAnimationLoopMode::ANIMATION_LOOP_PINGPONG)
				{
					Follower.SetPlayDirection(LeaderDirection);
				}
				continue;
			}

			Follower.SetPositionSecondsPreservingAdvanceSegments(NormalizedPhase * Duration);
			if (LoopMode == EAnimationLoopMode::ANIMATION_LOOP_PINGPONG)
			{
				// A reflected leader plays backward for half the cycle; followers must reflect
				// with it or phase sync only matches on the forward pass.
				Follower.SetPlayDirection(LeaderDirection);
			}
		}
	}

	void FAnimNode_BlendSpace::SamplePlayers(BOOL32 bInApplyRootMotion) const
	{
		if (!Skeleton)
		{
			return;
		}
		for (INT32 SampleIndex = 0; SampleIndex < RuntimeSamples.Num(); SampleIndex++)
		{
			FAnimPose& SamplePose = SamplePoses[SampleIndex];
			SamplePose.bValid = FALSE;
			// A zero-weight sample does not contribute to the final pose; sampling it would
			// only spend the clip evaluation budget on a pose Evaluate never reads.
			if ((!IsSampleUsable(SampleIndex)) || (SampleIndex >= Weights.Num())
				|| (Weights[SampleIndex] <= 1.0e-5f))
			{
				continue;
			}
			if ((BoneContainer) && (BoneContainer->IsValid()))
			{
				SamplePose.ResetToDefault(*Skeleton, *BoneContainer);
				if (RuntimeSamples[SampleIndex].Player.Evaluate(RuntimeSamples[SampleIndex].Binding
					, *BoneContainer, SamplePose, bInApplyRootMotion))
				{
					SamplePose.bValid = TRUE;
				}
			}
			else
			{
				SamplePose.ResetToDefault(*Skeleton);
				if (RuntimeSamples[SampleIndex].Player.Evaluate(RuntimeSamples[SampleIndex].Binding, SamplePose, bInApplyRootMotion))
				{
					SamplePose.bValid = TRUE;
				}
			}
		}
	}

}
