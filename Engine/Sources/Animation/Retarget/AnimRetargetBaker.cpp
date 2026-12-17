#include <Animation/Retarget/AnimRetargetBaker.h>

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
	UINT64 ComputeRetargetBakeFingerprint(const EAnimRetarget& InDefinition
		, const ESkeleton& InSourceSkeleton, const ESkeleton& InTargetSkeleton
		, const ESkeletonAnimation& InSourceAnimation
		, const FAnimRetargetBakeOptions& InOptions
		, const ESkeletonAnimation* InTargetReferenceAnimation)
	{
		UINT64 Hash = EAnimationBakeHash::OffsetBasis;
		EAnimationBakeHash::HashString(Hash, InDefinition.SourceJson);
		EAnimationBakeHash::HashString(Hash, InDefinition.Name);
		EAnimationBakeHash::HashString(Hash, InDefinition.SourceSkeletonName);
		EAnimationBakeHash::HashString(Hash, InDefinition.TargetSkeletonName);
		auto HashProfile = [&Hash](const FAnimRetargetProfile& InProfile) -> void
		{
			EAnimationBakeHash::HashString(Hash, InProfile.SkeletonName);
			EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InProfile.Bones.Num()));
			for (INT32 BoneIndex = 0; BoneIndex < InProfile.Bones.Num(); BoneIndex++)
			{
				EAnimationBakeHash::HashString(Hash, InProfile.Bones[BoneIndex].BoneName);
				EAnimationBakeHash::HashString(Hash, InProfile.Bones[BoneIndex].Semantic);
			}
			EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InProfile.Chains.Num()));
			for (INT32 ChainIndex = 0; ChainIndex < InProfile.Chains.Num(); ChainIndex++)
			{
				EAnimationBakeHash::HashString(Hash, InProfile.Chains[ChainIndex].Name);
				EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InProfile.Chains[ChainIndex].BoneNames.Num()));
				for (INT32 BoneIndex = 0; BoneIndex < InProfile.Chains[ChainIndex].BoneNames.Num(); BoneIndex++)
				{
					EAnimationBakeHash::HashString(Hash, InProfile.Chains[ChainIndex].BoneNames[BoneIndex]);
				}
			}
		};
		auto HashRetargetPose = [&Hash](const FAnimRetargetPose& InPose) -> void
		{
			EAnimationBakeHash::HashString(Hash, InPose.SkeletonName);
			EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InPose.Bones.Num()));
			for (INT32 BoneIndex = 0; BoneIndex < InPose.Bones.Num(); BoneIndex++)
			{
				EAnimationBakeHash::HashString(Hash, InPose.Bones[BoneIndex].BoneName);
				EAnimationBakeHash::HashVector3(Hash, InPose.Bones[BoneIndex].Transform.Position);
				EAnimationBakeHash::HashQuaternion(Hash, InPose.Bones[BoneIndex].Transform.Rotation);
				EAnimationBakeHash::HashVector3(Hash, InPose.Bones[BoneIndex].Transform.Scaling);
			}
		};
		HashProfile(InDefinition.SourceProfile);
		HashProfile(InDefinition.TargetProfile);
		HashRetargetPose(InDefinition.SourceRetargetPose);
		HashRetargetPose(InDefinition.TargetRetargetPose);
		EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InDefinition.BoneMap.Num()));
		for (INT32 BoneIndex = 0; BoneIndex < InDefinition.BoneMap.Num(); BoneIndex++)
		{
			EAnimationBakeHash::HashString(Hash, InDefinition.BoneMap[BoneIndex].SourceBoneName);
			EAnimationBakeHash::HashString(Hash, InDefinition.BoneMap[BoneIndex].TargetBoneName);
		}
		EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InDefinition.bRetargetRootMotion));
		EAnimationBakeHash::HashString(Hash, InDefinition.TargetRootMotionBoneName);
		EAnimationBakeHash::HashFloat(Hash, InDefinition.RootMotionScale);
		EAnimationBakeHash::HashQuaternion(Hash, InDefinition.ComponentBasis);
		EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InDefinition.ComponentPositionBones.Num()));
		for (INT32 BoneIndex = 0; BoneIndex < InDefinition.ComponentPositionBones.Num(); BoneIndex++)
		{
			EAnimationBakeHash::HashString(Hash, InDefinition.ComponentPositionBones[BoneIndex]);
		}
		EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InDefinition.bAdditive));
		EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InDefinition.bSyncReferenceTime));
		EAnimationBakeHash::HashString(Hash, InDefinition.SourceReferenceClipName);
		EAnimationBakeHash::HashString(Hash, InDefinition.TargetReferenceAnimationAssetName);
		EAnimationBakeHash::HashString(Hash, InDefinition.TargetReferenceClipName);

		EAnimationBakeHash::HashSkeletonBakeInput(Hash, InSourceSkeleton);
		EAnimationBakeHash::HashSkeletonBakeInput(Hash, InTargetSkeleton);
		EAnimationBakeHash::HashString(Hash, InSourceAnimation.GetAnimationName());
		EAnimationBakeHash::HashString(Hash, InSourceAnimation.GetSkeletonName());
		EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InSourceAnimation.GetAnimationClipNum()));

		auto HashClipByName = [&Hash, &InSourceAnimation](const EString& InClipName)
		{
			EAnimationBakeHash::HashString(Hash, InClipName);
			const ESkeletonAnimationClip* Clip = InSourceAnimation.GetAnimationClip(InClipName);
			EAnimationBakeHash::HashU32(Hash, (Clip ? 1u : 0u));
			if (Clip)
			{
				EAnimationBakeHash::HashAnimationClipBakeInput(Hash, *Clip);
			}
		};
		if (InOptions.ClipNames.Num() > 0)
		{
			EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InOptions.ClipNames.Num()));
			for (INT32 ClipIndex = 0; ClipIndex < InOptions.ClipNames.Num(); ClipIndex++)
			{
				HashClipByName(InOptions.ClipNames[ClipIndex]);
			}
		}
		else
		{
			const TArray<ESkeletonAnimationClip>& Clips = InSourceAnimation.GetAnimationClips();
			EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(Clips.Num()));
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
			EAnimationBakeHash::HashU32(Hash, 1u);
			EAnimationBakeHash::HashString(Hash, InTargetReferenceAnimation->GetAnimationName());
			EAnimationBakeHash::HashString(Hash, InTargetReferenceAnimation->GetSkeletonName());
			EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InTargetReferenceAnimation->GetAnimationClipNum()));
			const ESkeletonAnimationClip* TargetReferenceClip = InTargetReferenceAnimation->GetAnimationClip(
				InDefinition.TargetReferenceClipName);
			EAnimationBakeHash::HashU32(Hash, (TargetReferenceClip ? 1u : 0u));
			if (TargetReferenceClip)
			{
				EAnimationBakeHash::HashAnimationClipBakeInput(Hash, *TargetReferenceClip);
			}
		}
		else
		{
			EAnimationBakeHash::HashU32(Hash, 0u);
		}

		EAnimationBakeHash::HashString(Hash, InOptions.OutputAssetName);
		EAnimationBakeHash::HashFloat(Hash, InOptions.SampleRate);
		EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InOptions.bReduceKeys));
		EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InOptions.bCopyNotifies));
		EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InOptions.bCopyFloatCurves));
		EAnimationBakeHash::HashU32(Hash, static_cast<UINT32>(InOptions.bCopyTags));
		return Hash;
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
		, BOOL32 InIsSyncReferenceTime) const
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
			Curves[BoneIndex].PreState = EAnimationBehaviourType::ANIMATION_BEHAVIOUR_LINEAR;
			Curves[BoneIndex].PostState = EAnimationBehaviourType::ANIMATION_BEHAVIOUR_LINEAR;
		}

		ESkeletonBinding SourceBinding;
		if (!SourceBinding.Bind(&InSourceSkeleton, &InSourceAnimation))
		{
			OutWarnings.Add(EString(PE_TEXT("Source animation could not bind to the source skeleton.")));
			return FALSE;
		}
		EAnimationClipPlayer Player;
		Player.SetClip(&InSourceClip, InSourceClipIndex);
		Player.SetLoopMode(EAnimationLoopMode::ANIMATION_LOOP_CLAMP);

		const BOOL32 bAdditive = ((InSourceReferenceClip) && (InTargetReferenceClip)
			&& (InTargetReferenceBinding)) ? TRUE : FALSE;
		const BOOL32 bSyncReferenceTime = ((bAdditive != FALSE) && (InIsSyncReferenceTime != FALSE))
			? TRUE : FALSE;
		FAnimPose SourceReferencePose;
		FAnimPose TargetReferencePose;
		EAnimationClipPlayer SourceReferencePlayer;
		EAnimationClipPlayer TargetReferencePlayer;
		if (bAdditive != FALSE)
		{
			SourceReferencePlayer.SetClip(InSourceReferenceClip, InSourceReferenceClipIndex);
			TargetReferencePlayer.SetClip(InTargetReferenceClip, InTargetReferenceClipIndex);
			SourceReferencePlayer.SetLoopMode(EAnimationLoopMode::ANIMATION_LOOP_CLAMP);
			TargetReferencePlayer.SetLoopMode(EAnimationLoopMode::ANIMATION_LOOP_CLAMP);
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
				OutWarnings.Add(EString(PE_TEXT("Retarget solve failed at time ")) + EString::FromFloat(Time) + PE_TEXT("."));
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
		if (OutClip.RootMotion.IsEnabled())
		{
			FAnimationRootMotionProfile TargetProfile;
			if (InRetargeter.MapRootMotionProfile(OutClip.RootMotion, TargetProfile))
			{
				OutClip.RootMotion = TargetProfile;
			}
			else
			{
				OutClip.RootMotion = FAnimationRootMotionProfile();
			}
		}
		OutClip.ClipName = InSourceClip.ClipName;
		OutClip.Duration = TargetDuration;
		OutClip.TicksPerSecond = TargetTicksPerSecond;
		OutClip.KeyStorage = EAnimationKeyStorageType::ANIMATION_KEY_STORAGE_FLOAT;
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
		if (bSyncReferenceTime != FALSE)
		{
			BOOL32 bHasSyncTag = FALSE;
			for (INT32 TagIndex = 0; TagIndex < OutClip.Tags.Num(); TagIndex++)
			{
				if (OutClip.Tags[TagIndex] == EString(RetargetSyncReferenceTimeClipTag))
				{
					bHasSyncTag = TRUE;
					break;
				}
			}
			if (bHasSyncTag == FALSE)
			{
				OutClip.Tags.Add(EString(RetargetSyncReferenceTimeClipTag));
			}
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
			OutError = EString(PE_TEXT("Retarget bake needs an output asset name."));
			return FALSE;
		}
		if (!InDefinition.IsValid())
		{
			OutError = EString(PE_TEXT("Retarget asset is not valid."));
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
					OutError = EString(PE_TEXT("Additive retarget target reference animation missing: "))
						+ InDefinition.TargetReferenceAnimationAssetName;
					return FALSE;
				}
				TargetReferenceAnimation = LoadedTargetReferenceAsset->GetStoragedResource();
			}
			if (!InSourceAnimation.GetAnimationClipMapping().FindValue(
				InDefinition.SourceReferenceClipName, SourceReferenceClipIndex))
			{
				OutError = EString(PE_TEXT("Additive retarget source reference clip missing: "))
					+ InDefinition.SourceReferenceClipName;
				return FALSE;
			}
			SourceReferenceClip = InSourceAnimation.GetAnimationClip(SourceReferenceClipIndex);
			if (!TargetReferenceAnimation->GetAnimationClipMapping().FindValue(
				InDefinition.TargetReferenceClipName, TargetReferenceClipIndex))
			{
				OutError = EString(PE_TEXT("Additive retarget target reference clip missing: "))
					+ InDefinition.TargetReferenceClipName;
				return FALSE;
			}
			TargetReferenceClip = TargetReferenceAnimation->GetAnimationClip(TargetReferenceClipIndex);
			if ((!SourceReferenceClip) || (!TargetReferenceClip)
				|| (!TargetReferenceBinding.Bind(&InTargetSkeleton, TargetReferenceAnimation)))
			{
				OutError = EString(PE_TEXT("Additive retarget reference clips could not bind to their skeletons."));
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
				OutError = EString(PE_TEXT("Could not bake clip: ")) + SourceClip->ClipName;
				return FALSE;
			}
			if (!Result->AddAnimationClip(TargetClip))
			{
				delete Result;
				OutError = EString(PE_TEXT("Could not add baked clip: ")) + SourceClip->ClipName;
				return FALSE;
			}
			OutResult.ClipCount += 1;
			OutResult.KeyCount += ClipKeyCount;
		}
		if (OutResult.ClipCount <= 0)
		{
			delete Result;
			OutError = EString(PE_TEXT("Retarget bake selected no clips."));
			return FALSE;
		}
		if ((InDefinition.bAdditive != FALSE) && (TargetReferenceClip))
		{
			ESkeletonAnimationClip BaseClip = *TargetReferenceClip;
			EString BaseClipName = TargetReferenceClip->ClipName + EString(PE_TEXT("_Base"));
			while (Result->GetAnimationClip(BaseClipName))
			{
				BaseClipName += EString(PE_TEXT("_Base"));
			}
			BaseClip.ClipName = BaseClipName;
			BaseClip.ClipId = EAnimationCompression::ComputeClipId(
				EString(InOptions.OutputAssetName) + EString(EEngineSettings::ENGINE_ASSET_NAME_TYPE)
				, BaseClipName);
			if (InDefinition.bSyncReferenceTime != FALSE)
			{
				BOOL32 bHasSyncTag = FALSE;
				for (INT32 TagIndex = 0; TagIndex < BaseClip.Tags.Num(); TagIndex++)
				{
					if (BaseClip.Tags[TagIndex] == EString(RetargetSyncReferenceTimeClipTag))
					{
						bHasSyncTag = TRUE;
						break;
					}
				}
				if (bHasSyncTag == FALSE)
				{
					BaseClip.Tags.Add(EString(RetargetSyncReferenceTimeClipTag));
				}
			}
			if (!Result->AddAnimationClip(BaseClip))
			{
				delete Result;
				OutError = EString(PE_TEXT("Could not add the additive target reference clip to the baked asset."));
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
			OutError = EString(PE_TEXT("Baked animation resource is invalid."));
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
		snprintf(StampText, sizeof(StampText), PE_TEXT("%016llx")
			, static_cast<unsigned long long>(OutResult.Fingerprint));
		(void)EFileHelper::SaveStringToFile(StampPath, EString(StampText));
		return TRUE;
	}
#endif
}
