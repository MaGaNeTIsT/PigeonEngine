#include <Animation/Core/SkeletonBinding.h>

#include <AnimationAsset/AnimationAsset.h>
#include <Development/EditorLogManager.h>
#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{

	BOOL32 ESkeletonBinding::Bind(const ESkeleton* InSkeleton, const ESkeletonAnimation* InAnimation)
	{
		Unbind();
		if ((!InSkeleton) || (!InAnimation))
		{
			return FALSE;
		}
		if ((!InSkeleton->IsResourceValid()) || (!InAnimation->IsResourceValid()))
		{
			return FALSE;
		}

		Skeleton = InSkeleton;
		Animation = InAnimation;

		// The recorded skeleton name is a compatibility hint, not a hard link: a retargeted or
		// renamed skeleton can still serve the clip when the bone names line up. A mismatch is
		// worth surfacing because it usually means the wrong skeleton was picked.
		const EString& AuthoredSkeletonName = InAnimation->GetSkeletonName();
		const EString& TargetSkeletonName = InSkeleton->GetSkeletonName();
		if ((AuthoredSkeletonName.Length() > 0u)
			&& (AuthoredSkeletonName != EString(EEngineSettings::ENGINE_DEFAULT_NAME))
			&& (AuthoredSkeletonName != TargetSkeletonName))
		{
			PE_LOG_WARN(EString(PE_TEXT("Skeleton animation '")) + InAnimation->GetAnimationName()
				+ EString(PE_TEXT("' was authored against skeleton '")) + AuthoredSkeletonName
				+ EString(PE_TEXT("' but is bound to '")) + TargetSkeletonName + EString(PE_TEXT("'.")));
		}

		const TArray<ESkeletonAnimationClip>& AnimationClips = InAnimation->GetAnimationClips();
		ClipCurveBoneIndices.SetNum(AnimationClips.Num());

		INT32 BoundCurveNum = 0;
		for (INT32 ClipIndex = 0; ClipIndex < AnimationClips.Num(); ClipIndex++)
		{
			const ESkeletonAnimationClip& AnimationClip = AnimationClips[ClipIndex];
			TArray<INT32>& CurveBoneIndices = ClipCurveBoneIndices[ClipIndex];
			CurveBoneIndices.SetNum(AnimationClip.AnimationCurves.Num());

			for (INT32 CurveIndex = 0; CurveIndex < AnimationClip.AnimationCurves.Num(); CurveIndex++)
			{
				const EBoneAnimationCurve& Curve = AnimationClip.AnimationCurves[CurveIndex];
				USHORT BoneIndex = 0u;
				if (InSkeleton->GetBoneMapping().FindValue(Curve.BoneName, BoneIndex))
				{
					CurveBoneIndices[CurveIndex] = static_cast<INT32>(BoneIndex);
					BoundCurveNum++;
				}
				else
				{
					CurveBoneIndices[CurveIndex] = -1;
					MissingBoneNum++;
				}
			}
		}

		// A binding with no usable curve cannot animate anything. Treating it as a failed
		// bind is better than letting the player run a clip that writes nothing.
		if (BoundCurveNum <= 0)
		{
			Unbind();
			return FALSE;
		}

		if (MissingBoneNum > 0)
		{
			PE_LOG_WARN(EString(PE_TEXT("Skeleton animation '")) + InAnimation->GetAnimationName()
				+ EString(PE_TEXT("' has ")) + ToString(MissingBoneNum)
				+ EString(PE_TEXT(" curve(s) whose bone does not exist in skeleton '"))
				+ InSkeleton->GetSkeletonName() + EString(PE_TEXT("'.")));
		}
		RebuildBoneDepths();
		RebuildBoneLODMask();

		// Resolve root motion source chains now that curve/bone indices are mapped. The
		// reference pose is clip time zero; sampling it costs once per binding, not per frame.
		ClipRootMotions.SetNum(AnimationClips.Num());
		const ESkeleton::EBonePart& Bones = InSkeleton->GetBonePart();
		for (INT32 ClipIndex = 0; ClipIndex < AnimationClips.Num(); ClipIndex++)
		{
			const ESkeletonAnimationClip& AnimationClip = AnimationClips[ClipIndex];
			FClipRootMotionBinding& ClipRootMotion = ClipRootMotions[ClipIndex];
			if (!AnimationClip.RootMotion.IsEnabled())
			{
				continue;
			}
			const USHORT* SourceBone = InSkeleton->GetBoneMapping().FindValueAsPtr(
				AnimationClip.RootMotion.SourceBoneName);
			if (!SourceBone)
			{
				PE_LOG_WARN(EString(PE_TEXT("Root motion source bone is missing from skeleton: "))
					+ AnimationClip.RootMotion.SourceBoneName + EString(PE_TEXT(" (clip "))
					+ AnimationClip.ClipName + EString(PE_TEXT(").")));
				continue;
			}
			ClipRootMotion.SourceBoneIndex = static_cast<INT32>(*SourceBone);
			const TArray<INT32>& CurveBoneIndices = ClipCurveBoneIndices[ClipIndex];
			INT32 CurrentBone = ClipRootMotion.SourceBoneIndex;
			INT32 Guard = 0;
			while ((CurrentBone >= 0) && (CurrentBone < Bones.Num()) && (Guard++ < 1024))
			{
				ClipRootMotion.ChainBoneIndices.Add(static_cast<SHORT>(CurrentBone));
				INT32 FoundCurve = -1;
				for (INT32 CurveIndex = 0; CurveIndex < CurveBoneIndices.Num(); CurveIndex++)
				{
					if (CurveBoneIndices[CurveIndex] == CurrentBone)
					{
						FoundCurve = CurveIndex;
						break;
					}
				}
				ClipRootMotion.ChainCurveIndices.Add(FoundCurve);
				CurrentBone = static_cast<INT32>(Bones[CurrentBone].Parent);
			}
			if (ClipRootMotion.ChainBoneIndices.Num() <= 0)
			{
				continue;
			}
			ClipRootMotion.bValid = TRUE;
			if (!SampleClipRootMotionBoneTransform(ClipIndex, 0.0f
				, ClipRootMotion.ReferencePosition, ClipRootMotion.ReferenceRotation))
			{
				ClipRootMotion.bValid = FALSE;
			}
		}
		return TRUE;
	}

	void ESkeletonBinding::Unbind()
	{
		Skeleton = nullptr;
		Animation = nullptr;
		ClipCurveBoneIndices.Empty();
		BoneDepths.Empty();
		BoneActive.Empty();
		ClipRootMotions.Empty();
		BoneLODDepth = 0;
		MissingBoneNum = 0;
	}

	void ESkeletonBinding::SetBoneLODDepth(INT32 InDepth)
	{
		const INT32 ClampedDepth = EMath::Max(InDepth, 0);
		if (BoneLODDepth == ClampedDepth)
		{
			return;
		}
		BoneLODDepth = ClampedDepth;
		RebuildBoneLODMask();
	}

	INT32 ESkeletonBinding::GetBoneLODDepth() const
	{
		return BoneLODDepth;
	}

	BOOL32 ESkeletonBinding::IsBoneActive(INT32 InSkeletonBoneIndex) const
	{
		if ((InSkeletonBoneIndex < 0) || (InSkeletonBoneIndex >= BoneActive.Num()))
		{
			return TRUE;
		}
		return BoneActive[InSkeletonBoneIndex];
	}

	const TArray<BOOL32>& ESkeletonBinding::GetBoneActiveMask() const
	{
		return BoneActive;
	}

	void ESkeletonBinding::RebuildBoneDepths()
	{
		BoneDepths.Empty();
		if (!Skeleton)
		{
			return;
		}
		const ESkeleton::EBonePart& Bones = Skeleton->GetBonePart();
		const INT32 BoneNum = Bones.Num();
		BoneDepths.SetNum(BoneNum);
		for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
		{
			INT32 Depth = 0;
			INT32 ParentIndex = Bones[BoneIndex].Parent;
			INT32 Guard = 0;
			while ((ParentIndex >= 0) && (ParentIndex < BoneNum) && (Guard++ < BoneNum))
			{
				Depth++;
				ParentIndex = Bones[ParentIndex].Parent;
			}
			BoneDepths[BoneIndex] = Depth;
		}
	}

	void ESkeletonBinding::RebuildBoneLODMask()
	{
		BoneActive.Empty();
		if ((!Skeleton) || (BoneLODDepth <= 0))
		{
			return;
		}
		const INT32 BoneNum = Skeleton->GetBoneCount();
		if (BoneDepths.Num() != BoneNum)
		{
			RebuildBoneDepths();
		}
		BoneActive.SetNum(BoneDepths.Num());
		for (INT32 BoneIndex = 0; BoneIndex < BoneDepths.Num(); BoneIndex++)
		{
			BoneActive[BoneIndex] = (BoneDepths[BoneIndex] <= BoneLODDepth) ? TRUE : FALSE;
		}
	}

	BOOL32 ESkeletonBinding::IsValid() const
	{
		return (((Skeleton != nullptr) && (Animation != nullptr) && (ClipCurveBoneIndices.Num() > 0)) ? TRUE : FALSE);
	}

	const ESkeleton* ESkeletonBinding::GetSkeleton() const
	{
		return Skeleton;
	}

	const ESkeletonAnimation* ESkeletonBinding::GetAnimation() const
	{
		return Animation;
	}

	INT32 ESkeletonBinding::GetMissingBoneNum() const
	{
		return MissingBoneNum;
	}

	INT32 ESkeletonBinding::GetBoneIndex(INT32 InClipIndex, INT32 InCurveIndex) const
	{
		if ((InClipIndex < 0) || (InClipIndex >= ClipCurveBoneIndices.Num()))
		{
			return -1;
		}
		const TArray<INT32>& CurveBoneIndices = ClipCurveBoneIndices[InClipIndex];
		if ((InCurveIndex < 0) || (InCurveIndex >= CurveBoneIndices.Num()))
		{
			return -1;
		}
		return CurveBoneIndices[InCurveIndex];
	}

	BOOL32 ESkeletonBinding::HasClipRootMotion(INT32 InClipIndex) const
	{
		return ((InClipIndex >= 0) && (InClipIndex < ClipRootMotions.Num())
			&& (ClipRootMotions[InClipIndex].bValid != FALSE)) ? TRUE : FALSE;
	}

	INT32 ESkeletonBinding::GetClipRootMotionBoneIndex(INT32 InClipIndex) const
	{
		return HasClipRootMotion(InClipIndex)
			? ClipRootMotions[InClipIndex].SourceBoneIndex : -1;
	}

	BOOL32 ESkeletonBinding::GetClipRootMotionReference(INT32 InClipIndex
		, Vector3& OutPosition, Quaternion& OutRotation) const
	{
		if (!HasClipRootMotion(InClipIndex))
		{
			return FALSE;
		}
		const FClipRootMotionBinding& ClipRootMotion = ClipRootMotions[InClipIndex];
		OutPosition = ClipRootMotion.ReferencePosition;
		OutRotation = ClipRootMotion.ReferenceRotation;
		return TRUE;
	}

	BOOL32 ESkeletonBinding::SampleClipRootMotionBoneTransform(INT32 InClipIndex, FLOAT InKeyTime
		, Vector3& OutPosition, Quaternion& OutRotation) const
	{
		if ((!Skeleton) || (!Animation) || (InClipIndex < 0)
			|| (InClipIndex >= ClipRootMotions.Num()))
		{
			return FALSE;
		}
		const FClipRootMotionBinding& ClipRootMotion = ClipRootMotions[InClipIndex];
		if (ClipRootMotion.ChainBoneIndices.Num() <= 0)
		{
			return FALSE;
		}
		const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(InClipIndex);
		if (!Clip)
		{
			return FALSE;
		}
		const ESkeleton::EBonePart& Bones = Skeleton->GetBonePart();
		Matrix4x4 ComponentMatrix = Matrix4x4::Identity();
		BOOL32 bHasMatrix = FALSE;
		for (INT32 ChainIndex = 0; ChainIndex < ClipRootMotion.ChainBoneIndices.Num(); ChainIndex++)
		{
			const INT32 BoneIndex = static_cast<INT32>(ClipRootMotion.ChainBoneIndices[ChainIndex]);
			if ((BoneIndex < 0) || (BoneIndex >= Bones.Num()))
			{
				return FALSE;
			}
			const EBoneData& Bone = Bones[BoneIndex];
			EBoneTransform Local(Bone.DefaultPosition, Bone.DefaultRotation, Bone.DefaultScaling);
			const INT32 CurveIndex = ((ChainIndex < ClipRootMotion.ChainCurveIndices.Num())
				? ClipRootMotion.ChainCurveIndices[ChainIndex] : -1);
			if ((CurveIndex >= 0) && (CurveIndex < Clip->AnimationCurves.Num()))
			{
				const FLOAT ClampedKeyTime = EMath::Clamp(InKeyTime, 0.0f, Clip->Duration);
				EAnimationCompression::SampleCurve(Clip->AnimationCurves[CurveIndex]
					, ClampedKeyTime, Clip->Duration, Local);
			}
			const Matrix4x4 LocalMatrix = Local.ToMatrix4x4();
			ComponentMatrix = ((bHasMatrix != FALSE) ? (ComponentMatrix * LocalMatrix) : LocalMatrix);
			bHasMatrix = TRUE;
		}
		if (bHasMatrix == FALSE)
		{
			return FALSE;
		}
		OutPosition = Vector3(ComponentMatrix._41, ComponentMatrix._42, ComponentMatrix._43);
		const ETransform ComponentTransform = ETransform::FromMatrix(ComponentMatrix);
		OutRotation = Quaternion::Normalize(ComponentTransform.GetRotation_Local());
		return TRUE;
	}

}
