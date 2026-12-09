#include <Animation/Retarget/AnimRetarget.h>

#include <Animation/Core/AnimationBakeHash.h>
#include <Animation/Runtime/AnimationClipPlayer.h>
#include <Animation/Core/AnimationPose.h>
#include <Animation/Core/SkeletonBinding.h>
#include <AnimationAsset/AnimationAsset.h>
#include <Config/EngineConfig.h>
#include <IO/FileHelper.h>
#include <cstdio>

namespace PigeonEngine
{
	namespace
	{
		constexpr FLOAT RetargetEpsilon = 1.0e-4f;

		BOOL32 IsBoneParentValid(const ESkeleton& InSkeleton, INT32 InParent)
		{
			return ((InParent >= 0) && (InParent < InSkeleton.GetBoneCount())) ? TRUE : FALSE;
		}

		BOOL32 IsTransformNearlyEqual(const EBoneTransform& InA, const EBoneTransform& InB, FLOAT InTolerance)
		{
			if (Vector3::DistanceSquare(InA.Position, InB.Position) > (InTolerance * InTolerance))
			{
				return FALSE;
			}
			if (Vector3::DistanceSquare(InA.Scaling, InB.Scaling) > (InTolerance * InTolerance))
			{
				return FALSE;
			}
			const FLOAT Dot = (InA.Rotation.x * InB.Rotation.x) + (InA.Rotation.y * InB.Rotation.y)
				+ (InA.Rotation.z * InB.Rotation.z) + (InA.Rotation.w * InB.Rotation.w);
			return ((EMath::Abs(Dot) >= (1.0f - InTolerance)) ? TRUE : FALSE);
		}

		EString NormalizeBoneName(const EString& InBoneName)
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
			const CHAR* const Prefixes[] = { "mixamorig", "bip01", "bip001", "armature" };
			for (INT32 PrefixIndex = 0; PrefixIndex < 4; PrefixIndex++)
			{
				const EString Prefix(Prefixes[PrefixIndex]);
				// A bone literally named "armature" must keep its name so the semantic table
				// can still map it to root; stripping to an empty string loses that case.
				if ((Name.StartWith(Prefix)) && (Name.Length() > Prefix.Length()))
				{
					Name = Name.Right(Name.Length() - Prefix.Length());
				}
			}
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

		EString NormalizeSemantic(const EString& InSemantic)
		{
			return NormalizeBoneName(InSemantic);
		}

		struct FRetargetNamePair
		{
			const CHAR* Name;
			const CHAR* Semantic;
		};

		const FRetargetNamePair RetargetNamePairs[] =
		{
			{ "root", "root" }, { "armature", "root" }, { "scene", "root" },
			{ "pelvis", "pelvis" }, { "hips", "pelvis" }, { "hip", "pelvis" },
			{ "spine", "spine_01" }, { "spine01", "spine_01" },
			{ "spine1", "spine_02" }, { "spine02", "spine_02" },
			{ "spine2", "spine_03" }, { "spine03", "spine_03" }, { "chest", "spine_03" }, { "upperchest", "spine_03" },
			{ "neck", "neck" }, { "neck1", "neck" }, { "neck01", "neck" },
			{ "head", "head" },
			{ "claviclel", "clavicle_l" }, { "leftclavicle", "clavicle_l" }, { "leftshoulder", "clavicle_l" },
			{ "shoulderl", "clavicle_l" }, { "leftcollar", "clavicle_l" },
			{ "clavicler", "clavicle_r" }, { "rightclavicle", "clavicle_r" }, { "rightshoulder", "clavicle_r" },
			{ "shoulderr", "clavicle_r" }, { "rightcollar", "clavicle_r" },
			{ "upperarml", "upperarm_l" }, { "leftupperarm", "upperarm_l" }, { "leftarm", "upperarm_l" }, { "arml", "upperarm_l" },
			{ "upperarmr", "upperarm_r" }, { "rightupperarm", "upperarm_r" }, { "rightarm", "upperarm_r" }, { "armr", "upperarm_r" },
			{ "lowerarml", "lowerarm_l" }, { "leftlowerarm", "lowerarm_l" }, { "leftforearm", "lowerarm_l" }, { "forearml", "lowerarm_l" },
			{ "lowerarmr", "lowerarm_r" }, { "rightlowerarm", "lowerarm_r" }, { "rightforearm", "lowerarm_r" }, { "forearmr", "lowerarm_r" },
			{ "handl", "hand_l" }, { "lefthand", "hand_l" },
			{ "handr", "hand_r" }, { "righthand", "hand_r" },
			{ "thighl", "thigh_l" }, { "leftthigh", "thigh_l" }, { "leftupleg", "thigh_l" }, { "uplegl", "thigh_l" },
			{ "thighr", "thigh_r" }, { "rightthigh", "thigh_r" }, { "rightupleg", "thigh_r" }, { "uplegr", "thigh_r" },
			{ "calfl", "calf_l" }, { "leftcalf", "calf_l" }, { "leftleg", "calf_l" }, { "legl", "calf_l" },
			{ "calfr", "calf_r" }, { "rightcalf", "calf_r" }, { "rightleg", "calf_r" }, { "legr", "calf_r" },
			{ "footl", "foot_l" }, { "leftfoot", "foot_l" },
			{ "footr", "foot_r" }, { "rightfoot", "foot_r" },
			{ "balll", "ball_l" }, { "lefttoebase", "ball_l" }, { "toebasel", "ball_l" }, { "leftball", "ball_l" }, { "toel", "ball_l" },
			{ "ballr", "ball_r" }, { "righttoebase", "ball_r" }, { "toebaser", "ball_r" }, { "rightball", "ball_r" }, { "toer", "ball_r" },
		};

		FLOAT ComputeComponentExtent(const TArray<Matrix4x4>& InComponents)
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

		INT32 FindBoneIndex(const ESkeleton& InSkeleton, const EString& InBoneName)
		{
			const USHORT* Found = InSkeleton.GetBoneMapping().FindValueAsPtr(InBoneName);
			if ((!Found) || (*Found >= static_cast<USHORT>(InSkeleton.GetBoneCount())))
			{
				return -1;
			}
			return static_cast<INT32>(*Found);
		}

		INT32 FindRootBone(const ESkeleton& InSkeleton)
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

		void HashSkeletonBakeInput(UINT64& InOutHash, const ESkeleton& InSkeleton)
		{
			using namespace EAnimationBakeHash;
			HashString(InOutHash, InSkeleton.GetSkeletonName());
			const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
			HashU32(InOutHash, static_cast<UINT32>(Bones.Num()));
			for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
			{
				const EBoneData& Bone = Bones[BoneIndex];
				HashString(InOutHash, Bone.Name);
				HashU32(InOutHash, static_cast<UINT32>(Bone.Index));
				HashU32(InOutHash, static_cast<UINT32>(Bone.Parent));
				HashVector3(InOutHash, Bone.DefaultPosition);
				HashQuaternion(InOutHash, Bone.DefaultRotation);
				HashVector3(InOutHash, Bone.DefaultScaling);
			}
		}

		void HashAnimationCurveBakeInput(UINT64& InOutHash, const EBoneAnimationCurve& InCurve)
		{
			using namespace EAnimationBakeHash;
			HashString(InOutHash, InCurve.BoneName);
			HashU32(InOutHash, static_cast<UINT32>(InCurve.PreState));
			HashU32(InOutHash, static_cast<UINT32>(InCurve.PostState));
			HashU32(InOutHash, static_cast<UINT32>(InCurve.PositionKeys.Num()));
			for (INT32 KeyIndex = 0; KeyIndex < InCurve.PositionKeys.Num(); KeyIndex++)
			{
				HashFloat(InOutHash, InCurve.PositionKeys[KeyIndex].Time);
				HashVector3(InOutHash, InCurve.PositionKeys[KeyIndex].Value);
			}
			HashU32(InOutHash, static_cast<UINT32>(InCurve.RotationKeys.Num()));
			for (INT32 KeyIndex = 0; KeyIndex < InCurve.RotationKeys.Num(); KeyIndex++)
			{
				HashFloat(InOutHash, InCurve.RotationKeys[KeyIndex].Time);
				HashQuaternion(InOutHash, InCurve.RotationKeys[KeyIndex].Value);
			}
			HashU32(InOutHash, static_cast<UINT32>(InCurve.ScalingKeys.Num()));
			for (INT32 KeyIndex = 0; KeyIndex < InCurve.ScalingKeys.Num(); KeyIndex++)
			{
				HashFloat(InOutHash, InCurve.ScalingKeys[KeyIndex].Time);
				HashVector3(InOutHash, InCurve.ScalingKeys[KeyIndex].Value);
			}
			HashU32(InOutHash, static_cast<UINT32>(InCurve.CompressedPositionKeys.Num()));
			if (InCurve.CompressedPositionKeys.Num() > 0)
			{
				HashBytes(InOutHash, InCurve.CompressedPositionKeys.GetData()
					, static_cast<SIZE_T>(InCurve.CompressedPositionKeys.Num())
						* sizeof(EBoneAnimationCurve::FCompressedVectorKey));
			}
			HashU32(InOutHash, static_cast<UINT32>(InCurve.CompressedRotationKeys.Num()));
			if (InCurve.CompressedRotationKeys.Num() > 0)
			{
				HashBytes(InOutHash, InCurve.CompressedRotationKeys.GetData()
					, static_cast<SIZE_T>(InCurve.CompressedRotationKeys.Num())
						* sizeof(EBoneAnimationCurve::FCompressedRotationKey));
			}
			HashU32(InOutHash, static_cast<UINT32>(InCurve.CompressedScalingKeys.Num()));
			if (InCurve.CompressedScalingKeys.Num() > 0)
			{
				HashBytes(InOutHash, InCurve.CompressedScalingKeys.GetData()
					, static_cast<SIZE_T>(InCurve.CompressedScalingKeys.Num())
						* sizeof(EBoneAnimationCurve::FCompressedVectorKey));
			}
			HashVector3(InOutHash, InCurve.PositionRangeMin);
			HashVector3(InOutHash, InCurve.PositionRangeMax);
			HashVector3(InOutHash, InCurve.ScalingRangeMin);
			HashVector3(InOutHash, InCurve.ScalingRangeMax);
		}

		void HashAnimationClipBakeInput(UINT64& InOutHash, const ESkeletonAnimationClip& InClip)
		{
			using namespace EAnimationBakeHash;
			HashString(InOutHash, InClip.ClipName);
			HashU64(InOutHash, InClip.ClipId);
			HashFloat(InOutHash, InClip.Duration);
			HashFloat(InOutHash, InClip.TicksPerSecond);
			HashU32(InOutHash, static_cast<UINT32>(InClip.KeyStorage));
			HashU32(InOutHash, static_cast<UINT32>(InClip.AnimationCurves.Num()));
			for (INT32 CurveIndex = 0; CurveIndex < InClip.AnimationCurves.Num(); CurveIndex++)
			{
				HashAnimationCurveBakeInput(InOutHash, InClip.AnimationCurves[CurveIndex]);
			}
			HashU32(InOutHash, static_cast<UINT32>(InClip.FloatCurves.Num()));
			for (INT32 CurveIndex = 0; CurveIndex < InClip.FloatCurves.Num(); CurveIndex++)
			{
				const EFloatAnimationCurve& Curve = InClip.FloatCurves[CurveIndex];
				HashString(InOutHash, Curve.Name);
				HashU32(InOutHash, static_cast<UINT32>(Curve.Keys.Num()));
				for (INT32 KeyIndex = 0; KeyIndex < Curve.Keys.Num(); KeyIndex++)
				{
					HashFloat(InOutHash, Curve.Keys[KeyIndex].Time);
					HashFloat(InOutHash, Curve.Keys[KeyIndex].Value);
				}
			}
			HashU32(InOutHash, static_cast<UINT32>(InClip.Notifies.Num()));
			for (INT32 NotifyIndex = 0; NotifyIndex < InClip.Notifies.Num(); NotifyIndex++)
			{
				const FAnimNotifyEvent& Notify = InClip.Notifies[NotifyIndex];
				HashString(InOutHash, Notify.NotifyName);
				HashString(InOutHash, Notify.NotifyClassName);
				HashString(InOutHash, Notify.NotifyAssetName);
				HashString(InOutHash, Notify.PayloadJson);
				HashFloat(InOutHash, Notify.Time);
				HashFloat(InOutHash, Notify.StateDuration);
				HashU32(InOutHash, static_cast<UINT32>(Notify.bIsState));
				HashU32(InOutHash, static_cast<UINT32>(Notify.bStateDurationOverride));
				HashU32(InOutHash, static_cast<UINT32>(Notify.bPayloadOverride));
			}
			HashU32(InOutHash, static_cast<UINT32>(InClip.Tags.Num()));
			for (INT32 TagIndex = 0; TagIndex < InClip.Tags.Num(); TagIndex++)
			{
				HashString(InOutHash, InClip.Tags[TagIndex]);
			}
		}

	}

	UINT64 ComputeRetargetBakeFingerprint(const EAnimRetarget& InDefinition
		, const ESkeleton& InSourceSkeleton, const ESkeleton& InTargetSkeleton
		, const ESkeletonAnimation& InSourceAnimation
		, const FAnimRetargetBakeOptions& InOptions
		, const ESkeletonAnimation* InTargetReferenceAnimation)
	{
		using namespace EAnimationBakeHash;
		UINT64 Hash = OffsetBasis;
		HashString(Hash, InDefinition.SourceJson);
		HashString(Hash, InDefinition.Name);
		HashString(Hash, InDefinition.SourceSkeletonName);
		HashString(Hash, InDefinition.TargetSkeletonName);
		auto HashProfile = [&Hash](const FAnimRetargetProfile& InProfile) -> void
		{
			HashString(Hash, InProfile.SkeletonName);
			HashU32(Hash, static_cast<UINT32>(InProfile.Bones.Num()));
			for (INT32 BoneIndex = 0; BoneIndex < InProfile.Bones.Num(); BoneIndex++)
			{
				HashString(Hash, InProfile.Bones[BoneIndex].BoneName);
				HashString(Hash, InProfile.Bones[BoneIndex].Semantic);
			}
			HashU32(Hash, static_cast<UINT32>(InProfile.Chains.Num()));
			for (INT32 ChainIndex = 0; ChainIndex < InProfile.Chains.Num(); ChainIndex++)
			{
				HashString(Hash, InProfile.Chains[ChainIndex].Name);
				HashU32(Hash, static_cast<UINT32>(InProfile.Chains[ChainIndex].BoneNames.Num()));
				for (INT32 BoneIndex = 0; BoneIndex < InProfile.Chains[ChainIndex].BoneNames.Num(); BoneIndex++)
				{
					HashString(Hash, InProfile.Chains[ChainIndex].BoneNames[BoneIndex]);
				}
			}
		};
		auto HashRetargetPose = [&Hash](const FAnimRetargetPose& InPose) -> void
		{
			HashString(Hash, InPose.SkeletonName);
			HashU32(Hash, static_cast<UINT32>(InPose.Bones.Num()));
			for (INT32 BoneIndex = 0; BoneIndex < InPose.Bones.Num(); BoneIndex++)
			{
				HashString(Hash, InPose.Bones[BoneIndex].BoneName);
				HashVector3(Hash, InPose.Bones[BoneIndex].Transform.Position);
				HashQuaternion(Hash, InPose.Bones[BoneIndex].Transform.Rotation);
				HashVector3(Hash, InPose.Bones[BoneIndex].Transform.Scaling);
			}
		};
		HashProfile(InDefinition.SourceProfile);
		HashProfile(InDefinition.TargetProfile);
		HashRetargetPose(InDefinition.SourceRetargetPose);
		HashRetargetPose(InDefinition.TargetRetargetPose);
		HashU32(Hash, static_cast<UINT32>(InDefinition.BoneMap.Num()));
		for (INT32 BoneIndex = 0; BoneIndex < InDefinition.BoneMap.Num(); BoneIndex++)
		{
			HashString(Hash, InDefinition.BoneMap[BoneIndex].SourceBoneName);
			HashString(Hash, InDefinition.BoneMap[BoneIndex].TargetBoneName);
		}
		HashU32(Hash, static_cast<UINT32>(InDefinition.bRetargetRootMotion));
		HashString(Hash, InDefinition.TargetRootMotionBoneName);
		HashFloat(Hash, InDefinition.RootMotionScale);
		HashQuaternion(Hash, InDefinition.ComponentBasis);
		HashU32(Hash, static_cast<UINT32>(InDefinition.ComponentPositionBones.Num()));
		for (INT32 BoneIndex = 0; BoneIndex < InDefinition.ComponentPositionBones.Num(); BoneIndex++)
		{
			HashString(Hash, InDefinition.ComponentPositionBones[BoneIndex]);
		}
		HashU32(Hash, static_cast<UINT32>(InDefinition.bAdditive));
		HashU32(Hash, static_cast<UINT32>(InDefinition.bSyncReferenceTime));
		HashString(Hash, InDefinition.SourceReferenceClipName);
		HashString(Hash, InDefinition.TargetReferenceAnimationAssetName);
		HashString(Hash, InDefinition.TargetReferenceClipName);

		HashSkeletonBakeInput(Hash, InSourceSkeleton);
		HashSkeletonBakeInput(Hash, InTargetSkeleton);
		HashString(Hash, InSourceAnimation.GetAnimationName());
		HashString(Hash, InSourceAnimation.GetSkeletonName());
		HashU32(Hash, static_cast<UINT32>(InSourceAnimation.GetAnimationClipNum()));

		auto HashClipByName = [&Hash, &InSourceAnimation](const EString& InClipName)
		{
			using namespace EAnimationBakeHash;
			HashString(Hash, InClipName);
			const ESkeletonAnimationClip* Clip = InSourceAnimation.GetAnimationClip(InClipName);
			HashU32(Hash, (Clip ? 1u : 0u));
			if (Clip)
			{
				HashAnimationClipBakeInput(Hash, *Clip);
			}
		};
		if (InOptions.ClipNames.Num() > 0)
		{
			HashU32(Hash, static_cast<UINT32>(InOptions.ClipNames.Num()));
			for (INT32 ClipIndex = 0; ClipIndex < InOptions.ClipNames.Num(); ClipIndex++)
			{
				HashClipByName(InOptions.ClipNames[ClipIndex]);
			}
		}
		else
		{
			const TArray<ESkeletonAnimationClip>& Clips = InSourceAnimation.GetAnimationClips();
			HashU32(Hash, static_cast<UINT32>(Clips.Num()));
			for (INT32 ClipIndex = 0; ClipIndex < Clips.Num(); ClipIndex++)
			{
				HashClipByName(Clips[ClipIndex].ClipName);
			}
		}

		// Additive retargeting samples this clip even when the caller's clip list omits it,
		// so its keys must invalidate the bake independently of the option list.
		HashClipByName(InDefinition.SourceReferenceClipName);
		if (InTargetReferenceAnimation)
		{
			HashU32(Hash, 1u);
			HashString(Hash, InTargetReferenceAnimation->GetAnimationName());
			HashString(Hash, InTargetReferenceAnimation->GetSkeletonName());
			HashU32(Hash, static_cast<UINT32>(InTargetReferenceAnimation->GetAnimationClipNum()));
			const ESkeletonAnimationClip* TargetReferenceClip = InTargetReferenceAnimation->GetAnimationClip(
				InDefinition.TargetReferenceClipName);
			HashU32(Hash, (TargetReferenceClip ? 1u : 0u));
			if (TargetReferenceClip)
			{
				HashAnimationClipBakeInput(Hash, *TargetReferenceClip);
			}
		}
		else
		{
			HashU32(Hash, 0u);
		}

		HashString(Hash, InOptions.OutputAssetName);
		HashFloat(Hash, InOptions.SampleRate);
		HashU32(Hash, static_cast<UINT32>(InOptions.bReduceKeys));
		HashU32(Hash, static_cast<UINT32>(InOptions.bCopyNotifies));
		HashU32(Hash, static_cast<UINT32>(InOptions.bCopyFloatCurves));
		HashU32(Hash, static_cast<UINT32>(InOptions.bCopyTags));
		return Hash;
	}

	void FAnimRetargetProfile::Reset()
	{
		SkeletonName = EString();
		Bones.Empty();
		Chains.Empty();
	}

	void FAnimRetargetPose::Reset()
	{
		SkeletonName = EString();
		Bones.Empty();
	}

	BOOL32 FAnimRetargetPose::BuildPose(const ESkeleton& InSkeleton, TArray<EBoneTransform>& OutPose
		, TArray<EString>* OutWarnings) const
	{
		const ESkeleton::EBonePart& BoneParts = InSkeleton.GetBonePart();
		OutPose.SetNum(BoneParts.Num());
		for (INT32 BoneIndex = 0; BoneIndex < BoneParts.Num(); BoneIndex++)
		{
			OutPose[BoneIndex] = EBoneTransform(BoneParts[BoneIndex].DefaultPosition
				, BoneParts[BoneIndex].DefaultRotation, BoneParts[BoneIndex].DefaultScaling);
		}
		for (INT32 PoseIndex = 0; PoseIndex < Bones.Num(); PoseIndex++)
		{
			const INT32 BoneIndex = FindBoneIndex(InSkeleton, Bones[PoseIndex].BoneName);
			if (BoneIndex < 0)
			{
				if (OutWarnings)
				{
					OutWarnings->Add(EString("Retarget pose bone is missing from the skeleton: ")
						+ Bones[PoseIndex].BoneName);
				}
				continue;
			}
			OutPose[BoneIndex] = Bones[PoseIndex].Transform;
		}
		return TRUE;
	}

	BOOL32 FAnimRetargetPose::CaptureFromPose(const ESkeleton& InSkeleton
		, const TArray<EBoneTransform>& InPose, FLOAT InTolerance)
	{
		if (InPose.Num() != InSkeleton.GetBoneCount())
		{
			return FALSE;
		}
		Reset();
		SkeletonName = InSkeleton.GetSkeletonName();
		const ESkeleton::EBonePart& BoneParts = InSkeleton.GetBonePart();
		for (INT32 BoneIndex = 0; BoneIndex < BoneParts.Num(); BoneIndex++)
		{
			const EBoneTransform Bind(BoneParts[BoneIndex].DefaultPosition
				, BoneParts[BoneIndex].DefaultRotation, BoneParts[BoneIndex].DefaultScaling);
			if (IsTransformNearlyEqual(Bind, InPose[BoneIndex], InTolerance) == FALSE)
			{
				FAnimRetargetPoseBone Bone;
				Bone.BoneName = BoneParts[BoneIndex].Name;
				Bone.Transform = InPose[BoneIndex];
				Bones.Add(Bone);
			}
		}
		return TRUE;
	}

	EAnimRetarget::EAnimRetarget()
	{
	}

	EAnimRetarget::~EAnimRetarget()
	{
	}

	BOOL32 EAnimRetarget::IsResourceValid() const
	{
		return IsValid();
	}

	BOOL32 EAnimRetarget::InitResource()
	{
		return TRUE;
	}

	void EAnimRetarget::ReleaseResource()
	{
		Reset();
	}

	void EAnimRetarget::Reset()
	{
		Name = EString();
		SourceSkeletonName = EString();
		TargetSkeletonName = EString();
		SourceProfile.Reset();
		TargetProfile.Reset();
		SourceRetargetPose.Reset();
		TargetRetargetPose.Reset();
		BoneMap.Empty();
		bRetargetRootMotion = TRUE;
		TargetRootMotionBoneName = EString();
		RootMotionScale = 0.0f;
		ComponentBasis = Quaternion::Identity();
		ComponentPositionBones.Empty();
		bAdditive = FALSE;
		bSyncReferenceTime = FALSE;
		SourceReferenceClipName = EString();
		TargetReferenceAnimationAssetName = EString();
		TargetReferenceClipName = EString();
		SourceJson = EString();
	}

	BOOL32 EAnimRetarget::IsValid() const
	{
		if ((SourceSkeletonName.Length() <= 0u) || (TargetSkeletonName.Length() <= 0u))
		{
			return FALSE;
		}
		if (RootMotionScale < 0.0f)
		{
			return FALSE;
		}
		TArray<EString> SourceNames;
		TArray<EString> TargetNames;
		for (INT32 MapIndex = 0; MapIndex < BoneMap.Num(); MapIndex++)
		{
			const FAnimRetargetBoneMapEntry& Entry = BoneMap[MapIndex];
			if ((Entry.SourceBoneName.Length() <= 0u) || (Entry.TargetBoneName.Length() <= 0u))
			{
				return FALSE;
			}
			for (INT32 ExistingIndex = 0; ExistingIndex < SourceNames.Num(); ExistingIndex++)
			{
				if (SourceNames[ExistingIndex] == Entry.SourceBoneName)
				{
					return FALSE;
				}
			}
			for (INT32 ExistingIndex = 0; ExistingIndex < TargetNames.Num(); ExistingIndex++)
			{
				if (TargetNames[ExistingIndex] == Entry.TargetBoneName)
				{
					return FALSE;
				}
			}
			SourceNames.Add(Entry.SourceBoneName);
			TargetNames.Add(Entry.TargetBoneName);
		}
		return TRUE;
	}

	BOOL32 EAnimRetarget::HasCompleteAdditiveSettings() const
	{
		if (bAdditive == FALSE)
		{
			return TRUE;
		}
		return ((SourceReferenceClipName.Length() > 0u)
			&& (TargetReferenceAnimationAssetName.Length() > 0u)
			&& (TargetReferenceClipName.Length() > 0u)) ? TRUE : FALSE;
	}

	BOOL32 FAnimRetargeter::BuildHierarchyOrder(const ESkeleton& InSkeleton
		, TArray<INT32>& OutOrder, EString& OutError) const
	{
		const INT32 BoneCount = InSkeleton.GetBoneCount();
		OutOrder.Empty();
		if (BoneCount <= 0)
		{
			OutError = EString("Skeleton has no bones.");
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
				OutError = EString("Skeleton bone hierarchy contains a cycle.");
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
		const INT32 SourceBoneCount = m_SourceSkeleton->GetBoneCount();
		const INT32 TargetBoneCount = m_TargetSkeleton->GetBoneCount();
		if ((SourceBoneCount <= 0) || (TargetBoneCount <= 0))
		{
			OutError = EString("Retarget source or target skeleton has no bones.");
			return FALSE;
		}
		if (!InDefinition.SourceRetargetPose.BuildPose(*m_SourceSkeleton, m_SourceReferencePose, OutWarnings))
		{
			OutError = EString("Could not build the source retarget pose.");
			return FALSE;
		}
		if (!InDefinition.TargetRetargetPose.BuildPose(*m_TargetSkeleton, m_TargetReferencePose, OutWarnings))
		{
			OutError = EString("Could not build the target retarget pose.");
			return FALSE;
		}
		return TRUE;
	}

	void FAnimRetargeter::ComputeReferenceComponents()
	{
		const INT32 SourceBoneCount = m_SourceSkeleton->GetBoneCount();
		const INT32 TargetBoneCount = m_TargetSkeleton->GetBoneCount();
		m_SourceReferenceComponents.SetNum(SourceBoneCount);
		m_TargetReferenceComponents.SetNum(TargetBoneCount);
		m_SourceReferenceRotations.SetNum(SourceBoneCount);
		m_TargetReferenceRotations.SetNum(TargetBoneCount);
		for (INT32 OrderIndex = 0; OrderIndex < m_SourceOrder.Num(); OrderIndex++)
		{
			const INT32 BoneIndex = m_SourceOrder[OrderIndex];
			const INT32 Parent = m_SourceSkeleton->GetBonePart()[BoneIndex].Parent;
			const Matrix4x4 ParentComponent = (IsBoneParentValid(*m_SourceSkeleton, Parent)
				? m_SourceReferenceComponents[Parent] : Matrix4x4::Identity());
			m_SourceReferenceComponents[BoneIndex] = m_SourceReferencePose[BoneIndex].ToMatrix4x4() * ParentComponent;
			m_SourceReferenceRotations[BoneIndex] = Quaternion::Normalize(
				ETransform::FromMatrix(m_SourceReferenceComponents[BoneIndex]).GetRotation_Local());
		}
		for (INT32 OrderIndex = 0; OrderIndex < m_TargetOrder.Num(); OrderIndex++)
		{
			const INT32 BoneIndex = m_TargetOrder[OrderIndex];
			const INT32 Parent = m_TargetSkeleton->GetBonePart()[BoneIndex].Parent;
			const Matrix4x4 ParentComponent = (IsBoneParentValid(*m_TargetSkeleton, Parent)
				? m_TargetReferenceComponents[Parent] : Matrix4x4::Identity());
			m_TargetReferenceComponents[BoneIndex] = m_TargetReferencePose[BoneIndex].ToMatrix4x4() * ParentComponent;
			m_TargetReferenceRotations[BoneIndex] = Quaternion::Normalize(
				ETransform::FromMatrix(m_TargetReferenceComponents[BoneIndex]).GetRotation_Local());
		}
	}

	void FAnimRetargeter::ComputeExtents()
	{
		// T-pose arm span dominates a full-skeleton AABB and makes short/long-armed rigs
		// scale root motion incorrectly. Prefer the pelvis-to-root height: it tracks body
		// proportions. Fall back to the old extent only when no pelvis semantic is found.
		const FLOAT SourceHeight = ComputeReferenceHeight(*m_SourceSkeleton, m_SourceReferenceComponents);
		const FLOAT TargetHeight = ComputeReferenceHeight(*m_TargetSkeleton, m_TargetReferenceComponents);
		const FLOAT SourceExtent = ((SourceHeight > RetargetEpsilon)
			? SourceHeight : ComputeComponentExtent(m_SourceReferenceComponents));
		const FLOAT TargetExtent = ((TargetHeight > RetargetEpsilon)
			? TargetHeight : ComputeComponentExtent(m_TargetReferenceComponents));
		m_AutoRootMotionScale = ((SourceExtent > RetargetEpsilon) && (TargetExtent > RetargetEpsilon))
			? (TargetExtent / SourceExtent) : 1.0f;
		m_EffectiveRootMotionScale = (m_EffectiveRootMotionScale > 0.0f)
			? m_EffectiveRootMotionScale : m_AutoRootMotionScale;
	}

	BOOL32 FAnimRetargeter::BuildBindings(const EAnimRetarget& InDefinition
		, EString& OutError, TArray<EString>* OutWarnings)
	{
		m_BoneMap = InDefinition.BoneMap;
		if (m_BoneMap.Num() <= 0)
		{
			OutError = EString("Retarget bone map is empty; use Auto Map or add mappings.");
			return FALSE;
		}
		const INT32 SourceBoneCount = m_SourceSkeleton->GetBoneCount();
		const INT32 TargetBoneCount = m_TargetSkeleton->GetBoneCount();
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
		m_Bindings.Empty();
		for (INT32 MapIndex = 0; MapIndex < m_BoneMap.Num(); MapIndex++)
		{
			const FAnimRetargetBoneMapEntry& Entry = m_BoneMap[MapIndex];
			const INT32 SourceIndex = FindBoneIndex(*m_SourceSkeleton, Entry.SourceBoneName);
			const INT32 TargetIndex = FindBoneIndex(*m_TargetSkeleton, Entry.TargetBoneName);
			if (SourceIndex < 0)
			{
				OutError = EString("Retarget source bone is missing: ") + Entry.SourceBoneName;
				return FALSE;
			}
			if (TargetIndex < 0)
			{
				OutError = EString("Retarget target bone is missing: ") + Entry.TargetBoneName;
				return FALSE;
			}
			if (SourceUsed[SourceIndex] != FALSE)
			{
				OutError = EString("Retarget source bone is mapped twice: ") + Entry.SourceBoneName;
				return FALSE;
			}
			if (TargetUsed[TargetIndex] != FALSE)
			{
				OutError = EString("Retarget target bone is mapped twice: ") + Entry.TargetBoneName;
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
				m_Bindings.Add(Binding);
		}
		m_SourceRootIndex = FindRootBone(*m_SourceSkeleton);
		m_TargetRootIndex = FindRootBone(*m_TargetSkeleton);
		if (InDefinition.TargetRootMotionBoneName.Length() > 0u)
		{
			const INT32 NamedRootIndex = FindBoneIndex(*m_TargetSkeleton
				, InDefinition.TargetRootMotionBoneName);
			if (NamedRootIndex < 0)
			{
				OutError = EString("Retarget target root-motion bone is missing: ")
					+ InDefinition.TargetRootMotionBoneName;
				return FALSE;
			}
			m_TargetRootIndex = NamedRootIndex;
		}

		// Keep the binding list in target hierarchy order so a child is solved after its
		// parent. The target reference pose supplies every parent that is not mapped.
		TArray<FBinding> SortedBindings;
		SortedBindings.Reserve(m_Bindings.Num());
		for (INT32 OrderIndex = 0; OrderIndex < m_TargetOrder.Num(); OrderIndex++)
		{
			const INT32 TargetIndex = m_TargetOrder[OrderIndex];
			for (INT32 BindingIndex = 0; BindingIndex < m_Bindings.Num(); BindingIndex++)
			{
				FBinding Binding = m_Bindings[BindingIndex];
				if (Binding.TargetBoneIndex == TargetIndex)
				{
					Binding.bRoot = ((TargetIndex == m_TargetRootIndex) ? TRUE : FALSE);
					SortedBindings.Add(Binding);
					break;
				}
			}
		}
		m_Bindings = SortedBindings;

		BOOL32 bTargetRootMapped = FALSE;
		for (INT32 BindingIndex = 0; BindingIndex < m_Bindings.Num(); BindingIndex++)
		{
			if (m_Bindings[BindingIndex].TargetBoneIndex == m_TargetRootIndex)
			{
				bTargetRootMapped = TRUE;
				break;
			}
		}
		if ((OutWarnings) && (bTargetRootMapped == FALSE))
		{
			OutWarnings->Add(EString("Retarget target root bone is not mapped; root motion will be ignored."));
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
			OutError = EString("Additive RetargetAsset needs a source reference clip, target reference animation and target reference clip.");
			return FALSE;
		}
		m_SourceSkeleton = &InSourceSkeleton;
		m_TargetSkeleton = &InTargetSkeleton;
		m_bRetargetRootMotion = InDefinition.bRetargetRootMotion;
		m_EffectiveRootMotionScale = InDefinition.RootMotionScale;
		const Quaternion& Basis = InDefinition.ComponentBasis;
		const FLOAT BasisLengthSq = (Basis.x * Basis.x) + (Basis.y * Basis.y)
			+ (Basis.z * Basis.z) + (Basis.w * Basis.w);
		if ((BasisLengthSq > 1.0e-10f) && EMath::IsFinite(BasisLengthSq))
		{
			m_SourceToTargetBasis = Quaternion::Normalize(Basis);
		}
		else
		{
			m_SourceToTargetBasis = Quaternion::Identity();
			if (OutWarnings)
			{
				OutWarnings->Add(EString("Retarget ComponentBasis is zero or non-finite; identity is used."));
			}
		}
		if (!BuildHierarchyOrder(InSourceSkeleton, m_SourceOrder, OutError))
		{
			return FALSE;
		}
		if (!BuildHierarchyOrder(InTargetSkeleton, m_TargetOrder, OutError))
		{
			return FALSE;
		}
		if (!BuildReferencePoses(InDefinition, OutError, OutWarnings))
		{
			return FALSE;
		}
		ComputeReferenceComponents();
		ComputeExtents();
		if (!BuildBindings(InDefinition, OutError, OutWarnings))
		{
			return FALSE;
		}
		m_bValid = TRUE;
		return TRUE;
	}

	void FAnimRetargeter::Reset()
	{
		m_SourceSkeleton = nullptr;
		m_TargetSkeleton = nullptr;
		m_bValid = FALSE;
		m_bRetargetRootMotion = TRUE;
		m_SourceReferencePose.Empty();
		m_TargetReferencePose.Empty();
		m_SourceReferenceComponents.Empty();
		m_TargetReferenceComponents.Empty();
		m_SourceReferenceRotations.Empty();
		m_TargetReferenceRotations.Empty();
		m_SourceOrder.Empty();
		m_TargetOrder.Empty();
		m_Bindings.Empty();
		m_BoneMap.Empty();
		m_SourceRootIndex = -1;
		m_TargetRootIndex = -1;
		m_SourceToTargetBasis = Quaternion::Identity();
		m_AutoRootMotionScale = 1.0f;
		m_EffectiveRootMotionScale = 1.0f;
	}

	BOOL32 FAnimRetargeter::IsValid() const
	{
		return m_bValid;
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
		, const TArray<Matrix4x4>& InComponents)
	{
		const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
		if ((Bones.Num() <= 0) || (InComponents.Num() != Bones.Num()))
		{
			return 0.0f;
		}
		INT32 RootIndex = -1;
		INT32 PelvisIndex = -1;
		for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
		{
			if ((RootIndex < 0) && (Bones[BoneIndex].Parent < 0))
			{
				RootIndex = BoneIndex;
			}
			// Compare compact semantics: the table returns underscored names while profile
			// values are normalized without separators.
			const EString Semantic(NormalizeBoneName(
				FAnimRetargeter::GetHumanoidSemantic(Bones[BoneIndex].Name)));
			if ((PelvisIndex < 0) && (Semantic == EString("pelvis")))
			{
				PelvisIndex = BoneIndex;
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
		, BOOL32 bInAdditive, TArray<EBoneTransform>& OutTargetPose) const
	{
		if ((m_bValid == FALSE) || (!m_SourceSkeleton) || (!m_TargetSkeleton))
		{
			return FALSE;
		}
		const INT32 SourceBoneCount = m_SourceSkeleton->GetBoneCount();
		const INT32 TargetBoneCount = m_TargetSkeleton->GetBoneCount();
		if ((InSourcePose.Num() != SourceBoneCount)
			|| (InSourceReferencePose.Num() != SourceBoneCount)
			|| (InTargetReferencePose.Num() != TargetBoneCount)
			|| (InSourceComponents.Num() != SourceBoneCount)
			|| (InSourceReferenceComponents.Num() != SourceBoneCount)
			|| (InTargetReferenceComponents.Num() != TargetBoneCount)
			|| (InSourceReferenceRotations.Num() != SourceBoneCount)
			|| (InTargetReferenceRotations.Num() != TargetBoneCount))
		{
			return FALSE;
		}

		OutTargetPose = InTargetReferencePose;
		TArray<INT32> BindingByTarget;
		BindingByTarget.SetNum(TargetBoneCount);
		for (INT32 TargetIndex = 0; TargetIndex < TargetBoneCount; TargetIndex++)
		{
			BindingByTarget[TargetIndex] = -1;
		}
		for (INT32 BindingIndex = 0; BindingIndex < m_Bindings.Num(); BindingIndex++)
		{
			BindingByTarget[m_Bindings[BindingIndex].TargetBoneIndex] = BindingIndex;
		}

		TArray<Matrix4x4> TargetComponents;
		TargetComponents.SetNum(TargetBoneCount);
		const Quaternion Basis = m_SourceToTargetBasis;
		const Quaternion BasisInverse = Quaternion::Inverse(Basis);
		for (INT32 OrderIndex = 0; OrderIndex < m_TargetOrder.Num(); OrderIndex++)
		{
			const INT32 TargetIndex = m_TargetOrder[OrderIndex];
			const INT32 TargetParent = m_TargetSkeleton->GetBonePart()[TargetIndex].Parent;
			const Matrix4x4 ParentComponent = (IsBoneParentValid(*m_TargetSkeleton, TargetParent)
				? TargetComponents[TargetParent] : Matrix4x4::Identity());
			const Quaternion ParentRotation = Quaternion::Normalize(
				ETransform::FromMatrix(ParentComponent).GetRotation_Local());

			const INT32 BindingIndex = BindingByTarget[TargetIndex];
			EBoneTransform TargetLocal = InTargetReferencePose[TargetIndex];
			if (BindingIndex >= 0)
			{
				const FBinding& Binding = m_Bindings[BindingIndex];
				const Quaternion SourceRotation = Quaternion::Normalize(
					ETransform::FromMatrix(InSourceComponents[Binding.SourceBoneIndex]).GetRotation_Local());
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

				if (bInAdditive != FALSE)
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

				const BOOL32 bApplyPosition = ((bInAdditive != FALSE)
					? (((Binding.bRoot != FALSE) && (m_bRetargetRootMotion == FALSE)) ? FALSE : TRUE)
					: (((Binding.bRoot != FALSE) && (m_bRetargetRootMotion != FALSE)) ? TRUE : FALSE));
				if ((bApplyPosition != FALSE) || (Binding.bComponentPosition != FALSE))
				{
					const Vector3 SourcePosition = GetMatrixPosition(InSourceComponents[Binding.SourceBoneIndex]);
					const Vector3 SourceReferencePosition = GetMatrixPosition(
						InSourceReferenceComponents[Binding.SourceBoneIndex]);
					const Vector3 TargetReferencePosition = GetMatrixPosition(
						InTargetReferenceComponents[TargetIndex]);
					const Vector3 SourceDelta = QuaternionTransformVector(m_SourceToTargetBasis
						, Vector3(SourcePosition.x - SourceReferencePosition.x
							, SourcePosition.y - SourceReferencePosition.y
							, SourcePosition.z - SourceReferencePosition.z));
					// Root motion follows the authored/auto body scale; component-position
					// bones (feet) use the automatic proportion scale so an explicit root
					// multiplier does not stretch them.
					const FLOAT PositionScale = ((Binding.bRoot != FALSE)
						? m_EffectiveRootMotionScale : m_AutoRootMotionScale);
					const Vector3 TargetPosition = TargetReferencePosition
						+ (SourceDelta * PositionScale);
					// TargetLocal.Rotation is already parent-local. Only the component
					// position is transformed back into local space; rebuilding a component
					// matrix from the local rotation and multiplying by Parent^-1 applied the
					// parent inverse twice and corrupted every position-applied bone.
					TargetLocal.Position = Matrix4x4TransformPosition(ParentComponent.Inverse()
						, TargetPosition);
				}
			}
			OutTargetPose[TargetIndex] = TargetLocal;
			TargetComponents[TargetIndex] = TargetLocal.ToMatrix4x4() * ParentComponent;
		}
		return TRUE;
	}

	BOOL32 FAnimRetargeter::RetargetPose(const TArray<EBoneTransform>& InSourcePose
		, TArray<EBoneTransform>& OutTargetPose) const
	{
		if ((m_bValid == FALSE) || (!m_SourceSkeleton) || (!m_TargetSkeleton)
			|| (InSourcePose.Num() != m_SourceSkeleton->GetBoneCount()))
		{
			return FALSE;
		}
		TArray<Matrix4x4> SourceComponents;
		ComputePoseComponents(*m_SourceSkeleton, m_SourceOrder, InSourcePose, SourceComponents);
		return RetargetPoseInternal(InSourcePose, m_SourceReferencePose, m_TargetReferencePose
			, SourceComponents, m_SourceReferenceComponents, m_TargetReferenceComponents
			, m_SourceReferenceRotations, m_TargetReferenceRotations, FALSE, OutTargetPose);
	}

	BOOL32 FAnimRetargeter::RetargetPoseAdditive(const TArray<EBoneTransform>& InSourcePose
		, const TArray<EBoneTransform>& InSourceReferencePose
		, const TArray<EBoneTransform>& InTargetReferencePose
		, TArray<EBoneTransform>& OutTargetPose) const
	{
		if ((m_bValid == FALSE) || (!m_SourceSkeleton) || (!m_TargetSkeleton))
		{
			return FALSE;
		}
		const INT32 SourceBoneCount = m_SourceSkeleton->GetBoneCount();
		const INT32 TargetBoneCount = m_TargetSkeleton->GetBoneCount();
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
		ComputePoseComponents(*m_SourceSkeleton, m_SourceOrder, InSourcePose, SourceComponents);
		ComputePoseComponents(*m_SourceSkeleton, m_SourceOrder, InSourceReferencePose, SourceReferenceComponents);
		ComputePoseComponents(*m_TargetSkeleton, m_TargetOrder, InTargetReferencePose, TargetReferenceComponents);
		ComputeReferenceRotations(SourceReferenceComponents, SourceReferenceRotations);
		ComputeReferenceRotations(TargetReferenceComponents, TargetReferenceRotations);
		return RetargetPoseInternal(InSourcePose, InSourceReferencePose, InTargetReferencePose
			, SourceComponents, SourceReferenceComponents, TargetReferenceComponents
			, SourceReferenceRotations, TargetReferenceRotations, TRUE, OutTargetPose);
	}

	FLOAT FAnimRetargeter::GetAutoRootMotionScale() const
	{
		return m_AutoRootMotionScale;
	}

	FLOAT FAnimRetargeter::GetEffectiveRootMotionScale() const
	{
		return m_EffectiveRootMotionScale;
	}

	const TArray<FAnimRetargetBoneMapEntry>& FAnimRetargeter::GetBoneMap() const
	{
		return m_BoneMap;
	}

	const TArray<INT32>& FAnimRetargeter::GetTargetHierarchyOrder() const
	{
		return m_TargetOrder;
	}

	EString FAnimRetargeter::GetHumanoidSemantic(const EString& InBoneName)
	{
		const EString Normalized = NormalizeBoneName(InBoneName);
		for (INT32 PairIndex = 0; PairIndex < static_cast<INT32>(sizeof(RetargetNamePairs) / sizeof(RetargetNamePairs[0])); PairIndex++)
		{
			if (Normalized == EString(RetargetNamePairs[PairIndex].Name))
			{
				return EString(RetargetNamePairs[PairIndex].Semantic);
			}
		}
		return EString();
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
			OutError = EString("Auto Map needs two non-empty skeletons.");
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
				if (OutSemantics[BoneIndex].Length() <= 0u)
				{
					// Profile semantics are normalized (underscores removed); normalize the
					// built-in table result the same way or "upperarm_l" never matches
					// a profile-supplied "upperarm_l".
					OutSemantics[BoneIndex] = NormalizeSemantic(FAnimRetargeter::GetHumanoidSemantic(BoneName));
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
			OutError = EString("Auto Map could not match any bone.");
			return FALSE;
		}
		return TRUE;
	}

	BOOL32 FAnimRetargetBaker::BuildTargetClip(const ESkeleton& InSourceSkeleton
		, const ESkeleton& InTargetSkeleton
		, const FAnimRetargeter& InRetargeter, const ESkeletonAnimation& InSourceAnimation
		, const ESkeletonAnimationClip& InSourceClip, INT32 InSourceClipIndex
		, const FAnimRetargetBakeOptions& InOptions, ESkeletonAnimationClip& OutClip
		, INT32& OutKeyCount, TArray<EString>& OutWarnings
		, const ESkeletonAnimationClip* InSourceReferenceClip
		, const ESkeletonAnimationClip* InTargetReferenceClip
		, const ESkeletonBinding* InTargetReferenceBinding
		, INT32 InSourceReferenceClipIndex, INT32 InTargetReferenceClipIndex
		, BOOL32 bInSyncReferenceTime) const
	{
		const FLOAT SampleRate = EMath::Max(1.0f, InOptions.SampleRate);
		const FLOAT SourceTicksPerSecond = (InSourceClip.TicksPerSecond > 0.0f)
			? InSourceClip.TicksPerSecond : 30.0f;
		const FLOAT DurationSeconds = (InSourceClip.Duration > 0.0f)
			? (InSourceClip.Duration / SourceTicksPerSecond) : 0.0f;
		const FLOAT TargetTicksPerSecond = SampleRate;
		const FLOAT TargetDuration = DurationSeconds * TargetTicksPerSecond;

		TArray<FLOAT> SampleTimes;
		if (DurationSeconds <= 0.0f)
		{
			SampleTimes.Add(0.0f);
		}
		else
		{
			const INT32 FrameCount = EMath::Max(1, EMath::CeilToInt32(DurationSeconds * SampleRate));
			for (INT32 FrameIndex = 0; FrameIndex <= FrameCount; FrameIndex++)
			{
				const FLOAT Time = EMath::Min(DurationSeconds, static_cast<FLOAT>(FrameIndex) / SampleRate);
				if ((SampleTimes.Num() <= 0) || (Time > SampleTimes[SampleTimes.Num() - 1] + 1.0e-6f))
				{
					SampleTimes.Add(Time);
				}
			}
			if (SampleTimes[SampleTimes.Num() - 1] < DurationSeconds - 1.0e-6f)
			{
				SampleTimes.Add(DurationSeconds);
			}
		}

		const INT32 TargetBoneCount = InTargetSkeleton.GetBoneCount();
		TArray<EBoneAnimationCurve> Curves;
		Curves.SetNum(TargetBoneCount);
		for (INT32 BoneIndex = 0; BoneIndex < TargetBoneCount; BoneIndex++)
		{
			Curves[BoneIndex].BoneName = InTargetSkeleton.GetBonePart()[BoneIndex].Name;
			Curves[BoneIndex].PreState = ANIMATION_BEHAVIOUR_LINEAR;
			Curves[BoneIndex].PostState = ANIMATION_BEHAVIOUR_LINEAR;
		}

		ESkeletonBinding SourceBinding;
		if (!SourceBinding.Bind(&InSourceSkeleton, &InSourceAnimation))
		{
			OutWarnings.Add(EString("Source animation could not bind to the source skeleton."));
			return FALSE;
		}
		EAnimationClipPlayer Player;
		Player.SetClip(&InSourceClip, InSourceClipIndex);
		Player.SetLoopMode(ANIMATION_LOOP_CLAMP);

		const BOOL32 bAdditive = ((InSourceReferenceClip) && (InTargetReferenceClip)
			&& (InTargetReferenceBinding)) ? TRUE : FALSE;
		const BOOL32 bSyncReferenceTime = ((bAdditive != FALSE) && (bInSyncReferenceTime != FALSE))
			? TRUE : FALSE;
		FAnimPose SourceReferencePose;
		FAnimPose TargetReferencePose;
		EAnimationClipPlayer SourceReferencePlayer;
		EAnimationClipPlayer TargetReferencePlayer;
		if (bAdditive != FALSE)
		{
			SourceReferencePlayer.SetClip(InSourceReferenceClip, InSourceReferenceClipIndex);
			TargetReferencePlayer.SetClip(InTargetReferenceClip, InTargetReferenceClipIndex);
			SourceReferencePlayer.SetLoopMode(ANIMATION_LOOP_CLAMP);
			TargetReferencePlayer.SetLoopMode(ANIMATION_LOOP_CLAMP);
			SourceReferencePlayer.SetPositionSeconds(0.0f);
			TargetReferencePlayer.SetPositionSeconds(0.0f);
			if (bSyncReferenceTime == FALSE)
			{
				SourceReferencePlayer.Pause();
				TargetReferencePlayer.Pause();
				SourceReferencePose.ResetToDefault(InSourceSkeleton);
				(void)SourceReferencePlayer.Evaluate(SourceBinding, SourceReferencePose);
				TargetReferencePose.ResetToDefault(InTargetSkeleton);
				(void)TargetReferencePlayer.Evaluate(*InTargetReferenceBinding, TargetReferencePose);
			}
		}

		FAnimPose SourcePose;
		TArray<EBoneTransform> TargetPose;
		for (INT32 TimeIndex = 0; TimeIndex < SampleTimes.Num(); TimeIndex++)
		{
			const FLOAT Time = SampleTimes[TimeIndex];
			SourcePose.ResetToDefault(InSourceSkeleton);
			Player.SetPositionSeconds(Time);
			(void)Player.Evaluate(SourceBinding, SourcePose);
			if (bSyncReferenceTime != FALSE)
			{
				SourceReferencePlayer.SetPositionSeconds(Time);
				TargetReferencePlayer.SetPositionSeconds(Time);
				SourceReferencePose.ResetToDefault(InSourceSkeleton);
				(void)SourceReferencePlayer.Evaluate(SourceBinding, SourceReferencePose);
				TargetReferencePose.ResetToDefault(InTargetSkeleton);
				(void)TargetReferencePlayer.Evaluate(*InTargetReferenceBinding, TargetReferencePose);
			}
			const BOOL32 bSolved = ((bAdditive != FALSE)
				? InRetargeter.RetargetPoseAdditive(SourcePose.LocalTransforms
					, SourceReferencePose.LocalTransforms, TargetReferencePose.LocalTransforms, TargetPose)
				: InRetargeter.RetargetPose(SourcePose.LocalTransforms, TargetPose));
			if (!bSolved)
			{
				OutWarnings.Add(EString("Retarget solve failed at time ") + EString::FromFloat(Time) + ".");
				return FALSE;
			}
			const FLOAT Tick = EMath::Min(TargetDuration, Time * TargetTicksPerSecond);
			for (INT32 BoneIndex = 0; BoneIndex < TargetBoneCount; BoneIndex++)
			{
				Curves[BoneIndex].PositionKeys.Add(EBoneAnimationCurve::TPositionKey(Tick, TargetPose[BoneIndex].Position));
				Curves[BoneIndex].RotationKeys.Add(EBoneAnimationCurve::TRotationKey(Tick, TargetPose[BoneIndex].Rotation));
				Curves[BoneIndex].ScalingKeys.Add(EBoneAnimationCurve::TScalingKey(Tick, TargetPose[BoneIndex].Scaling));
			}
		}

		OutClip = InSourceClip;
		OutClip.ClipName = InSourceClip.ClipName;
		OutClip.Duration = TargetDuration;
		OutClip.TicksPerSecond = TargetTicksPerSecond;
		OutClip.KeyStorage = ANIMATION_KEY_STORAGE_FLOAT;
		OutClip.AnimationCurves = Curves;
		OutClip.FloatCurves.Empty();
		if (InOptions.bCopyFloatCurves != FALSE)
		{
			OutClip.FloatCurves = InSourceClip.FloatCurves;
			// Float-curve key times are in the source clip's tick space. The baked clip uses
			// the bake sample rate as its tick rate, so rescale the times to keep seconds.
			const FLOAT TimeScale = TargetTicksPerSecond / SourceTicksPerSecond;
			for (INT32 CurveIndex = 0; CurveIndex < OutClip.FloatCurves.Num(); CurveIndex++)
			{
				for (INT32 KeyIndex = 0; KeyIndex < OutClip.FloatCurves[CurveIndex].Keys.Num(); KeyIndex++)
				{
					OutClip.FloatCurves[CurveIndex].Keys[KeyIndex].Time *= TimeScale;
				}
			}
		}
		if (InOptions.bCopyTags != FALSE)
		{
			OutClip.Tags = InSourceClip.Tags;
		}
		else
		{
			OutClip.Tags.Empty();
		}
		if (InOptions.bCopyNotifies != FALSE)
		{
			OutClip.Notifies = InSourceClip.Notifies;
			for (INT32 NotifyIndex = 0; NotifyIndex < OutClip.Notifies.Num(); NotifyIndex++)
			{
				OutClip.Notifies[NotifyIndex].ResetCompiledNotify();
				OutClip.Notifies[NotifyIndex].Compile();
			}
		}
		else
		{
			OutClip.Notifies.Empty();
		}
		OutClip.ClipId = EAnimationCompression::ComputeClipId(EString(InOptions.OutputAssetName)
			+ EString(EEngineSettings::ENGINE_ASSET_NAME_TYPE), InSourceClip.ClipName);
#if ENGINE_EDITOR_ONLY
		if (InOptions.bReduceKeys != FALSE)
		{
			EAnimationCompression::FClipStats Stats;
			EAnimationCompression::ReduceClipKeys(OutClip, Stats);
		}
#endif
		OutKeyCount = 0;
		for (INT32 BoneIndex = 0; BoneIndex < OutClip.AnimationCurves.Num(); BoneIndex++)
		{
			OutKeyCount += OutClip.AnimationCurves[BoneIndex].PositionKeys.Num();
			OutKeyCount += OutClip.AnimationCurves[BoneIndex].RotationKeys.Num();
			OutKeyCount += OutClip.AnimationCurves[BoneIndex].ScalingKeys.Num();
		}
		return TRUE;
	}

	BOOL32 FAnimRetargetBaker::BakeResource(const ESkeleton& InSourceSkeleton
		, const ESkeleton& InTargetSkeleton, const EAnimRetarget& InDefinition
		, const ESkeletonAnimation& InSourceAnimation, const FAnimRetargetBakeOptions& InOptions
		, ESkeletonAnimation*& OutResource, FAnimRetargetBakeResult& OutResult, EString& OutError
		, const ESkeletonAnimation* InTargetReferenceAnimation)
	{
		OutResource = nullptr;
		OutResult = FAnimRetargetBakeResult();
		OutError = EString();
		if (InOptions.OutputAssetName.Length() <= 0u)
		{
			OutError = EString("Retarget bake needs an output asset name.");
			return FALSE;
		}
		if (!InDefinition.IsValid())
		{
			OutError = EString("Retarget asset is not valid.");
			return FALSE;
		}
		FAnimRetargeter Retargeter;
		if (!Retargeter.Build(InSourceSkeleton, InTargetSkeleton, InDefinition, OutError, &OutResult.Warnings))
		{
			return FALSE;
		}
		const ESkeletonAnimation* TargetReferenceAnimation = InTargetReferenceAnimation;
		const ESkeletonAnimationAsset* LoadedTargetReferenceAsset = nullptr;
		const ESkeletonAnimationClip* SourceReferenceClip = nullptr;
		const ESkeletonAnimationClip* TargetReferenceClip = nullptr;
		INT32 SourceReferenceClipIndex = -1;
		INT32 TargetReferenceClipIndex = -1;
		ESkeletonBinding TargetReferenceBinding;
		if (InDefinition.bAdditive != FALSE)
		{
			if (!TargetReferenceAnimation)
			{
				if (!EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
					EBaseSettings::ENGINE_ANIMATION_PATH, InDefinition.TargetReferenceAnimationAssetName
					, LoadedTargetReferenceAsset, TRUE) || (!LoadedTargetReferenceAsset)
					|| (!LoadedTargetReferenceAsset->GetStoragedResource()))
				{
					OutError = EString("Additive retarget target reference animation missing: ")
						+ InDefinition.TargetReferenceAnimationAssetName;
					return FALSE;
				}
				TargetReferenceAnimation = LoadedTargetReferenceAsset->GetStoragedResource();
			}
			if (!InSourceAnimation.GetAnimationClipMapping().FindValue(
				InDefinition.SourceReferenceClipName, SourceReferenceClipIndex))
			{
				OutError = EString("Additive retarget source reference clip missing: ")
					+ InDefinition.SourceReferenceClipName;
				return FALSE;
			}
			SourceReferenceClip = InSourceAnimation.GetAnimationClip(SourceReferenceClipIndex);
			if (!TargetReferenceAnimation->GetAnimationClipMapping().FindValue(
				InDefinition.TargetReferenceClipName, TargetReferenceClipIndex))
			{
				OutError = EString("Additive retarget target reference clip missing: ")
					+ InDefinition.TargetReferenceClipName;
				return FALSE;
			}
			TargetReferenceClip = TargetReferenceAnimation->GetAnimationClip(TargetReferenceClipIndex);
			if ((!SourceReferenceClip) || (!TargetReferenceClip)
				|| (!TargetReferenceBinding.Bind(&InTargetSkeleton, TargetReferenceAnimation)))
			{
				OutError = EString("Additive retarget reference clips could not bind to their skeletons.");
				return FALSE;
			}
		}

		ESkeletonAnimation* Result = new ESkeletonAnimation(InOptions.OutputAssetName);
		Result->SetSkeletonName(InTargetSkeleton.GetSkeletonName());
		const INT32 TargetRootIndex = Retargeter.GetTargetRootMotionBoneIndex();
		if ((TargetRootIndex >= 0) && (TargetRootIndex < InTargetSkeleton.GetBoneCount()))
		{
			Result->SetRootBoneName(InTargetSkeleton.GetBonePart()[TargetRootIndex].Name);
		}
		for (INT32 ClipIndex = 0; ClipIndex < InSourceAnimation.GetAnimationClipNum(); ClipIndex++)
		{
			const ESkeletonAnimationClip* SourceClip = InSourceAnimation.GetAnimationClip(ClipIndex);
			if (!SourceClip)
			{
				continue;
			}
			if (InOptions.ClipNames.Num() > 0)
			{
				BOOL32 bSelected = FALSE;
				for (INT32 NameIndex = 0; NameIndex < InOptions.ClipNames.Num(); NameIndex++)
				{
					if (InOptions.ClipNames[NameIndex] == SourceClip->ClipName)
					{
						bSelected = TRUE;
						break;
					}
				}
				if (bSelected == FALSE)
				{
					continue;
				}
			}
			ESkeletonAnimationClip TargetClip;
			INT32 ClipKeyCount = 0;
			if (!BuildTargetClip(InSourceSkeleton, InTargetSkeleton, Retargeter
				, InSourceAnimation, *SourceClip, ClipIndex, InOptions, TargetClip
				, ClipKeyCount, OutResult.Warnings, SourceReferenceClip, TargetReferenceClip
				, ((InDefinition.bAdditive != FALSE) ? &TargetReferenceBinding : nullptr)
				, SourceReferenceClipIndex, TargetReferenceClipIndex
				, InDefinition.bSyncReferenceTime))
			{
				delete Result;
				OutError = EString("Could not bake clip: ") + SourceClip->ClipName;
				return FALSE;
			}
			if (!Result->AddAnimationClip(TargetClip))
			{
				delete Result;
				OutError = EString("Could not add baked clip: ") + SourceClip->ClipName;
				return FALSE;
			}
			OutResult.ClipCount += 1;
			OutResult.KeyCount += ClipKeyCount;
		}
		if (OutResult.ClipCount <= 0)
		{
			delete Result;
			OutError = EString("Retarget bake selected no clips.");
			return FALSE;
		}
		if ((InDefinition.bAdditive != FALSE) && (TargetReferenceClip))
		{
			ESkeletonAnimationClip BaseClip = *TargetReferenceClip;
			EString BaseClipName = TargetReferenceClip->ClipName + EString("_Base");
			while (Result->GetAnimationClip(BaseClipName))
			{
				BaseClipName += EString("_Base");
			}
			BaseClip.ClipName = BaseClipName;
			BaseClip.ClipId = EAnimationCompression::ComputeClipId(
				EString(InOptions.OutputAssetName) + EString(EEngineSettings::ENGINE_ASSET_NAME_TYPE)
				, BaseClipName);
			if (!Result->AddAnimationClip(BaseClip))
			{
				delete Result;
				OutError = EString("Could not add the additive target reference clip to the baked asset.");
				return FALSE;
			}
			OutResult.ReferenceClipName = BaseClipName;
			OutResult.ReferenceClipCount = 1;
			for (INT32 CurveIndex = 0; CurveIndex < BaseClip.AnimationCurves.Num(); CurveIndex++)
			{
				OutResult.KeyCount += BaseClip.AnimationCurves[CurveIndex].PositionKeys.Num();
				OutResult.KeyCount += BaseClip.AnimationCurves[CurveIndex].RotationKeys.Num();
				OutResult.KeyCount += BaseClip.AnimationCurves[CurveIndex].ScalingKeys.Num();
			}
		}
		Result->RebuildWholeMapping();
		if (!Result->InitResource())
		{
			delete Result;
			OutError = EString("Baked animation resource is invalid.");
			return FALSE;
		}
		// The additive reference animation is resolved here, so the fingerprint has to be
		// computed here as well; BakeAndSave no longer recomputes it without that input.
		OutResult.Fingerprint = ComputeRetargetBakeFingerprint(InDefinition, InSourceSkeleton
			, InTargetSkeleton, InSourceAnimation, InOptions, TargetReferenceAnimation);
		OutResource = Result;
		return TRUE;
	}

#if ENGINE_EDITOR_ONLY
	BOOL32 FAnimRetargetBaker::BakeAndSave(const ESkeleton& InSourceSkeleton
		, const ESkeleton& InTargetSkeleton, const EAnimRetarget& InDefinition
		, const ESkeletonAnimation& InSourceAnimation, const FAnimRetargetBakeOptions& InOptions
		, FAnimRetargetBakeResult& OutResult, EString& OutError)
	{
		ESkeletonAnimation* Resource = nullptr;
		if (!BakeResource(InSourceSkeleton, InTargetSkeleton, InDefinition, InSourceAnimation
			, InOptions, Resource, OutResult, OutError))
		{
			return FALSE;
		}
		const ESkeletonAnimationAsset* Asset = nullptr;
		if (!EAnimationManager::GetManagerSingleton()->SaveGeneratedSkeletonAnimation(
			InOptions.OutputAssetName, Resource, InOptions.bOverwrite, Asset, OutError))
		{
			return FALSE;
		}
		OutResult.Asset = Asset;
		/*
		* The stamp is a cache marker only. A failed write leaves the bake successful; the
		* next run sees no stamp and rebuilds instead of reading a stale output.
		*/
		EString StampPath(EBaseSettings::ENGINE_ANIMATION_PATH);
		StampPath += InOptions.OutputAssetName;
		StampPath += EString(PE_TEXT(".bakehash"));
		CHAR StampText[32] = {};
		snprintf(StampText, sizeof(StampText), "%016llx"
			, static_cast<unsigned long long>(OutResult.Fingerprint));
		(void)EFileHelper::SaveStringToFile(StampPath, EString(StampText));
		return TRUE;
	}
#endif
}
