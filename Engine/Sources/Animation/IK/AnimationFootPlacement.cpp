#include <Animation/IK/AnimationFootPlacement.h>
#include <Animation/Graph/AnimationGraphMotionMatching.h>
#include <Animation/Graph/AnimationGraphRuntime.h>
#include <Animation/IK/AnimationTwoBoneIK.h>
#include <Animation/MotionMatching/MotionDatabase.h>

#include <Animation/Core/AnimationPose.h>
#include <Animation/Core/AnimationPoseMath.h>
#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{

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


	void FFootPlacementSolver::Reset()
	{
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			FootLocks[FootIndex] = FMotionMatchingFootLockState();
			FootLockTargetErrors[FootIndex] = 0.0f;
		}


		PelvisOffsetSmoothed = 0.0f;
		}

	void FFootPlacementSolver::UpdateLocks(const FFootPlacementContext& Context, FLOAT InDeltaSeconds, BOOL32 bInHistoryValid, FLOAT InRequestedWeight)
	{
		const ESkeleton* Skeleton = Context.Skeleton;
		const FBoneContainer* BoneContainer = Context.BoneContainer;
		const EAnimMotionDatabase* Database = Context.Database;
		const FAnimGraphExternalContext* ExternalContext = Context.External;
		FAnimPose& CurrentPose = *Context.Pose;
		const INT32* FootBoneIndices = Context.FootBoneIndices;
		const UINT8 LastFootContactMask = Context.LastFootContactMask;
		auto ResolveCompactBoneIndex = [&](INT32 InSkeletonIndex) -> INT32
		{
			if ((BoneContainer) && (BoneContainer->IsValid()))
			{
				return BoneContainer->GetCompactBoneIndex(InSkeletonIndex);
			}
			return InSkeletonIndex;
		};
		auto GetPoseBonePosition = [&](const FAnimPose& InPose, INT32 InSkeletonIndex) -> Vector3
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
		};

		const FLOAT RequestedWeight = InRequestedWeight;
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

	void FFootPlacementSolver::ApplyToPose(const FFootPlacementContext& InFootContext)
	{
		const ESkeleton* Skeleton = InFootContext.Skeleton;
		const FBoneContainer* BoneContainer = InFootContext.BoneContainer;
		const EAnimMotionDatabase* Database = InFootContext.Database;
		FAnimPose& CurrentPose = *InFootContext.Pose;
		const INT32* FootBoneIndices = InFootContext.FootBoneIndices;
		auto ResolveCompactBoneIndex = [&](INT32 InSkeletonIndex) -> INT32
		{
			if ((BoneContainer) && (BoneContainer->IsValid()))
			{
				return BoneContainer->GetCompactBoneIndex(InSkeletonIndex);
			}
			return InSkeletonIndex;
		};
		auto GetPoseBonePosition = [&](const FAnimPose& InPose, INT32 InSkeletonIndex) -> Vector3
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
		};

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

}
