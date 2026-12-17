#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>
#include <BaseAsset.h>
#include <AssetLoadManager.h>
#include <MultiThread/Atomic.h>
#include <Animation/Runtime/AnimationNotify.h>
#include <Animation/Core/AnimationTypes.h>

namespace PigeonEngine
{

	struct EBoneTransform;

	/*
	* Animation asset file starts with the asset type, then a format marker and a version, then
	* the animation type. The marker makes a pre-version file fail with a clear message instead
	* of being misread: before this header existed the first field after the asset type was the
	* animation type (0/1), which can never equal the marker. Animation PAssets are generated
	* files; the editor re-imports them from AssetSources.json when the load fails.
	*/
	PE_CONSTEXPR_STATIC UINT32	ANIMATION_ASSET_FORMAT_MAGIC	= 0x314E4150u;	// "PAN1" little-endian
	// 2: single-take sources name their clip after the asset instead of the FBX take name.
	// 3: clips carry named float curves (authoring sidecar: <asset>.curves.json).
	// 4: transform keys are stored quantised; the editor decodes them, runtime keeps them packed.
	// 5: clips carry a stable ClipId derived from the source file and take name.
	// 6: each clip records whether its transform keys are packed or stored as float keys.
	// 7: each clip carries an authoring tag array.
	// 8: the asset stores its quantization precision (QuantizeBits).
	// 9: each clip carries its root motion profile (source bone, channels, ground axis, scale).
	// 10: import key reduction preserves bounded rotation spans so turn direction survives.
	// 11: import key reduction bounds chord error across kept spans and uses tight tolerances.
	PE_CONSTEXPR_STATIC UINT32	ANIMATION_ASSET_FORMAT_VERSION	= 11u;

	enum EAnimationBehaviourType : UINT8
	{
		ANIMATION_BEHAVIOUR_DEFAULT		= 0,
		ANIMATION_BEHAVIOUR_CONSTANT	= 1,
		ANIMATION_BEHAVIOUR_LINEAR		= 2,
		ANIMATION_BEHAVIOUR_REPEAT		= 3
	};

	enum EAnimationKeyStorageType : UINT8
	{
		ANIMATION_KEY_STORAGE_PACKED	= 0,
		ANIMATION_KEY_STORAGE_FLOAT		= 1
	};

	struct EBoneAnimationCurve : public ETransformTimeCurve<FLOAT>
	{
		/*
		* Quantised storage used by the runtime. Authored keys stay in the base class for the
		* editor and the import pipeline; a runtime load fills these arrays instead. Times are
		* 16-bit fractions of the clip duration, vector components use a per-track range, and
		* rotations use the smallest-three encoding. The two representations share the curve
		* order, so the skeleton binding does not need to know which one a clip carries.
		*/
		struct FCompressedVectorKey
		{
			UINT16	Time;
			UINT16	X;
			UINT16	Y;
			UINT16	Z;
		};
		struct FCompressedRotationKey
		{
			UINT16	Time;
			UINT16	X;
			UINT16	Y;
			UINT16	Z;
			// 0..3 selects the omitted component; its sign is folded into the three stored
			// components so the reconstructed component is always non-negative.
			UINT16	LargestComponent;
		};

		EBoneAnimationCurve() noexcept : BoneName(EEngineSettings::ENGINE_DEFAULT_NAME), PreState(EAnimationBehaviourType::ANIMATION_BEHAVIOUR_DEFAULT), PostState(EAnimationBehaviourType::ANIMATION_BEHAVIOUR_DEFAULT) {}
		EBoneAnimationCurve(const EBoneAnimationCurve& Other) noexcept : ETransformTimeCurve<FLOAT>(Other), BoneName(Other.BoneName), PreState(Other.PreState), PostState(Other.PostState)
		{
			CopyCompressedFromOtherCurve(Other);
		}
		EBoneAnimationCurve(const EString& InBoneName) noexcept : BoneName(InBoneName), PreState(EAnimationBehaviourType::ANIMATION_BEHAVIOUR_DEFAULT), PostState(EAnimationBehaviourType::ANIMATION_BEHAVIOUR_DEFAULT) {}
		EBoneAnimationCurve& operator=(const EBoneAnimationCurve& Other)
		{
			if (this == &Other)
			{
				return (*this);
			}
			if (PositionKeys.Num() > 0)
			{
				PositionKeys.Empty();
			}
			if (RotationKeys.Num() > 0)
			{
				RotationKeys.Empty();
			}
			if (ScalingKeys.Num() > 0)
			{
				ScalingKeys.Empty();
			}
			ClearCompressedKeys();
			CopyFromOtherCurve(Other);
			CopyCompressedFromOtherCurve(Other);
			BoneName = Other.BoneName;
			PreState = Other.PreState;
			PostState = Other.PostState;
			return (*this);
		}
		void CopyCompressedFromOtherCurve(const EBoneAnimationCurve& Other)
		{
			for (INT32 i = 0, n = Other.CompressedPositionKeys.Num(); i < n; i++)
			{
				CompressedPositionKeys.Add(Other.CompressedPositionKeys[i]);
			}
			for (INT32 i = 0, n = Other.CompressedRotationKeys.Num(); i < n; i++)
			{
				CompressedRotationKeys.Add(Other.CompressedRotationKeys[i]);
			}
			for (INT32 i = 0, n = Other.CompressedScalingKeys.Num(); i < n; i++)
			{
				CompressedScalingKeys.Add(Other.CompressedScalingKeys[i]);
			}
			PositionRangeMin = Other.PositionRangeMin;
			PositionRangeMax = Other.PositionRangeMax;
			ScalingRangeMin = Other.ScalingRangeMin;
			ScalingRangeMax = Other.ScalingRangeMax;
		}
		void ClearCompressedKeys()
		{
			if (CompressedPositionKeys.Num() > 0)
			{
				CompressedPositionKeys.Empty();
			}
			if (CompressedRotationKeys.Num() > 0)
			{
				CompressedRotationKeys.Empty();
			}
			if (CompressedScalingKeys.Num() > 0)
			{
				CompressedScalingKeys.Empty();
			}
		}
		PE_NODISCARD BOOL32 HasCompressedKeys() const
		{
			return ((CompressedPositionKeys.Num() > 0) || (CompressedRotationKeys.Num() > 0) || (CompressedScalingKeys.Num() > 0)) ? TRUE : FALSE;
		}
		BOOL32 IsValid() const
		{
			return ((PositionKeys.Num() > 0) || (RotationKeys.Num() > 0) || (ScalingKeys.Num() > 0)
				|| (CompressedPositionKeys.Num() > 0) || (CompressedRotationKeys.Num() > 0) || (CompressedScalingKeys.Num() > 0)) ? TRUE : FALSE;
		}

		EString						BoneName;
		EAnimationBehaviourType		PreState;
		EAnimationBehaviourType		PostState;
		TArray<FCompressedVectorKey>	CompressedPositionKeys;
		TArray<FCompressedRotationKey>	CompressedRotationKeys;
		TArray<FCompressedVectorKey>	CompressedScalingKeys;
		Vector3						PositionRangeMin;
		Vector3						PositionRangeMax;
		Vector3						ScalingRangeMin;
		Vector3						ScalingRangeMax;
	};

	/*
	* A named float track authored alongside a clip. Times are in the clip's tick space, the
	* same as bone keys; the sidecar importer converts authored seconds to ticks. Values are
	* linearly interpolated and clamped outside the key range.
	*/
	struct EFloatAnimationCurve
	{
	public:
		using TKey = ETimeKey<FLOAT, FLOAT>;

		EFloatAnimationCurve() = default;
		EFloatAnimationCurve(const EName& InName) noexcept : Name(InName) {}

		PE_NODISCARD BOOL32 IsValid() const
		{
			return ((Name.IsValid() != FALSE) && (Keys.Num() > 0)) ? TRUE : FALSE;
		}

	public:
		EName			Name;
		TArray<TKey>	Keys;
	};

	struct ESkeletonAnimationClip
	{
		ESkeletonAnimationClip() noexcept : ClipName(EEngineSettings::ENGINE_DEFAULT_NAME), Duration(0.f), TicksPerSecond(0.f), ClipId(0u), KeyStorage(ANIMATION_KEY_STORAGE_PACKED) {}
		ESkeletonAnimationClip(const ESkeletonAnimationClip& Other) noexcept
			: ClipName(Other.ClipName), Duration(Other.Duration), TicksPerSecond(Other.TicksPerSecond), ClipId(Other.ClipId), KeyStorage(Other.KeyStorage), RootMotion(Other.RootMotion)
		{
			if (const UINT32 AnimationCurveNum = Other.AnimationCurves.Num<UINT32>(); AnimationCurveNum > 0u)
			{
				for (UINT32 i = 0u; i < AnimationCurveNum; i++)
				{
					AnimationCurves.Add(Other.AnimationCurves[i]);
				}
			}
			if (const UINT32 FloatCurveNum = Other.FloatCurves.Num<UINT32>(); FloatCurveNum > 0u)
			{
				for (UINT32 i = 0u; i < FloatCurveNum; i++)
				{
					FloatCurves.Add(Other.FloatCurves[i]);
				}
			}
			if (const UINT32 NotifyNum = Other.Notifies.Num<UINT32>(); NotifyNum > 0u)
			{
				for (UINT32 i = 0u; i < NotifyNum; i++)
				{
					Notifies.Add(Other.Notifies[i]);
				}
			}
			if (const UINT32 TagNum = Other.Tags.Num<UINT32>(); TagNum > 0u)
			{
				for (UINT32 i = 0u; i < TagNum; i++)
				{
					Tags.Add(Other.Tags[i]);
				}
			}
		}
		ESkeletonAnimationClip(const EString& InClipName) noexcept : ClipName(InClipName), Duration(0.f), TicksPerSecond(0.f), ClipId(0u), KeyStorage(ANIMATION_KEY_STORAGE_PACKED) {}
		ESkeletonAnimationClip& operator=(const ESkeletonAnimationClip& Other) noexcept
		{
			if (this == &Other)
			{
				return (*this);
			}
			if (AnimationCurves.Num() > 0)
			{
				AnimationCurves.Empty();
			}
			if (FloatCurves.Num() > 0)
			{
				FloatCurves.Empty();
			}
			if (Notifies.Num() > 0)
			{
				Notifies.Empty();
			}
			if (Tags.Num() > 0)
			{
				Tags.Empty();
			}
			ClipName = Other.ClipName;
			Duration = Other.Duration;
			TicksPerSecond = Other.TicksPerSecond;
			ClipId = Other.ClipId;
			KeyStorage = Other.KeyStorage;
			RootMotion = Other.RootMotion;
			if (const UINT32 AnimationCurveNum = Other.AnimationCurves.Num<UINT32>(); AnimationCurveNum > 0u)
			{
				for (UINT32 i = 0u; i < AnimationCurveNum; i++)
				{
					AnimationCurves.Add(Other.AnimationCurves[i]);
				}
			}
			if (const UINT32 FloatCurveNum = Other.FloatCurves.Num<UINT32>(); FloatCurveNum > 0u)
			{
				for (UINT32 i = 0u; i < FloatCurveNum; i++)
				{
					FloatCurves.Add(Other.FloatCurves[i]);
				}
			}
			if (const UINT32 NotifyNum = Other.Notifies.Num<UINT32>(); NotifyNum > 0u)
			{
				for (UINT32 i = 0u; i < NotifyNum; i++)
				{
					Notifies.Add(Other.Notifies[i]);
				}
			}
			if (const UINT32 TagNum = Other.Tags.Num<UINT32>(); TagNum > 0u)
			{
				for (UINT32 i = 0u; i < TagNum; i++)
				{
					Tags.Add(Other.Tags[i]);
				}
			}
			return (*this);
		}
		BOOL32 IsValid() const
		{
			const UINT32 AnimationCurveNum = AnimationCurves.Num();
			// A tick rate of 0 is accepted here because some FBX files report it; the player
			// substitutes EEngineSettings::ENGINE_ANIMATION_DEFAULT_TICKS_PER_SECOND. A
			// negative rate is not a valid source value.
			BOOL32 Result = (Duration > 0.0f) && (TicksPerSecond >= 0.0f) && (AnimationCurveNum > 0u);
			if (Result)
			{
				for (UINT32 i = 0u; i < AnimationCurveNum; i++)
				{
					Result = Result && (AnimationCurves[i].IsValid());
				}
			}
			if (Result)
			{
				for (UINT32 i = 0u; i < FloatCurves.Num<UINT32>(); i++)
				{
					Result = Result && (FloatCurves[i].IsValid());
				}
			}
			return Result;
		}

		EString							ClipName;
		FLOAT							Duration;
		FLOAT							TicksPerSecond;
		/*
		* Stable identity of the source take. It is derived from the import path and the raw
		* take name, survives clip renames/merges/per-clip copies, and is independent of the
		* asset name, so two per-clip assets that select the same take share it.
		*/
		UINT64							ClipId;
		/*
		* Packed keys are the runtime quantised form. Float keys are the authoring form and are
		* selected per source when an asset opts out of quantisation (precision/debug content).
		*/
		EAnimationKeyStorageType		KeyStorage;
		// Root motion extraction profile for this clip. Disabled by default; imported from the
		// clip metadata sidecar or authored by retarget baking.
		FAnimationRootMotionProfile	RootMotion;
		// Authoring labels used by tooling/search (for example Motion Matching queries).
		TArray<EString>					Tags;
		TArray<EBoneAnimationCurve>		AnimationCurves;
		TArray<EFloatAnimationCurve>	FloatCurves;
		TArray<FAnimNotifyEvent>		Notifies;
	};

	/*
	* Import-time key reduction and file-time quantisation. Reduction removes interior keys
	* that lie on the linear/slerp path between their neighbours (or are constant), which is
	* the lossless half of the compression work. Quantisation then packs the remaining keys
	* into the runtime representation: 16-bit key times, per-track vector ranges and
	* smallest-three rotations. A runtime load keeps that representation and samples it
	* directly; the editor decodes it back to float keys so authoring is unchanged.
	*/
	namespace EAnimationCompression
	{
		struct FClipStats
		{
		public:
			INT32 OriginalKeys = 0;
			INT32 ReducedKeys = 0;
			PE_NODISCARD INT32 RemovedKeys() const { return (OriginalKeys - ReducedKeys); }
		};

		void ReduceClipKeys(ESkeletonAnimationClip& InOutClip, FClipStats& OutStats);
		/*
		* FNV-1a over the import path and raw take name. The result is stable across reimports
		* of the same source and identical for per-clip assets that select the same take.
		*/
		UINT64 ComputeClipId(const EString& InSourcePath, const EString& InRawClipName);
		// Builds the packed representation of InCurve into OutCurve. OutCurve keeps the bone
		// name and state values; its float key arrays are left empty. InDurationTicks is the
		// clip duration the key times are normalised against.
		void CompressCurve(const EBoneAnimationCurve& InCurve, FLOAT InDurationTicks, EBoneAnimationCurve& OutCurve
			, INT32 InQuantizeBits = 16);
		// Decodes the packed representation into the float key arrays. When bClearCompressed
		// is TRUE the packed arrays are released, which is the editor's load path.
		void DecompressCurve(EBoneAnimationCurve& InOutCurve, FLOAT InDurationTicks, BOOL32 bClearCompressed = TRUE);
		void DecompressClip(ESkeletonAnimationClip& InOutClip, BOOL32 bClearCompressed = TRUE);
		// Samples whichever representation the curve carries. InDuration is the clip duration
		// in ticks, used by the packed key times.
		BOOL32 SampleCurve(const EBoneAnimationCurve& InCurve, FLOAT InKeyTime, FLOAT InDuration, EBoneTransform& OutTransform);
		// Serialised size of the packed representation, including the three key counts and the
		// vector ranges. Save and load both derive their buffers from this number.
		UINT32 GetCompressedCurveBytes(const EBoneAnimationCurve& InCurve);
	}

	class ESkeletonAnimation : public EObjectBase, public EResourceInterface
	{
	public:
		virtual BOOL32	IsResourceValid() const override;
		virtual BOOL32	InitResource() override;
		virtual void	ReleaseResource() override;
	public:
		const EString&							GetAnimationName() const;
		INT32									GetAnimationClipNum() const;
		const ESkeletonAnimationClip*			GetAnimationClip(INT32 InIndex) const;
		const ESkeletonAnimationClip*			GetAnimationClip(const EString& InClipName) const;
		const TArray<ESkeletonAnimationClip>&	GetAnimationClips() const;
		const TMap<EString, INT32>&				GetAnimationClipMapping() const;
		// Mutable access is for the editor, which edits the notify list in place before
		// saving the asset. Runtime playback only reads the clips.
		TArray<ESkeletonAnimationClip>&			GetAnimationClips();
		ESkeletonAnimationClip*					GetAnimationClip(INT32 InIndex);
		ESkeletonAnimationClip*					GetAnimationClip(const EString& InClipName);
		PE_NODISCARD const EString&				GetSkeletonName() const;
		PE_NODISCARD const EString&				GetRootBoneName() const;
		// Quantization grid used when this asset is packed. 16 is the historical precision;
		// the value is stored in the PAsset so an editor re-save keeps the authored option.
		PE_NODISCARD INT32						GetQuantizeBits() const;
	public:
		void	RebuildWholeMapping();
		BOOL32	AddAnimationClip(const ESkeletonAnimationClip& InClip);
		BOOL32	RemoveAnimationClip(INT32 InIndex);
		BOOL32	RemoveAnimationClip(const EString& InClipName);
		void	SetSkeletonName(const EString& InSkeletonName);
		void	SetRootBoneName(const EString& InRootBoneName);
		void	SetQuantizeBits(INT32 InQuantizeBits);
	protected:
		EString							AnimationName;
		/*
		* The skeleton the clip was authored against, when the source or the importer could
		* name it. It is a compatibility hint rather than a hard reference: the runtime bind
		* still resolves each curve by bone name, so a renamed or retargeted skeleton can be
		* used, with a warning when the names differ.
		*/
		EString							SkeletonName;
		EString							RootBoneName;
		INT32							QuantizeBits = 16;
		TArray<ESkeletonAnimationClip>	AnimationClips;
		TMap<EString, INT32>			AnimationClipMapping;
	public:
		ESkeletonAnimation(const EString& InName);
		virtual ~ESkeletonAnimation();
	private:
		friend class EAnimationManager;
	public:
		ESkeletonAnimation() = delete;

		CLASS_REMOVE_COPY_BODY(ESkeletonAnimation)

	};

	class ESkeletonAnimationAsset : public TBaseAsset<ESkeletonAnimation>
	{
	public:
		ESkeletonAnimationAsset(const EString& InAssetPath, const EString& InAssetName
#if ENGINE_EDITOR_ONLY
			, const EString& InDebugName
#endif
		);
		virtual ~ESkeletonAnimationAsset();
	public:
		virtual BOOL32	InitResource() override;
		// Manager-assigned monotonic serial. A reload/COW replacement gets a new serial while
		// the old asset keeps its own, so a live instance can detect a stale binding.
		PE_NODISCARD UINT32 GetPublishSerial() const;
	private:
		friend class EAnimationManager;
	public:
		ESkeletonAnimationAsset() = delete;

		CLASS_REMOVE_COPY_BODY(ESkeletonAnimationAsset)
	private:
		UINT32	PublishSerial = 0u;
	};

	/*
	* Memory report for the animation cache. Key bytes count the actual key arrays only; the
	* float estimate is what the same clips would cost if every packed key were expanded.
	* The editor keeps authored float keys, so both values are usually equal there; a runtime
	* load reports the packed bytes and the larger float estimate.
	*/
	struct FAnimationClipReference
	{
	public:
		UINT64	ClipId = 0u;
		EString	AssetName;
		EString	ClipName;
		INT32	ClipIndex = -1;
	};

	struct FAnimationMemoryStats
	{
	public:
		UINT32	AssetCount = 0u;
		UINT32	ClipCount = 0u;
		UINT64	BoneCurveCount = 0u;
		UINT64	AuthoredBoneKeyCount = 0u;
		UINT64	PackedBoneKeyCount = 0u;
		UINT64	FloatCurveKeyCount = 0u;
		UINT64	RuntimeKeyBytes = 0u;
		UINT64	FloatEquivalentKeyBytes = 0u;
		// Replacement objects parked by COW/reload. They still own their full resource, so this
		// is real session memory that the loaded-asset line above intentionally excludes.
		UINT32	RetiredAssetCount = 0u;
		UINT64	RetiredRuntimeKeyBytes = 0u;
	};

	class EAnimationManager;

	/*
	* RAII reference to a streamed per-clip animation asset. Only assets acquired through
	* AcquireSkeletonAnimationAsset participate in streaming; normal Load calls pin an asset so
	* it is never evicted. The lease is move-only and must not outlive the manager.
	*/
	class FAnimationAssetLease final
	{
	public:
		FAnimationAssetLease() = default;
		~FAnimationAssetLease();
		FAnimationAssetLease(const FAnimationAssetLease&) = delete;
		FAnimationAssetLease& operator=(const FAnimationAssetLease&) = delete;
		FAnimationAssetLease(FAnimationAssetLease&& Other) noexcept;
		FAnimationAssetLease& operator=(FAnimationAssetLease&& Other) noexcept;
		PE_NODISCARD const ESkeletonAnimationAsset* GetAsset() const;
		void Reset();
	private:
		friend class EAnimationManager;
		FAnimationAssetLease(EAnimationManager* InManager, const ESkeletonAnimationAsset* InAsset);
		EAnimationManager*			Manager = nullptr;
		const ESkeletonAnimationAsset*	Asset = nullptr;
	};

	class EAnimationManager : public EManagerBase
	{
		friend class FAnimationAssetLease;
	public:
		typedef TAssetManager<EString, ESkeletonAnimationAsset>	ESkeletonAnimationAssetManager;
	public:
		virtual void	Initialize() override;
		virtual void	ShutDown() override;
		virtual void	Uninit() override;
		PE_NODISCARD FAnimationMemoryStats GetAnimationMemoryStats();
		// Monotonic catalog version. It changes whenever a fresh animation asset is cached or
		// published, so instances can cheaply poll for a replacement without scanning.
		PE_NODISCARD UINT32 GetCatalogVersion() const;
		// Borrowed lookup by the full asset path key. The asset stays valid until the manager
		// releases it; callers that keep it should use Find each catalog change.
		PE_NODISCARD const ESkeletonAnimationAsset* FindSkeletonAnimationAsset(const EString& InFullPathName);
		/*
		* Resolves a stable ClipId against the assets currently in the cache. One source take can
		* be referenced by its bundle and by several per-clip assets, so this returns every hit.
		* The scan is meant for editor/tooling and reference audits, not per-frame playback.
		*/
		void	FindClipReferences(UINT64 InClipId, TArray<FAnimationClipReference>& OutReferences);
	public:
#if ENGINE_EDITOR_ONLY
		/*
		* Imports an animation asset from a raw source file. InSkeletonName and InRootBoneName
		* are the skeleton the clips were authored against and the bone that carries root
		* motion; both may be empty when the source or the importer cannot name them. They are
		* written into the asset and used as compatibility hints, not as hard references.
		*/
		BOOL32	ImportSkeletonAnimation(const EString& InAssetName, const EString& InImportFullPathName, const EString& InSavePath
			, const EString& InSkeletonName = EString(), const EString& InRootBoneName = EString()
			, const EString& InClipName = EString()
			, BOOL32 bInReduceKeys = TRUE, BOOL32 bInQuantizeKeys = TRUE
			, const TArray<EString>& InTags = TArray<EString>()
			, INT32 InQuantizeBits = 16, BOOL32 bInStripRootTranslation = FALSE
			, INT32 InImportBoneLODDepth = 0, const EString& InSyncMarkers = EString());
		/*
		* Builds an animation asset that contains the clips of several source assets. This is a
		* composition step for content that needs clip switching before per-clip assets land;
		* duplicate clip names keep the source asset prefix. The result is saved as a normal
		* animation PAsset and loaded into the cache.
		*/
		BOOL32	MergeAnimationAssets(const EString& InNewAssetName, const TArray<EString>& InSourceAssetNames
			, EString& OutError);
		/*
		* Editor: saves a generated animation resource and publishes it. Takes ownership of
		* InResource on every path. An existing asset is replaced copy-on-write when
		* bInOverwrite is TRUE; otherwise the call fails without touching the cache.
		*/
		BOOL32	SaveGeneratedSkeletonAnimation(const EString& InAssetName, ESkeletonAnimation* InResource
			, BOOL32 bInOverwrite, const ESkeletonAnimationAsset*& OutAsset, EString& OutError);
#endif
		BOOL32	LoadSkeletonAnimationAsset(const EString& InLoadPath, const EString& InLoadName, const ESkeletonAnimationAsset*& OutSkeletonAnimationAsset, const BOOL32 bTryLoad = FALSE);
		/*
		* Streaming v1: acquires a lease on a per-clip animation asset. If the asset was loaded
		* through the normal Load path it is pinned and OutLease is null; otherwise the lease
		* participates in refcounting and TrimUnusedAnimationAssets can evict it when the count
		* reaches zero.
		*/
		BOOL32	AcquireSkeletonAnimationAsset(const EString& InLoadPath, const EString& InLoadName
			, const ESkeletonAnimationAsset*& OutSkeletonAnimationAsset
			, TUniquePtr<FAnimationAssetLease>& OutLease, const BOOL32 bTryLoad = FALSE);
		/*
		* Generic retain lease for a loaded animation asset (pinned or streamed). The lease
		* freezes retired/replaced entries the same way the other animation asset families do.
		*/
		BOOL32	AcquireSkeletonAnimationLeaseByResource(const ESkeletonAnimationAsset* InAsset
			, TUniquePtr<TAssetLease<ESkeletonAnimationAsset, EAnimationManager>>& OutLease);
		void	ReleaseAssetRetain(ESkeletonAnimationAsset* InAsset);
		// Game thread: evicts streamed assets whose leases reached zero.
		void	TrimUnusedAnimationAssets();
		// Live-instance holders keep a retired (reload/COW) asset alive even when its lease
		// count is zero. Instances refresh this set when they rebind or are destroyed.
		void	AddAnimationAssetHolder(const ESkeletonAnimation* InAnimation);
		void	RemoveAnimationAssetHolder(const ESkeletonAnimation* InAnimation);
		// Releases retired assets with no holder and no streamed lease. Called once per frame
		// after animation updates; editor documents that keep a raw asset pinned stay excluded.
		void	TrimRetiredAnimationAssets();
		/*
		* Editor: loads a fresh object from disk, swaps the cache entry and keeps the old object
		* alive for instances that already hold it. OutSkeletonAnimationAsset receives the new
		* object; the previous one keeps serving running instances until they rebind or restart.
		*/
		BOOL32	ReloadSkeletonAnimationAsset(const EString& InLoadPath, const EString& InLoadName
			, const ESkeletonAnimationAsset*& OutSkeletonAnimationAsset, EString& OutError);
		// Editor save: writes the asset back to the path and name it was loaded from. OutError
		// is filled when the resource is invalid or the file could not be replaced.
		BOOL32	SaveSkeletonAnimationAsset(const ESkeletonAnimationAsset* InSkeletonAnimationAsset, EString& OutError);
		// Editor copy-on-write: builds a fresh animation resource with the supplied notify
		// arrays, publishes it into the cache and retires the old object for live instances.
		// Apply does not touch disk; the save variant writes the PAsset after validation.
		BOOL32	ApplySkeletonAnimationAsset(const ESkeletonAnimationAsset* InAsset
			, const TArray<TArray<FAnimNotifyEvent>>& InNotifies
			, const ESkeletonAnimationAsset*& OutAsset, EString& OutError);
		// Editor: same as above, while also replacing the named float-curve draft. A null
		// pointer keeps the source curves (notify-only edit).
		BOOL32	ApplySkeletonAnimationAsset(const ESkeletonAnimationAsset* InAsset
			, const TArray<TArray<FAnimNotifyEvent>>& InNotifies
			, const TArray<TArray<EFloatAnimationCurve>>* InFloatCurves
			, const ESkeletonAnimationAsset*& OutAsset, EString& OutError);
		BOOL32	ApplySkeletonAnimationAsset(const ESkeletonAnimationAsset* InAsset
			, const TArray<TArray<FAnimNotifyEvent>>& InNotifies
			, const TArray<TArray<EString>>* InTags
			, const TArray<TArray<EFloatAnimationCurve>>* InFloatCurves
			, const ESkeletonAnimationAsset*& OutAsset, EString& OutError);
		// Editor: same as above, while also replacing each clip's root motion profile. A
		// null pointer keeps the source profiles.
		BOOL32	ApplySkeletonAnimationAsset(const ESkeletonAnimationAsset* InAsset
			, const TArray<TArray<FAnimNotifyEvent>>& InNotifies
			, const TArray<TArray<EString>>* InTags
			, const TArray<TArray<EFloatAnimationCurve>>* InFloatCurves
			, const TArray<FAnimationRootMotionProfile>* InRootMotions
			, const ESkeletonAnimationAsset*& OutAsset, EString& OutError);
		BOOL32	SaveSkeletonAnimationAssetCopyOnWrite(const ESkeletonAnimationAsset* InAsset
			, const TArray<TArray<FAnimNotifyEvent>>& InNotifies
			, const ESkeletonAnimationAsset*& OutAsset, EString& OutError);
		BOOL32	SaveSkeletonAnimationAssetCopyOnWrite(const ESkeletonAnimationAsset* InAsset
			, const TArray<TArray<FAnimNotifyEvent>>& InNotifies
			, const TArray<TArray<EFloatAnimationCurve>>* InFloatCurves
			, const ESkeletonAnimationAsset*& OutAsset, EString& OutError);
		BOOL32	SaveSkeletonAnimationAssetCopyOnWrite(const ESkeletonAnimationAsset* InAsset
			, const TArray<TArray<FAnimNotifyEvent>>& InNotifies
			, const TArray<TArray<EString>>* InTags
			, const TArray<TArray<EFloatAnimationCurve>>* InFloatCurves
			, const ESkeletonAnimationAsset*& OutAsset, EString& OutError);
		BOOL32	SaveSkeletonAnimationAssetCopyOnWrite(const ESkeletonAnimationAsset* InAsset
			, const TArray<TArray<FAnimNotifyEvent>>& InNotifies
			, const TArray<TArray<EString>>* InTags
			, const TArray<TArray<EFloatAnimationCurve>>* InFloatCurves
			, const TArray<FAnimationRootMotionProfile>* InRootMotions
			, const ESkeletonAnimationAsset*& OutAsset, EString& OutError);
		// Reference index: every animation asset currently resident in the cache.
		void	GetLoadedAssets(TArray<const ESkeletonAnimationAsset*>& OutAssets);
		// Re-applies every standalone notify asset to loaded clip events in place. Event
		// addresses stay stable, so active notify-state windows remain valid.
		void	RefreshNotifyReferences();
		/*
		* Any thread: the animation when it is already loaded, otherwise FALSE and a null output
		* after recording one load request for the load thread (EAssetLoadManager). Never blocks
		* and never reads the disk on the calling thread; ask again next frame. Load* above is the
		* load thread's synchronous half. InImportSource is the editor's fallback for an animation
		* that was never imported: the load thread imports from the raw source and loads again.
		* InOnLoadComplete runs on the load thread once the request is done; see
		* EAssetLoadCompleteType.
		*/
		BOOL32	RequireLoadSkeletonAnimationAsset(const EString& InLoadPath, const EString& InLoadName
			, const ESkeletonAnimationAsset*& OutSkeletonAnimationAsset
			, const FAssetImportSource* InImportSource = nullptr
			, EAssetLoadCompleteType InOnLoadComplete = nullptr);
	private:
		void	ClearSkeletonAnimations();
		// Releases every asset this manager caches. Shared by ShutDown and Uninit so the two
		// paths cannot drift apart.
		void	ReleaseAllAssets();
	private:
		ESkeletonAnimationAsset* LoadSkeletonAnimationAsset(const EString& InLoadPath, const EString& InLoadName, const BOOL32 bTryLoad = FALSE);
		BOOL32 LoadSkeletonAnimationAssetInternal(const EString& InLoadPath, const EString& InLoadName
			, const ESkeletonAnimationAsset*& OutSkeletonAnimationAsset, const BOOL32 bTryLoad);
		void	PinAsset(const ESkeletonAnimationAsset* InAsset);
		void	UntrackStreamedAsset(const ESkeletonAnimationAsset* InAsset);
		void	ReleaseSkeletonAnimationAssetLease(const ESkeletonAnimationAsset* InAsset);
		void	AssignPublishSerial(ESkeletonAnimationAsset* InAsset);
		ESkeletonAnimation* LoadSkeletonAnimationResource(const EString& InLoadPath, const EString& InLoadName, const BOOL32 bTryLoad = FALSE);
		BOOL32 SaveSkeletonAnimationResource(const EString& InSavePath, const EString& InSaveName, const ESkeletonAnimation* InSkeletonAnimationResource);
		BOOL32 BuildAndPublishSkeletonAnimationAsset(const ESkeletonAnimationAsset* InAsset
			, const TArray<TArray<FAnimNotifyEvent>>& InNotifies
			, const TArray<TArray<EString>>* InTags
			, const TArray<TArray<EFloatAnimationCurve>>* InFloatCurves
			, const TArray<FAnimationRootMotionProfile>* InRootMotions, BOOL32 bInSaveToDisk
			, const ESkeletonAnimationAsset*& OutAsset, EString& OutError);
	private:
		ESkeletonAnimationAssetManager	SkeletonAnimationAssetManager;
		mutable EMutex					StreamedMutex;
		TMap<const ESkeletonAnimationAsset*, INT32> StreamedRefCounts;
		// Number of live animation instances currently bound to an asset. Guarded by the same
		// mutex as streamed refcounts; used only to decide whether a retired asset is safe.
		TMap<const ESkeletonAnimation*, INT32> AssetHolderCounts;
		TAtomic<UINT32>					CatalogVersion{ 0u };

		CLASS_MANAGER_VIRTUAL_SINGLETON_BODY(EAnimationManager)

	};

	/*
	* Loads an animation asset, and when the PAsset is not on disk yet and an import source
	* is supplied, imports it from the raw file and loads again. This is the editor's fallback;
	* a shipping build only performs the load.
	*/
	extern void TryLoadSkeletonAnimation(const EString& InLoadPath, const EString& InLoadName,
		const ESkeletonAnimationAsset*& OutAsset,
		const FAssetImportSource* InImportSource = nullptr);

};
