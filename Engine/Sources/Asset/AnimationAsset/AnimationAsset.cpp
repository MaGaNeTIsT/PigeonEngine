#include "AnimationAsset.h"
#include <Asset/AssetLoadManager.h>
#include <Asset/AssetSourceRegistry.h>
#include <Animation/Core/AnimationSampler.h>
#include <SkeletonAsset/SkeletonAsset.h>
#include <AnimationNotifyAsset/AnimationNotifyAsset.h>
#include <Development/EditorLogManager.h>
#include <IO/FileHelper.h>
#include <filesystem>
#if ENGINE_EDITOR_ONLY
#include "../../../EngineThirdParty/assimp/Headers/assimpManager.h"
#include <RapidJson/Headers/JsonObject.h>
#endif

namespace PigeonEngine
{

	/*
	* A clip event may reference a standalone notify asset. The asset supplies the class,
	* state kind and default data; the event's saved inline values are the fallback when the
	* asset is missing, so a clip stays playable if only the shared definition was removed.
	*/
	static BOOL32 ResolveNotifyDefinitionReference(FAnimNotifyEvent& InOutNotify)
	{
		if (InOutNotify.NotifyAssetName.Length() <= 0u)
		{
			return FALSE;
		}
		const EAnimNotifyDefinition* Definition = nullptr;
		if ((!EAnimNotifyManager::GetManagerSingleton()->ResolveNotifyDefinition(InOutNotify.NotifyAssetName, Definition))
			|| (!Definition))
		{
			PE_LOG_WARN(EString("Clip notify '") + InOutNotify.NotifyName
				+ EString("' could not resolve notify asset '") + InOutNotify.NotifyAssetName + EString("'."));
			return FALSE;
		}
		ApplyNotifyDefinitionToEvent(InOutNotify, *Definition);
		return ((InOutNotify.CachedNotify != nullptr) ? TRUE : FALSE);
	}

	void EAnimationManager::RefreshNotifyReferences()
	{
		TArray<ESkeletonAnimationAsset*> LoadedAssets;
		SkeletonAnimationAssetManager.GenerateValueArray(LoadedAssets);
		for (INT32 AssetIndex = 0; AssetIndex < LoadedAssets.Num(); AssetIndex++)
		{
			ESkeletonAnimation* Animation = (LoadedAssets[AssetIndex]
				? const_cast<ESkeletonAnimation*>(LoadedAssets[AssetIndex]->GetStoragedResource()) : nullptr);
			if (!Animation)
			{
				continue;
			}
			TArray<ESkeletonAnimationClip>& Clips = Animation->GetAnimationClips();
			for (INT32 ClipIndex = 0; ClipIndex < Clips.Num(); ClipIndex++)
			{
				TArray<FAnimNotifyEvent>& Notifies = Clips[ClipIndex].Notifies;
				for (INT32 NotifyIndex = 0; NotifyIndex < Notifies.Num(); NotifyIndex++)
				{
					FAnimNotifyEvent& Notify = Notifies[NotifyIndex];
					if (Notify.NotifyAssetName.Length() <= 0u)
					{
						continue;
					}
					const EAnimNotifyDefinition* Definition = nullptr;
					if ((EAnimNotifyManager::GetManagerSingleton()->ResolveNotifyDefinition(Notify.NotifyAssetName, Definition))
						&& Definition)
					{
						ApplyNotifyDefinitionToEvent(Notify, *Definition);
					}
					else
					{
						PE_LOG_WARN(EString("Clip notify '") + Notify.NotifyName
							+ EString("' could not resolve notify asset '") + Notify.NotifyAssetName + EString("'."));
					}
				}
			}
		}
	}

	static void RegisterClassTypes()
	{
		RegisterClassType<ESkeletonAnimation, EObjectBase, EResourceInterface>();

		RegisterBaseAssetClassTypes<ESkeletonAnimation>();

		RegisterClassType<ESkeletonAnimationAsset, TBaseAsset<ESkeletonAnimation>>();

		RegisterClassType<EAnimationManager, EManagerBase>();
	}

	PE_REGISTER_CLASS_TYPE(&RegisterClassTypes);

	ESkeletonAnimation::ESkeletonAnimation(const EString& InName)
		: AnimationName(InName)
		, SkeletonName(EEngineSettings::ENGINE_DEFAULT_NAME)
		, RootBoneName(EEngineSettings::ENGINE_DEFAULT_NAME)
	{
	}
	ESkeletonAnimation::~ESkeletonAnimation()
	{
		ReleaseResource();
	}
	BOOL32 ESkeletonAnimation::IsResourceValid() const
	{
		BOOL32 Result = FALSE;
		if (const INT32 AnimationClipNum = AnimationClips.Num(); AnimationClipNum > 0)
		{
			for (INT32 i = 0; i < AnimationClipNum; i++)
			{
				Result = Result || (AnimationClips[i].IsValid());
			}
		}
		PE_CHECK((ENGINE_ASSET_ERROR), ("Check if skeleton animation mapping num fits failed."), (AnimationClipMapping.Num() == AnimationClips.Num()));
		return Result;
	}
	BOOL32 ESkeletonAnimation::InitResource()
	{
		// Skeleton animation resource must init by animation manager.
		return TRUE;
	}
	void ESkeletonAnimation::ReleaseResource()
	{
		// Skeleton animation resource do not need release.
		AnimationClips.Empty();
		AnimationClipMapping.Empty();
	}
	const EString& ESkeletonAnimation::GetAnimationName() const
	{
		return AnimationName;
	}
	INT32 ESkeletonAnimation::GetAnimationClipNum() const
	{
		return (AnimationClips.Num());
	}
	const ESkeletonAnimationClip* ESkeletonAnimation::GetAnimationClip(INT32 InIndex) const
	{
		if ((InIndex >= 0) && (InIndex < AnimationClips.Num()))
		{
			return (&(AnimationClips[InIndex]));
		}
		return nullptr;
	}
	const ESkeletonAnimationClip* ESkeletonAnimation::GetAnimationClip(const EString& InClipName) const
	{
		if (INT32 FindIndex = 0; AnimationClipMapping.FindValue(InClipName, FindIndex))
		{
			return (GetAnimationClip(FindIndex));
		}
		return nullptr;
	}
	const TArray<ESkeletonAnimationClip>& ESkeletonAnimation::GetAnimationClips() const
	{
		return AnimationClips;
	}
	const TMap<EString, INT32>& ESkeletonAnimation::GetAnimationClipMapping() const
	{
		return AnimationClipMapping;
	}
	TArray<ESkeletonAnimationClip>& ESkeletonAnimation::GetAnimationClips()
	{
		return AnimationClips;
	}
	ESkeletonAnimationClip* ESkeletonAnimation::GetAnimationClip(INT32 InIndex)
	{
		if ((InIndex >= 0) && (InIndex < AnimationClips.Num()))
		{
			return (&(AnimationClips[InIndex]));
		}
		return nullptr;
	}
	ESkeletonAnimationClip* ESkeletonAnimation::GetAnimationClip(const EString& InClipName)
	{
		INT32 FindIndex = 0;
		if (AnimationClipMapping.FindValue(InClipName, FindIndex))
		{
			return (GetAnimationClip(FindIndex));
		}
		return nullptr;
	}
	const EString& ESkeletonAnimation::GetSkeletonName() const
	{
		return SkeletonName;
	}
	const EString& ESkeletonAnimation::GetRootBoneName() const
	{
		return RootBoneName;
	}
	INT32 ESkeletonAnimation::GetQuantizeBits() const
	{
		return QuantizeBits;
	}
	void ESkeletonAnimation::SetSkeletonName(const EString& InSkeletonName)
	{
		SkeletonName = InSkeletonName;
	}
	void ESkeletonAnimation::SetRootBoneName(const EString& InRootBoneName)
	{
		RootBoneName = InRootBoneName;
	}
	void ESkeletonAnimation::SetQuantizeBits(INT32 InQuantizeBits)
	{
		QuantizeBits = EMath::Clamp(InQuantizeBits, 4, 16);
	}
	void ESkeletonAnimation::RebuildWholeMapping()
	{
		AnimationClipMapping.Empty();
		for (INT32 i = 0u, n = AnimationClips.Num(); i < n; i++)
		{
			AnimationClipMapping.Add(AnimationClips[i].ClipName, i);
		}
		PE_CHECK((ENGINE_ASSET_ERROR), ("Check if skeleton animation mapping num fits failed."), (AnimationClipMapping.Num() == AnimationClips.Num()));
	}
	BOOL32 ESkeletonAnimation::AddAnimationClip(const ESkeletonAnimationClip& InClip)
	{
		if (InClip.IsValid())
		{
			if (!(AnimationClipMapping.ContainsKey(InClip.ClipName)))
			{
				AnimationClips.Add(InClip);
				AnimationClipMapping.Add(InClip.ClipName, AnimationClips.Num() - 1);
				PE_CHECK((ENGINE_ASSET_ERROR), ("Check if skeleton animation mapping num fits failed."), (AnimationClipMapping.Num() == AnimationClips.Num()));
				return TRUE;
			}
#if ENGINE_EDITOR_ONLY
			else
			{
				EString ErrorInfo = EString("Try to add animation clip but already exist [animation clip name = ") + InClip.ClipName + "].";
				PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorInfo));
			}
#endif
		}
		PE_FAILED((ENGINE_ASSET_ERROR), ("Add skeleton animation clip failed."));
		return FALSE;
	}
	BOOL32 ESkeletonAnimation::RemoveAnimationClip(INT32 InIndex)
	{
		if ((InIndex >= 0) && (InIndex < AnimationClips.Num()))
		{
			AnimationClips.RemoveAt(InIndex);

			//TODO
			// This operation is quite slow because we
			// rebuild whole mapping when remove animation clip.
			// This will be fixed in any time.
			RebuildWholeMapping();

			return TRUE;
		}
		return FALSE;
	}
	BOOL32 ESkeletonAnimation::RemoveAnimationClip(const EString& InClipName)
	{
		if (INT32 FindIndex = 0u; AnimationClipMapping.FindValue(InClipName, FindIndex))
		{
			return (RemoveAnimationClip(FindIndex));
		}
		return FALSE;
	}

	ESkeletonAnimationAsset::ESkeletonAnimationAsset(const EString& InAssetPath, const EString& InAssetName
#if ENGINE_EDITOR_ONLY
		, const EString& InDebugName
#endif
	) : TBaseAsset<ESkeletonAnimation>(InAssetPath, InAssetName
#if ENGINE_EDITOR_ONLY
		, InDebugName
#endif
	)
	{
	}
	ESkeletonAnimationAsset::~ESkeletonAnimationAsset()
	{
	}
	BOOL32 ESkeletonAnimationAsset::InitResource()
	{
		// Skeleton animation resource do not need to initialize.
		if (IsInitialized())
		{
#if ENGINE_EDITOR_ONLY
			{
				EString ErrorInfo = EString("Skeleton animation name=[") + GetAssetName() + "] path = [" + GetAssetPath() + "] has been Initialized.";
				PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorInfo));
			}
#endif
			return TRUE;
		}
		bIsInitialized = TRUE;
		return TRUE;
	}

	UINT32 ESkeletonAnimationAsset::GetPublishSerial() const
	{
		return PublishSerial;
	}

	EAnimationManager::EAnimationManager()
	{
#if ENGINE_EDITOR_ONLY
		DebugName = ENGINE_ANIMATION_ASSET_MANAGER_NAME;
#endif
	}
	EAnimationManager::~EAnimationManager()
	{
	}
	void EAnimationManager::Initialize()
	{

	}
	void EAnimationManager::ShutDown()
	{
		ReleaseAllAssets();
	}
	void EAnimationManager::Uninit()
	{
		ReleaseAllAssets();
	}
	void EAnimationManager::ReleaseAllAssets()
	{
		ClearSkeletonAnimations();
	}

	void EAnimationManager::FindClipReferences(UINT64 InClipId, TArray<FAnimationClipReference>& OutReferences)
	{
		OutReferences.Empty();
		if (InClipId == 0u)
		{
			return;
		}
		TArray<const ESkeletonAnimationAsset*> LoadedAssets;
		GetLoadedAssets(LoadedAssets);
		for (INT32 AssetIndex = 0; AssetIndex < LoadedAssets.Num(); AssetIndex++)
		{
			const ESkeletonAnimationAsset* Asset = LoadedAssets[AssetIndex];
			const ESkeletonAnimation* Resource = (Asset ? Asset->GetStoragedResource() : nullptr);
			if (!Resource)
			{
				continue;
			}
			const TArray<ESkeletonAnimationClip>& Clips = Resource->GetAnimationClips();
			for (INT32 ClipIndex = 0; ClipIndex < Clips.Num(); ClipIndex++)
			{
				if (Clips[ClipIndex].ClipId != InClipId)
				{
					continue;
				}
				FAnimationClipReference Reference;
				Reference.ClipId = InClipId;
				Reference.AssetName = Asset->GetAssetName();
				Reference.ClipName = Clips[ClipIndex].ClipName;
				Reference.ClipIndex = ClipIndex;
				OutReferences.Add(Reference);
			}
		}
	}

	namespace
	{
		void AccumulateAnimationMemoryStats(const ESkeletonAnimationAsset* InAsset
			, FAnimationMemoryStats& InOutStats)
		{
			const ESkeletonAnimation* Resource = (InAsset ? InAsset->GetStoragedResource() : nullptr);
			if (!Resource)
			{
				return;
			}
			InOutStats.AssetCount += 1u;
			const TArray<ESkeletonAnimationClip>& Clips = Resource->GetAnimationClips();
			for (INT32 ClipIndex = 0; ClipIndex < Clips.Num(); ClipIndex++)
			{
				const ESkeletonAnimationClip& Clip = Clips[ClipIndex];
				InOutStats.ClipCount += 1u;
				for (INT32 CurveIndex = 0; CurveIndex < Clip.AnimationCurves.Num(); CurveIndex++)
				{
					const EBoneAnimationCurve& Curve = Clip.AnimationCurves[CurveIndex];
					InOutStats.BoneCurveCount += 1u;

					const UINT64 PositionCount = static_cast<UINT64>(Curve.PositionKeys.Num());
					const UINT64 RotationCount = static_cast<UINT64>(Curve.RotationKeys.Num());
					const UINT64 ScalingCount = static_cast<UINT64>(Curve.ScalingKeys.Num());
					const UINT64 PackedPositionCount = static_cast<UINT64>(Curve.CompressedPositionKeys.Num());
					const UINT64 PackedRotationCount = static_cast<UINT64>(Curve.CompressedRotationKeys.Num());
					const UINT64 PackedScalingCount = static_cast<UINT64>(Curve.CompressedScalingKeys.Num());

					InOutStats.AuthoredBoneKeyCount += PositionCount + RotationCount + ScalingCount;
					InOutStats.PackedBoneKeyCount += PackedPositionCount + PackedRotationCount + PackedScalingCount;
					InOutStats.RuntimeKeyBytes += (PositionCount * sizeof(EBoneAnimationCurve::TPositionKey))
						+ (RotationCount * sizeof(EBoneAnimationCurve::TRotationKey))
						+ (ScalingCount * sizeof(EBoneAnimationCurve::TScalingKey))
						+ (PackedPositionCount * sizeof(EBoneAnimationCurve::FCompressedVectorKey))
						+ (PackedRotationCount * sizeof(EBoneAnimationCurve::FCompressedRotationKey))
						+ (PackedScalingCount * sizeof(EBoneAnimationCurve::FCompressedVectorKey));
					InOutStats.FloatEquivalentKeyBytes += (PositionCount * sizeof(EBoneAnimationCurve::TPositionKey))
						+ (RotationCount * sizeof(EBoneAnimationCurve::TRotationKey))
						+ (ScalingCount * sizeof(EBoneAnimationCurve::TScalingKey))
						+ (PackedPositionCount * sizeof(EBoneAnimationCurve::TPositionKey))
						+ (PackedRotationCount * sizeof(EBoneAnimationCurve::TRotationKey))
						+ (PackedScalingCount * sizeof(EBoneAnimationCurve::TScalingKey));
				}
				for (INT32 CurveIndex = 0; CurveIndex < Clip.FloatCurves.Num(); CurveIndex++)
				{
					const UINT64 KeyCount = static_cast<UINT64>(Clip.FloatCurves[CurveIndex].Keys.Num());
					const UINT64 KeyBytes = KeyCount * sizeof(EFloatAnimationCurve::TKey);
					InOutStats.FloatCurveKeyCount += KeyCount;
					InOutStats.RuntimeKeyBytes += KeyBytes;
					InOutStats.FloatEquivalentKeyBytes += KeyBytes;
				}
			}
		}
	}

	FAnimationMemoryStats EAnimationManager::GetAnimationMemoryStats()
	{
		FAnimationMemoryStats Stats;
		TArray<ESkeletonAnimationAsset*> LoadedAssets;
		SkeletonAnimationAssetManager.GenerateValueArray(LoadedAssets);
		for (INT32 AssetIndex = 0; AssetIndex < LoadedAssets.Num(); AssetIndex++)
		{
			AccumulateAnimationMemoryStats(LoadedAssets[AssetIndex], Stats);
		}

		// Retired copies are invisible to GenerateValueArray; report them separately so the
		// editor can see COW growth without changing loaded-asset counts.
		TArray<ESkeletonAnimationAsset*> RetiredAssets;
		SkeletonAnimationAssetManager.GenerateRetiredValueArray(RetiredAssets);
		FAnimationMemoryStats RetiredStats;
		for (INT32 AssetIndex = 0; AssetIndex < RetiredAssets.Num(); AssetIndex++)
		{
			AccumulateAnimationMemoryStats(RetiredAssets[AssetIndex], RetiredStats);
		}
		Stats.RetiredAssetCount = RetiredAssets.Num<UINT32>();
		Stats.RetiredRuntimeKeyBytes = RetiredStats.RuntimeKeyBytes;
		return Stats;
	}

	UINT32 EAnimationManager::GetCatalogVersion() const
	{
		return CatalogVersion.Load();
	}

	const ESkeletonAnimationAsset* EAnimationManager::FindSkeletonAnimationAsset(const EString& InFullPathName)
	{
		return SkeletonAnimationAssetManager.Find(InFullPathName);
	}

	void EAnimationManager::AssignPublishSerial(ESkeletonAnimationAsset* InAsset)
	{
		if (InAsset)
		{
			InAsset->PublishSerial = CatalogVersion.FetchAdd(1u) + 1u;
		}
	}
#if ENGINE_EDITOR_ONLY
	namespace
	{
		struct FAnimationJsonArrayOwner
		{
			explicit FAnimationJsonArrayOwner(TArray<CJsonObject*>& InObjects) : Objects(InObjects) {}
			~FAnimationJsonArrayOwner()
			{
				for (INT32 Index = 0; Index < Objects.Num(); Index++)
				{
					delete Objects[Index];
				}
			}
			TArray<CJsonObject*>& Objects;
		};

	namespace
	{
		/*
		* Span reduction keeps every omitted key within tolerance of the chord between the two
		* keys that remain around it. Checking only immediate neighbors lets a slow, small
		* amplitude curve drop every interior key even though the accumulated chord error over
		* the whole clip is large, which turns subtle idle motion into visible stepping.
		*/
		template <typename TKey, typename TRedundant>
		INT32 ReduceKeyArray(TArray<TKey>& InOutKeys, const TRedundant& IsRedundant)
		{
			const INT32 KeyCount = InOutKeys.Num();
			if (KeyCount <= 2)
			{
				return 0;
			}
			TArray<TKey> Reduced;
			Reduced.Reserve(KeyCount);
			Reduced.Add(InOutKeys[0]);
			INT32 AnchorIndex = 0;
			while (AnchorIndex < KeyCount - 1)
			{
				INT32 NextKeptIndex = AnchorIndex + 1;
				for (INT32 CandidateIndex = AnchorIndex + 2; CandidateIndex < KeyCount; CandidateIndex++)
				{
					BOOL32 bSpanRedundant = TRUE;
					for (INT32 TestIndex = AnchorIndex + 1; TestIndex < CandidateIndex; TestIndex++)
					{
						if (!IsRedundant(InOutKeys[AnchorIndex], InOutKeys[TestIndex], InOutKeys[CandidateIndex]))
						{
							bSpanRedundant = FALSE;
							break;
						}
					}
					if (bSpanRedundant == FALSE)
					{
						break;
					}
					NextKeptIndex = CandidateIndex;
				}
				Reduced.Add(InOutKeys[NextKeptIndex]);
				AnchorIndex = NextKeptIndex;
			}
			const INT32 Removed = static_cast<INT32>(KeyCount - Reduced.Num());
			if (Removed > 0)
			{
				InOutKeys = Reduced;
			}
			return Removed;
		}

		FLOAT KeyAlpha(FLOAT InPreviousTime, FLOAT InTime, FLOAT InNextTime)
		{
			const FLOAT Span = InNextTime - InPreviousTime;
			return ((Span > 1.0e-6f) ? EMath::Clamp((InTime - InPreviousTime) / Span, 0.0f, 1.0f) : 0.0f);
		}

		PE_NODISCARD FLOAT QuaternionDot(const Quaternion& InA, const Quaternion& InB)
		{
			return ((InA.x * InB.x) + (InA.y * InB.y) + (InA.z * InB.z) + (InA.w * InB.w));
		}

		/*
		* Rotation keys need a path-preserving reduction: SLerp takes the shortest arc, so an
		* interior key is only redundant while the kept-to-next span stays bounded and the
		* quaternion dot product keeps that arc unambiguous. Collapsing a 180/360-degree turn
		* to its first and last keys otherwise turns opposite turn directions into the same
		* sampled motion. The tight dot tolerance bounds orientation error to ~0.05 degrees per
		* omitted key so small, slow rotations keep their shape.
		*/
		PE_NODISCARD BOOL32 RotationKeyRedundant(const EBoneAnimationCurve::TRotationKey& InPrevious
			, const EBoneAnimationCurve::TRotationKey& InCurrent
			, const EBoneAnimationCurve::TRotationKey& InNext)
		{
			constexpr FLOAT MinSpanDot = 0.75f; // Keep each slerp segment below ~83 degrees.
			constexpr FLOAT RedundantDot = 1.0f - 1.0e-7f;
			const Quaternion PreviousRotation = Quaternion::Normalize(InPrevious.Value);
			const Quaternion CurrentRotation = Quaternion::Normalize(InCurrent.Value);
			const Quaternion NextRotation = Quaternion::Normalize(InNext.Value);
			if (EMath::Abs(QuaternionDot(PreviousRotation, NextRotation)) <= MinSpanDot)
			{
				return FALSE;
			}
			const FLOAT Alpha = KeyAlpha(InPrevious.Time, InCurrent.Time, InNext.Time);
			const Quaternion ExpectedRotation = Quaternion::Normalize(
				Quaternion::SLerp(PreviousRotation, NextRotation, Alpha));
			return ((EMath::Abs(QuaternionDot(CurrentRotation, ExpectedRotation)) >= RedundantDot)
				? TRUE : FALSE);
		}

		INT32 ReduceRotationKeyArray(TArray<EBoneAnimationCurve::TRotationKey>& InOutKeys)
		{
			return ReduceKeyArray(InOutKeys, RotationKeyRedundant);
		}
	}

	}

	void EAnimationCompression::ReduceClipKeys(ESkeletonAnimationClip& InOutClip, FClipStats& OutStats)
	{
		OutStats.OriginalKeys = 0;
		OutStats.ReducedKeys = 0;
		auto CountKeys = [](const ESkeletonAnimationClip& InClip) -> INT32
		{
			INT32 Count = 0;
			for (INT32 CurveIndex = 0; CurveIndex < InClip.AnimationCurves.Num(); CurveIndex++)
			{
				Count += InClip.AnimationCurves[CurveIndex].PositionKeys.Num();
				Count += InClip.AnimationCurves[CurveIndex].RotationKeys.Num();
				Count += InClip.AnimationCurves[CurveIndex].ScalingKeys.Num();
			}
			for (INT32 CurveIndex = 0; CurveIndex < InClip.FloatCurves.Num(); CurveIndex++)
			{
				Count += InClip.FloatCurves[CurveIndex].Keys.Num();
			}
			return Count;
		};
		OutStats.OriginalKeys = CountKeys(InOutClip);

		for (INT32 CurveIndex = 0; CurveIndex < InOutClip.AnimationCurves.Num(); CurveIndex++)
		{
			EBoneAnimationCurve& Curve = InOutClip.AnimationCurves[CurveIndex];
			auto PositionRedundant = [](const EBoneAnimationCurve::TPositionKey& InPrevious
				, const EBoneAnimationCurve::TPositionKey& InCurrent
				, const EBoneAnimationCurve::TPositionKey& InNext) -> BOOL32
			{
				const FLOAT Alpha = KeyAlpha(InPrevious.Time, InCurrent.Time, InNext.Time);
				const Vector3 Expected = Vector3::Lerp(InPrevious.Value, InNext.Value, Alpha);
				return ((Vector3::DistanceSquare(Expected, InCurrent.Value) <= 1.0e-8f) ? TRUE : FALSE);
			};
			auto ScalingRedundant = PositionRedundant;
			ReduceKeyArray(Curve.PositionKeys, PositionRedundant);
			ReduceRotationKeyArray(Curve.RotationKeys);
			ReduceKeyArray(Curve.ScalingKeys, ScalingRedundant);
		}
		for (INT32 CurveIndex = 0; CurveIndex < InOutClip.FloatCurves.Num(); CurveIndex++)
		{
			EFloatAnimationCurve& Curve = InOutClip.FloatCurves[CurveIndex];
			auto KeyRedundant = [](const EFloatAnimationCurve::TKey& InPrevious
				, const EFloatAnimationCurve::TKey& InCurrent
				, const EFloatAnimationCurve::TKey& InNext) -> BOOL32
			{
				const FLOAT Alpha = KeyAlpha(InPrevious.Time, InCurrent.Time, InNext.Time);
				const FLOAT Expected = InPrevious.Value + ((InNext.Value - InPrevious.Value) * Alpha);
				return ((EMath::Abs(Expected - InCurrent.Value) <= 1.0e-6f) ? TRUE : FALSE);
			};
			ReduceKeyArray(Curve.Keys, KeyRedundant);
		}
		OutStats.ReducedKeys = CountKeys(InOutClip);
	}

	namespace
	{
		void MergeClipTags(ESkeletonAnimationClip& InOutClip, const TArray<EString>& InTags)
		{
			for (INT32 TagIndex = 0; TagIndex < InTags.Num(); TagIndex++)
			{
				if (InTags[TagIndex].Length() <= 0u)
				{
					continue;
				}
				BOOL32 bExists = FALSE;
				for (INT32 ExistingIndex = 0; ExistingIndex < InOutClip.Tags.Num(); ExistingIndex++)
				{
					if (InOutClip.Tags[ExistingIndex] == InTags[TagIndex])
					{
						bExists = TRUE;
						break;
					}
				}
				if (bExists == FALSE)
				{
					InOutClip.Tags.Add(InTags[TagIndex]);
				}
			}
		}

		/*
		* Float curves are authored next to the source as <asset>.curves.json. FBX does not
		* carry a portable named-float-curve channel through assimp, so the sidecar is the
		* authoring source; a missing sidecar simply leaves the clips without curves.
		*
		* Keys are authored in seconds and stored in the clip's tick space. Clip names are the
		* post-import names (a single-take asset names its clip after the asset).
		*/
		/*
		* AssetSources import options beyond the raw FBX: sync-marker curves, root translation
		* stripping and an import-time bone LOD. They run before reduction/compression so the
		* resulting PAsset is the single source of truth for the baked form.
		*/
		void ApplySyncMarkersFromSource(TArray<ESkeletonAnimationClip>& InOutClips
			, const EString& InMarkers, const EString& InAssetName)
		{
			if (InMarkers.Length() <= 0u)
			{
				return;
			}
			const EString Markers = InMarkers.Replace(EString(PE_TEXT(" ")), EString());
			INT32 AppliedCurveCount = 0;
			EString RemainingMarkers = Markers;
			while (RemainingMarkers.Length() > 0u)
			{
				const INT32 Semicolon = RemainingMarkers.Find(EString(PE_TEXT(";")));
				EString Group = ((Semicolon >= 0)
					? RemainingMarkers.Left(static_cast<UINT32>(Semicolon)) : RemainingMarkers);
				RemainingMarkers = ((Semicolon >= 0)
					? RemainingMarkers.Right(RemainingMarkers.Length() - static_cast<UINT32>(Semicolon) - 1u)
					: EString());
				const INT32 Colon = Group.Find(EString(PE_TEXT(":")));
				if ((Group.Length() <= 0u) || (Colon <= 0))
				{
					continue;
				}
				const EString CurveNameText = Group.Left(static_cast<UINT32>(Colon));
				const EName CurveName(CurveNameText);
				const EString Times = Group.Right(Group.Length() - static_cast<UINT32>(Colon) - 1u);
				TArray<FLOAT> MarkerTimes;
				EString RemainingTimes = Times;
				while (RemainingTimes.Length() > 0u)
				{
					const INT32 Comma = RemainingTimes.Find(EString(PE_TEXT(",")));
					const EString TimeText = ((Comma >= 0)
						? RemainingTimes.Left(static_cast<UINT32>(Comma)) : RemainingTimes);
					RemainingTimes = ((Comma >= 0)
						? RemainingTimes.Right(RemainingTimes.Length() - static_cast<UINT32>(Comma) - 1u)
						: EString());
					if (TimeText.Length() > 0u)
					{
						MarkerTimes.Add(static_cast<FLOAT>(TimeText.AtoF()));
					}
				}
				if ((CurveName.IsValid() == FALSE) || (MarkerTimes.Num() <= 0))
				{
					continue;
				}
				for (INT32 ClipIndex = 0; ClipIndex < InOutClips.Num(); ClipIndex++)
				{
					ESkeletonAnimationClip& Clip = InOutClips[ClipIndex];
					const FLOAT TicksPerSecond = ((Clip.TicksPerSecond > 1.0e-3f)
						? Clip.TicksPerSecond : EEngineSettings::ENGINE_ANIMATION_DEFAULT_TICKS_PER_SECOND);
					EFloatAnimationCurve Curve(CurveName);
					for (INT32 TimeIndex = 0; TimeIndex < MarkerTimes.Num(); TimeIndex++)
					{
						Curve.Keys.Add(EFloatAnimationCurve::TKey(MarkerTimes[TimeIndex] * TicksPerSecond, 1.0f));
					}
					Curve.Keys.Sort([](const EFloatAnimationCurve::TKey& InA
						, const EFloatAnimationCurve::TKey& InB) -> BOOL32
						{
							return ((InA.Time < InB.Time) ? TRUE : FALSE);
						});
					INT32 ExistingIndex = -1;
					for (INT32 CurveIndex = 0; CurveIndex < Clip.FloatCurves.Num(); CurveIndex++)
					{
						if (Clip.FloatCurves[CurveIndex].Name == CurveName)
						{
							ExistingIndex = CurveIndex;
							break;
						}
					}
					if (ExistingIndex >= 0)
					{
						Clip.FloatCurves[ExistingIndex] = Curve;
					}
					else
					{
						Clip.FloatCurves.Add(Curve);
					}
					AppliedCurveCount++;
				}
			}
			if (AppliedCurveCount > 0)
			{
				PE_LOG_LOG(EString(PE_TEXT("Animation import sync markers: ")) + InAssetName
					+ EString(PE_TEXT(" -> ")) + ToString(AppliedCurveCount) + EString(PE_TEXT(" curve(s).")));
			}
		}

		void StripRootTranslationFromClips(TArray<ESkeletonAnimationClip>& InOutClips
			, const EString& InRootBoneName, const EString& InAssetName)
		{
			if (InRootBoneName.Length() <= 0u)
			{
				PE_LOG_WARN(EString(PE_TEXT("Animation import strip root translation skipped (no root bone): "))
					+ InAssetName);
				return;
			}
			INT32 StrippedCurveCount = 0;
			for (INT32 ClipIndex = 0; ClipIndex < InOutClips.Num(); ClipIndex++)
			{
				ESkeletonAnimationClip& Clip = InOutClips[ClipIndex];
				for (INT32 CurveIndex = 0; CurveIndex < Clip.AnimationCurves.Num(); CurveIndex++)
				{
					EBoneAnimationCurve& Curve = Clip.AnimationCurves[CurveIndex];
					if (Curve.BoneName != InRootBoneName)
					{
						continue;
					}
					for (INT32 KeyIndex = 0; KeyIndex < Curve.PositionKeys.Num(); KeyIndex++)
					{
						Curve.PositionKeys[KeyIndex].Value = Vector3::Zero();
					}
					Curve.CompressedPositionKeys.Empty();
					StrippedCurveCount++;
				}
			}
			if (StrippedCurveCount > 0)
			{
				PE_LOG_LOG(EString(PE_TEXT("Animation import stripped root translation: ")) + InAssetName
					+ EString(PE_TEXT(" root='")) + InRootBoneName + EString(PE_TEXT("'.")));
			}
			else
			{
				PE_LOG_WARN(EString(PE_TEXT("Animation import strip root translation found no curve for root '"))
					+ InRootBoneName + EString(PE_TEXT("' in ")) + InAssetName);
			}
		}

		void ApplyImportBoneLOD(TArray<ESkeletonAnimationClip>& InOutClips, const ESkeleton* InSkeleton
			, INT32 InMaxDepth, const EString& InAssetName)
		{
			if ((InMaxDepth <= 0) || (!InSkeleton))
			{
				return;
			}
			const ESkeleton::EBonePart& Bones = InSkeleton->GetBonePart();
			TArray<INT32> BoneDepths;
			BoneDepths.SetNum(Bones.Num());
			for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
			{
				INT32 Depth = 0;
				INT32 Parent = Bones[BoneIndex].Parent;
				while ((Parent >= 0) && (Parent < Bones.Num()) && (Depth < Bones.Num()))
				{
					Depth++;
					Parent = Bones[Parent].Parent;
				}
				BoneDepths[BoneIndex] = Depth;
			}
			INT32 RemovedCurveCount = 0;
			for (INT32 ClipIndex = 0; ClipIndex < InOutClips.Num(); ClipIndex++)
			{
				ESkeletonAnimationClip& Clip = InOutClips[ClipIndex];
				for (INT32 CurveIndex = Clip.AnimationCurves.Num() - 1; CurveIndex >= 0; CurveIndex--)
				{
					const USHORT* BoneIndex = InSkeleton->GetBoneMapping().FindValueAsPtr(
						Clip.AnimationCurves[CurveIndex].BoneName);
					if ((!BoneIndex) || (*BoneIndex >= BoneDepths.Num())
						|| (BoneDepths[*BoneIndex] > InMaxDepth))
					{
						Clip.AnimationCurves.RemoveAt(CurveIndex);
						RemovedCurveCount++;
					}
				}
			}
			PE_LOG_LOG(EString(PE_TEXT("Animation import bone LOD: ")) + InAssetName
				+ EString(PE_TEXT(" depth=")) + ToString(InMaxDepth)
				+ EString(PE_TEXT(" removed=")) + ToString(RemovedCurveCount)
				+ EString(PE_TEXT(" curve(s).")));
		}

		EAnimationRootMotionTranslation ParseRootMotionTranslation(const EString& InText)
		{
			if (InText == EString(PE_TEXT("Full3D"))) { return EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_FULL3D; }
			if (InText == EString(PE_TEXT("GroundPlane"))) { return EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_GROUND_PLANE; }
			return EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_NONE;
		}

		EAnimationRootMotionRotation ParseRootMotionRotation(const EString& InText)
		{
			if (InText == EString(PE_TEXT("Full3D"))) { return EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_FULL3D; }
			if (InText == EString(PE_TEXT("Yaw"))) { return EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_YAW; }
			return EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_NONE;
		}

		/*
		* Authoring metadata next to an animation source: <source>.rootmotion.json. Each clip
		* entry declares the source bone and which motion channels belong to root motion; clips
		* absent from the sidecar remain root-motion disabled.
		*/
		void LoadRootMotionSidecar(const EString& InImportFullPathName
			, TArray<ESkeletonAnimationClip>& InOutClips)
		{
			EString BasePath;
			EString SourceExtension;
			if (!SplitByLastSign('.', InImportFullPathName, BasePath, SourceExtension))
			{
				return;
			}
			const EString SidecarPath = BasePath + EString(PE_TEXT(".rootmotion.json"));
			if (!EFileHelper::IsFileExists(SidecarPath))
			{
				return;
			}
			EString Text;
			if (!EFileHelper::ReadFileAsString(SidecarPath, Text))
			{
				PE_LOG_WARN(EString(PE_TEXT("Animation root motion sidecar could not be read: ")) + SidecarPath);
				return;
			}
			CJsonObject Root(*Text);
			if (!Root.IsValid())
			{
				PE_LOG_WARN(EString(PE_TEXT("Animation root motion sidecar is not a valid JSON object: ")) + SidecarPath);
				return;
			}
			TArray<CJsonObject*> ClipObjects;
			Root.GetObjectArrayField(PE_TEXT("Clips"), ClipObjects);
			FAnimationJsonArrayOwner ClipOwner(ClipObjects);
			INT32 LoadedCount = 0;
			for (INT32 ClipObjectIndex = 0; ClipObjectIndex < ClipObjects.Num(); ClipObjectIndex++)
			{
				CJsonObject* ClipObject = ClipObjects[ClipObjectIndex];
				if (!ClipObject)
				{
					continue;
				}
				EString ClipName;
				ClipObject->GetStringField(PE_TEXT("Name"), ClipName);
				ESkeletonAnimationClip* TargetClip = nullptr;
				for (INT32 ClipIndex = 0; ClipIndex < InOutClips.Num(); ClipIndex++)
				{
					if (InOutClips[ClipIndex].ClipName == ClipName)
					{
						TargetClip = &InOutClips[ClipIndex];
						break;
					}
				}
				if (!TargetClip)
				{
					PE_LOG_WARN(EString(PE_TEXT("Animation root motion sidecar names an unknown clip: ")) + ClipName
						+ EString(PE_TEXT(" (")) + SidecarPath + EString(PE_TEXT(")")));
					continue;
				}
				FAnimationRootMotionProfile Profile;
				ClipObject->GetStringField(PE_TEXT("SourceBone"), Profile.SourceBoneName);
				EString TranslationText;
				EString RotationText;
				ClipObject->GetStringField(PE_TEXT("Translation"), TranslationText);
				ClipObject->GetStringField(PE_TEXT("Rotation"), RotationText);
				Profile.TranslationMode = ParseRootMotionTranslation(TranslationText);
				Profile.RotationMode = ParseRootMotionRotation(RotationText);
				TArray<FLOAT> AxisValues;
				if (ClipObject->GetFloatArrayField(PE_TEXT("GroundAxis"), AxisValues) && (AxisValues.Num() >= 3))
				{
					Profile.GroundAxis = Vector3(AxisValues[0], AxisValues[1], AxisValues[2]);
				}
				ClipObject->GetFloatField(PE_TEXT("Scale"), Profile.Scale);
				if (Profile.Scale <= 0.0f)
				{
					Profile.Scale = 1.0f;
				}
				Profile.bEnabled = ((Profile.SourceBoneName.Length() > 0u)
					&& ((Profile.TranslationMode != EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_NONE)
						|| (Profile.RotationMode != EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_NONE))) ? TRUE : FALSE;
				TargetClip->RootMotion = Profile;
				if (Profile.bEnabled != FALSE)
				{
					LoadedCount++;
				}
			}
			if (LoadedCount > 0)
			{
				PE_LOG_LOG(EString(PE_TEXT("Animation root motion sidecar configured ")) + ToString(LoadedCount)
					+ EString(PE_TEXT(" clip(s).")));
			}
		}

		void LoadFloatCurveSidecar(const EString& InImportFullPathName
			, TArray<ESkeletonAnimationClip>& InOutClips)
		{
			EString BasePath;
			EString SourceExtension;
			if (!SplitByLastSign('.', InImportFullPathName, BasePath, SourceExtension))
			{
				return;
			}
			const EString SidecarPath = BasePath + EString(PE_TEXT(".curves.json"));
			if (!EFileHelper::IsFileExists(SidecarPath))
			{
				return;
			}
			EString Text;
			if (!EFileHelper::ReadFileAsString(SidecarPath, Text))
			{
				PE_LOG_WARN(EString(PE_TEXT("Animation curves sidecar could not be read: ")) + SidecarPath);
				return;
			}
			CJsonObject Root(*Text);
			if (!Root.IsValid())
			{
				PE_LOG_WARN(EString(PE_TEXT("Animation curves sidecar is not a valid JSON object: ")) + SidecarPath);
				return;
			}
			TArray<CJsonObject*> ClipObjects;
			Root.GetObjectArrayField(PE_TEXT("Clips"), ClipObjects);
			FAnimationJsonArrayOwner ClipOwner(ClipObjects);
			for (INT32 ClipObjectIndex = 0; ClipObjectIndex < ClipObjects.Num(); ClipObjectIndex++)
			{
				CJsonObject* ClipObject = ClipObjects[ClipObjectIndex];
				if (!ClipObject)
				{
					continue;
				}
				EString ClipName;
				ClipObject->GetStringField(PE_TEXT("Name"), ClipName);
				ESkeletonAnimationClip* TargetClip = nullptr;
				for (INT32 ClipIndex = 0; ClipIndex < InOutClips.Num(); ClipIndex++)
				{
					if (InOutClips[ClipIndex].ClipName == ClipName)
					{
						TargetClip = &InOutClips[ClipIndex];
						break;
					}
				}
				if (!TargetClip)
				{
					PE_LOG_WARN(EString(PE_TEXT("Animation curves sidecar names an unknown clip: ")) + ClipName
						+ EString(PE_TEXT(" (")) + SidecarPath + EString(PE_TEXT(")")));
					continue;
				}
				TArray<EString> SidecarTags;
				ClipObject->GetStringArrayField(PE_TEXT("Tags"), SidecarTags);
				MergeClipTags(*TargetClip, SidecarTags);

				TArray<CJsonObject*> CurveObjects;
				ClipObject->GetObjectArrayField(PE_TEXT("Curves"), CurveObjects);
				FAnimationJsonArrayOwner CurveOwner(CurveObjects);
				const FLOAT TicksPerSecond = ((TargetClip->TicksPerSecond > 1.0e-3f)
					? TargetClip->TicksPerSecond : EEngineSettings::ENGINE_ANIMATION_DEFAULT_TICKS_PER_SECOND);
				INT32 CurveCount = 0;
				for (INT32 CurveObjectIndex = 0; CurveObjectIndex < CurveObjects.Num(); CurveObjectIndex++)
				{
					CJsonObject* CurveObject = CurveObjects[CurveObjectIndex];
					if (!CurveObject)
					{
						continue;
					}
					EFloatAnimationCurve Curve;
					EString CurveNameText;
					CurveObject->GetStringField(PE_TEXT("Name"), CurveNameText);
					Curve.Name = EName(CurveNameText);
					TArray<CJsonObject*> KeyObjects;
					CurveObject->GetObjectArrayField(PE_TEXT("Keys"), KeyObjects);
					FAnimationJsonArrayOwner KeyOwner(KeyObjects);
					for (INT32 KeyObjectIndex = 0; KeyObjectIndex < KeyObjects.Num(); KeyObjectIndex++)
					{
						CJsonObject* KeyObject = KeyObjects[KeyObjectIndex];
						if (!KeyObject)
						{
							continue;
						}
						FLOAT TimeSeconds = 0.0f;
						FLOAT Value = 0.0f;
						KeyObject->GetFloatField(PE_TEXT("Time"), TimeSeconds);
						KeyObject->GetFloatField(PE_TEXT("Value"), Value);
						Curve.Keys.Add(EFloatAnimationCurve::TKey(TimeSeconds * TicksPerSecond, Value));
					}
					if (!Curve.IsValid())
					{
						continue;
					}
					Curve.Keys.Sort([](const EFloatAnimationCurve::TKey& InA
						, const EFloatAnimationCurve::TKey& InB) -> BOOL32
						{
							return ((InA.Time < InB.Time) ? TRUE : FALSE);
						});
					INT32 ExistingIndex = -1;
					for (INT32 Existing = 0; Existing < TargetClip->FloatCurves.Num(); Existing++)
					{
						if (TargetClip->FloatCurves[Existing].Name == Curve.Name)
						{
							ExistingIndex = Existing;
							break;
						}
					}
					if (ExistingIndex >= 0)
					{
						TargetClip->FloatCurves[ExistingIndex] = Curve;
					}
					else
					{
						TargetClip->FloatCurves.Add(Curve);
					}
					CurveCount++;
				}
				if (CurveCount > 0)
				{
					PE_LOG_LOG(EString(PE_TEXT("Animation curves sidecar loaded ")) + ToString(CurveCount)
						+ EString(PE_TEXT(" curve(s) for clip '")) + ClipName + EString(PE_TEXT("'.")));
				}
			}
		}
	}

	BOOL32 EAnimationManager::ImportSkeletonAnimation(const EString& InAssetName, const EString& InImportFullPathName, const EString& InSavePath
		, const EString& InSkeletonName, const EString& InRootBoneName, const EString& InClipName
		, BOOL32 bInReduceKeys, BOOL32 bInQuantizeKeys, const TArray<EString>& InTags
		, INT32 InQuantizeBits, BOOL32 bInStripRootTranslation, INT32 InImportBoneLODDepth
		, const EString& InSyncMarkers)
	{
		EString TempFullPathName(InSavePath);
		TempFullPathName = TempFullPathName + InAssetName + EEngineSettings::ENGINE_ASSET_NAME_TYPE;
		if ((InImportFullPathName.Length() < 3u) || (TempFullPathName.Length() < 10u))
		{
#if ENGINE_EDITOR_ONLY
			{
				EString ErrorData("Error file path for skeleton animation importer (import file path : ");
				ErrorData = ErrorData + InImportFullPathName + ", save assset path : " + TempFullPathName + ").";
				PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorData));
			}
#endif
			return FALSE;
		}
		EString ImportPathName; EString ImportFileType;
		if (!(SplitByLastSign('.', InImportFullPathName, ImportPathName, ImportFileType)))
		{
#if ENGINE_EDITOR_ONLY
			{
				EString ErrorData("Error file path for skeleton animation importer (import file path : ");
				ErrorData = ErrorData + InImportFullPathName + ", save assset path : " + TempFullPathName + ").";
				PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorData));
			}
#endif
			return FALSE;
		}
		//TODO Check import type(like fbx, ab...).
		if (ImportPathName.Length() <= 3u)
		{
#if ENGINE_EDITOR_ONLY
			{
				EString ErrorData("Error file path for skeleton animation importer (import file path : ");
				ErrorData = ErrorData + InImportFullPathName + ", save assset path : " + TempFullPathName + ").";
				PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorData));
			}
#endif
			return FALSE;
		}
		EString UsedSkeletonAnimation;
		if (InAssetName.Length() < 2u)
		{
			UsedSkeletonAnimation = EEngineSettings::ENGINE_DEFAULT_NAME;
		}
		else
		{
			UsedSkeletonAnimation = InAssetName;
		}
		ESkeletonAnimation AssimpSkeletonAnimation(UsedSkeletonAnimation);
		AssimpSkeletonAnimation.SetSkeletonName(InSkeletonName);
		AssimpSkeletonAnimation.SetRootBoneName(InRootBoneName);
		CAssimpManager* AssimpManager = CAssimpManager::GetManagerSingleton();
		TArray<ESkeletonAnimationClip> AssimpSkeletonAnimationClips;
		if ((AssimpManager->ReadSkeletonAnimationFile(InImportFullPathName, AssimpSkeletonAnimationClips)) != (CAssimpManager::CReadFileStateType::ASSIMP_READ_FILE_STATE_SUCCEED))
		{
#if ENGINE_EDITOR_ONLY
			{
				EString ErrorData("Assimp importer can not load skeleton animation file from path (import file path : ");
				ErrorData = ErrorData + InImportFullPathName + ", save assset path : " + TempFullPathName + ").";
				PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorData));
			}
#endif
			return FALSE;
		}
		// The identity is based on the raw source take, before the single-take rename. Two
		// per-clip assets that select the same take therefore share it, and a reimport keeps
		// it even when the output asset name changes.
		TArray<EString> RawClipNames;
		TMap<EString, INT32> RawNameCounts;
		for (UINT32 i = 0u, n = AssimpSkeletonAnimationClips.Num(); i < n; i++)
		{
			const EString& RawName = AssimpSkeletonAnimationClips[i].ClipName;
			RawClipNames.Add(RawName);
			INT32 Count = 0;
			RawNameCounts.FindValue(RawName, Count);
			RawNameCounts[RawName] = Count + 1;
		}
		TMap<EString, INT32> RawNameSeen;
		for (UINT32 i = 0u, n = AssimpSkeletonAnimationClips.Num(); i < n; i++)
		{
			const EString& RawName = RawClipNames[i];
			INT32 Count = 0;
			RawNameCounts.FindValue(RawName, Count);
			INT32 Seen = 0;
			RawNameSeen.FindValue(RawName, Seen);
			EString IdentityName = RawName;
			if (Count > 1)
			{
				IdentityName += EString(PE_TEXT("#")) + ToString(Seen);
			}
			RawNameSeen[RawName] = Seen + 1;
			AssimpSkeletonAnimationClips[i].ClipId = EAnimationCompression::ComputeClipId(InImportFullPathName, IdentityName);
		}
		/*
		* FBX exporters commonly name the animation track after the file ("Unreal Take",
		* "Take 001") or give every take the same name. A single-take asset is named after the
		* asset so state machines, graphs and blend spaces do not reference several clips that
		* all read "Unreal Take". Multi-take assets keep their authored names; only empty or
		* duplicate names get an asset/index fallback.
		*/
		if (AssimpSkeletonAnimationClips.Num() == 1u)
		{
			AssimpSkeletonAnimationClips[0].ClipName = UsedSkeletonAnimation;
		}
		else
		{
			TMap<EString, INT32> UsedClipNames;
			for (UINT32 i = 0u, n = AssimpSkeletonAnimationClips.Num(); i < n; i++)
			{
				EString& ClipName = AssimpSkeletonAnimationClips[i].ClipName;
				if ((ClipName.Length() <= 0u) || (UsedClipNames.ContainsKey(ClipName)))
				{
					EString Candidate = UsedSkeletonAnimation + EString("_") + ToString(i);
					INT32 Suffix = 1;
					while (UsedClipNames.ContainsKey(Candidate))
					{
						Candidate = UsedSkeletonAnimation + EString("_") + ToString(i)
							+ EString("_") + ToString(Suffix++);
					}
					ClipName = Candidate;
				}
				UsedClipNames.Add(ClipName, static_cast<INT32>(i));
			}
		}
		LoadFloatCurveSidecar(InImportFullPathName, AssimpSkeletonAnimationClips);
		LoadRootMotionSidecar(InImportFullPathName, AssimpSkeletonAnimationClips);
		if (InClipName.Length() > 0u)
		{
			INT32 SelectedIndex = -1;
			for (UINT32 i = 0u, n = AssimpSkeletonAnimationClips.Num(); i < n; i++)
			{
				const BOOL32 bNameMatches = (AssimpSkeletonAnimationClips[i].ClipName == InClipName) ? TRUE : FALSE;
				const BOOL32 bRawNameMatches = ((i < static_cast<UINT32>(RawClipNames.Num()))
					&& (RawClipNames[i] == InClipName)) ? TRUE : FALSE;
				if ((bNameMatches != FALSE) || (bRawNameMatches != FALSE))
				{
					SelectedIndex = static_cast<INT32>(i);
					break;
				}
			}
			if (SelectedIndex < 0)
			{
				EString AvailableClips;
				for (UINT32 i = 0u, n = AssimpSkeletonAnimationClips.Num(); i < n; i++)
				{
					AvailableClips += ((i > 0u) ? EString(PE_TEXT(", ")) : EString());
					AvailableClips += AssimpSkeletonAnimationClips[i].ClipName;
				}
				PE_LOG_ERROR(EString(PE_TEXT("Animation import clip not found: '")) + InClipName
					+ EString(PE_TEXT("' in ")) + InImportFullPathName + EString(PE_TEXT(" (available: "))
					+ AvailableClips + EString(PE_TEXT(").")));
				return FALSE;
			}
			TArray<ESkeletonAnimationClip> SelectedClips;
			SelectedClips.Add(AssimpSkeletonAnimationClips[SelectedIndex]);
			AssimpSkeletonAnimationClips = SelectedClips;
			PE_LOG_LOG(EString(PE_TEXT("Animation import selected clip '")) + InClipName
				+ EString(PE_TEXT("' for asset ")) + InAssetName + EString(PE_TEXT(".")));
		}
		ApplySyncMarkersFromSource(AssimpSkeletonAnimationClips, InSyncMarkers, InAssetName);
		if (bInStripRootTranslation != FALSE)
		{
			StripRootTranslationFromClips(AssimpSkeletonAnimationClips, InRootBoneName, InAssetName);
		}
		if (InImportBoneLODDepth > 0)
		{
			const ESkeletonAsset* SkeletonAsset = nullptr;
			if ((InSkeletonName.Length() > 0u)
				&& (ESkeletonAssetManager::GetManagerSingleton()->LoadSkeletonAsset(
					EBaseSettings::ENGINE_SKELETON_PATH, InSkeletonName, SkeletonAsset, TRUE))
				&& (SkeletonAsset) && (SkeletonAsset->GetStoragedResource()))
			{
				ApplyImportBoneLOD(AssimpSkeletonAnimationClips, SkeletonAsset->GetStoragedResource()
					, InImportBoneLODDepth, InAssetName);
			}
			else
			{
				PE_LOG_WARN(EString(PE_TEXT("Animation import bone LOD skipped (skeleton missing): "))
					+ InAssetName + EString(PE_TEXT(" skeleton='")) + InSkeletonName + EString(PE_TEXT("'.")));
			}
		}
		AssimpSkeletonAnimation.SetQuantizeBits(InQuantizeBits);
		INT32 OriginalKeyCount = 0;
		INT32 ReducedKeyCount = 0;
		const EAnimationKeyStorageType KeyStorage = ((bInQuantizeKeys != FALSE)
			? ANIMATION_KEY_STORAGE_PACKED : ANIMATION_KEY_STORAGE_FLOAT);
		for (UINT32 i = 0u, n = AssimpSkeletonAnimationClips.Num(); i < n; i++)
		{
			MergeClipTags(AssimpSkeletonAnimationClips[i], InTags);
			AssimpSkeletonAnimationClips[i].KeyStorage = KeyStorage;
			if (bInReduceKeys != FALSE)
			{
				EAnimationCompression::FClipStats Stats;
				EAnimationCompression::ReduceClipKeys(AssimpSkeletonAnimationClips[i], Stats);
				OriginalKeyCount += Stats.OriginalKeys;
				ReducedKeyCount += Stats.ReducedKeys;
			}
			AssimpSkeletonAnimation.AddAnimationClip(AssimpSkeletonAnimationClips[i]);
		}
		if (ReducedKeyCount < OriginalKeyCount)
		{
			PE_LOG_LOG(EString(PE_TEXT("Animation import key reduction: ")) + ToString(OriginalKeyCount)
				+ EString(PE_TEXT(" -> ")) + ToString(ReducedKeyCount) + EString(PE_TEXT(" keys.")));
		}
		return (SaveSkeletonAnimationResource(InSavePath, InAssetName, (&(AssimpSkeletonAnimation))));
	}

	BOOL32 EAnimationManager::MergeAnimationAssets(const EString& InNewAssetName
		, const TArray<EString>& InSourceAssetNames, EString& OutError)
	{
		OutError = EString();
		if ((InNewAssetName.Length() <= 0u) || (InSourceAssetNames.Num() <= 0))
		{
			OutError = EString("Merged animation asset needs a name and at least one source.");
			return FALSE;
		}
		const ESkeletonAnimationAsset* ExistingAsset = nullptr;
		if (LoadSkeletonAnimationAsset(EBaseSettings::ENGINE_ANIMATION_PATH, InNewAssetName, ExistingAsset, TRUE))
		{
			return TRUE;
		}

		ESkeletonAnimation* Merged = new ESkeletonAnimation(InNewAssetName);
		TMap<EString, INT32> UsedClipNames;
		BOOL32 bHasSource = FALSE;
		for (INT32 SourceIndex = 0; SourceIndex < InSourceAssetNames.Num(); SourceIndex++)
		{
			const EString& SourceName = InSourceAssetNames[SourceIndex];
			const ESkeletonAnimationAsset* SourceAsset = nullptr;
			BOOL32 bLoaded = LoadSkeletonAnimationAsset(EBaseSettings::ENGINE_ANIMATION_PATH, SourceName, SourceAsset, TRUE);
			if (!bLoaded)
			{
				FAssetImportSource ImportSource;
				if (EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::ANIMATION, SourceName, ImportSource))
				{
					const EString JsonPath = ImportSource.ImportPath + ImportSource.ImportName
						+ EString(PE_TEXT(".")) + ImportSource.ImportFileType;
					if (ImportSkeletonAnimation(SourceName, JsonPath, EBaseSettings::ENGINE_ANIMATION_PATH
						, ImportSource.SkeletonName, ImportSource.RootBoneName, ImportSource.ClipName
						, ImportSource.bReduceAnimationKeys, ImportSource.bQuantizeAnimationKeys
						, ImportSource.Tags, ImportSource.QuantizeBits, ImportSource.bStripRootTranslation
						, ImportSource.ImportBoneLODDepth, ImportSource.SyncMarkers))
					{
						bLoaded = LoadSkeletonAnimationAsset(EBaseSettings::ENGINE_ANIMATION_PATH, SourceName, SourceAsset, TRUE);
					}
				}
			}
			if ((!bLoaded) || (!SourceAsset) || (!SourceAsset->GetStoragedResource()))
			{
				OutError = EString("Merged animation source could not be loaded: ") + SourceName;
				delete Merged;
				return FALSE;
			}
			const ESkeletonAnimation* Source = SourceAsset->GetStoragedResource();
			if (!bHasSource)
			{
				Merged->SetSkeletonName(Source->GetSkeletonName());
				Merged->SetRootBoneName(Source->GetRootBoneName());
				bHasSource = TRUE;
			}
			for (INT32 ClipIndex = 0; ClipIndex < Source->GetAnimationClipNum(); ClipIndex++)
			{
				const ESkeletonAnimationClip* SourceClip = Source->GetAnimationClip(ClipIndex);
				if (!SourceClip)
				{
					continue;
				}
				ESkeletonAnimationClip Clip = *SourceClip;
				if (UsedClipNames.ContainsKey(Clip.ClipName))
				{
					EString Candidate = SourceName + EString("_") + Clip.ClipName;
					INT32 Suffix = 1;
					while (UsedClipNames.ContainsKey(Candidate))
					{
						Candidate = SourceName + EString("_") + Clip.ClipName
							+ EString("_") + ToString(Suffix++);
					}
					Clip.ClipName = Candidate;
				}
				UsedClipNames.Add(Clip.ClipName, ClipIndex);
				Merged->AddAnimationClip(Clip);
			}
		}
		if (UsedClipNames.Num() <= 0)
		{
			OutError = EString("Merged animation asset has no clips.");
			delete Merged;
			return FALSE;
		}
		if (!SaveSkeletonAnimationResource(EBaseSettings::ENGINE_ANIMATION_PATH, InNewAssetName, Merged))
		{
			OutError = EString("Merged animation asset could not be saved: ") + InNewAssetName;
			delete Merged;
			return FALSE;
		}
		delete Merged;

		const ESkeletonAnimationAsset* MergedAsset = nullptr;
		if (!LoadSkeletonAnimationAsset(EBaseSettings::ENGINE_ANIMATION_PATH, InNewAssetName, MergedAsset, TRUE))
		{
			OutError = EString("Merged animation asset could not be loaded after saving: ") + InNewAssetName;
			return FALSE;
		}
		return TRUE;
	}

	BOOL32 EAnimationManager::SaveGeneratedSkeletonAnimation(const EString& InAssetName
		, ESkeletonAnimation* InResource, BOOL32 bInOverwrite
		, const ESkeletonAnimationAsset*& OutAsset, EString& OutError)
	{
		OutAsset = nullptr;
		OutError = EString();
		if (!InResource)
		{
			OutError = EString("Generated animation resource is null.");
			return FALSE;
		}
		if (InAssetName.Length() <= 0u)
		{
			delete InResource;
			OutError = EString("Generated animation asset needs a name.");
			return FALSE;
		}
		if (!InResource->IsResourceValid())
		{
			delete InResource;
			OutError = EString("Generated animation resource is invalid.");
			return FALSE;
		}

		const EString FullPathName = MakeAssetFullPathName(EBaseSettings::ENGINE_ANIMATION_PATH, InAssetName);
		const BOOL32 bCached = (SkeletonAnimationAssetManager.Find(FullPathName) != nullptr) ? TRUE : FALSE;
		const BOOL32 bFileExists = EFileHelper::IsFileExists(FullPathName);
		if (((bCached != FALSE) || (bFileExists != FALSE)) && (bInOverwrite == FALSE))
		{
			delete InResource;
			OutError = EString("Animation asset already exists: ") + InAssetName;
			return FALSE;
		}
		if (!SaveSkeletonAnimationResource(EBaseSettings::ENGINE_ANIMATION_PATH, InAssetName, InResource))
		{
			delete InResource;
			OutError = EString("Generated animation asset could not be saved: ") + InAssetName;
			return FALSE;
		}
		// The PAsset owns the serialized copy; the in-memory resource was only the bake output.
		delete InResource;

		if (bCached != FALSE)
		{
			return ReloadSkeletonAnimationAsset(EBaseSettings::ENGINE_ANIMATION_PATH, InAssetName
				, OutAsset, OutError);
		}
		if (!LoadSkeletonAnimationAsset(EBaseSettings::ENGINE_ANIMATION_PATH, InAssetName, OutAsset, TRUE))
		{
			OutError = EString("Generated animation asset could not be loaded after saving: ") + InAssetName;
			return FALSE;
		}
		return TRUE;
	}
#endif
	namespace
	{
		PE_CONSTEXPR_STATIC FLOAT	COMPRESSED_ROTATION_RANGE = 0.70710678118f;
		PE_CONSTEXPR_STATIC UINT32	COMPRESSED_TIME_MAX = 65535u;

		UINT32 QuantizeBitsMaxValue(INT32 InQuantizeBits)
		{
			const INT32 Bits = EMath::Clamp(InQuantizeBits, 4, 16);
			return ((1u << Bits) - 1u);
		}

		UINT16 QuantizeUnit(FLOAT InValue, FLOAT InMin, FLOAT InMax, UINT32 InMaxValue)
		{
			const FLOAT Span = InMax - InMin;
			if (Span <= 1.0e-8f)
			{
				return 0u;
			}
			const FLOAT Normalized = EMath::Clamp((InValue - InMin) / Span, 0.0f, 1.0f);
			const UINT32 MaxValue = EMath::Max(InMaxValue, 1u);
			const UINT32 Quantized = static_cast<UINT32>(EMath::Clamp(
				EMath::RoundToInt32(Normalized * static_cast<FLOAT>(MaxValue))
				, 0, static_cast<INT32>(MaxValue)));
			return static_cast<UINT16>((Quantized * COMPRESSED_TIME_MAX) / MaxValue);
		}

		FLOAT DequantizeUnit(UINT16 InValue, FLOAT InMin, FLOAT InMax)
		{
			const FLOAT Alpha = static_cast<FLOAT>(InValue) / static_cast<FLOAT>(COMPRESSED_TIME_MAX);
			return (InMin + ((InMax - InMin) * Alpha));
		}

		UINT16 QuantizeTime(FLOAT InTime, FLOAT InDuration, UINT32 InMaxValue)
		{
			if ((InDuration <= 1.0e-6f) || (InTime <= 0.0f))
			{
				return 0u;
			}
			const UINT32 MaxValue = EMath::Max(InMaxValue, 1u);
			if (InTime >= InDuration)
			{
				return static_cast<UINT16>(COMPRESSED_TIME_MAX);
			}
			const FLOAT Normalized = EMath::Clamp(InTime / InDuration, 0.0f, 1.0f);
			const UINT32 Quantized = static_cast<UINT32>(EMath::Clamp(
				EMath::RoundToInt32(Normalized * static_cast<FLOAT>(MaxValue))
				, 0, static_cast<INT32>(MaxValue)));
			return static_cast<UINT16>((Quantized * COMPRESSED_TIME_MAX) / MaxValue);
		}

		FLOAT DequantizeTime(UINT16 InTime, FLOAT InDuration)
		{
			return (InDuration * (static_cast<FLOAT>(InTime) / static_cast<FLOAT>(COMPRESSED_TIME_MAX)));
		}

		UINT16 QuantizeRotationComponent(FLOAT InValue, UINT32 InMaxValue)
		{
			const FLOAT Normalized = EMath::Clamp(InValue / COMPRESSED_ROTATION_RANGE, -1.0f, 1.0f);
			const INT32 MaxValue = static_cast<INT32>(EMath::Max(InMaxValue / 2u, 1u));
			const INT32 Quantized = EMath::Clamp(EMath::RoundToInt32(Normalized * static_cast<FLOAT>(MaxValue))
				, -MaxValue, MaxValue);
			return static_cast<UINT16>(static_cast<INT16>((Quantized * 32767) / MaxValue));
		}

		FLOAT DequantizeRotationComponent(UINT16 InValue)
		{
			return (static_cast<FLOAT>(static_cast<INT16>(InValue)) * (COMPRESSED_ROTATION_RANGE / 32767.0f));
		}

		void CompressVectorTrack(const TArray<ETimeKey<Vector3, FLOAT>>& InKeys, FLOAT InDuration
			, TArray<EBoneAnimationCurve::FCompressedVectorKey>& OutKeys, Vector3& OutMin, Vector3& OutMax
			, UINT32 InMaxValue)
		{
			OutMin = Vector3(0.0f);
			OutMax = Vector3(0.0f);
			if (InKeys.Num() <= 0)
			{
				return;
			}
			OutMin = InKeys[0].Value;
			OutMax = InKeys[0].Value;
			for (INT32 KeyIndex = 1; KeyIndex < InKeys.Num(); KeyIndex++)
			{
				const Vector3& Value = InKeys[KeyIndex].Value;
				OutMin.x = EMath::Min(OutMin.x, Value.x);
				OutMin.y = EMath::Min(OutMin.y, Value.y);
				OutMin.z = EMath::Min(OutMin.z, Value.z);
				OutMax.x = EMath::Max(OutMax.x, Value.x);
				OutMax.y = EMath::Max(OutMax.y, Value.y);
				OutMax.z = EMath::Max(OutMax.z, Value.z);
			}
			for (INT32 KeyIndex = 0; KeyIndex < InKeys.Num(); KeyIndex++)
			{
				EBoneAnimationCurve::FCompressedVectorKey Key;
				Key.Time = QuantizeTime(InKeys[KeyIndex].Time, InDuration, InMaxValue);
				Key.X = QuantizeUnit(InKeys[KeyIndex].Value.x, OutMin.x, OutMax.x, InMaxValue);
				Key.Y = QuantizeUnit(InKeys[KeyIndex].Value.y, OutMin.y, OutMax.y, InMaxValue);
				Key.Z = QuantizeUnit(InKeys[KeyIndex].Value.z, OutMin.z, OutMax.z, InMaxValue);
				OutKeys.Add(Key);
			}
		}

		void DecompressVectorTrack(const TArray<EBoneAnimationCurve::FCompressedVectorKey>& InKeys
			, const Vector3& InMin, const Vector3& InMax, FLOAT InDuration
			, TArray<ETimeKey<Vector3, FLOAT>>& OutKeys)
		{
			for (INT32 KeyIndex = 0; KeyIndex < InKeys.Num(); KeyIndex++)
			{
				const EBoneAnimationCurve::FCompressedVectorKey& Key = InKeys[KeyIndex];
				const Vector3 Value(DequantizeUnit(Key.X, InMin.x, InMax.x)
					, DequantizeUnit(Key.Y, InMin.y, InMax.y)
					, DequantizeUnit(Key.Z, InMin.z, InMax.z));
				OutKeys.Add(ETimeKey<Vector3, FLOAT>(DequantizeTime(Key.Time, InDuration), Value));
			}
		}

		void CompressRotationTrack(const TArray<ETimeKey<Quaternion, FLOAT>>& InKeys, FLOAT InDuration
			, TArray<EBoneAnimationCurve::FCompressedRotationKey>& OutKeys, UINT32 InMaxValue)
		{
			for (INT32 KeyIndex = 0; KeyIndex < InKeys.Num(); KeyIndex++)
			{
				Quaternion Value = InKeys[KeyIndex].Value;
				const FLOAT LengthSquared = (Value.x * Value.x) + (Value.y * Value.y)
					+ (Value.z * Value.z) + (Value.w * Value.w);
				if (LengthSquared <= 1.0e-12f)
				{
					Value = Quaternion::Identity();
				}
				else
				{
					Value = Quaternion::Normalize(Value);
				}
				FLOAT Components[4] = { Value.x, Value.y, Value.z, Value.w };
				UINT16 LargestComponent = 0u;
				FLOAT LargestAbs = EMath::Abs(Components[0]);
				for (UINT16 ComponentIndex = 1u; ComponentIndex < 4u; ComponentIndex++)
				{
					const FLOAT Candidate = EMath::Abs(Components[ComponentIndex]);
					if (Candidate > LargestAbs)
					{
						LargestAbs = Candidate;
						LargestComponent = ComponentIndex;
					}
				}
				// Smallest-three stores the omitted component as non-negative; folding the sign
				// into the whole quaternion changes nothing after a rotation.
				if (Components[LargestComponent] < 0.0f)
				{
					for (INT32 ComponentIndex = 0; ComponentIndex < 4; ComponentIndex++)
					{
						Components[ComponentIndex] = -Components[ComponentIndex];
					}
				}
				EBoneAnimationCurve::FCompressedRotationKey Key;
				Key.Time = QuantizeTime(InKeys[KeyIndex].Time, InDuration, InMaxValue);
				Key.LargestComponent = LargestComponent;
				UINT16* Stored[3] = { &Key.X, &Key.Y, &Key.Z };
				INT32 StoredIndex = 0;
				for (INT32 ComponentIndex = 0; ComponentIndex < 4; ComponentIndex++)
				{
					if (ComponentIndex == static_cast<INT32>(LargestComponent))
					{
						continue;
					}
					*(Stored[StoredIndex++]) = QuantizeRotationComponent(Components[ComponentIndex], InMaxValue);
				}
				OutKeys.Add(Key);
			}
		}

		Quaternion DecompressRotationKey(const EBoneAnimationCurve::FCompressedRotationKey& InKey)
		{
			if (InKey.LargestComponent > 3u)
			{
				return Quaternion::Identity();
			}
			FLOAT Components[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
			const UINT16 Stored[3] = { InKey.X, InKey.Y, InKey.Z };
			INT32 StoredIndex = 0;
			FLOAT StoredLengthSquared = 0.0f;
			for (INT32 ComponentIndex = 0; ComponentIndex < 4; ComponentIndex++)
			{
				if (ComponentIndex == static_cast<INT32>(InKey.LargestComponent))
				{
					continue;
				}
				Components[ComponentIndex] = DequantizeRotationComponent(Stored[StoredIndex++]);
				StoredLengthSquared += Components[ComponentIndex] * Components[ComponentIndex];
			}
			Components[InKey.LargestComponent] = EMath::Sqrt(EMath::Max(0.0f, 1.0f - StoredLengthSquared));
			return Quaternion::Normalize(Quaternion(Components[0], Components[1], Components[2], Components[3]));
		}

		template <typename TKeyType>
		void FindCompressedInterval(const TArray<TKeyType>& InKeys, FLOAT InKeyTime, FLOAT InDuration
			, INT32& OutLowIndex, INT32& OutHighIndex, FLOAT& OutAlpha)
		{
			if (InKeys.Num() <= 0)
			{
				OutLowIndex = OutHighIndex = -1;
				OutAlpha = 0.0f;
				return;
			}
			if (InKeys.Num() == 1)
			{
				OutLowIndex = OutHighIndex = 0;
				OutAlpha = 0.0f;
				return;
			}
			const UINT16 TargetTime = QuantizeTime(InKeyTime, InDuration, COMPRESSED_TIME_MAX);
			if (TargetTime <= InKeys[0].Time)
			{
				OutLowIndex = OutHighIndex = 0;
				OutAlpha = 0.0f;
				return;
			}
			if (TargetTime >= InKeys[InKeys.Num() - 1].Time)
			{
				OutLowIndex = OutHighIndex = InKeys.Num() - 1;
				OutAlpha = 0.0f;
				return;
			}
			INT32 LowIndex = 0;
			INT32 HighIndex = InKeys.Num() - 1;
			while ((LowIndex + 1) < HighIndex)
			{
				const INT32 MidIndex = (LowIndex + HighIndex) / 2;
				if (InKeys[MidIndex].Time <= TargetTime)
				{
					LowIndex = MidIndex;
				}
				else
				{
					HighIndex = MidIndex;
				}
			}
			const FLOAT CurrentTime = DequantizeTime(InKeys[LowIndex].Time, InDuration);
			const FLOAT NextTime = DequantizeTime(InKeys[HighIndex].Time, InDuration);
			const FLOAT Span = NextTime - CurrentTime;
			OutLowIndex = LowIndex;
			OutHighIndex = HighIndex;
			OutAlpha = ((Span > 1.0e-6f) ? EMath::Clamp((InKeyTime - CurrentTime) / Span, 0.0f, 1.0f) : 0.0f);
		}

		BOOL32 SampleCompressedVector(const TArray<EBoneAnimationCurve::FCompressedVectorKey>& InKeys
			, const Vector3& InMin, const Vector3& InMax, FLOAT InKeyTime, FLOAT InDuration, Vector3& OutValue)
		{
			INT32 LowIndex = -1;
			INT32 HighIndex = -1;
			FLOAT Alpha = 0.0f;
			FindCompressedInterval(InKeys, InKeyTime, InDuration, LowIndex, HighIndex, Alpha);
			if (LowIndex < 0)
			{
				return FALSE;
			}
			auto Decode = [&InMin, &InMax](const EBoneAnimationCurve::FCompressedVectorKey& InKey) -> Vector3
			{
				return Vector3(DequantizeUnit(InKey.X, InMin.x, InMax.x)
					, DequantizeUnit(InKey.Y, InMin.y, InMax.y)
					, DequantizeUnit(InKey.Z, InMin.z, InMax.z));
			};
			if (LowIndex == HighIndex)
			{
				OutValue = Decode(InKeys[LowIndex]);
			}
			else
			{
				OutValue = Vector3::Lerp(Decode(InKeys[LowIndex]), Decode(InKeys[HighIndex]), Alpha);
			}
			return TRUE;
		}

		BOOL32 SampleCompressedRotation(const TArray<EBoneAnimationCurve::FCompressedRotationKey>& InKeys
			, FLOAT InKeyTime, FLOAT InDuration, Quaternion& OutValue)
		{
			INT32 LowIndex = -1;
			INT32 HighIndex = -1;
			FLOAT Alpha = 0.0f;
			FindCompressedInterval(InKeys, InKeyTime, InDuration, LowIndex, HighIndex, Alpha);
			if (LowIndex < 0)
			{
				return FALSE;
			}
			if (LowIndex == HighIndex)
			{
				OutValue = DecompressRotationKey(InKeys[LowIndex]);
			}
			else
			{
				OutValue = Quaternion::SLerp(DecompressRotationKey(InKeys[LowIndex])
					, DecompressRotationKey(InKeys[HighIndex]), Alpha);
			}
			return TRUE;
		}
	}

	UINT64 EAnimationCompression::ComputeClipId(const EString& InSourcePath, const EString& InRawClipName)
	{
		UINT64 Hash = 14695981039346656037ull;
		auto HashText = [&Hash](const EString& InText) -> void
		{
			const CHAR* Data = *InText;
			while (*Data != '\0')
			{
				Hash ^= static_cast<UINT64>(static_cast<UINT8>(*Data));
				Hash *= 1099511628211ull;
				Data++;
			}
		};
		// Keep the identity machine-independent by hashing the project-relative source path.
		// The raw import path is absolute and would change when the checkout moves.
		EString StablePath = InSourcePath.Replace(EString(PE_TEXT("\\")), EString(PE_TEXT("/")));
		const EString AssetRoot = EString(EBaseSettings::ENGINE_ASSET_DIRECTORY)
			.Replace(EString(PE_TEXT("\\")), EString(PE_TEXT("/")));
		if ((AssetRoot.Length() > 0u) && (StablePath.Length() > AssetRoot.Length())
			&& (StablePath.Left(AssetRoot.Length()) == AssetRoot))
		{
			StablePath = StablePath.Right(StablePath.Length() - AssetRoot.Length());
		}
		HashText(StablePath);
		HashText(EString(PE_TEXT("::")));
		HashText(InRawClipName);
		return Hash;
	}

	void EAnimationCompression::CompressCurve(const EBoneAnimationCurve& InCurve, FLOAT InDurationTicks
		, EBoneAnimationCurve& OutCurve, INT32 InQuantizeBits)
	{
		OutCurve.ClearCompressedKeys();
		OutCurve.BoneName = InCurve.BoneName;
		OutCurve.PreState = InCurve.PreState;
		OutCurve.PostState = InCurve.PostState;
		if ((InCurve.PositionKeys.Num() <= 0) && (InCurve.RotationKeys.Num() <= 0)
			&& (InCurve.ScalingKeys.Num() <= 0) && (InCurve.HasCompressedKeys() != FALSE))
		{
			// Already packed (a runtime-loaded clip saved back): copy instead of compressing
			// empty float tracks.
			OutCurve.CopyCompressedFromOtherCurve(InCurve);
			return;
		}
		const UINT32 MaxValue = QuantizeBitsMaxValue(InQuantizeBits);
		CompressVectorTrack(InCurve.PositionKeys, InDurationTicks, OutCurve.CompressedPositionKeys
			, OutCurve.PositionRangeMin, OutCurve.PositionRangeMax, MaxValue);
		CompressRotationTrack(InCurve.RotationKeys, InDurationTicks, OutCurve.CompressedRotationKeys, MaxValue);
		CompressVectorTrack(InCurve.ScalingKeys, InDurationTicks, OutCurve.CompressedScalingKeys
			, OutCurve.ScalingRangeMin, OutCurve.ScalingRangeMax, MaxValue);
	}

	void EAnimationCompression::DecompressCurve(EBoneAnimationCurve& InOutCurve, FLOAT InDurationTicks
		, BOOL32 bClearCompressed)
	{
		if (InOutCurve.CompressedPositionKeys.Num() > 0)
		{
			InOutCurve.PositionKeys.Empty();
			DecompressVectorTrack(InOutCurve.CompressedPositionKeys, InOutCurve.PositionRangeMin
				, InOutCurve.PositionRangeMax, InDurationTicks, InOutCurve.PositionKeys);
		}
		if (InOutCurve.CompressedRotationKeys.Num() > 0)
		{
			InOutCurve.RotationKeys.Empty();
			for (INT32 KeyIndex = 0; KeyIndex < InOutCurve.CompressedRotationKeys.Num(); KeyIndex++)
			{
				const EBoneAnimationCurve::FCompressedRotationKey& Key = InOutCurve.CompressedRotationKeys[KeyIndex];
				InOutCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(
					DequantizeTime(Key.Time, InDurationTicks), DecompressRotationKey(Key)));
			}
		}
		if (InOutCurve.CompressedScalingKeys.Num() > 0)
		{
			InOutCurve.ScalingKeys.Empty();
			DecompressVectorTrack(InOutCurve.CompressedScalingKeys, InOutCurve.ScalingRangeMin
				, InOutCurve.ScalingRangeMax, InDurationTicks, InOutCurve.ScalingKeys);
		}
		if (bClearCompressed != FALSE)
		{
			InOutCurve.ClearCompressedKeys();
		}
	}

	void EAnimationCompression::DecompressClip(ESkeletonAnimationClip& InOutClip, BOOL32 bClearCompressed)
	{
		for (INT32 CurveIndex = 0; CurveIndex < InOutClip.AnimationCurves.Num(); CurveIndex++)
		{
			DecompressCurve(InOutClip.AnimationCurves[CurveIndex], InOutClip.Duration, bClearCompressed);
		}
	}

	BOOL32 EAnimationCompression::SampleCurve(const EBoneAnimationCurve& InCurve, FLOAT InKeyTime
		, FLOAT InDuration, EBoneTransform& OutTransform)
	{
		BOOL32 bSampled = FALSE;
		if (InCurve.CompressedPositionKeys.Num() > 0)
		{
			bSampled = SampleCompressedVector(InCurve.CompressedPositionKeys, InCurve.PositionRangeMin
				, InCurve.PositionRangeMax, InKeyTime, InDuration, OutTransform.Position) ? TRUE : bSampled;
		}
		else
		{
			auto VectorLerp = [](const Vector3& InValue0, const Vector3& InValue1, FLOAT InAlpha) -> Vector3
			{
				return Vector3::Lerp(InValue0, InValue1, InAlpha);
			};
			bSampled = EAnimationSampler::SampleKey(InKeyTime, InCurve.PositionKeys
				, OutTransform.Position, VectorLerp) ? TRUE : bSampled;
		}
		if (InCurve.CompressedRotationKeys.Num() > 0)
		{
			bSampled = SampleCompressedRotation(InCurve.CompressedRotationKeys, InKeyTime
				, InDuration, OutTransform.Rotation) ? TRUE : bSampled;
		}
		else
		{
			auto QuaternionLerp = [](const Quaternion& InValue0, const Quaternion& InValue1, FLOAT InAlpha) -> Quaternion
			{
				return Quaternion::SLerp(InValue0, InValue1, InAlpha);
			};
			bSampled = EAnimationSampler::SampleKey(InKeyTime, InCurve.RotationKeys
				, OutTransform.Rotation, QuaternionLerp) ? TRUE : bSampled;
		}
		if (InCurve.CompressedScalingKeys.Num() > 0)
		{
			bSampled = SampleCompressedVector(InCurve.CompressedScalingKeys, InCurve.ScalingRangeMin
				, InCurve.ScalingRangeMax, InKeyTime, InDuration, OutTransform.Scaling) ? TRUE : bSampled;
		}
		else
		{
			auto VectorLerp = [](const Vector3& InValue0, const Vector3& InValue1, FLOAT InAlpha) -> Vector3
			{
				return Vector3::Lerp(InValue0, InValue1, InAlpha);
			};
			bSampled = EAnimationSampler::SampleKey(InKeyTime, InCurve.ScalingKeys
				, OutTransform.Scaling, VectorLerp) ? TRUE : bSampled;
		}
		return bSampled;
	}

	UINT32 EAnimationCompression::GetCompressedCurveBytes(const EBoneAnimationCurve& InCurve)
	{
		UINT32 Result = 0u;
		// Every curve carries the two vector ranges and all three key counts, even when a
		// track is empty; that keeps the loader a fixed sequence instead of a per-track flag.
		Result += sizeof(Vector3) * 4u;
		Result += sizeof(UINT32) * 3u;
		Result += sizeof(EBoneAnimationCurve::FCompressedVectorKey) * InCurve.CompressedPositionKeys.Num<UINT32>();
		Result += sizeof(EBoneAnimationCurve::FCompressedRotationKey) * InCurve.CompressedRotationKeys.Num<UINT32>();
		Result += sizeof(EBoneAnimationCurve::FCompressedVectorKey) * InCurve.CompressedScalingKeys.Num<UINT32>();
		return Result;
	}

	FAnimationAssetLease::FAnimationAssetLease(EAnimationManager* InManager
		, const ESkeletonAnimationAsset* InAsset)
		: Manager(InManager), Asset(InAsset)
	{
	}

	FAnimationAssetLease::~FAnimationAssetLease()
	{
		Reset();
	}

	FAnimationAssetLease::FAnimationAssetLease(FAnimationAssetLease&& Other) noexcept
		: Manager(Other.Manager), Asset(Other.Asset)
	{
		Other.Manager = nullptr;
		Other.Asset = nullptr;
	}

	FAnimationAssetLease& FAnimationAssetLease::operator=(FAnimationAssetLease&& Other) noexcept
	{
		if (this != &Other)
		{
			Reset();
			Manager = Other.Manager;
			Asset = Other.Asset;
			Other.Manager = nullptr;
			Other.Asset = nullptr;
		}
		return (*this);
	}

	const ESkeletonAnimationAsset* FAnimationAssetLease::GetAsset() const
	{
		return Asset;
	}

	void FAnimationAssetLease::Reset()
	{
		if (Manager && Asset)
		{
			Manager->ReleaseSkeletonAnimationAssetLease(Asset);
		}
		Manager = nullptr;
		Asset = nullptr;
	}

	BOOL32 EAnimationManager::LoadSkeletonAnimationAsset(const EString& InLoadPath, const EString& InLoadName
		, const ESkeletonAnimationAsset*& OutSkeletonAnimationAsset, const BOOL32 bTryLoad)
	{
		if (!LoadSkeletonAnimationAssetInternal(InLoadPath, InLoadName, OutSkeletonAnimationAsset, bTryLoad))
		{
#if ENGINE_EDITOR_ONLY
			// Generated animation PAssets are disposable. When a file is missing or carries
			// an older format version, editor sessions rebuild it from the source entry once
			// instead of leaving every caller to fail with a missing asset.
			FAssetImportSource ImportSource;
			if (EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::ANIMATION, InLoadName, ImportSource))
			{
				EString ImportFullPath = ImportSource.ImportPath + ImportSource.ImportName
					+ EString(PE_TEXT(".")) + ImportSource.ImportFileType;
				if (!ImportSkeletonAnimation(InLoadName, ImportFullPath, InLoadPath
					, ImportSource.SkeletonName, ImportSource.RootBoneName, ImportSource.ClipName
					, ImportSource.bReduceAnimationKeys, ImportSource.bQuantizeAnimationKeys
					, ImportSource.Tags, ImportSource.QuantizeBits, ImportSource.bStripRootTranslation
					, ImportSource.ImportBoneLODDepth, ImportSource.SyncMarkers))
				{
					return FALSE;
				}
				if (!LoadSkeletonAnimationAssetInternal(InLoadPath, InLoadName, OutSkeletonAnimationAsset, bTryLoad))
				{
					return FALSE;
				}
			}
			else
			{
				return FALSE;
			}
#else
			return FALSE;
#endif
		}
		PinAsset(OutSkeletonAnimationAsset);
		return TRUE;
	}

#if ENGINE_EDITOR_ONLY
	static BOOL32 IsAnimationFileNewer(const EString& InCandidatePath, const std::filesystem::file_time_type& InCacheTime)
	{
		std::error_code ErrorCode;
		if (!EFileHelper::IsFileExists(InCandidatePath))
		{
			return FALSE;
		}
		const std::filesystem::file_time_type CandidateTime =
			std::filesystem::last_write_time(std::filesystem::path(*InCandidatePath), ErrorCode);
		return ((!ErrorCode) && (CandidateTime > InCacheTime)) ? TRUE : FALSE;
	}

	static BOOL32 IsAnimationSourceNewerThanCache(const EString& InLoadPath, const EString& InLoadName
		, const EString& InImportFullPathName)
	{
		const EString CachePath = InLoadPath + InLoadName + EEngineSettings::ENGINE_ASSET_NAME_TYPE;
		if (!EFileHelper::IsFileExists(CachePath))
		{
			return FALSE;
		}
		std::error_code ErrorCode;
		const std::filesystem::file_time_type CacheTime =
			std::filesystem::last_write_time(std::filesystem::path(*CachePath), ErrorCode);
		if (ErrorCode)
		{
			return FALSE;
		}
		if (IsAnimationFileNewer(InImportFullPathName, CacheTime))
		{
			return TRUE;
		}
		const INT32 DotIndex = InImportFullPathName.LastIndex();
		if (DotIndex > 0)
		{
			const EString BasePath = InImportFullPathName.Left(static_cast<UINT32>(DotIndex));
			if (IsAnimationFileNewer(BasePath + EString(PE_TEXT(".rootmotion.json")), CacheTime)
				|| IsAnimationFileNewer(BasePath + EString(PE_TEXT(".curves.json")), CacheTime))
			{
				return TRUE;
			}
		}
		return FALSE;
	}
#endif

	BOOL32 EAnimationManager::LoadSkeletonAnimationAssetInternal(const EString& InLoadPath, const EString& InLoadName
		, const ESkeletonAnimationAsset*& OutSkeletonAnimationAsset, const BOOL32 bTryLoad)
	{
		EString TempFullPathName(InLoadPath);
		TempFullPathName = TempFullPathName + InLoadName + EEngineSettings::ENGINE_ASSET_NAME_TYPE;
#if ENGINE_EDITOR_ONLY
		if (SkeletonAnimationAssetManager.Find(TempFullPathName))
		{
			FAssetImportSource ImportSource;
			if (EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::ANIMATION, InLoadName, ImportSource))
			{
				const EString ImportFullPath = ImportSource.ImportPath + ImportSource.ImportName
					+ EString(PE_TEXT(".")) + ImportSource.ImportFileType;
				if (IsAnimationSourceNewerThanCache(InLoadPath, InLoadName, ImportFullPath))
				{
					if (ImportSkeletonAnimation(InLoadName, ImportFullPath, InLoadPath
						, ImportSource.SkeletonName, ImportSource.RootBoneName, ImportSource.ClipName
						, ImportSource.bReduceAnimationKeys, ImportSource.bQuantizeAnimationKeys
						, ImportSource.Tags, ImportSource.QuantizeBits, ImportSource.bStripRootTranslation
						, ImportSource.ImportBoneLODDepth, ImportSource.SyncMarkers))
					{
						ESkeletonAnimationAsset* OldAsset = SkeletonAnimationAssetManager.Detach(TempFullPathName);
						SkeletonAnimationAssetManager.RetireDetached(OldAsset);
					}
				}
			}
		}
#endif
		ESkeletonAnimationAsset* ResultAsset = SkeletonAnimationAssetManager.Find(TempFullPathName);
		if (ResultAsset)
		{
			OutSkeletonAnimationAsset = ResultAsset;
			return TRUE;
		}
		ResultAsset = LoadSkeletonAnimationAsset(InLoadPath, InLoadName, bTryLoad);
		if (!ResultAsset)
		{
			return FALSE;
		}
		if (!ResultAsset->InitResource())
		{
			delete ResultAsset;
			return FALSE;
		}
		if (SkeletonAnimationAssetManager.Add(TempFullPathName, ResultAsset, TRUE) == 0u)
		{
#if ENGINE_EDITOR_ONLY
			{
				EString ErrorInfo = EString("Pixel shader path = [") + TempFullPathName + "] add into manager list failed.";
				PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorInfo));
			}
#endif
			delete ResultAsset;
			return FALSE;
		}
		AssignPublishSerial(ResultAsset);
		OutSkeletonAnimationAsset = ResultAsset;
		return TRUE;
	}
	BOOL32 EAnimationManager::AcquireSkeletonAnimationAsset(const EString& InLoadPath, const EString& InLoadName
		, const ESkeletonAnimationAsset*& OutSkeletonAnimationAsset
		, TUniquePtr<FAnimationAssetLease>& OutLease, const BOOL32 bTryLoad)
	{
		OutSkeletonAnimationAsset = nullptr;
		OutLease.reset();
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);
		{
			// Keep the cache lookup and the refcount bump under one lock: TrimUnused can
			// otherwise remove and release the entry between them.
			EScopedLock Lock(StreamedMutex);
			if (ESkeletonAnimationAsset* Existing = SkeletonAnimationAssetManager.Find(FullPathName))
			{
				OutSkeletonAnimationAsset = Existing;
				INT32* RefCount = StreamedRefCounts.FindValueAsPtr(Existing);
				if (!RefCount)
				{
					// Loaded through the normal path: pinned, not evictable.
					return TRUE;
				}
				*RefCount += 1;
				OutLease = TUniquePtr<FAnimationAssetLease>(new FAnimationAssetLease(this, Existing));
				return TRUE;
			}
		}
		const ESkeletonAnimationAsset* LoadedAsset = nullptr;
		if (!LoadSkeletonAnimationAssetInternal(InLoadPath, InLoadName, LoadedAsset, bTryLoad)
			|| (!LoadedAsset))
		{
			return FALSE;
		}
		{
			EScopedLock Lock(StreamedMutex);
			StreamedRefCounts.Add(LoadedAsset, 1);
		}
		OutSkeletonAnimationAsset = LoadedAsset;
		OutLease = TUniquePtr<FAnimationAssetLease>(new FAnimationAssetLease(this, LoadedAsset));
		return TRUE;
	}

	BOOL32 EAnimationManager::AcquireSkeletonAnimationLeaseByResource(const ESkeletonAnimationAsset* InAsset
		, TUniquePtr<TAssetLease<ESkeletonAnimationAsset, EAnimationManager>>& OutLease)
	{
		OutLease.reset();
		if (!InAsset)
		{
			return FALSE;
		}
		TArray<ESkeletonAnimationAsset*> Assets;
		SkeletonAnimationAssetManager.GenerateValueArray(Assets);
		TArray<ESkeletonAnimationAsset*> RetiredAssets;
		SkeletonAnimationAssetManager.GenerateRetiredValueArray(RetiredAssets);
		for (INT32 RetiredIndex = 0; RetiredIndex < RetiredAssets.Num(); RetiredIndex++)
		{
			Assets.Add(RetiredAssets[RetiredIndex]);
		}
		for (INT32 Index = 0; Index < Assets.Num(); Index++)
		{
			ESkeletonAnimationAsset* Asset = Assets[Index];
			if ((Asset == InAsset) && (SkeletonAnimationAssetManager.RetainAsset(Asset)))
			{
				OutLease.reset(new TAssetLease<ESkeletonAnimationAsset, EAnimationManager>(this, Asset));
				return TRUE;
			}
		}
		return FALSE;
	}

	void EAnimationManager::ReleaseAssetRetain(ESkeletonAnimationAsset* InAsset)
	{
		SkeletonAnimationAssetManager.ReleaseAssetRetain(InAsset);
	}

	void EAnimationManager::AddAnimationAssetHolder(const ESkeletonAnimation* InAnimation)
	{
		if (!InAnimation)
		{
			return;
		}
		EScopedLock Lock(StreamedMutex);
		INT32* Count = AssetHolderCounts.FindValueAsPtr(InAnimation);
		if (Count)
		{
			*Count += 1;
		}
		else
		{
			AssetHolderCounts.Add(InAnimation, 1);
		}
	}

	void EAnimationManager::RemoveAnimationAssetHolder(const ESkeletonAnimation* InAnimation)
	{
		if (!InAnimation)
		{
			return;
		}
		EScopedLock Lock(StreamedMutex);
		INT32* Count = AssetHolderCounts.FindValueAsPtr(InAnimation);
		if (!Count)
		{
			return;
		}
		*Count -= 1;
		if (*Count <= 0)
		{
			AssetHolderCounts.Remove(InAnimation);
		}
	}

	void EAnimationManager::TrimRetiredAnimationAssets()
	{
		TArray<ESkeletonAnimationAsset*> RetiredAssets;
		SkeletonAnimationAssetManager.GenerateRetiredValueArray(RetiredAssets);
		if (RetiredAssets.Num() <= 0)
		{
			return;
		}
		// Bound the per-frame work so a large reload does not release everything in one hitch.
		PE_CONSTEXPR_STATIC UINT32 MaxReleasesPerFrame = 4u;
		UINT32 ReleasedNum = 0u;
		for (INT32 Index = 0; (Index < RetiredAssets.Num()) && (ReleasedNum < MaxReleasesPerFrame); Index++)
		{
			ESkeletonAnimationAsset* Asset = RetiredAssets[Index];
			if (!Asset)
			{
				continue;
			}
			BOOL32 bReferenced = FALSE;
			{
				EScopedLock Lock(StreamedMutex);
				const INT32* HolderCount = AssetHolderCounts.FindValueAsPtr(Asset->GetStoragedResource());
				const INT32* StreamedCount = StreamedRefCounts.FindValueAsPtr(Asset);
				bReferenced = (((HolderCount) && (*HolderCount > 0))
					|| ((StreamedCount) && (*StreamedCount > 0))
					|| (SkeletonAnimationAssetManager.GetAssetRetainCount(Asset) > 0)) ? TRUE : FALSE;
			}
			if ((bReferenced == FALSE)
				&& (SkeletonAnimationAssetManager.ReleaseRetiredAsset(Asset) != FALSE))
			{
				ReleasedNum++;
			}
		}
	}

	void EAnimationManager::TrimUnusedAnimationAssets()
	{
		TArray<const ESkeletonAnimationAsset*> Candidates;
		{
			EScopedLock Lock(StreamedMutex);
			for (TMap<const ESkeletonAnimationAsset*, INT32>::TIterator It = StreamedRefCounts.Begin()
				; It != StreamedRefCounts.End(); ++It)
			{
				if (It->second <= 0)
				{
					Candidates.Add(It->first);
				}
			}
		}
		for (INT32 Index = 0; Index < Candidates.Num(); Index++)
		{
			const ESkeletonAnimationAsset* Asset = Candidates[Index];
			if (!Asset)
			{
				continue;
			}
			bool bStillUnused = false;
			{
				EScopedLock Lock(StreamedMutex);
				const INT32* RefCount = StreamedRefCounts.FindValueAsPtr(Asset);
				bStillUnused = ((RefCount) && (*RefCount <= 0));
			}
			if ((!bStillUnused) || (SkeletonAnimationAssetManager.GetAssetRetainCount(Asset) > 0))
			{
				continue;
			}
			const EString FullPathName = MakeAssetFullPathName(Asset->GetAssetPath(), Asset->GetAssetName());
			if (SkeletonAnimationAssetManager.Find(FullPathName) == Asset)
			{
				SkeletonAnimationAssetManager.Remove(FullPathName);
			}
			EScopedLock Lock(StreamedMutex);
			StreamedRefCounts.Remove(Asset);
		}
	}

	void EAnimationManager::PinAsset(const ESkeletonAnimationAsset* InAsset)
	{
		if (!InAsset)
		{
			return;
		}
		EScopedLock Lock(StreamedMutex);
		StreamedRefCounts.Remove(InAsset);
	}

	void EAnimationManager::UntrackStreamedAsset(const ESkeletonAnimationAsset* InAsset)
	{
		if (!InAsset)
		{
			return;
		}
		EScopedLock Lock(StreamedMutex);
		StreamedRefCounts.Remove(InAsset);
	}

	void EAnimationManager::ReleaseSkeletonAnimationAssetLease(const ESkeletonAnimationAsset* InAsset)
	{
		if (!InAsset)
		{
			return;
		}
		EScopedLock Lock(StreamedMutex);
		INT32* RefCount = StreamedRefCounts.FindValueAsPtr(InAsset);
		if (RefCount)
		{
			*RefCount = EMath::Max(*RefCount - 1, 0);
		}
	}

	BOOL32 EAnimationManager::ReloadSkeletonAnimationAsset(const EString& InLoadPath, const EString& InLoadName
		, const ESkeletonAnimationAsset*& OutSkeletonAnimationAsset, EString& OutError)
	{
		OutSkeletonAnimationAsset = nullptr;
		OutError = EString();
		EString TempFullPathName(InLoadPath);
		TempFullPathName = TempFullPathName + InLoadName + EEngineSettings::ENGINE_ASSET_NAME_TYPE;

		ESkeletonAnimationAsset* FreshAsset = LoadSkeletonAnimationAsset(InLoadPath, InLoadName, FALSE);
		if (!FreshAsset)
		{
			OutError = EString(PE_TEXT("Failed to load animation asset from disk: ")) + TempFullPathName;
			return FALSE;
		}
		if (!FreshAsset->InitResource())
		{
			delete FreshAsset;
			OutError = EString(PE_TEXT("Animation asset has no valid resource: ")) + TempFullPathName;
			return FALSE;
		}

		ESkeletonAnimationAsset* OldAsset = SkeletonAnimationAssetManager.Detach(TempFullPathName);
		if (SkeletonAnimationAssetManager.Add(TempFullPathName, FreshAsset, FALSE) == 0u)
		{
			// Put the old entry back if the swap could not be published. Retire it only when
			// even that fails, so the pointer a live instance holds never dangles.
			if (OldAsset && (SkeletonAnimationAssetManager.Add(TempFullPathName, OldAsset, FALSE) == 0u))
			{
				SkeletonAnimationAssetManager.RetireDetached(OldAsset);
			}
			delete FreshAsset;
			OutError = EString(PE_TEXT("Failed to publish reloaded animation asset: ")) + TempFullPathName;
			return FALSE;
		}
		AssignPublishSerial(FreshAsset);
		UntrackStreamedAsset(OldAsset);
		PinAsset(FreshAsset);
		SkeletonAnimationAssetManager.RetireDetached(OldAsset);
		OutSkeletonAnimationAsset = FreshAsset;
		return TRUE;
	}
	BOOL32 EAnimationManager::RequireLoadSkeletonAnimationAsset(const EString& InLoadPath, const EString& InLoadName
		, const ESkeletonAnimationAsset*& OutSkeletonAnimationAsset
		, const FAssetImportSource* InImportSource
		, EAssetLoadCompleteType InOnLoadComplete)
	{
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);
		if (ESkeletonAnimationAsset* LoadedAsset = SkeletonAnimationAssetManager.Find(FullPathName))
		{
			PinAsset(LoadedAsset);
			OutSkeletonAnimationAsset = LoadedAsset;
			return TRUE;
		}
		OutSkeletonAnimationAsset = nullptr;
		// The import source is copied into the request: a request outlives the frame that made
		// it, so it may not read the caller's strings.
		FAssetImportSource ImportSource;
		if (InImportSource)
		{
			ImportSource = *InImportSource;
		}
#if ENGINE_EDITOR_ONLY
		if (!ImportSource.IsValid())
		{
			(void)EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::ANIMATION, InLoadName, ImportSource);
		}
#endif
		EAssetLoadManager::GetManagerSingleton()->RequestLoad(
			MakeAssetLoadRequestKey(PE_TEXT("SkeletonAnimation"), FullPathName),
			[InLoadPath, InLoadName, ImportSource]() -> BOOL32
			{
				const ESkeletonAnimationAsset* LoadedAsset = nullptr;
				if (ImportSource.IsValid())
				{
					// The editor form: load, and when the PAsset is not on disk yet, import from
					// the raw source and load again. Both halves run here, on the load thread.
					TryLoadSkeletonAnimation(InLoadPath, InLoadName, LoadedAsset, &ImportSource);
				}
				else
				{
					EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(InLoadPath, InLoadName, LoadedAsset);
				}
				return ((LoadedAsset != nullptr) ? TRUE : FALSE);
			},
			static_cast<EAssetLoadCompleteType&&>(InOnLoadComplete));
		return FALSE;
	}
	BOOL32 EAnimationManager::SaveSkeletonAnimationAsset(const ESkeletonAnimationAsset* InSkeletonAnimationAsset, EString& OutError)
	{
		OutError = EString();
		if (!InSkeletonAnimationAsset)
		{
			OutError = EString(PE_TEXT("Cannot save a null skeleton animation asset."));
			return FALSE;
		}
		const ESkeletonAnimation* SavedResource = InSkeletonAnimationAsset->GetStoragedResource();
		if ((!SavedResource) || (!(SavedResource->IsResourceValid())))
		{
			OutError = EString(PE_TEXT("Skeleton animation asset has no valid resource."));
			return FALSE;
		}
		if (!SaveSkeletonAnimationResource(InSkeletonAnimationAsset->GetAssetPath()
			, InSkeletonAnimationAsset->GetAssetName(), SavedResource))
		{
			OutError = EString(PE_TEXT("Failed to write skeleton animation asset: "))
				+ InSkeletonAnimationAsset->GetAssetPath() + InSkeletonAnimationAsset->GetAssetName();
			return FALSE;
		}
		return TRUE;
	}

	void EAnimationManager::GetLoadedAssets(TArray<const ESkeletonAnimationAsset*>& OutAssets)
	{
		OutAssets.Empty();
		TArray<ESkeletonAnimationAsset*> LoadedAssets;
		SkeletonAnimationAssetManager.GenerateValueArray(LoadedAssets);
		for (INT32 AssetIndex = 0; AssetIndex < LoadedAssets.Num(); AssetIndex++)
		{
			if (LoadedAssets[AssetIndex])
			{
				OutAssets.Add(LoadedAssets[AssetIndex]);
			}
		}
	}

	BOOL32 EAnimationManager::ApplySkeletonAnimationAsset(const ESkeletonAnimationAsset* InAsset
		, const TArray<TArray<FAnimNotifyEvent>>& InNotifies
		, const ESkeletonAnimationAsset*& OutAsset, EString& OutError)
	{
		return BuildAndPublishSkeletonAnimationAsset(InAsset, InNotifies, nullptr, nullptr, nullptr, FALSE, OutAsset, OutError);
	}

	BOOL32 EAnimationManager::ApplySkeletonAnimationAsset(const ESkeletonAnimationAsset* InAsset
		, const TArray<TArray<FAnimNotifyEvent>>& InNotifies
		, const TArray<TArray<EFloatAnimationCurve>>* InFloatCurves
		, const ESkeletonAnimationAsset*& OutAsset, EString& OutError)
	{
		return BuildAndPublishSkeletonAnimationAsset(InAsset, InNotifies, nullptr, InFloatCurves, nullptr, FALSE, OutAsset, OutError);
	}

	BOOL32 EAnimationManager::SaveSkeletonAnimationAssetCopyOnWrite(const ESkeletonAnimationAsset* InAsset
		, const TArray<TArray<FAnimNotifyEvent>>& InNotifies
		, const ESkeletonAnimationAsset*& OutAsset, EString& OutError)
	{
		return BuildAndPublishSkeletonAnimationAsset(InAsset, InNotifies, nullptr, nullptr, nullptr, TRUE, OutAsset, OutError);
	}

	BOOL32 EAnimationManager::SaveSkeletonAnimationAssetCopyOnWrite(const ESkeletonAnimationAsset* InAsset
		, const TArray<TArray<FAnimNotifyEvent>>& InNotifies
		, const TArray<TArray<EFloatAnimationCurve>>* InFloatCurves
		, const ESkeletonAnimationAsset*& OutAsset, EString& OutError)
	{
		return BuildAndPublishSkeletonAnimationAsset(InAsset, InNotifies, nullptr, InFloatCurves, nullptr, TRUE, OutAsset, OutError);
	}

	BOOL32 EAnimationManager::ApplySkeletonAnimationAsset(const ESkeletonAnimationAsset* InAsset
		, const TArray<TArray<FAnimNotifyEvent>>& InNotifies
		, const TArray<TArray<EString>>* InTags
		, const TArray<TArray<EFloatAnimationCurve>>* InFloatCurves
		, const ESkeletonAnimationAsset*& OutAsset, EString& OutError)
	{
		return BuildAndPublishSkeletonAnimationAsset(InAsset, InNotifies, InTags, InFloatCurves, nullptr
			, FALSE, OutAsset, OutError);
	}

	BOOL32 EAnimationManager::ApplySkeletonAnimationAsset(const ESkeletonAnimationAsset* InAsset
		, const TArray<TArray<FAnimNotifyEvent>>& InNotifies
		, const TArray<TArray<EString>>* InTags
		, const TArray<TArray<EFloatAnimationCurve>>* InFloatCurves
		, const TArray<FAnimationRootMotionProfile>* InRootMotions
		, const ESkeletonAnimationAsset*& OutAsset, EString& OutError)
	{
		return BuildAndPublishSkeletonAnimationAsset(InAsset, InNotifies, InTags, InFloatCurves
			, InRootMotions, FALSE, OutAsset, OutError);
	}

	BOOL32 EAnimationManager::SaveSkeletonAnimationAssetCopyOnWrite(const ESkeletonAnimationAsset* InAsset
		, const TArray<TArray<FAnimNotifyEvent>>& InNotifies
		, const TArray<TArray<EString>>* InTags
		, const TArray<TArray<EFloatAnimationCurve>>* InFloatCurves
		, const ESkeletonAnimationAsset*& OutAsset, EString& OutError)
	{
		return BuildAndPublishSkeletonAnimationAsset(InAsset, InNotifies, InTags, InFloatCurves, nullptr
			, TRUE, OutAsset, OutError);
	}

	BOOL32 EAnimationManager::SaveSkeletonAnimationAssetCopyOnWrite(const ESkeletonAnimationAsset* InAsset
		, const TArray<TArray<FAnimNotifyEvent>>& InNotifies
		, const TArray<TArray<EString>>* InTags
		, const TArray<TArray<EFloatAnimationCurve>>* InFloatCurves
		, const TArray<FAnimationRootMotionProfile>* InRootMotions
		, const ESkeletonAnimationAsset*& OutAsset, EString& OutError)
	{
		return BuildAndPublishSkeletonAnimationAsset(InAsset, InNotifies, InTags, InFloatCurves
			, InRootMotions, TRUE, OutAsset, OutError);
	}

	BOOL32 EAnimationManager::BuildAndPublishSkeletonAnimationAsset(const ESkeletonAnimationAsset* InAsset
		, const TArray<TArray<FAnimNotifyEvent>>& InNotifies
		, const TArray<TArray<EString>>* InTags
		, const TArray<TArray<EFloatAnimationCurve>>* InFloatCurves
		, const TArray<FAnimationRootMotionProfile>* InRootMotions, BOOL32 bInSaveToDisk
		, const ESkeletonAnimationAsset*& OutAsset, EString& OutError)
	{
		OutAsset = nullptr;
		OutError = EString();
		if (!InAsset)
		{
			OutError = EString("Null animation asset.");
			return FALSE;
		}
		const ESkeletonAnimation* SourceResource = InAsset->GetStoragedResource();
		if (!SourceResource)
		{
			OutError = EString("Animation asset has no resource.");
			return FALSE;
		}
		if (InNotifies.Num() != SourceResource->GetAnimationClipNum())
		{
			OutError = EString("Notify draft clip count does not match the animation asset.");
			return FALSE;
		}
		if ((InFloatCurves) && (InFloatCurves->Num() != SourceResource->GetAnimationClipNum()))
		{
			OutError = EString("Float-curve draft clip count does not match the animation asset.");
			return FALSE;
		}
		if ((InTags) && (InTags->Num() != SourceResource->GetAnimationClipNum()))
		{
			OutError = EString("Tag draft clip count does not match the animation asset.");
			return FALSE;
		}
		if ((InRootMotions) && (InRootMotions->Num() != SourceResource->GetAnimationClipNum()))
		{
			OutError = EString("Root-motion draft clip count does not match the animation asset.");
			return FALSE;
		}

		// Deep-copy the resource so the published asset owns its curves while live instances
		// keep the previous object pointer until they rebind.
		ESkeletonAnimation* NewResource = new ESkeletonAnimation(SourceResource->GetAnimationName());
		NewResource->SetSkeletonName(SourceResource->GetSkeletonName());
		NewResource->SetRootBoneName(SourceResource->GetRootBoneName());
		NewResource->AnimationClips = SourceResource->GetAnimationClips();
		for (INT32 ClipIndex = 0; ClipIndex < NewResource->AnimationClips.Num(); ClipIndex++)
		{
			TArray<FAnimNotifyEvent>& Notifies = NewResource->AnimationClips[ClipIndex].Notifies;
			Notifies = InNotifies[ClipIndex];
			for (INT32 NotifyIndex = 0; NotifyIndex < Notifies.Num(); NotifyIndex++)
			{
				Notifies[NotifyIndex].ResetCompiledNotify();
				Notifies[NotifyIndex].Compile();
			}
			if (InTags)
			{
				NewResource->AnimationClips[ClipIndex].Tags = (*InTags)[ClipIndex];
			}
			if (InFloatCurves)
			{
				NewResource->AnimationClips[ClipIndex].FloatCurves = (*InFloatCurves)[ClipIndex];
			}
			if (InRootMotions)
			{
				NewResource->AnimationClips[ClipIndex].RootMotion = (*InRootMotions)[ClipIndex];
			}
		}
		NewResource->RebuildWholeMapping();
		if (!NewResource->InitResource())
		{
			delete NewResource;
			OutError = EString("Animation resource could not be rebuilt.");
			return FALSE;
		}

		ESkeletonAnimationAsset* FreshAsset = new ESkeletonAnimationAsset(InAsset->GetAssetPath()
			, InAsset->GetAssetName()
#if ENGINE_EDITOR_ONLY
			, InAsset->GetAssetName()
#endif
		);
		if (!(FreshAsset->StorageResourceInternal([NewResource]() -> ESkeletonAnimation*
			{
				return NewResource;
			})))
		{
			delete NewResource;
			delete FreshAsset;
			OutError = EString("Failed to build the new animation resource.");
			return FALSE;
		}
		if (!(FreshAsset->InitResource()))
		{
			delete FreshAsset;
			OutError = EString("Animation asset has no valid resource.");
			return FALSE;
		}
		if (bInSaveToDisk != FALSE)
		{
			if (!SaveSkeletonAnimationResource(FreshAsset->GetAssetPath(), FreshAsset->GetAssetName()
				, FreshAsset->GetStoragedResource()))
			{
				delete FreshAsset;
				OutError = EString(PE_TEXT("Failed to write skeleton animation asset: "))
					+ InAsset->GetAssetPath() + InAsset->GetAssetName();
				return FALSE;
			}
		}

		const EString FullPathName = MakeAssetFullPathName(InAsset->GetAssetPath(), InAsset->GetAssetName());
		ESkeletonAnimationAsset* OldAsset = SkeletonAnimationAssetManager.Detach(FullPathName);
		if (SkeletonAnimationAssetManager.Add(FullPathName, FreshAsset, FALSE) == 0u)
		{
			if (OldAsset && (SkeletonAnimationAssetManager.Add(FullPathName, OldAsset, FALSE) == 0u))
			{
				SkeletonAnimationAssetManager.RetireDetached(OldAsset);
			}
			delete FreshAsset;
			OutError = EString(PE_TEXT("Failed to publish animation asset: ")) + FullPathName;
			return FALSE;
		}
		AssignPublishSerial(FreshAsset);
		UntrackStreamedAsset(OldAsset);
		PinAsset(FreshAsset);
		SkeletonAnimationAssetManager.RetireDetached(OldAsset);
		OutAsset = FreshAsset;
		return TRUE;
	}

	void EAnimationManager::ClearSkeletonAnimations()
	{
		{
			EScopedLock Lock(StreamedMutex);
			StreamedRefCounts.Empty();
		}
		SkeletonAnimationAssetManager.Clear();
	}
	ESkeletonAnimationAsset* EAnimationManager::LoadSkeletonAnimationAsset(const EString& InLoadPath, const EString& InLoadName, const BOOL32 bTryLoad)
	{
		ESkeletonAnimationAsset* NewAsset = nullptr;
		ESkeletonAnimation* LoadedResource = LoadSkeletonAnimationResource(InLoadPath, InLoadName, bTryLoad);
		if ((!LoadedResource) || (!(LoadedResource->IsResourceValid())))
		{
			return NewAsset;
		}
		NewAsset = new ESkeletonAnimationAsset(InLoadPath, InLoadName
#if ENGINE_EDITOR_ONLY
			, InLoadName
#endif
		);
		if (!(NewAsset->StorageResourceInternal(
			[LoadedResource]()->ESkeletonAnimation*
			{
				return LoadedResource;
			})))
		{
			//TODO
			delete NewAsset;
			NewAsset = nullptr;
			return NewAsset;
		}
		return NewAsset;
	}
	ESkeletonAnimation* EAnimationManager::LoadSkeletonAnimationResource(const EString& InLoadPath, const EString& InLoadName, const BOOL32 bTryLoad)
	{
		EString TempFullPathName(InLoadPath);
		TempFullPathName = TempFullPathName + InLoadName + EEngineSettings::ENGINE_ASSET_NAME_TYPE;
		if (TempFullPathName.Length() < 10u)
		{
#if ENGINE_EDITOR_ONLY
			{
				EString ErrorData("Load skeleton animation asset path name check failed (load file path : ");
				ErrorData += InLoadPath;
				ErrorData += ", load file name : ";
				ErrorData += InLoadName;
				ErrorData += ").";
				PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorData));
			}
#endif
			return nullptr;
		}
		ESkeletonAnimation* LoadedSkeletonAnimationResource = nullptr;
		void* ReadFileMem = nullptr; ULONG ReadFileSize = 0u;
		if (!EFileHelper::ReadFileAsBinary(TempFullPathName, ReadFileMem, ReadFileSize))
		{
			if (ReadFileMem)
			{
				delete[]ReadFileMem;
			}
#if ENGINE_EDITOR_ONLY
			{
				EString ErrorData("Load skeleton animation asset failed (load file path : ");
				ErrorData += TempFullPathName;
				ErrorData += ").";
				if (bTryLoad)
				{
					PE_LOG_WARN(ErrorData);
				}
				else
				{
					PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorData));
				}
			}
#endif
			return LoadedSkeletonAnimationResource;
		}

		const void* RstMemPtr = ReadFileMem;
		LONGLONG RstMemSize = static_cast<LONGLONG>(ReadFileSize);

#define LOAD_ASSET_MEMORY(__MemType, __MemSize, __OutputValue) \
		__MemType __OutputValue{};\
		{\
			if (RstMemSize < static_cast<LONGLONG>(__MemSize))\
			{\
				PE_LOG_ERROR(EString(PE_TEXT("Truncated animation asset (re-import required): ")) + TempFullPathName);\
				delete[]ReadFileMem;\
				return LoadedSkeletonAnimationResource;\
			}\
			const __MemType* TempPtr = (const __MemType*)RstMemPtr;\
			(__OutputValue) = TempPtr[0];\
			RstMemPtr = &(TempPtr[1]);\
			RstMemSize -= (__MemSize);\
		}\

#define LOAD_ASSET_STRING_MEMORY(__LengthMax, __OutputEString) \
		EString __OutputEString;\
		{\
			const UINT32 StrStride = sizeof(CHAR) * (__LengthMax);\
			if (RstMemSize < static_cast<LONGLONG>(StrStride))\
			{\
				PE_LOG_ERROR(EString(PE_TEXT("Truncated animation asset (re-import required): ")) + TempFullPathName);\
				delete[]ReadFileMem;\
				return LoadedSkeletonAnimationResource;\
			}\
			const CHAR* TempPtr = (const CHAR*)RstMemPtr;\
			CHAR StrValues[(__LengthMax)];\
			::memcpy_s(StrValues, StrStride, TempPtr, StrStride);\
			StrValues[(__LengthMax) - 1u] = '\0';\
			(__OutputEString) = StrValues;\
			RstMemPtr = &(TempPtr[(__LengthMax)]);\
			RstMemSize -= StrStride;\
		}\

#define LOAD_ASSET_PTR_MEMORY(__ElementStride, __ElementNum, __PtrType, __OutputPtr) \
		__PtrType* __OutputPtr = nullptr;\
		{\
			const UINT64 MemSize64 = static_cast<UINT64>(__ElementStride) * static_cast<UINT64>(__ElementNum);\
			if ((__ElementNum != 0u) && ((MemSize64 / static_cast<UINT64>(__ElementNum)) != static_cast<UINT64>(__ElementStride)))\
			{\
				PE_LOG_ERROR(EString(PE_TEXT("Invalid animation asset allocation (re-import required): ")) + TempFullPathName);\
				delete[]ReadFileMem;\
				return LoadedSkeletonAnimationResource;\
			}\
			if (MemSize64 > static_cast<UINT64>(RstMemSize))\
			{\
				PE_LOG_ERROR(EString(PE_TEXT("Truncated animation asset (re-import required): ")) + TempFullPathName);\
				delete[]ReadFileMem;\
				return LoadedSkeletonAnimationResource;\
			}\
			const UINT32 MemSize = static_cast<UINT32>(MemSize64);\
			void* NewPtr = new BYTE[MemSize];\
			const BYTE* TempPtr = (const BYTE*)RstMemPtr;\
			::memcpy_s(NewPtr, MemSize, TempPtr, MemSize);\
			(__OutputPtr) = (__PtrType*)NewPtr;\
			RstMemPtr = &(TempPtr[MemSize]);\
			RstMemSize -= MemSize;\
		}\

		{
			{
				LOAD_ASSET_MEMORY(UINT32, sizeof(UINT32), TempAssetType);
				EAssetType AssetType = static_cast<EAssetType>(TempAssetType);
				if (AssetType != EAssetType::ASSET_TYPE_ANIMATION)
				{
#if ENGINE_EDITOR_ONLY
					{
						EString ErrorData("Load skeleton animation asset failed (load file path : ");
						ErrorData += TempFullPathName;
						ErrorData += ") this asset is not skeleton animation type.";
						PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorData));
					}
#endif
					delete[]ReadFileMem;
					return LoadedSkeletonAnimationResource;
				}
			}
			{
				LOAD_ASSET_MEMORY(UINT32, sizeof(UINT32), TempFormatMagic);
				LOAD_ASSET_MEMORY(UINT32, sizeof(UINT32), TempFormatVersion);
				if (TempFormatMagic != ANIMATION_ASSET_FORMAT_MAGIC)
				{
					// Old files start with the animation type here, which can never match the
					// marker. Animation PAssets are generated; the editor re-imports them.
					PE_LOG_ERROR(EString(PE_TEXT("Animation asset has no format marker (re-import required): ")) + TempFullPathName);
					delete[]ReadFileMem;
					return LoadedSkeletonAnimationResource;
				}
				if (TempFormatVersion != ANIMATION_ASSET_FORMAT_VERSION)
				{
					PE_LOG_ERROR(EString(PE_TEXT("Animation asset format version is not supported (re-import required): "))
						+ TempFullPathName + EString(PE_TEXT(" version=")) + ToString(TempFormatVersion));
					delete[]ReadFileMem;
					return LoadedSkeletonAnimationResource;
				}
			}
			{
				LOAD_ASSET_MEMORY(UINT32, sizeof(UINT32), TempAnimationType);
				EAnimationType AnimationType = static_cast<EAnimationType>(TempAnimationType);
				if ((AnimationType == EAnimationType::ANIMATION_TYPE_UNKNOWN) || (AnimationType >= EAnimationType::ANIMATION_TYPE_COUNT))
				{
#if ENGINE_EDITOR_ONLY
					{
						EString ErrorData("Load skeleton animation asset failed (load file path : ");
						ErrorData += TempFullPathName;
						ErrorData += ") this asset is not skeleton animation type.";
						PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorData));
					}
#endif
					delete[]ReadFileMem;
					return LoadedSkeletonAnimationResource;
				}
			}
			{
				LOAD_ASSET_STRING_MEMORY(EEngineSettings::ENGINE_ANIMATION_NAME_LENGTH_MAX, TempAnimationName);
				LOAD_ASSET_STRING_MEMORY(EEngineSettings::ENGINE_SKELETON_NAME_LENGTH_MAX, TempSkeletonName);
				LOAD_ASSET_STRING_MEMORY(EEngineSettings::ENGINE_BONE_NAME_LENGTH_MAX, TempRootBoneName);
				LOAD_ASSET_MEMORY(UINT8, sizeof(UINT8), TempQuantizeBits);
				LoadedSkeletonAnimationResource = new ESkeletonAnimation(TempAnimationName);
				LoadedSkeletonAnimationResource->SkeletonName = TempSkeletonName;
				LoadedSkeletonAnimationResource->RootBoneName = TempRootBoneName;
				LoadedSkeletonAnimationResource->SetQuantizeBits(static_cast<INT32>(TempQuantizeBits));
			}
			{
				LOAD_ASSET_MEMORY(UINT32, sizeof(UINT32), TempAnimationClipNum);

				TArray<ESkeletonAnimationClip>& AnimationClips = LoadedSkeletonAnimationResource->AnimationClips;

				for (UINT32 i = 0u; i < TempAnimationClipNum; i++)
				{
					LOAD_ASSET_STRING_MEMORY(EEngineSettings::ENGINE_ANIMATION_CLIP_NAME_LENGTH_MAX, TempAnimationClipName);
					LOAD_ASSET_MEMORY(FLOAT, sizeof(FLOAT), TempDuration);
					LOAD_ASSET_MEMORY(FLOAT, sizeof(FLOAT), TempTicksPerSecond);
					LOAD_ASSET_MEMORY(UINT64, sizeof(UINT64), TempClipId);
					LOAD_ASSET_MEMORY(UINT8, sizeof(UINT8), TempKeyStorage);
					if (TempKeyStorage > static_cast<UINT8>(ANIMATION_KEY_STORAGE_FLOAT))
					{
						PE_LOG_ERROR(EString(PE_TEXT("Animation asset has an invalid key storage mode (re-import required): "))
							+ TempFullPathName);
						delete[]ReadFileMem;
						return LoadedSkeletonAnimationResource;
					}

					ESkeletonAnimationClip& AnimationClip = AnimationClips.AddDefaultGetRef();
					AnimationClip.ClipName = TempAnimationClipName;
					AnimationClip.Duration = TempDuration;
					AnimationClip.TicksPerSecond = TempTicksPerSecond;
					AnimationClip.ClipId = TempClipId;
					AnimationClip.KeyStorage = static_cast<EAnimationKeyStorageType>(TempKeyStorage);

					LOAD_ASSET_MEMORY(UINT8, sizeof(UINT8), TempRootMotionEnabled);
					LOAD_ASSET_STRING_MEMORY(EEngineSettings::ENGINE_BONE_NAME_LENGTH_MAX, TempRootMotionBone);
					LOAD_ASSET_MEMORY(UINT8, sizeof(UINT8), TempRootTranslationMode);
					LOAD_ASSET_MEMORY(UINT8, sizeof(UINT8), TempRootRotationMode);
					LOAD_ASSET_MEMORY(Vector3, sizeof(Vector3), TempRootGroundAxis);
					LOAD_ASSET_MEMORY(FLOAT, sizeof(FLOAT), TempRootMotionScale);
					AnimationClip.RootMotion.bEnabled = (TempRootMotionEnabled != 0u) ? TRUE : FALSE;
					AnimationClip.RootMotion.SourceBoneName = TempRootMotionBone;
					AnimationClip.RootMotion.TranslationMode = static_cast<EAnimationRootMotionTranslation>(TempRootTranslationMode);
					AnimationClip.RootMotion.RotationMode = static_cast<EAnimationRootMotionRotation>(TempRootRotationMode);
					AnimationClip.RootMotion.GroundAxis = TempRootGroundAxis;
					AnimationClip.RootMotion.Scale = ((TempRootMotionScale > 0.0f) ? TempRootMotionScale : 1.0f);
					LOAD_ASSET_MEMORY(UINT32, sizeof(UINT32), TempAnimationCurveNum);

					TArray<EBoneAnimationCurve>& BoneAnimationCurves = AnimationClip.AnimationCurves;

					for (UINT32 j = 0u; j < TempAnimationCurveNum; j++)
					{
						LOAD_ASSET_STRING_MEMORY(EEngineSettings::ENGINE_BONE_NAME_LENGTH_MAX, TempBoneName);
						LOAD_ASSET_MEMORY(EAnimationBehaviourType, sizeof(EAnimationBehaviourType), TempPreState);
						LOAD_ASSET_MEMORY(EAnimationBehaviourType, sizeof(EAnimationBehaviourType), TempPostState);

						EBoneAnimationCurve& BoneAnimationCurve = BoneAnimationCurves.AddDefaultGetRef();
						BoneAnimationCurve.BoneName = TempBoneName;
						BoneAnimationCurve.PreState = TempPreState;
						BoneAnimationCurve.PostState = TempPostState;

						// Bone animation curve transform key part.
						if (AnimationClip.KeyStorage == ANIMATION_KEY_STORAGE_PACKED)
						{
							TArray<EBoneAnimationCurve::FCompressedVectorKey>& PositionKeys = BoneAnimationCurve.CompressedPositionKeys;
							TArray<EBoneAnimationCurve::FCompressedRotationKey>& RotationKeys = BoneAnimationCurve.CompressedRotationKeys;
							TArray<EBoneAnimationCurve::FCompressedVectorKey>& ScalingKeys = BoneAnimationCurve.CompressedScalingKeys;

							LOAD_ASSET_MEMORY(Vector3, sizeof(Vector3), TempPositionRangeMin);
							LOAD_ASSET_MEMORY(Vector3, sizeof(Vector3), TempPositionRangeMax);
							BoneAnimationCurve.PositionRangeMin = TempPositionRangeMin;
							BoneAnimationCurve.PositionRangeMax = TempPositionRangeMax;
							LOAD_ASSET_MEMORY(UINT32, sizeof(UINT32), TempPositionKeyNum);
							for (UINT32 k = 0u; k < TempPositionKeyNum; k++)
							{
								LOAD_ASSET_MEMORY(EBoneAnimationCurve::FCompressedVectorKey, sizeof(EBoneAnimationCurve::FCompressedVectorKey), TempCompressedPositionKey);
								PositionKeys.Add(TempCompressedPositionKey);
							}

							LOAD_ASSET_MEMORY(UINT32, sizeof(UINT32), TempRotationKeyNum);
							for (UINT32 k = 0u; k < TempRotationKeyNum; k++)
							{
								LOAD_ASSET_MEMORY(EBoneAnimationCurve::FCompressedRotationKey, sizeof(EBoneAnimationCurve::FCompressedRotationKey), TempCompressedRotationKey);
								RotationKeys.Add(TempCompressedRotationKey);
							}

							LOAD_ASSET_MEMORY(Vector3, sizeof(Vector3), TempScalingRangeMin);
							LOAD_ASSET_MEMORY(Vector3, sizeof(Vector3), TempScalingRangeMax);
							BoneAnimationCurve.ScalingRangeMin = TempScalingRangeMin;
							BoneAnimationCurve.ScalingRangeMax = TempScalingRangeMax;
							LOAD_ASSET_MEMORY(UINT32, sizeof(UINT32), TempScalingKeyNum);
							for (UINT32 k = 0u; k < TempScalingKeyNum; k++)
							{
								LOAD_ASSET_MEMORY(EBoneAnimationCurve::FCompressedVectorKey, sizeof(EBoneAnimationCurve::FCompressedVectorKey), TempCompressedScalingKey);
								ScalingKeys.Add(TempCompressedScalingKey);
							}
						}
						else
						{
							TArray<EBoneAnimationCurve::TPositionKey>& PositionKeys = BoneAnimationCurve.PositionKeys;
							TArray<EBoneAnimationCurve::TRotationKey>& RotationKeys = BoneAnimationCurve.RotationKeys;
							TArray<EBoneAnimationCurve::TScalingKey>& ScalingKeys = BoneAnimationCurve.ScalingKeys;

							LOAD_ASSET_MEMORY(UINT32, sizeof(UINT32), TempPositionKeyNum);
							for (UINT32 k = 0u; k < TempPositionKeyNum; k++)
							{
								LOAD_ASSET_MEMORY(EBoneAnimationCurve::TPositionKey, sizeof(EBoneAnimationCurve::TPositionKey), TempPositionKey);
								PositionKeys.Add(TempPositionKey);
							}
							LOAD_ASSET_MEMORY(UINT32, sizeof(UINT32), TempRotationKeyNum);
							for (UINT32 k = 0u; k < TempRotationKeyNum; k++)
							{
								LOAD_ASSET_MEMORY(EBoneAnimationCurve::TRotationKey, sizeof(EBoneAnimationCurve::TRotationKey), TempRotationKey);
								RotationKeys.Add(TempRotationKey);
							}
							LOAD_ASSET_MEMORY(UINT32, sizeof(UINT32), TempScalingKeyNum);
							for (UINT32 k = 0u; k < TempScalingKeyNum; k++)
							{
								LOAD_ASSET_MEMORY(EBoneAnimationCurve::TScalingKey, sizeof(EBoneAnimationCurve::TScalingKey), TempScalingKey);
								ScalingKeys.Add(TempScalingKey);
							}
						}
					}

#if ENGINE_EDITOR_ONLY
					// Authoring never sees the packed form: decode the clip once on load. The
					// packed arrays are released, so an editor session does not hold both.
					if (AnimationClip.KeyStorage == ANIMATION_KEY_STORAGE_PACKED)
					{
						EAnimationCompression::DecompressClip(AnimationClip, TRUE);
					}
#endif

					LOAD_ASSET_MEMORY(UINT32, sizeof(UINT32), TempFloatCurveNum);
					for (UINT32 j = 0u; j < TempFloatCurveNum; j++)
					{
						LOAD_ASSET_STRING_MEMORY(EEngineSettings::ENGINE_ANIMATION_CLIP_NAME_LENGTH_MAX, TempFloatCurveName);
						LOAD_ASSET_MEMORY(UINT32, sizeof(UINT32), TempFloatKeyNum);
						EFloatAnimationCurve& FloatCurve = AnimationClip.FloatCurves.AddDefaultGetRef();
						FloatCurve.Name = EName(TempFloatCurveName);
						for (UINT32 k = 0u; k < TempFloatKeyNum; k++)
						{
							LOAD_ASSET_MEMORY(EFloatAnimationCurve::TKey, sizeof(EFloatAnimationCurve::TKey), TempFloatKey);
							FloatCurve.Keys.Add(TempFloatKey);
						}
					}

					LOAD_ASSET_MEMORY(UINT32, sizeof(UINT32), TempNotifyNum);
					for (UINT32 j = 0u; j < TempNotifyNum; j++)
					{
						LOAD_ASSET_STRING_MEMORY(EEngineSettings::ENGINE_ANIMATION_NOTIFY_NAME_LENGTH_MAX, TempNotifyName);
						LOAD_ASSET_STRING_MEMORY(EEngineSettings::ENGINE_ANIMATION_NOTIFY_CLASS_NAME_LENGTH_MAX, TempNotifyClassName);
						LOAD_ASSET_MEMORY(FLOAT, sizeof(FLOAT), TempNotifyTime);
						LOAD_ASSET_STRING_MEMORY(EEngineSettings::ENGINE_ANIMATION_NOTIFY_PAYLOAD_LENGTH_MAX, TempNotifyPayload);
						LOAD_ASSET_MEMORY(UINT32, sizeof(UINT32), TempNotifyIsState);
						LOAD_ASSET_MEMORY(FLOAT, sizeof(FLOAT), TempNotifyStateDuration);
						LOAD_ASSET_MEMORY(UINT32, sizeof(UINT32), TempNotifyDurationOverride);
						LOAD_ASSET_MEMORY(UINT32, sizeof(UINT32), TempNotifyPayloadOverride);
						LOAD_ASSET_STRING_MEMORY(EEngineSettings::ENGINE_ANIMATION_NOTIFY_ASSET_NAME_LENGTH_MAX, TempNotifyAssetName);

						FAnimNotifyEvent& Notify = AnimationClip.Notifies.AddDefaultGetRef();
						Notify.NotifyName = TempNotifyName;
						Notify.NotifyClassName = TempNotifyClassName;
						Notify.NotifyAssetName = TempNotifyAssetName;
						Notify.Time = TempNotifyTime;
						Notify.PayloadJson = TempNotifyPayload;
						Notify.bIsState = ((TempNotifyIsState != 0u) ? TRUE : FALSE);
						Notify.StateDuration = TempNotifyStateDuration;
						Notify.bStateDurationOverride = ((TempNotifyDurationOverride != 0u) ? TRUE : FALSE);
						Notify.bPayloadOverride = ((TempNotifyPayloadOverride != 0u) ? TRUE : FALSE);
						// Resolve the shared definition when possible; otherwise compile the
						// inline fallback saved with the clip. Either way playback never
						// allocates a notify object.
						if (!ResolveNotifyDefinitionReference(Notify))
						{
							Notify.Compile();
						}
					}
					LOAD_ASSET_MEMORY(UINT32, sizeof(UINT32), TempTagNum);
					for (UINT32 j = 0u; j < TempTagNum; j++)
					{
						LOAD_ASSET_STRING_MEMORY(EEngineSettings::ENGINE_ANIMATION_CLIP_TAG_LENGTH_MAX, TempTag);
						AnimationClip.Tags.Add(TempTag);
					}
				}
			}
			PE_CHECK((ENGINE_ASSET_ERROR), ("Check read skeleton animation resource rest memory already failed."), (RstMemSize == 0));
		}

#undef LOAD_ASSET_MEMORY
#undef LOAD_ASSET_STRING_MEMORY
#undef LOAD_ASSET_PTR_MEMORY

		delete[]ReadFileMem;

		LoadedSkeletonAnimationResource->RebuildWholeMapping();
		if (!(LoadedSkeletonAnimationResource->IsResourceValid()))
		{
			delete LoadedSkeletonAnimationResource;
			LoadedSkeletonAnimationResource = nullptr;
		}
		return LoadedSkeletonAnimationResource;
	}
	BOOL32 EAnimationManager::SaveSkeletonAnimationResource(const EString& InSavePath, const EString& InSaveName, const ESkeletonAnimation* InSkeletonAnimationResource)
	{
		if ((!InSkeletonAnimationResource) || (!(InSkeletonAnimationResource->IsResourceValid())))
		{
			PE_FAILED((ENGINE_ASSET_ERROR), ("Check skeleton animation resource error, skeleton animation resource is null."));
			return FALSE;
		}
		EString TempFullPathName(InSavePath);
		TempFullPathName = TempFullPathName + InSaveName + EEngineSettings::ENGINE_ASSET_NAME_TYPE;
		if (TempFullPathName.Length() < 10u)
		{
#if ENGINE_EDITOR_ONLY
			{
				EString ErrorData("Save skeleton animation asset path name check failed (save file path : ");
				ErrorData += InSavePath;
				ErrorData += ", save file name : ";
				ErrorData += InSaveName;
				ErrorData += ").";
				PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorData));
			}
#endif
			return FALSE;
		}

		auto CalculateSkeletonAnimationBytes = [](const ESkeletonAnimation* InSkeletonAnimation)->ULONG
		{
			ULONG Result = 0u;

			Result += sizeof(UINT32);		// EAssetType
			Result += sizeof(UINT32);		// Format magic
			Result += sizeof(UINT32);		// Format version
			Result += sizeof(UINT32);		// EAnimationType
			Result += sizeof(CHAR) * EEngineSettings::ENGINE_ANIMATION_NAME_LENGTH_MAX;	// Skeleton animation name
			Result += sizeof(CHAR) * EEngineSettings::ENGINE_SKELETON_NAME_LENGTH_MAX;	// Bound skeleton name
			Result += sizeof(CHAR) * EEngineSettings::ENGINE_BONE_NAME_LENGTH_MAX;		// Root bone name
			Result += sizeof(UINT8);		// Quantize bits
			Result += sizeof(UINT32);		// Animation clip num

			const TArray<ESkeletonAnimationClip>& AnimationClips = InSkeletonAnimation->GetAnimationClips();
			for (INT32 i = 0, n = AnimationClips.Num(); i < n; i++)
			{
				const ESkeletonAnimationClip& AnimationClip = AnimationClips[i];

				Result += sizeof(CHAR) * EEngineSettings::ENGINE_ANIMATION_CLIP_NAME_LENGTH_MAX;	// Animation clip name
				Result += sizeof(FLOAT);	// Animation clip duration
				Result += sizeof(FLOAT);	// Animation clip ticks per second
				Result += sizeof(UINT64);	// Animation clip stable id
				Result += sizeof(UINT8);	// Animation clip key storage mode
				Result += sizeof(UINT8);	// Root motion enabled
				Result += sizeof(CHAR) * EEngineSettings::ENGINE_BONE_NAME_LENGTH_MAX;	// Root motion source bone
				Result += sizeof(UINT8) * 2u;	// Translation / rotation channel modes
				Result += sizeof(Vector3);	// Ground axis
				Result += sizeof(FLOAT);	// Root motion scale
				Result += sizeof(UINT32);	// Animation clip bone animation curve num

				const TArray<EBoneAnimationCurve>& BoneAnimationCurves = AnimationClip.AnimationCurves;
				for (INT32 j = 0, m = BoneAnimationCurves.Num(); j < m; j++)
				{
					const EBoneAnimationCurve& BoneAnimationCurve = BoneAnimationCurves[j];

					Result += sizeof(CHAR) * EEngineSettings::ENGINE_BONE_NAME_LENGTH_MAX;	// Bone animation curve bone name
					Result += sizeof(EAnimationBehaviourType);	// Bone animation curve pre state
					Result += sizeof(EAnimationBehaviourType);	// Bone animation curve post state

					// Bone animation curve transform key part
					if (AnimationClip.KeyStorage == ANIMATION_KEY_STORAGE_FLOAT)
					{
						EBoneAnimationCurve DecodedCurve;
						const EBoneAnimationCurve* CurveToMeasure = &BoneAnimationCurve;
						if ((BoneAnimationCurve.HasCompressedKeys() != FALSE)
							&& ((BoneAnimationCurve.PositionKeys.Num() <= 0) || (BoneAnimationCurve.RotationKeys.Num() <= 0)
								|| (BoneAnimationCurve.ScalingKeys.Num() <= 0)))
						{
							DecodedCurve = BoneAnimationCurve;
							EAnimationCompression::DecompressCurve(DecodedCurve, AnimationClip.Duration, TRUE);
							CurveToMeasure = &DecodedCurve;
						}
						Result += sizeof(UINT32) * 3u;
						Result += sizeof(EBoneAnimationCurve::TPositionKey) * CurveToMeasure->PositionKeys.Num<UINT32>();
						Result += sizeof(EBoneAnimationCurve::TRotationKey) * CurveToMeasure->RotationKeys.Num<UINT32>();
						Result += sizeof(EBoneAnimationCurve::TScalingKey) * CurveToMeasure->ScalingKeys.Num<UINT32>();
					}
					else
					{
						EBoneAnimationCurve CompressedCurve;
						EAnimationCompression::CompressCurve(BoneAnimationCurve, AnimationClip.Duration, CompressedCurve
							, InSkeletonAnimation->GetQuantizeBits());
						Result += EAnimationCompression::GetCompressedCurveBytes(CompressedCurve);
					}
				}

				const TArray<EFloatAnimationCurve>& FloatCurves = AnimationClip.FloatCurves;
				Result += sizeof(UINT32);	// Animation clip float curve num
				for (INT32 j = 0, m = FloatCurves.Num(); j < m; j++)
				{
					const EFloatAnimationCurve& FloatCurve = FloatCurves[j];
					Result += sizeof(CHAR) * EEngineSettings::ENGINE_ANIMATION_CLIP_NAME_LENGTH_MAX;	// Float curve name
					Result += sizeof(UINT32);	// Float curve key num
					Result += sizeof(EFloatAnimationCurve::TKey) * FloatCurve.Keys.Num<UINT32>();	// Float curve key data
				}

				const TArray<FAnimNotifyEvent>& Notifies = AnimationClip.Notifies;
				Result += sizeof(UINT32);	// Animation clip notify num
				for (INT32 j = 0, m = Notifies.Num(); j < m; j++)
				{
					Result += sizeof(CHAR) * EEngineSettings::ENGINE_ANIMATION_NOTIFY_NAME_LENGTH_MAX;			// Notify name
					Result += sizeof(CHAR) * EEngineSettings::ENGINE_ANIMATION_NOTIFY_CLASS_NAME_LENGTH_MAX;	// Notify class name
					Result += sizeof(FLOAT);																		// Notify time
					Result += sizeof(CHAR) * EEngineSettings::ENGINE_ANIMATION_NOTIFY_PAYLOAD_LENGTH_MAX;		// Notify payload
					Result += sizeof(UINT32);																		// Notify is-state flag
					Result += sizeof(FLOAT);																		// Notify state duration
					Result += sizeof(UINT32);																		// Notify duration override flag
					Result += sizeof(UINT32);																		// Notify payload override flag
					Result += sizeof(CHAR) * EEngineSettings::ENGINE_ANIMATION_NOTIFY_ASSET_NAME_LENGTH_MAX;		// Notify asset name
				}
				Result += sizeof(UINT32);	// Animation clip tag num
				for (INT32 j = 0, m = AnimationClip.Tags.Num(); j < m; j++)
				{
					Result += sizeof(CHAR) * EEngineSettings::ENGINE_ANIMATION_CLIP_TAG_LENGTH_MAX;	// Tag
				}
			}

			return Result;
		};

		const ULONG OutputMemSize = CalculateSkeletonAnimationBytes(InSkeletonAnimationResource);
		BYTE* OutputMem = new BYTE[OutputMemSize];
		// The fixed-width string fields are only partly overwritten by a short name. Clearing
		// the buffer first makes every unused tail byte deterministic and guarantees that a
		// field truncated at its maximum still ends in a terminator.
		::memset(OutputMem, 0, OutputMemSize);

		void* RstMemPtr = OutputMem;
		LONGLONG RstMemSize = static_cast<LONGLONG>(OutputMemSize);

#define SAVE_ASSET_MEMORY(__Type, __Value) \
		{\
			PE_CHECK((ENGINE_ASSET_ERROR), ("Check save skeleton animation asset [rest memory size] failed."), (RstMemSize >= (sizeof(__Type))));\
			__Type* TempPtr = (__Type*)RstMemPtr;\
			TempPtr[0] = (__Value);\
			RstMemPtr = &(TempPtr[1]);\
			RstMemSize -= (sizeof(__Type));\
		}\

#define SAVE_ASSET_STRING_MEMORY(__EString, __LengthMax) \
		{\
			const UINT32 NameLengthMax = sizeof(CHAR) * (__LengthMax);\
			PE_CHECK((ENGINE_ASSET_ERROR), ("Check save skeleton animation asset [rest memory size] failed."), (RstMemSize >= NameLengthMax));\
			const EString& SavedName = (__EString);\
			const UINT32 NameLength = EMath::Clamp(static_cast<UINT32>(sizeof(CHAR) * (SavedName.Length() + 1u)), 0u, NameLengthMax);\
			CHAR* TempPtr = (CHAR*)RstMemPtr;\
			::memcpy_s(TempPtr, NameLengthMax, (*SavedName), NameLength);\
			if (NameLength >= NameLengthMax)\
			{\
				TempPtr[NameLengthMax - 1u] = '\0';\
			}\
			RstMemPtr = &(TempPtr[(__LengthMax)]);\
			RstMemSize -= NameLengthMax;\
		}\

#define SAVE_ASSET_PTR_MEMORY(__ElementStride, __ElementNum, __Ptr) \
		{\
			const UINT32 MemSize = (__ElementStride) * (__ElementNum);\
			PE_CHECK((ENGINE_ASSET_ERROR), ("Check save skeleton animation asset [rest memory size] failed."), (RstMemSize >= MemSize));\
			BYTE* TempPtr = (BYTE*)RstMemPtr;\
			::memcpy_s(TempPtr, MemSize, (__Ptr), MemSize);\
			RstMemPtr = &(TempPtr[MemSize]);\
			RstMemSize -= MemSize;\
		}\

		{
			SAVE_ASSET_MEMORY(UINT32, static_cast<UINT32>(EAssetType::ASSET_TYPE_ANIMATION));
			SAVE_ASSET_MEMORY(UINT32, ANIMATION_ASSET_FORMAT_MAGIC);
			SAVE_ASSET_MEMORY(UINT32, ANIMATION_ASSET_FORMAT_VERSION);
			SAVE_ASSET_MEMORY(UINT32, static_cast<UINT32>(EAnimationType::ANIMATION_TYPE_SKELETON));
			SAVE_ASSET_STRING_MEMORY(InSkeletonAnimationResource->GetAnimationName(), EEngineSettings::ENGINE_ANIMATION_NAME_LENGTH_MAX);
			SAVE_ASSET_STRING_MEMORY(InSkeletonAnimationResource->GetSkeletonName(), EEngineSettings::ENGINE_SKELETON_NAME_LENGTH_MAX);
			SAVE_ASSET_STRING_MEMORY(InSkeletonAnimationResource->GetRootBoneName(), EEngineSettings::ENGINE_BONE_NAME_LENGTH_MAX);
			SAVE_ASSET_MEMORY(UINT8, static_cast<UINT8>(InSkeletonAnimationResource->GetQuantizeBits()));

			const TArray<ESkeletonAnimationClip>& AnimationClips = InSkeletonAnimationResource->GetAnimationClips();
			const INT32 AnimationClipNum = AnimationClips.Num();

			SAVE_ASSET_MEMORY(UINT32, static_cast<UINT32>(AnimationClipNum));

			for (INT32 i = 0; i < AnimationClipNum; i++)
			{
				const ESkeletonAnimationClip& AnimationClip = AnimationClips[i];

				SAVE_ASSET_STRING_MEMORY(AnimationClip.ClipName, EEngineSettings::ENGINE_ANIMATION_CLIP_NAME_LENGTH_MAX);
				SAVE_ASSET_MEMORY(FLOAT, AnimationClip.Duration);
				SAVE_ASSET_MEMORY(FLOAT, AnimationClip.TicksPerSecond);
				SAVE_ASSET_MEMORY(UINT64, AnimationClip.ClipId);
				SAVE_ASSET_MEMORY(UINT8, static_cast<UINT8>(AnimationClip.KeyStorage));
				SAVE_ASSET_MEMORY(UINT8, static_cast<UINT8>((AnimationClip.RootMotion.bEnabled != FALSE) ? 1u : 0u));
				SAVE_ASSET_STRING_MEMORY(AnimationClip.RootMotion.SourceBoneName, EEngineSettings::ENGINE_BONE_NAME_LENGTH_MAX);
				SAVE_ASSET_MEMORY(UINT8, static_cast<UINT8>(AnimationClip.RootMotion.TranslationMode));
				SAVE_ASSET_MEMORY(UINT8, static_cast<UINT8>(AnimationClip.RootMotion.RotationMode));
				SAVE_ASSET_MEMORY(Vector3, AnimationClip.RootMotion.GroundAxis);
				SAVE_ASSET_MEMORY(FLOAT, AnimationClip.RootMotion.Scale);

				const TArray<EBoneAnimationCurve>& BoneAnimationCurves = AnimationClip.AnimationCurves;
				const INT32 BoneAnimationCurveNum = BoneAnimationCurves.Num();

				SAVE_ASSET_MEMORY(UINT32, static_cast<UINT32>(BoneAnimationCurveNum));

				for (INT32 j = 0; j < BoneAnimationCurveNum; j++)
				{
					const EBoneAnimationCurve& BoneAnimationCurve = BoneAnimationCurves[j];

					SAVE_ASSET_STRING_MEMORY(BoneAnimationCurve.BoneName, EEngineSettings::ENGINE_BONE_NAME_LENGTH_MAX);
					SAVE_ASSET_MEMORY(EAnimationBehaviourType, BoneAnimationCurve.PreState);
					SAVE_ASSET_MEMORY(EAnimationBehaviourType, BoneAnimationCurve.PostState);

					// Bone animation curve transform key part
					if (AnimationClip.KeyStorage == ANIMATION_KEY_STORAGE_FLOAT)
					{
						EBoneAnimationCurve DecodedCurve;
						const EBoneAnimationCurve* CurveToSave = &BoneAnimationCurve;
						if ((BoneAnimationCurve.HasCompressedKeys() != FALSE)
							&& ((BoneAnimationCurve.PositionKeys.Num() <= 0) || (BoneAnimationCurve.RotationKeys.Num() <= 0)
								|| (BoneAnimationCurve.ScalingKeys.Num() <= 0)))
						{
							DecodedCurve = BoneAnimationCurve;
							EAnimationCompression::DecompressCurve(DecodedCurve, AnimationClip.Duration, TRUE);
							CurveToSave = &DecodedCurve;
						}
						const TArray<EBoneAnimationCurve::TPositionKey>& PositionKeys = CurveToSave->PositionKeys;
						const TArray<EBoneAnimationCurve::TRotationKey>& RotationKeys = CurveToSave->RotationKeys;
						const TArray<EBoneAnimationCurve::TScalingKey>& ScalingKeys = CurveToSave->ScalingKeys;
						SAVE_ASSET_MEMORY(UINT32, static_cast<UINT32>(PositionKeys.Num()));
						for (INT32 k = 0; k < PositionKeys.Num(); k++)
						{
							SAVE_ASSET_MEMORY(EBoneAnimationCurve::TPositionKey, PositionKeys[k]);
						}
						SAVE_ASSET_MEMORY(UINT32, static_cast<UINT32>(RotationKeys.Num()));
						for (INT32 k = 0; k < RotationKeys.Num(); k++)
						{
							SAVE_ASSET_MEMORY(EBoneAnimationCurve::TRotationKey, RotationKeys[k]);
						}
						SAVE_ASSET_MEMORY(UINT32, static_cast<UINT32>(ScalingKeys.Num()));
						for (INT32 k = 0; k < ScalingKeys.Num(); k++)
						{
							SAVE_ASSET_MEMORY(EBoneAnimationCurve::TScalingKey, ScalingKeys[k]);
						}
					}
					else
					{
						EBoneAnimationCurve CompressedCurve;
						EAnimationCompression::CompressCurve(BoneAnimationCurve, AnimationClip.Duration, CompressedCurve
							, InSkeletonAnimationResource->GetQuantizeBits());

						const TArray<EBoneAnimationCurve::FCompressedVectorKey>& PositionKeys = CompressedCurve.CompressedPositionKeys;
						const TArray<EBoneAnimationCurve::FCompressedRotationKey>& RotationKeys = CompressedCurve.CompressedRotationKeys;
						const TArray<EBoneAnimationCurve::FCompressedVectorKey>& ScalingKeys = CompressedCurve.CompressedScalingKeys;

						{
							SAVE_ASSET_MEMORY(Vector3, CompressedCurve.PositionRangeMin);
							SAVE_ASSET_MEMORY(Vector3, CompressedCurve.PositionRangeMax);
							SAVE_ASSET_MEMORY(UINT32, static_cast<UINT32>(PositionKeys.Num()));
							for (INT32 k = 0; k < PositionKeys.Num(); k++)
							{
								SAVE_ASSET_MEMORY(EBoneAnimationCurve::FCompressedVectorKey, PositionKeys[k]);
							}
						}
						{
							SAVE_ASSET_MEMORY(UINT32, static_cast<UINT32>(RotationKeys.Num()));
							for (INT32 k = 0; k < RotationKeys.Num(); k++)
							{
								SAVE_ASSET_MEMORY(EBoneAnimationCurve::FCompressedRotationKey, RotationKeys[k]);
							}
						}
						{
							SAVE_ASSET_MEMORY(Vector3, CompressedCurve.ScalingRangeMin);
							SAVE_ASSET_MEMORY(Vector3, CompressedCurve.ScalingRangeMax);
							SAVE_ASSET_MEMORY(UINT32, static_cast<UINT32>(ScalingKeys.Num()));
							for (INT32 k = 0; k < ScalingKeys.Num(); k++)
							{
								SAVE_ASSET_MEMORY(EBoneAnimationCurve::FCompressedVectorKey, ScalingKeys[k]);
							}
						}
					}
				}

				const TArray<EFloatAnimationCurve>& FloatCurves = AnimationClip.FloatCurves;
				const INT32 FloatCurveNum = FloatCurves.Num();
				SAVE_ASSET_MEMORY(UINT32, static_cast<UINT32>(FloatCurveNum));
				for (INT32 j = 0; j < FloatCurveNum; j++)
				{
					const EFloatAnimationCurve& FloatCurve = FloatCurves[j];
					SAVE_ASSET_STRING_MEMORY(FloatCurve.Name.ToString(), EEngineSettings::ENGINE_ANIMATION_CLIP_NAME_LENGTH_MAX);
					const INT32 FloatKeyNum = FloatCurve.Keys.Num();
					SAVE_ASSET_MEMORY(UINT32, static_cast<UINT32>(FloatKeyNum));
					for (INT32 k = 0; k < FloatKeyNum; k++)
					{
						SAVE_ASSET_MEMORY(EFloatAnimationCurve::TKey, FloatCurve.Keys[k]);
					}
				}

				const TArray<FAnimNotifyEvent>& Notifies = AnimationClip.Notifies;
				const INT32 NotifyNum = Notifies.Num();
				SAVE_ASSET_MEMORY(UINT32, static_cast<UINT32>(NotifyNum));
				for (INT32 j = 0; j < NotifyNum; j++)
				{
					const FAnimNotifyEvent& Notify = Notifies[j];
					SAVE_ASSET_STRING_MEMORY(Notify.NotifyName, EEngineSettings::ENGINE_ANIMATION_NOTIFY_NAME_LENGTH_MAX);
					SAVE_ASSET_STRING_MEMORY(Notify.NotifyClassName, EEngineSettings::ENGINE_ANIMATION_NOTIFY_CLASS_NAME_LENGTH_MAX);
					SAVE_ASSET_MEMORY(FLOAT, Notify.Time);
					SAVE_ASSET_STRING_MEMORY(Notify.PayloadJson, EEngineSettings::ENGINE_ANIMATION_NOTIFY_PAYLOAD_LENGTH_MAX);
					SAVE_ASSET_MEMORY(UINT32, (Notify.bIsState ? 1u : 0u));
					SAVE_ASSET_MEMORY(FLOAT, Notify.StateDuration);
					SAVE_ASSET_MEMORY(UINT32, (Notify.bStateDurationOverride ? 1u : 0u));
					SAVE_ASSET_MEMORY(UINT32, (Notify.bPayloadOverride ? 1u : 0u));
					SAVE_ASSET_STRING_MEMORY(Notify.NotifyAssetName, EEngineSettings::ENGINE_ANIMATION_NOTIFY_ASSET_NAME_LENGTH_MAX);
				}
				const TArray<EString>& Tags = AnimationClip.Tags;
				SAVE_ASSET_MEMORY(UINT32, static_cast<UINT32>(Tags.Num()));
				for (INT32 j = 0; j < Tags.Num(); j++)
				{
					SAVE_ASSET_STRING_MEMORY(Tags[j], EEngineSettings::ENGINE_ANIMATION_CLIP_TAG_LENGTH_MAX);
				}
			}
			PE_CHECK((ENGINE_ASSET_ERROR), ("Check write skeleton animation resource rest memory already failed."), (RstMemSize == 0));
		}

#undef SAVE_ASSET_MEMORY
#undef SAVE_ASSET_STRING_MEMORY
#undef SAVE_ASSET_PTR_MEMORY

		if (EFileHelper::SaveBytesToFileAtomic(TempFullPathName, OutputMem, OutputMemSize))
		{
			delete[]OutputMem;
			return TRUE;
		}
		delete[]OutputMem;
		return FALSE;
	}

	void TryLoadSkeletonAnimation(const EString& InLoadPath, const EString& InLoadName
		, const ESkeletonAnimationAsset*& OutAsset
		, const FAssetImportSource* InImportSource)
	{
		EAnimationManager* AnimationManager = EAnimationManager::GetManagerSingleton();
		PE_CHECK((ENGINE_ASSET_ERROR), ("Check output skeleton animation asset pointer is initialized failed."), (!OutAsset));
		if (AnimationManager->LoadSkeletonAnimationAsset(InLoadPath, InLoadName, OutAsset, TRUE))
		{
			return;
		}
#if ENGINE_EDITOR_ONLY
		const BOOL32 bHasImport = ((InImportSource) && (InImportSource->IsValid())) ? TRUE : FALSE;
		if (bHasImport)
		{
			PE_LOG_WARN(EString("Skeleton animation '") + InLoadName + "' not yet on disk; will attempt import.");
		}
		else
		{
			PE_FAILED((ENGINE_ASSET_ERROR), ("Load skeleton animation asset failed."));
		}
		if (bHasImport)
		{
			EString TempImportFullPath(InImportSource->ImportPath);
			TempImportFullPath = TempImportFullPath + InImportSource->ImportName
				+ EString(PE_TEXT(".")) + InImportSource->ImportFileType;
			if (AnimationManager->ImportSkeletonAnimation(InLoadName, TempImportFullPath, InLoadPath
				, InImportSource->SkeletonName, InImportSource->RootBoneName, InImportSource->ClipName
				, InImportSource->bReduceAnimationKeys, InImportSource->bQuantizeAnimationKeys
				, InImportSource->Tags, InImportSource->QuantizeBits, InImportSource->bStripRootTranslation
				, InImportSource->ImportBoneLODDepth, InImportSource->SyncMarkers))
			{
				if (!(AnimationManager->LoadSkeletonAnimationAsset(InLoadPath, InLoadName, OutAsset, TRUE)))
				{
					PE_FAILED((ENGINE_ASSET_ERROR), ("Try load skeleton animation asset failed."));
				}
			}
			else
			{
				PE_FAILED((ENGINE_ASSET_ERROR), ("Try import skeleton animation asset failed."));
			}
		}
#else
		PE_FAILED((ENGINE_ASSET_ERROR), ("Load skeleton animation asset failed."));
#endif
	}

};
