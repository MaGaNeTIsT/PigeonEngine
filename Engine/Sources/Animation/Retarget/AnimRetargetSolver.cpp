#include <Animation/Retarget/AnimRetargetSolver.h>
#include <Animation/Retarget/AnimRetargetDetail.h>

#include <Animation/Core/AnimationPose.h>
#include <Animation/Core/AnimationRootMotion.h>
#include <Animation/Core/SkeletonBinding.h>
#include <AnimationAsset/AnimationAsset.h>

namespace PigeonEngine
{
	constexpr FLOAT RetargetEpsilon = 1.0e-4f;

	static BOOL32 IsBoneParentValid(const ESkeleton& InSkeleton, INT32 InParent)
	{
		return ((InParent >= 0) && (InParent < InSkeleton.GetBoneCount())) ? TRUE : FALSE;
	}

	static EString NormalizeBoneName(const EString& InBoneName)
	{
		EString Lower = InBoneName.ToLower();
		INT32 SeparatorIndex = -1;
		for (INT32 Index = 0; Index < static_cast<INT32>(Lower.Length()); Index++)
		{
			const CHAR Character = Lower[Index];
			if ((Character == ':') || (Character == '|'))
			{
				SeparatorIndex = Index;
			}
		}
		EString Name = ((SeparatorIndex >= 0)
			? Lower.Right(Lower.Length() - static_cast<UINT32>(SeparatorIndex) - 1u) : Lower);
		EString Result;
		for (INT32 Index = 0; Index < static_cast<INT32>(Name.Length()); Index++)
		{
			const CHAR Character = Name[Index];
			if ((Character == '_') || (Character == '-') || (Character == '.')
				|| (Character == ' ') || (Character == ':') || (Character == '|'))
			{
				continue;
			}
			Result += EString::FromChar(Character);
		}
		return Result;
	}

	static EString NormalizeSemantic(const EString& InSemantic)
	{
		return NormalizeBoneName(InSemantic);
	}

	static FLOAT ComputeComponentExtent(const TArray<Matrix4x4>& InComponents)
	{
		if (InComponents.Num() <= 0)
		{
			return 0.0f;
		}
		Vector3 Min = Vector3(InComponents[0]._41, InComponents[0]._42, InComponents[0]._43);
		Vector3 Max = Min;
		for (INT32 Index = 1; Index < InComponents.Num(); Index++)
		{
			const Vector3 Position(InComponents[Index]._41, InComponents[Index]._42, InComponents[Index]._43);
			Min = Vector3(EMath::Min(Min.x, Position.x), EMath::Min(Min.y, Position.y), EMath::Min(Min.z, Position.z));
			Max = Vector3(EMath::Max(Max.x, Position.x), EMath::Max(Max.y, Position.y), EMath::Max(Max.z, Position.z));
		}
		const Vector3 Span = Max - Min;
		return EMath::Max(Span.x, EMath::Max(Span.y, Span.z));
	}

	static FLOAT ComputeMaxRootDistance(const TArray<Matrix4x4>& InComponents, INT32 InRootIndex)
	{
		if ((InComponents.Num() <= 0) || (InRootIndex < 0) || (InRootIndex >= InComponents.Num()))
		{
			return 0.0f;
		}
		const Vector3 RootPosition(InComponents[InRootIndex]._41, InComponents[InRootIndex]._42
			, InComponents[InRootIndex]._43);
		FLOAT MaxDistance = 0.0f;
		for (INT32 Index = 0; Index < InComponents.Num(); Index++)
		{
			const Vector3 Position(InComponents[Index]._41, InComponents[Index]._42
				, InComponents[Index]._43);
			MaxDistance = EMath::Max(MaxDistance, Vector3::Distance(Position, RootPosition));
		}
		return MaxDistance;
	}

	static INT32 FindRootBone(const ESkeleton& InSkeleton)
	{
		const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
		for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
		{
			if (Bones[BoneIndex].Parent < 0)
			{
				return BoneIndex;
			}
		}
		return -1;
	}

	BOOL32 FAnimRetargeter::BuildHierarchyOrder(const ESkeleton& InSkeleton
		, TArray<INT32>& OutOrder, EString& OutError) const
	{
		const INT32 BoneCount = InSkeleton.GetBoneCount();
		OutOrder.Empty();
		if (BoneCount <= 0)
		{
			OutError = EString(PE_TEXT("Skeleton has no bones."));
			return FALSE;
		}
		TArray<BOOL32> Added;
		Added.SetNum(BoneCount);
		for (INT32 BoneIndex = 0; BoneIndex < BoneCount; BoneIndex++)
		{
			Added[BoneIndex] = FALSE;
		}
		while (OutOrder.Num() < BoneCount)
		{
			BOOL32 bProgress = FALSE;
			for (INT32 BoneIndex = 0; BoneIndex < BoneCount; BoneIndex++)
			{
				if (Added[BoneIndex] != FALSE)
				{
					continue;
				}
				const INT32 Parent = InSkeleton.GetBonePart()[BoneIndex].Parent;
				if ((Parent < 0) || (Parent >= BoneCount) || (Added[Parent] != FALSE))
				{
					OutOrder.Add(BoneIndex);
					Added[BoneIndex] = TRUE;
					bProgress = TRUE;
				}
			}
			if (bProgress == FALSE)
			{
				OutError = EString(PE_TEXT("Skeleton bone hierarchy contains a cycle."));
				return FALSE;
			}
		}
		return TRUE;
	}

	Vector3 FAnimRetargeter::GetMatrixPosition(const Matrix4x4& InMatrix)
	{
		return Vector3(InMatrix._41, InMatrix._42, InMatrix._43);
	}

	BOOL32 FAnimRetargeter::BuildReferencePoses(const EAnimRetarget& InDefinition
		, EString& OutError, TArray<EString>* OutWarnings)
	{
		const INT32 SourceBoneCount = SourceSkeleton->GetBoneCount();
		const INT32 TargetBoneCount = TargetSkeleton->GetBoneCount();
		if ((SourceBoneCount <= 0) || (TargetBoneCount <= 0))
		{
			OutError = EString(PE_TEXT("Retarget source or target skeleton has no bones."));
			return FALSE;
		}
		if (!InDefinition.SourceRetargetPose.BuildPose(*SourceSkeleton, SourceReferencePose, OutWarnings))
		{
			OutError = EString(PE_TEXT("Could not build the source retarget pose."));
			return FALSE;
		}
		if (!InDefinition.TargetRetargetPose.BuildPose(*TargetSkeleton, TargetReferencePose, OutWarnings))
		{
			OutError = EString(PE_TEXT("Could not build the target retarget pose."));
			return FALSE;
		}
		return TRUE;
	}

	void FAnimRetargeter::ComputeReferenceComponents()
	{
		const INT32 SourceBoneCount = SourceSkeleton->GetBoneCount();
		const INT32 TargetBoneCount = TargetSkeleton->GetBoneCount();
		SourceReferenceComponentMatrices.SetNum(SourceBoneCount);
		TargetReferenceComponentMatrices.SetNum(TargetBoneCount);
		SourceReferenceComponentRotations.SetNum(SourceBoneCount);
		TargetReferenceComponentRotations.SetNum(TargetBoneCount);
		for (INT32 OrderIndex = 0; OrderIndex < SourceOrder.Num(); OrderIndex++)
		{
			const INT32 BoneIndex = SourceOrder[OrderIndex];
			const INT32 Parent = SourceSkeleton->GetBonePart()[BoneIndex].Parent;
			const Matrix4x4 ParentComponent = (IsBoneParentValid(*SourceSkeleton, Parent)
				? SourceReferenceComponentMatrices[Parent] : Matrix4x4::Identity());
			SourceReferenceComponentMatrices[BoneIndex] = SourceReferencePose[BoneIndex].ToMatrix4x4() * ParentComponent;
			SourceReferenceComponentRotations[BoneIndex] = Quaternion::Normalize(
				ETransform::FromMatrix(SourceReferenceComponentMatrices[BoneIndex]).GetRotation_Local());
		}
		for (INT32 OrderIndex = 0; OrderIndex < TargetOrder.Num(); OrderIndex++)
		{
			const INT32 BoneIndex = TargetOrder[OrderIndex];
			const INT32 Parent = TargetSkeleton->GetBonePart()[BoneIndex].Parent;
			const Matrix4x4 ParentComponent = (IsBoneParentValid(*TargetSkeleton, Parent)
				? TargetReferenceComponentMatrices[Parent] : Matrix4x4::Identity());
			TargetReferenceComponentMatrices[BoneIndex] = TargetReferencePose[BoneIndex].ToMatrix4x4() * ParentComponent;
			TargetReferenceComponentRotations[BoneIndex] = Quaternion::Normalize(
				ETransform::FromMatrix(TargetReferenceComponentMatrices[BoneIndex]).GetRotation_Local());
		}
	}

	void FAnimRetargeter::ComputeExtents(const FAnimRetargetProfile& InSourceProfile
		, const FAnimRetargetProfile& InTargetProfile)
	{
		// T-pose arm span dominates a full-skeleton AABB and makes short/long-armed rigs
		// scale root motion incorrectly. Prefer the pelvis-to-root height: it tracks body
		// proportions. Fall back to the old extent only when the profile declares no pelvis.
		const FLOAT SourceHeight = ComputeReferenceHeight(*SourceSkeleton, SourceReferenceComponentMatrices
			, InSourceProfile);
		const FLOAT TargetHeight = ComputeReferenceHeight(*TargetSkeleton, TargetReferenceComponentMatrices
			, InTargetProfile);
		// Fallback is a root-distance measure rather than the full AABB span: a T-pose arm
		// span would otherwise dominate the auto scale for profiles without a pelvis semantic.
		const INT32 SourceRoot = FindRootBone(*SourceSkeleton);
		const INT32 TargetRoot = FindRootBone(*TargetSkeleton);
		const FLOAT SourceExtent = ((SourceHeight > RetargetEpsilon)
			? SourceHeight : ComputeMaxRootDistance(SourceReferenceComponentMatrices, SourceRoot));
		const FLOAT TargetExtent = ((TargetHeight > RetargetEpsilon)
			? TargetHeight : ComputeMaxRootDistance(TargetReferenceComponentMatrices, TargetRoot));
		AutoRootMotionScale = ((SourceExtent > RetargetEpsilon) && (TargetExtent > RetargetEpsilon))
			? (TargetExtent / SourceExtent) : 1.0f;
		EffectiveRootMotionScale = (EffectiveRootMotionScale > 0.0f)
			? EffectiveRootMotionScale : AutoRootMotionScale;
	}

	BOOL32 FAnimRetargeter::BuildBindings(const EAnimRetarget& InDefinition
		, EString& OutError, TArray<EString>* OutWarnings)
	{
		BoneMap = InDefinition.BoneMap;
		if (BoneMap.Num() <= 0)
		{
			OutError = EString(PE_TEXT("Retarget bone map is empty; use Auto Map or add mappings."));
			return FALSE;
		}
		const INT32 SourceBoneCount = SourceSkeleton->GetBoneCount();
		const INT32 TargetBoneCount = TargetSkeleton->GetBoneCount();
		TArray<BOOL32> SourceUsed;
		TArray<BOOL32> TargetUsed;
		SourceUsed.SetNum(SourceBoneCount);
		TargetUsed.SetNum(TargetBoneCount);
		for (INT32 Index = 0; Index < SourceBoneCount; Index++)
		{
			SourceUsed[Index] = FALSE;
		}
		for (INT32 Index = 0; Index < TargetBoneCount; Index++)
		{
			TargetUsed[Index] = FALSE;
		}
		Bindings.Empty();
		for (INT32 MapIndex = 0; MapIndex < BoneMap.Num(); MapIndex++)
		{
			const FAnimRetargetBoneMapEntry& Entry = BoneMap[MapIndex];
			const INT32 SourceIndex = AnimRetargetDetail::FindBoneIndex(*SourceSkeleton, Entry.SourceBoneName);
			const INT32 TargetIndex = AnimRetargetDetail::FindBoneIndex(*TargetSkeleton, Entry.TargetBoneName);
			if (SourceIndex < 0)
			{
				OutError = EString(PE_TEXT("Retarget source bone is missing: ")) + Entry.SourceBoneName;
				return FALSE;
			}
			if (TargetIndex < 0)
			{
				OutError = EString(PE_TEXT("Retarget target bone is missing: ")) + Entry.TargetBoneName;
				return FALSE;
			}
			if (SourceUsed[SourceIndex] != FALSE)
			{
				OutError = EString(PE_TEXT("Retarget source bone is mapped twice: ")) + Entry.SourceBoneName;
				return FALSE;
			}
			if (TargetUsed[TargetIndex] != FALSE)
			{
				OutError = EString(PE_TEXT("Retarget target bone is mapped twice: ")) + Entry.TargetBoneName;
				return FALSE;
			}
			SourceUsed[SourceIndex] = TRUE;
			TargetUsed[TargetIndex] = TRUE;
			FBinding Binding;
			Binding.SourceBoneIndex = SourceIndex;
			Binding.TargetBoneIndex = TargetIndex;
			Binding.bRoot = FALSE;
			for (INT32 PositionIndex = 0; PositionIndex < InDefinition.ComponentPositionBones.Num(); PositionIndex++)
			{
				if (InDefinition.ComponentPositionBones[PositionIndex] == Entry.TargetBoneName)
				{
					Binding.bComponentPosition = TRUE;
					break;
				}
			}
			Bindings.Add(Binding);
		}
		SourceRootIndex = FindRootBone(*SourceSkeleton);
		TargetRootIndex = FindRootBone(*TargetSkeleton);
		if (InDefinition.TargetRootMotionBoneName.Length() > 0u)
		{
			const INT32 NamedRootIndex = AnimRetargetDetail::FindBoneIndex(*TargetSkeleton
				, InDefinition.TargetRootMotionBoneName);
			if (NamedRootIndex < 0)
			{
				OutError = EString(PE_TEXT("Retarget target root-motion bone is missing: "))
					+ InDefinition.TargetRootMotionBoneName;
				return FALSE;
			}
			TargetRootIndex = NamedRootIndex;
		}

		// Keep the binding list in target hierarchy order so a child is solved after its
		// parent. The target reference pose supplies every parent that is not mapped.
		TArray<INT32> BindingByTarget;
		BindingByTarget.SetNum(TargetBoneCount);
		for (INT32 TargetIndex = 0; TargetIndex < TargetBoneCount; TargetIndex++)
		{
			BindingByTarget[TargetIndex] = -1;
		}
		for (INT32 BindingIndex = 0; BindingIndex < Bindings.Num(); BindingIndex++)
		{
			BindingByTarget[Bindings[BindingIndex].TargetBoneIndex] = BindingIndex;
		}
		TArray<FBinding> SortedBindings;
		SortedBindings.Reserve(Bindings.Num());
		for (INT32 OrderIndex = 0; OrderIndex < TargetOrder.Num(); OrderIndex++)
		{
			const INT32 TargetIndex = TargetOrder[OrderIndex];
			const INT32 BindingIndex = BindingByTarget[TargetIndex];
			if (BindingIndex < 0)
			{
				continue;
			}
			FBinding Binding = Bindings[BindingIndex];
			Binding.bRoot = ((TargetIndex == TargetRootIndex) ? TRUE : FALSE);
			SortedBindings.Add(Binding);
		}
		Bindings = SortedBindings;
		TargetBindingIndices.SetNum(TargetBoneCount);
		for (INT32 TargetIndex = 0; TargetIndex < TargetBoneCount; TargetIndex++)
		{
			TargetBindingIndices[TargetIndex] = -1;
		}
		for (INT32 BindingIndex = 0; BindingIndex < Bindings.Num(); BindingIndex++)
		{
			TargetBindingIndices[Bindings[BindingIndex].TargetBoneIndex] = BindingIndex;
		}

		BOOL32 bTargetRootMapped = FALSE;
		for (INT32 BindingIndex = 0; BindingIndex < Bindings.Num(); BindingIndex++)
		{
			if (Bindings[BindingIndex].TargetBoneIndex == TargetRootIndex)
			{
				bTargetRootMapped = TRUE;
				break;
			}
		}
		if ((OutWarnings) && (bTargetRootMapped == FALSE))
		{
			OutWarnings->Add(EString(PE_TEXT("Retarget target root bone is not mapped; root motion will be ignored.")));
		}
		return TRUE;
	}

	BOOL32 FAnimRetargeter::Build(const ESkeleton& InSourceSkeleton, const ESkeleton& InTargetSkeleton
		, const EAnimRetarget& InDefinition, EString& OutError, TArray<EString>* OutWarnings)
	{
		Reset();
		OutError = EString();
		if (!InDefinition.HasCompleteAdditiveSettings())
		{
			OutError = EString(PE_TEXT("Additive RetargetAsset needs a source reference clip, target reference animation and target reference clip."));
			return FALSE;
		}
		SourceSkeleton = &InSourceSkeleton;
		TargetSkeleton = &InTargetSkeleton;
		bRetargetRootMotion = InDefinition.bRetargetRootMotion;
		EffectiveRootMotionScale = InDefinition.RootMotionScale;
		const Quaternion& Basis = InDefinition.ComponentBasis;
		const FLOAT BasisLengthSq = (Basis.x * Basis.x) + (Basis.y * Basis.y)
			+ (Basis.z * Basis.z) + (Basis.w * Basis.w);
		if ((BasisLengthSq > 1.0e-10f) && EMath::IsFinite(BasisLengthSq))
		{
			SourceToTargetBasis = Quaternion::Normalize(Basis);
		}
		else
		{
			SourceToTargetBasis = Quaternion::Identity();
			if (OutWarnings)
			{
				OutWarnings->Add(EString(PE_TEXT("Retarget ComponentBasis is zero or non-finite; identity is used.")));
			}
		}
		if (!BuildHierarchyOrder(InSourceSkeleton, SourceOrder, OutError))
		{
			return FALSE;
		}
		if (!BuildHierarchyOrder(InTargetSkeleton, TargetOrder, OutError))
		{
			return FALSE;
		}
		if (!BuildReferencePoses(InDefinition, OutError, OutWarnings))
		{
			return FALSE;
		}
		ComputeReferenceComponents();
		ComputeExtents(InDefinition.SourceProfile, InDefinition.TargetProfile);
		if (!BuildBindings(InDefinition, OutError, OutWarnings))
		{
			return FALSE;
		}
		bValid = TRUE;
		return TRUE;
	}

	BOOL32 FAnimRetargeter::MapRootMotionProfile(const FAnimationRootMotionProfile& InSourceProfile
		, FAnimationRootMotionProfile& OutTargetProfile) const
	{
		OutTargetProfile = FAnimationRootMotionProfile();
		if ((bValid == FALSE) || (!TargetSkeleton) || (InSourceProfile.IsEnabled() == FALSE))
		{
			return FALSE;
		}
		EString TargetBoneName;
		for (INT32 MapIndex = 0; MapIndex < BoneMap.Num(); MapIndex++)
		{
			if (BoneMap[MapIndex].SourceBoneName == InSourceProfile.SourceBoneName)
			{
				TargetBoneName = BoneMap[MapIndex].TargetBoneName;
				break;
			}
		}
		if ((TargetBoneName.Length() <= 0u) && (TargetRootIndex >= 0)
			&& (TargetRootIndex < TargetSkeleton->GetBoneCount()))
		{
			TargetBoneName = TargetSkeleton->GetBonePart()[TargetRootIndex].Name;
		}
		if (TargetBoneName.Length() <= 0u)
		{
			return FALSE;
		}
		OutTargetProfile.bEnabled = TRUE;
		OutTargetProfile.SourceBoneName = TargetBoneName;
		OutTargetProfile.TranslationMode = InSourceProfile.TranslationMode;
		OutTargetProfile.RotationMode = InSourceProfile.RotationMode;
		Vector3 GroundAxis = ((InSourceProfile.GroundAxis.Length() > 1.0e-5f)
			? Vector3::Normalize(InSourceProfile.GroundAxis) : Vector3::YVector());
		GroundAxis = QuaternionTransformVector(SourceToTargetBasis, GroundAxis);
		if (GroundAxis.Length() <= 1.0e-5f)
		{
			GroundAxis = Vector3::YVector();
		}
		OutTargetProfile.GroundAxis = Vector3::Normalize(GroundAxis);
		OutTargetProfile.Scale = ((InSourceProfile.Scale > 0.0f) ? InSourceProfile.Scale : 1.0f);
		return TRUE;
	}

	BOOL32 FAnimRetargeter::MapRootMotionDelta(const FAnimationRootMotionProfile& InSourceProfile
		, const FAnimRootMotionDelta& InSourceDelta, FAnimRootMotionDelta& OutTargetDelta) const
	{
		OutTargetDelta = FAnimRootMotionDelta();
		FAnimationRootMotionProfile TargetProfile;
		if (!MapRootMotionProfile(InSourceProfile, TargetProfile))
		{
			OutTargetDelta.bResetRootMotionReference = InSourceDelta.bResetRootMotionReference;
			return FALSE;
		}
		OutTargetDelta.bResetRootMotionReference = InSourceDelta.bResetRootMotionReference;
		if (InSourceDelta.bHasDelta == FALSE)
		{
			return TRUE;
		}
		const FLOAT Scale = ((EffectiveRootMotionScale > 0.0f) ? EffectiveRootMotionScale : 1.0f);
		Vector3 Position = QuaternionTransformVector(SourceToTargetBasis, InSourceDelta.DeltaPosition) * Scale;
		if (TargetProfile.TranslationMode
			== EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_GROUND_PLANE)
		{
			const Vector3 UpAxis = TargetProfile.GroundAxis;
			Position = Position - (UpAxis * Vector3::Dot(Position, UpAxis));
		}
		Quaternion Rotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
			Quaternion::Inverse(SourceToTargetBasis)
			, Quaternion::MultiplyQuaternion(InSourceDelta.DeltaRotation, SourceToTargetBasis)));
		if (TargetProfile.RotationMode == EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_YAW)
		{
			Rotation = EAnimRootMotion::ExtractYawTwist(Rotation, TargetProfile.GroundAxis);
		}
		OutTargetDelta = EAnimRootMotion::MakeDelta({ Position, Rotation }
			, ((Position.LengthSquare() > 1.0e-10f) || (EMath::Abs(Rotation.w) < 0.999999f)) ? TRUE : FALSE);
		OutTargetDelta.bResetRootMotionReference = InSourceDelta.bResetRootMotionReference;
		return TRUE;
	}

	void FAnimRetargeter::Reset()
	{
		SourceSkeleton = nullptr;
		TargetSkeleton = nullptr;
		bValid = FALSE;
		bRetargetRootMotion = TRUE;
		SourceReferencePose.Empty();
		TargetReferencePose.Empty();
		SourceReferenceComponentMatrices.Empty();
		TargetReferenceComponentMatrices.Empty();
		SourceReferenceComponentRotations.Empty();
		TargetReferenceComponentRotations.Empty();
		SourceOrder.Empty();
		TargetOrder.Empty();
		Bindings.Empty();
		TargetBindingIndices.Empty();
		SourceComponentsScratch.Empty();
		SourceComponentRotationsScratch.Empty();
		TargetComponentsScratch.Empty();
		TargetComponentRotationsScratch.Empty();
		TargetComponentScalesScratch.Empty();
		BoneMap.Empty();
		SourceRootIndex = -1;
		TargetRootIndex = -1;
		SourceToTargetBasis = Quaternion::Identity();
		AutoRootMotionScale = 1.0f;
		EffectiveRootMotionScale = 1.0f;
	}

	BOOL32 FAnimRetargeter::IsValid() const
	{
		return bValid;
	}

	void FAnimRetargeter::ComputePoseComponents(const ESkeleton& InSkeleton
		, const TArray<INT32>& InOrder, const TArray<EBoneTransform>& InPose
		, TArray<Matrix4x4>& OutComponents) const
	{
		OutComponents.SetNum(InPose.Num());
		for (INT32 OrderIndex = 0; OrderIndex < InOrder.Num(); OrderIndex++)
		{
			const INT32 BoneIndex = InOrder[OrderIndex];
			const INT32 Parent = InSkeleton.GetBonePart()[BoneIndex].Parent;
			const Matrix4x4 ParentComponent = (IsBoneParentValid(InSkeleton, Parent)
				? OutComponents[Parent] : Matrix4x4::Identity());
			OutComponents[BoneIndex] = InPose[BoneIndex].ToMatrix4x4() * ParentComponent;
		}
	}

	void FAnimRetargeter::ComputeReferenceRotations(const TArray<Matrix4x4>& InComponents
		, TArray<Quaternion>& OutRotations) const
	{
		OutRotations.SetNum(InComponents.Num());
		for (INT32 Index = 0; Index < InComponents.Num(); Index++)
		{
			OutRotations[Index] = Quaternion::Normalize(
				ETransform::FromMatrix(InComponents[Index]).GetRotation_Local());
		}
	}

	FLOAT FAnimRetargeter::ComputeReferenceHeight(const ESkeleton& InSkeleton
		, const TArray<Matrix4x4>& InComponents, const FAnimRetargetProfile& InProfile)
	{
		const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
		if ((Bones.Num() <= 0) || (InComponents.Num() != Bones.Num()))
		{
			return 0.0f;
		}
		const EString PelvisSemantic = NormalizeSemantic(EString(PE_TEXT("pelvis")));
		INT32 RootIndex = -1;
		INT32 PelvisIndex = -1;
		for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
		{
			if ((RootIndex < 0) && (Bones[BoneIndex].Parent < 0))
			{
				RootIndex = BoneIndex;
			}
			if (PelvisIndex < 0)
			{
				for (INT32 ProfileIndex = 0; ProfileIndex < InProfile.Bones.Num(); ProfileIndex++)
				{
					const FAnimRetargetProfileBone& ProfileBone = InProfile.Bones[ProfileIndex];
					if ((ProfileBone.BoneName == Bones[BoneIndex].Name)
						&& (ProfileBone.Semantic.Length() > 0u)
						&& (NormalizeSemantic(ProfileBone.Semantic) == PelvisSemantic))
					{
						PelvisIndex = BoneIndex;
						break;
					}
				}
			}
		}
		if ((RootIndex < 0) || (PelvisIndex < 0) || (PelvisIndex == RootIndex))
		{
			return 0.0f;
		}
		const Vector3 RootPosition = GetMatrixPosition(InComponents[RootIndex]);
		const Vector3 PelvisPosition = GetMatrixPosition(InComponents[PelvisIndex]);
		return (PelvisPosition - RootPosition).Length();
	}

	BOOL32 FAnimRetargeter::RetargetPoseInternal(const TArray<EBoneTransform>& InSourcePose
		, const TArray<EBoneTransform>& InSourceReferencePose
		, const TArray<EBoneTransform>& InTargetReferencePose
		, const TArray<Matrix4x4>& InSourceComponents
		, const TArray<Matrix4x4>& InSourceReferenceComponents
		, const TArray<Matrix4x4>& InTargetReferenceComponents
		, const TArray<Quaternion>& InSourceReferenceRotations
		, const TArray<Quaternion>& InTargetReferenceRotations
		, BOOL32 InIsAdditive, TArray<EBoneTransform>& OutTargetPose) const
	{
		if ((bValid == FALSE) || (!SourceSkeleton) || (!TargetSkeleton))
		{
			return FALSE;
		}
		const INT32 SourceBoneCount = SourceSkeleton->GetBoneCount();
		const INT32 TargetBoneCount = TargetSkeleton->GetBoneCount();
		if ((InSourcePose.Num() != SourceBoneCount)
			|| (InSourceReferencePose.Num() != SourceBoneCount)
			|| (InTargetReferencePose.Num() != TargetBoneCount)
			|| (InSourceComponents.Num() != SourceBoneCount)
			|| (InSourceReferenceComponents.Num() != SourceBoneCount)
			|| (InTargetReferenceComponents.Num() != TargetBoneCount)
			|| (InSourceReferenceRotations.Num() != SourceBoneCount)
			|| (InTargetReferenceRotations.Num() != TargetBoneCount)
			|| (TargetBindingIndices.Num() != TargetBoneCount))
		{
			return FALSE;
		}

		// Copy instead of assigning the array: the caller reuses its output pose every frame.
		OutTargetPose.SetNum(TargetBoneCount);
		for (INT32 TargetIndex = 0; TargetIndex < TargetBoneCount; TargetIndex++)
		{
			OutTargetPose[TargetIndex] = InTargetReferencePose[TargetIndex];
		}

		// Source component rotations are built incrementally so a mapped bone does not have to
		// decompose its component matrix just to read the rotation.
		SourceComponentRotationsScratch.SetNum(SourceBoneCount);
		const ESkeleton::EBonePart& SourceBones = SourceSkeleton->GetBonePart();
		for (INT32 OrderIndex = 0; OrderIndex < SourceOrder.Num(); OrderIndex++)
		{
			const INT32 SourceIndex = SourceOrder[OrderIndex];
			const INT32 SourceParent = SourceBones[SourceIndex].Parent;
			const Quaternion SourceParentRotation = ((SourceParent >= 0) && (SourceParent < SourceBoneCount))
				? SourceComponentRotationsScratch[SourceParent] : Quaternion::Identity();
			SourceComponentRotationsScratch[SourceIndex] = Quaternion::Normalize(
				Quaternion::MultiplyQuaternion(InSourcePose[SourceIndex].Rotation, SourceParentRotation));
		}

		TargetComponentsScratch.SetNum(TargetBoneCount);
		TargetComponentRotationsScratch.SetNum(TargetBoneCount);
		TargetComponentScalesScratch.SetNum(TargetBoneCount);
		const Quaternion Basis = SourceToTargetBasis;
		const Quaternion BasisInverse = Quaternion::Inverse(Basis);
		const ESkeleton::EBonePart& TargetBones = TargetSkeleton->GetBonePart();
		for (INT32 OrderIndex = 0; OrderIndex < TargetOrder.Num(); OrderIndex++)
		{
			const INT32 TargetIndex = TargetOrder[OrderIndex];
			const INT32 TargetParent = TargetBones[TargetIndex].Parent;
			const BOOL32 bHasParent = IsBoneParentValid(*TargetSkeleton, TargetParent);
			const Matrix4x4 ParentComponent = (bHasParent != FALSE)
				? TargetComponentsScratch[TargetParent] : Matrix4x4::Identity();
			const Vector3 ParentPosition = (bHasParent != FALSE)
				? GetMatrixPosition(ParentComponent) : Vector3::Zero();
			const Quaternion ParentRotation = (bHasParent != FALSE)
				? TargetComponentRotationsScratch[TargetParent] : Quaternion::Identity();
			const Vector3 ParentScaling = (bHasParent != FALSE)
				? TargetComponentScalesScratch[TargetParent] : Vector3::One();

			const INT32 BindingIndex = TargetBindingIndices[TargetIndex];
			EBoneTransform TargetLocal = InTargetReferencePose[TargetIndex];
			if (BindingIndex >= 0)
			{
				const FBinding& Binding = Bindings[BindingIndex];
				const Quaternion SourceRotation = SourceComponentRotationsScratch[Binding.SourceBoneIndex];
				// Row-vector convention: component = local * parent, so a component rotation
				// composes left-to-right. Local delta = Inverse(SourceRef) * Source; convert it
				// into the target component frame with Inverse(Basis) * delta * Basis, then
				// apply it after the target reference component rotation.
				const Quaternion RotationDelta = Quaternion::MultiplyQuaternion(
					Quaternion::Inverse(InSourceReferenceRotations[Binding.SourceBoneIndex]), SourceRotation);
				const Quaternion TargetDelta = Quaternion::MultiplyQuaternion(BasisInverse,
					Quaternion::MultiplyQuaternion(RotationDelta, Basis));
				const Quaternion TargetComponentRotation = Quaternion::MultiplyQuaternion(
					InTargetReferenceRotations[TargetIndex], TargetDelta);
				TargetLocal.Rotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
					TargetComponentRotation, Quaternion::Inverse(ParentRotation)));

				if (InIsAdditive != FALSE)
				{
					const Vector3 SourceScaling = InSourcePose[Binding.SourceBoneIndex].Scaling;
					const Vector3 SourceReferenceScaling = InSourceReferencePose[Binding.SourceBoneIndex].Scaling;
					const Vector3 TargetReferenceScaling = InTargetReferencePose[TargetIndex].Scaling;
					TargetLocal.Scaling = Vector3(
						(EMath::Abs(SourceReferenceScaling.x) > 1.0e-5f)
							? (TargetReferenceScaling.x * (SourceScaling.x / SourceReferenceScaling.x))
							: TargetReferenceScaling.x,
						(EMath::Abs(SourceReferenceScaling.y) > 1.0e-5f)
							? (TargetReferenceScaling.y * (SourceScaling.y / SourceReferenceScaling.y))
							: TargetReferenceScaling.y,
						(EMath::Abs(SourceReferenceScaling.z) > 1.0e-5f)
							? (TargetReferenceScaling.z * (SourceScaling.z / SourceReferenceScaling.z))
							: TargetReferenceScaling.z);
				}

				const BOOL32 bApplyPosition = ((InIsAdditive != FALSE)
					? (((Binding.bRoot != FALSE) && (bRetargetRootMotion == FALSE)) ? FALSE : TRUE)
					: (((Binding.bRoot != FALSE) && (bRetargetRootMotion != FALSE)) ? TRUE : FALSE));
				if ((bApplyPosition != FALSE) || (Binding.bComponentPosition != FALSE))
				{
					const Vector3 SourcePosition = GetMatrixPosition(InSourceComponents[Binding.SourceBoneIndex]);
					const Vector3 SourceReferencePosition = GetMatrixPosition(
						InSourceReferenceComponents[Binding.SourceBoneIndex]);
					const Vector3 TargetReferencePosition = GetMatrixPosition(
						InTargetReferenceComponents[TargetIndex]);
					const Vector3 SourceDelta = QuaternionTransformVector(SourceToTargetBasis
						, Vector3(SourcePosition.x - SourceReferencePosition.x
							, SourcePosition.y - SourceReferencePosition.y
							, SourcePosition.z - SourceReferencePosition.z));
					// Root motion follows the authored/auto body scale; component-position
					// bones (feet) use the automatic proportion scale so an explicit root
					// multiplier does not stretch them.
					const FLOAT PositionScale = ((Binding.bRoot != FALSE)
						? EffectiveRootMotionScale : AutoRootMotionScale);
					const Vector3 TargetPosition = TargetReferencePosition
						+ (SourceDelta * PositionScale);
					// Convert the component position back through the parent's rotation/scale
					// instead of inverting the full 4x4 matrix.
					Vector3 LocalPosition = QuaternionTransformVector(Quaternion::Inverse(ParentRotation)
						, TargetPosition - ParentPosition);
					LocalPosition.x /= ((EMath::Abs(ParentScaling.x) > 1.0e-5f) ? ParentScaling.x : 1.0f);
					LocalPosition.y /= ((EMath::Abs(ParentScaling.y) > 1.0e-5f) ? ParentScaling.y : 1.0f);
					LocalPosition.z /= ((EMath::Abs(ParentScaling.z) > 1.0e-5f) ? ParentScaling.z : 1.0f);
					TargetLocal.Position = LocalPosition;
				}
			}
			OutTargetPose[TargetIndex] = TargetLocal;
			TargetComponentRotationsScratch[TargetIndex] = Quaternion::Normalize(
				Quaternion::MultiplyQuaternion(TargetLocal.Rotation, ParentRotation));
			TargetComponentScalesScratch[TargetIndex] = Vector3(
				TargetLocal.Scaling.x * ParentScaling.x
				, TargetLocal.Scaling.y * ParentScaling.y
				, TargetLocal.Scaling.z * ParentScaling.z);
			TargetComponentsScratch[TargetIndex] = TargetLocal.ToMatrix4x4() * ParentComponent;
		}
		return TRUE;
	}

	BOOL32 FAnimRetargeter::RetargetPose(const TArray<EBoneTransform>& InSourcePose
		, TArray<EBoneTransform>& OutTargetPose) const
	{
		if ((bValid == FALSE) || (!SourceSkeleton) || (!TargetSkeleton)
			|| (InSourcePose.Num() != SourceSkeleton->GetBoneCount()))
		{
			return FALSE;
		}
		ComputePoseComponents(*SourceSkeleton, SourceOrder, InSourcePose, SourceComponentsScratch);
		return RetargetPoseInternal(InSourcePose, SourceReferencePose, TargetReferencePose
			, SourceComponentsScratch, SourceReferenceComponentMatrices, TargetReferenceComponentMatrices
			, SourceReferenceComponentRotations, TargetReferenceComponentRotations, FALSE, OutTargetPose);
	}

	BOOL32 FAnimRetargeter::RetargetPoseAdditive(const TArray<EBoneTransform>& InSourcePose
		, const TArray<EBoneTransform>& InSourceReferencePose
		, const TArray<EBoneTransform>& InTargetReferencePose
		, TArray<EBoneTransform>& OutTargetPose) const
	{
		if ((bValid == FALSE) || (!SourceSkeleton) || (!TargetSkeleton))
		{
			return FALSE;
		}
		const INT32 SourceBoneCount = SourceSkeleton->GetBoneCount();
		const INT32 TargetBoneCount = TargetSkeleton->GetBoneCount();
		if ((InSourcePose.Num() != SourceBoneCount)
			|| (InSourceReferencePose.Num() != SourceBoneCount)
			|| (InTargetReferencePose.Num() != TargetBoneCount))
		{
			return FALSE;
		}
		TArray<Matrix4x4> SourceComponents;
		TArray<Matrix4x4> SourceReferenceComponents;
		TArray<Matrix4x4> TargetReferenceComponents;
		TArray<Quaternion> SourceReferenceRotations;
		TArray<Quaternion> TargetReferenceRotations;
		ComputePoseComponents(*SourceSkeleton, SourceOrder, InSourcePose, SourceComponents);
		ComputePoseComponents(*SourceSkeleton, SourceOrder, InSourceReferencePose, SourceReferenceComponents);
		ComputePoseComponents(*TargetSkeleton, TargetOrder, InTargetReferencePose, TargetReferenceComponents);
		ComputeReferenceRotations(SourceReferenceComponents, SourceReferenceRotations);
		ComputeReferenceRotations(TargetReferenceComponents, TargetReferenceRotations);
		return RetargetPoseInternal(InSourcePose, InSourceReferencePose, InTargetReferencePose
			, SourceComponents, SourceReferenceComponents, TargetReferenceComponents
			, SourceReferenceRotations, TargetReferenceRotations, TRUE, OutTargetPose);
	}

	FLOAT FAnimRetargeter::GetAutoRootMotionScale() const
	{
		return AutoRootMotionScale;
	}

	FLOAT FAnimRetargeter::GetEffectiveRootMotionScale() const
	{
		return EffectiveRootMotionScale;
	}

	const TArray<FAnimRetargetBoneMapEntry>& FAnimRetargeter::GetBoneMap() const
	{
		return BoneMap;
	}

	const TArray<INT32>& FAnimRetargeter::GetTargetHierarchyOrder() const
	{
		return TargetOrder;
	}

	BOOL32 FAnimRetargeter::BuildAutoBoneMap(const ESkeleton& InSourceSkeleton, const ESkeleton& InTargetSkeleton
		, const FAnimRetargetProfile& InSourceProfile, const FAnimRetargetProfile& InTargetProfile
		, TArray<FAnimRetargetBoneMapEntry>& OutBoneMap, EString& OutError)
	{
		OutBoneMap.Empty();
		OutError = EString();
		const INT32 SourceBoneCount = InSourceSkeleton.GetBoneCount();
		const INT32 TargetBoneCount = InTargetSkeleton.GetBoneCount();
		if ((SourceBoneCount <= 0) || (TargetBoneCount <= 0))
		{
			OutError = EString(PE_TEXT("Auto Map needs two non-empty skeletons."));
			return FALSE;
		}

		auto BuildSemanticMap = [](const ESkeleton& InSkeleton, const FAnimRetargetProfile& InProfile
			, TArray<EString>& OutSemantics) -> void
		{
			OutSemantics.SetNum(InSkeleton.GetBoneCount());
			for (INT32 BoneIndex = 0; BoneIndex < InSkeleton.GetBoneCount(); BoneIndex++)
			{
				OutSemantics[BoneIndex] = EString();
				const EString& BoneName = InSkeleton.GetBonePart()[BoneIndex].Name;
				for (INT32 ProfileIndex = 0; ProfileIndex < InProfile.Bones.Num(); ProfileIndex++)
				{
					if ((InProfile.Bones[ProfileIndex].BoneName == BoneName)
						&& (InProfile.Bones[ProfileIndex].Semantic.Length() > 0u))
					{
						OutSemantics[BoneIndex] = NormalizeSemantic(InProfile.Bones[ProfileIndex].Semantic);
						break;
					}
				}
			}
		};

		TArray<EString> SourceSemantics;
		TArray<EString> TargetSemantics;
		BuildSemanticMap(InSourceSkeleton, InSourceProfile, SourceSemantics);
		BuildSemanticMap(InTargetSkeleton, InTargetProfile, TargetSemantics);

		TMap<EString, INT32> TargetBySemantic;
		TMap<EString, INT32> TargetByNormalized;
		TMap<EString, INT32> TargetByRaw;
		for (INT32 TargetIndex = 0; TargetIndex < TargetBoneCount; TargetIndex++)
		{
			const EString& BoneName = InTargetSkeleton.GetBonePart()[TargetIndex].Name;
			if (TargetSemantics[TargetIndex].Length() > 0u)
			{
				const INT32* Existing = TargetBySemantic.FindValueAsPtr(TargetSemantics[TargetIndex]);
				if (!Existing)
				{
					TargetBySemantic.Add(TargetSemantics[TargetIndex], TargetIndex);
				}
			}
			const EString Normalized = NormalizeBoneName(BoneName);
			if (!TargetByNormalized.FindValueAsPtr(Normalized))
			{
				TargetByNormalized.Add(Normalized, TargetIndex);
			}
			if (!TargetByRaw.FindValueAsPtr(BoneName))
			{
				TargetByRaw.Add(BoneName, TargetIndex);
			}
		}

		TArray<BOOL32> SourceUsed;
		TArray<BOOL32> TargetUsed;
		SourceUsed.SetNum(SourceBoneCount);
		TargetUsed.SetNum(TargetBoneCount);
		for (INT32 Index = 0; Index < SourceBoneCount; Index++)
		{
			SourceUsed[Index] = FALSE;
		}
		for (INT32 Index = 0; Index < TargetBoneCount; Index++)
		{
			TargetUsed[Index] = FALSE;
		}
		struct FIndexPair
		{
			INT32 Source = -1;
			INT32 Target = -1;
		};
		TArray<FIndexPair> Matches;
		auto AddMapping = [&Matches, &SourceUsed, &TargetUsed](INT32 InSourceIndex, INT32 InTargetIndex) -> BOOL32
		{
			if ((SourceUsed[InSourceIndex] != FALSE) || (TargetUsed[InTargetIndex] != FALSE))
			{
				return FALSE;
			}
			FIndexPair Pair;
			Pair.Source = InSourceIndex;
			Pair.Target = InTargetIndex;
			Matches.Add(Pair);
			SourceUsed[InSourceIndex] = TRUE;
			TargetUsed[InTargetIndex] = TRUE;
			return TRUE;
		};

		for (INT32 SourceIndex = 0; SourceIndex < SourceBoneCount; SourceIndex++)
		{
			if ((SourceSemantics[SourceIndex].Length() <= 0u) || (SourceUsed[SourceIndex] != FALSE))
			{
				continue;
			}
			const INT32* TargetIndex = TargetBySemantic.FindValueAsPtr(SourceSemantics[SourceIndex]);
			if (TargetIndex && (TargetUsed[*TargetIndex] == FALSE))
			{
				AddMapping(SourceIndex, *TargetIndex);
			}
		}
		for (INT32 SourceIndex = 0; SourceIndex < SourceBoneCount; SourceIndex++)
		{
			if (SourceUsed[SourceIndex] != FALSE)
			{
				continue;
			}
			const EString Normalized = NormalizeBoneName(InSourceSkeleton.GetBonePart()[SourceIndex].Name);
			const INT32* TargetIndex = TargetByNormalized.FindValueAsPtr(Normalized);
			if (TargetIndex && (TargetUsed[*TargetIndex] == FALSE))
			{
				AddMapping(SourceIndex, *TargetIndex);
			}
		}
		for (INT32 SourceIndex = 0; SourceIndex < SourceBoneCount; SourceIndex++)
		{
			if (SourceUsed[SourceIndex] != FALSE)
			{
				continue;
			}
			const EString& BoneName = InSourceSkeleton.GetBonePart()[SourceIndex].Name;
			const INT32* TargetIndex = TargetByRaw.FindValueAsPtr(BoneName);
			if (TargetIndex && (TargetUsed[*TargetIndex] == FALSE))
			{
				AddMapping(SourceIndex, *TargetIndex);
			}
		}

		const INT32 SourceRoot = FindRootBone(InSourceSkeleton);
		const INT32 TargetRoot = FindRootBone(InTargetSkeleton);
		if ((SourceRoot >= 0) && (TargetRoot >= 0)
			&& (SourceUsed[SourceRoot] == FALSE) && (TargetUsed[TargetRoot] == FALSE))
		{
			AddMapping(SourceRoot, TargetRoot);
		}

		OutBoneMap.Reserve(Matches.Num());
		for (INT32 SourceIndex = 0; SourceIndex < SourceBoneCount; SourceIndex++)
		{
			for (INT32 MatchIndex = 0; MatchIndex < Matches.Num(); MatchIndex++)
			{
				if (Matches[MatchIndex].Source == SourceIndex)
				{
					FAnimRetargetBoneMapEntry Entry;
					Entry.SourceBoneName = InSourceSkeleton.GetBonePart()[SourceIndex].Name;
					Entry.TargetBoneName = InTargetSkeleton.GetBonePart()[Matches[MatchIndex].Target].Name;
					OutBoneMap.Add(Entry);
					break;
				}
			}
		}
		if (OutBoneMap.Num() <= 0)
		{
			OutError = EString(PE_TEXT("Auto Map could not match any bone."));
			return FALSE;
		}
		return TRUE;
	}

}
