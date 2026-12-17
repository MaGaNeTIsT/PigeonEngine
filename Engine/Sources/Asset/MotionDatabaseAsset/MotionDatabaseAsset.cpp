#include "MotionDatabaseAsset.h"

#include <Animation/MotionMatching/MotionDatabaseBake.h>
#include <AnimationAsset/AnimationAsset.h>
#include <Asset/AssetSourceRegistry.h>
#include <Base/Memory/Memory.h>
#include <Config/EngineConfig.h>
#include <IO/FileHelper.h>
#include <SkeletonAsset/SkeletonAsset.h>
#include <type_traits>
#if ENGINE_EDITOR_ONLY
#include <Development/EditorLogManager.h>
#endif

namespace PigeonEngine
{

	namespace
	{
		constexpr UINT32 MaxMotionDatabaseJsonLength = 16u * 1024u * 1024u;
		constexpr UINT32 MaxMotionDatabasePayloadBytes = 512u * 1024u * 1024u;
		constexpr UINT32 MotionDatabasePayloadHeaderSize = sizeof(UINT32) * 9u + sizeof(UINT64);

		UINT32 ComputePayloadChecksum(const UINT8* InBytes, UINT32 InSize)
		{
			UINT32 Hash = 2166136261u;
			for (UINT32 Index = 0u; Index < InSize; Index++)
			{
				Hash ^= static_cast<UINT32>(InBytes[Index]);
				Hash *= 16777619u;
			}
			return Hash;
		}

		struct FMotionPayloadWriter
		{
			explicit FMotionPayloadWriter(TArray<UINT8>& InOutBytes) : Bytes(InOutBytes) {}
			void WriteBytes(const void* InData, SIZE_T InSize)
			{
				if ((InSize > 0u) && (InData))
				{
					const UINT8* Source = static_cast<const UINT8*>(InData);
					for (SIZE_T Index = 0u; Index < InSize; Index++)
					{
						Bytes.Add(Source[Index]);
					}
				}
			}
			template <typename T> void WriteValue(const T& InValue)
			{
				static_assert(std::is_trivially_copyable<T>::value, "Payload values must be trivially copyable.");
				WriteBytes(&InValue, sizeof(T));
			}
			void WriteString(const EString& InText)
			{
				const UINT32 Length = static_cast<UINT32>(InText.Length());
				WriteValue(Length);
				WriteBytes(*InText, Length);
			}
			void WriteFloatArray(const TArray<FLOAT>& InValues)
			{
				const UINT32 Count = static_cast<UINT32>(InValues.Num());
				WriteValue(Count);
				if (Count > 0u)
				{
					WriteBytes(InValues.GetData(), sizeof(FLOAT) * Count);
				}
			}
			void WriteStringArray(const TArray<EString>& InValues)
			{
				const UINT32 Count = static_cast<UINT32>(InValues.Num());
				WriteValue(Count);
				for (UINT32 Index = 0u; Index < Count; Index++)
				{
					WriteString(InValues[Index]);
				}
			}
			TArray<UINT8>& Bytes;
		};

		struct FMotionPayloadReader
		{
			explicit FMotionPayloadReader(const TArray<UINT8>& InBytes, INT32 InOffset = 0)
				: Bytes(InBytes), Offset(InOffset) {}
			BOOL32 ReadBytes(void* OutData, SIZE_T InSize)
			{
				if ((InSize > static_cast<SIZE_T>(Bytes.Num() - Offset)) || (InSize > 0u && OutData == nullptr))
				{
					return FALSE;
				}
				if (InSize > 0u)
				{
					::memcpy_s(OutData, InSize, Bytes.GetData() + Offset, InSize);
					Offset += static_cast<INT32>(InSize);
				}
				return TRUE;
			}
			template <typename T> BOOL32 ReadValue(T& OutValue)
			{
				return ReadBytes(&OutValue, sizeof(T));
			}
			BOOL32 ReadString(EString& OutText)
			{
				UINT32 Length = 0u;
				if ((!ReadValue(Length)) || (Length > 1024u * 1024u) || (!ReadBytes(nullptr, 0u)))
				{
					return FALSE;
				}
				if (Length > static_cast<UINT32>(Bytes.Num() - Offset))
				{
					return FALSE;
				}
				TArray<CHAR> Buffer;
				Buffer.SetNum(static_cast<INT32>(Length) + 1);
				if (Length > 0u)
				{
					::memcpy_s(Buffer.GetData(), Length, Bytes.GetData() + Offset, Length);
					Offset += static_cast<INT32>(Length);
				}
				Buffer[static_cast<INT32>(Length)] = '\0';
				OutText = EString(Buffer.GetData());
				return TRUE;
			}
			BOOL32 ReadFloatArray(TArray<FLOAT>& OutValues)
			{
				UINT32 Count = 0u;
				if ((!ReadValue(Count)) || (Count > 64u * 1024u * 1024u))
				{
					return FALSE;
				}
				OutValues.SetNum(static_cast<INT32>(Count));
				if (Count > 0u)
				{
					if (!ReadBytes(OutValues.GetData(), sizeof(FLOAT) * Count))
					{
						OutValues.Empty();
						return FALSE;
					}
				}
				return TRUE;
			}
			BOOL32 ReadStringArray(TArray<EString>& OutValues)
			{
				UINT32 Count = 0u;
				if ((!ReadValue(Count)) || (Count > 4096u))
				{
					return FALSE;
				}
				OutValues.SetNum(static_cast<INT32>(Count));
				for (UINT32 Index = 0u; Index < Count; Index++)
				{
					if (!ReadString(OutValues[static_cast<INT32>(Index)]))
					{
						return FALSE;
					}
				}
				return TRUE;
			}
			const TArray<UINT8>& Bytes;
			INT32 Offset = 0;
		};
	}

	BOOL32 SerializeMotionDatabaseBakedPayload(const FMotionDatabaseBakedData& InData
		, const EAnimMotionDatabase& InDatabase, const ESkeleton& InSkeleton
		, const TArray<const ESkeletonAnimation*>& InAnimations
		, TArray<UINT8>& OutBytes, EString& OutError)
	{
		OutBytes.Empty();
		OutError = EString();
		if ((InData.FeatureNum < MotionDatabaseFeatureNum) || (InData.Frames.Num() <= 0)
			|| (InData.Features.Num() <= 0))
		{
			OutError = EString("Motion database baked data is empty or has an invalid layout.");
			return FALSE;
		}
		const FMotionDatabaseFeatureLayout ExpectedLayout = BuildMotionDatabaseFeatureLayout(InDatabase);
		if ((InData.FeatureLayoutVersion != ExpectedLayout.Version)
			|| (InData.FeatureNum != ExpectedLayout.FeatureNum))
		{
			OutError = EString("Motion database baked data layout does not match the recipe.");
			return FALSE;
		}
		TArray<UINT8> Body;
		FMotionPayloadWriter Writer(Body);
		for (INT32 FrameIndex = 0; FrameIndex < InData.Frames.Num(); FrameIndex++)
		{
			const FMotionDatabaseFrame& Frame = InData.Frames[FrameIndex];
			Writer.WriteValue(Frame.ClipIndex);
			Writer.WriteValue(Frame.Time);
			Writer.WriteValue(Frame.FeatureOffset);
			Writer.WriteValue(Frame.Contact.Mask);
			Writer.WriteValue(Frame.Contact.Phase[0]);
			Writer.WriteValue(Frame.Contact.Phase[1]);
		}
		Writer.WriteFloatArray(InData.Features);
		Writer.WriteValue(static_cast<UINT32>(InData.ClipInfos.Num()));
		for (INT32 ClipIndex = 0; ClipIndex < InData.ClipInfos.Num(); ClipIndex++)
		{
			Writer.WriteString(InData.ClipInfos[ClipIndex].AnimationAssetName);
			Writer.WriteString(InData.ClipInfos[ClipIndex].ClipName);
			Writer.WriteValue(InData.ClipInfos[ClipIndex].ClipId);
		}
		Writer.WriteFloatArray(InData.ClipDurations);
		Writer.WriteFloatArray(InData.ClipStartSpeeds);
		Writer.WriteFloatArray(InData.ClipEndSpeeds);
		Writer.WriteValue(InData.MaxClipSpeed);
		Writer.WriteValue(InData.BakeMilliseconds);
		Writer.WriteFloatArray(InData.FeatureMean);
		Writer.WriteFloatArray(InData.FeatureInvStdDev);
		Writer.WriteValue(static_cast<UINT8>((InData.bFeaturesNormalized != FALSE) ? 1u : 0u));
		Writer.WriteValue(InData.FacingFeatureIndex);
		Writer.WriteValue(InData.HistoryFeatureStart);
		Writer.WriteFloatArray(InData.HistoryOffsets);
		Writer.WriteValue(InData.PoseFeatureStart);
		Writer.WriteStringArray(InData.PoseBoneNames);
		Writer.WriteFloatArray(InData.PoseBoneWeights);
		Writer.WriteString(InData.RootBoneName);
		Writer.WriteString(InData.TurnBoneName);
		Writer.WriteValue(InData.TurnUpAxis.x);
		Writer.WriteValue(InData.TurnUpAxis.y);
		Writer.WriteValue(InData.TurnUpAxis.z);
		const UINT32 Checksum = ComputePayloadChecksum(Body.GetData(), static_cast<UINT32>(Body.Num()));
		const UINT64 Fingerprint = ComputeMotionDatabaseBakeFingerprint(InDatabase, InSkeleton, InAnimations);
		FMotionPayloadWriter Header(OutBytes);
		Header.WriteValue(static_cast<UINT32>(MotionDatabaseBakedPayloadMagic));
		Header.WriteValue(static_cast<UINT32>(MotionDatabaseBakedPayloadVersion));
		Header.WriteValue(static_cast<UINT32>(InData.FeatureLayoutVersion));
		Header.WriteValue(static_cast<UINT32>(InData.FeatureNum));
		Header.WriteValue(static_cast<UINT32>(InData.Frames.Num()));
		Header.WriteValue(static_cast<UINT32>(InData.ClipInfos.Num()));
		Header.WriteValue(static_cast<UINT32>(InData.Features.Num()));
		Header.WriteValue(static_cast<UINT32>(Body.Num()));
		Header.WriteValue(Checksum);
		Header.WriteValue(Fingerprint);
		Header.WriteBytes(Body.GetData(), static_cast<SIZE_T>(Body.Num()));
		return TRUE;
	}

	BOOL32 DeserializeMotionDatabaseBakedPayload(const TArray<UINT8>& InBytes
		, const EAnimMotionDatabase& InDatabase, const ESkeleton& InSkeleton
		, const TArray<const ESkeletonAnimation*>& InAnimations
		, FMotionDatabaseBakedData& OutData, EString& OutError)
	{
		OutData = FMotionDatabaseBakedData();
		OutError = EString();
		if (InBytes.Num() < static_cast<INT32>(MotionDatabasePayloadHeaderSize))
		{
			OutError = EString("Motion database baked payload is truncated.");
			return FALSE;
		}
		FMotionPayloadReader Header(InBytes);
		UINT32 Magic = 0u;
		UINT32 Version = 0u;
		UINT32 LayoutVersion = 0u;
		UINT32 FeatureNum = 0u;
		UINT32 FrameNum = 0u;
		UINT32 ClipInfoNum = 0u;
		UINT32 FeatureValueNum = 0u;
		UINT32 BodySize = 0u;
		UINT32 Checksum = 0u;
		UINT64 Fingerprint = 0u;
		if ((!Header.ReadValue(Magic)) || (!Header.ReadValue(Version)) || (!Header.ReadValue(LayoutVersion))
			|| (!Header.ReadValue(FeatureNum)) || (!Header.ReadValue(FrameNum)) || (!Header.ReadValue(ClipInfoNum))
			|| (!Header.ReadValue(FeatureValueNum)) || (!Header.ReadValue(BodySize)) || (!Header.ReadValue(Checksum))
			|| (!Header.ReadValue(Fingerprint)))
		{
			OutError = EString("Motion database baked payload header is truncated.");
			return FALSE;
		}
		if (Magic != MotionDatabaseBakedPayloadMagic)
		{
			OutError = EString("Motion database baked payload has an invalid magic value.");
			return FALSE;
		}
		if (Version != MotionDatabaseBakedPayloadVersion)
		{
			OutError = EString("Motion database baked payload version is unsupported.");
			return FALSE;
		}
		if ((LayoutVersion != MotionDatabaseFeatureLayoutVersion)
			|| (FeatureNum < static_cast<UINT32>(MotionDatabaseFeatureNum)))
		{
			OutError = EString("Motion database baked payload feature layout is stale.");
			return FALSE;
		}
		const FMotionDatabaseFeatureLayout ExpectedLayout = BuildMotionDatabaseFeatureLayout(InDatabase);
		if ((FeatureNum != static_cast<UINT32>(ExpectedLayout.FeatureNum))
			|| (ClipInfoNum != static_cast<UINT32>(InDatabase.Clips.Num()))
			|| (FrameNum <= 0u) || (FrameNum > 4000000u)
			|| (BodySize != static_cast<UINT32>(InBytes.Num() - static_cast<INT32>(MotionDatabasePayloadHeaderSize))))
		{
			OutError = EString("Motion database baked payload layout or count is stale.");
			return FALSE;
		}
		const UINT8* BodyBytes = InBytes.GetData() + MotionDatabasePayloadHeaderSize;
		if (ComputePayloadChecksum(BodyBytes, BodySize) != Checksum)
		{
			OutError = EString("Motion database baked payload checksum is invalid.");
			return FALSE;
		}
		const UINT64 ExpectedFingerprint = ComputeMotionDatabaseBakeFingerprint(InDatabase, InSkeleton, InAnimations);
		if (Fingerprint != ExpectedFingerprint)
		{
			OutError = EString("Motion database baked payload fingerprint is stale.");
			return FALSE;
		}
		if ((FeatureValueNum != FrameNum * FeatureNum) || (FeatureValueNum > 64u * 1024u * 1024u))
		{
			OutError = EString("Motion database baked payload feature count is invalid.");
			return FALSE;
		}
		FMotionPayloadReader Reader(InBytes, static_cast<INT32>(MotionDatabasePayloadHeaderSize));
		OutData.FeatureLayoutVersion = static_cast<INT32>(LayoutVersion);
		OutData.FeatureNum = static_cast<INT32>(FeatureNum);
		OutData.Frames.SetNum(static_cast<INT32>(FrameNum));
		for (UINT32 FrameIndex = 0u; FrameIndex < FrameNum; FrameIndex++)
		{
			FMotionDatabaseFrame& Frame = OutData.Frames[static_cast<INT32>(FrameIndex)];
			if ((!Reader.ReadValue(Frame.ClipIndex)) || (!Reader.ReadValue(Frame.Time))
				|| (!Reader.ReadValue(Frame.FeatureOffset)) || (!Reader.ReadValue(Frame.Contact.Mask))
				|| (!Reader.ReadValue(Frame.Contact.Phase[0])) || (!Reader.ReadValue(Frame.Contact.Phase[1])))
			{
				OutError = EString("Motion database baked payload frame table is truncated.");
				return FALSE;
			}
			if ((Frame.ClipIndex < 0) || (Frame.ClipIndex >= static_cast<INT32>(ClipInfoNum))
				|| (Frame.FeatureOffset + FeatureNum > FeatureValueNum))
			{
				OutError = EString("Motion database baked payload frame entry is invalid.");
				return FALSE;
			}
		}
		if ((!Reader.ReadFloatArray(OutData.Features)) || (OutData.Features.Num() != static_cast<INT32>(FeatureValueNum)))
		{
			OutError = EString("Motion database baked payload feature table is invalid.");
			return FALSE;
		}
		UINT32 StoredClipInfoNum = 0u;
		if ((!Reader.ReadValue(StoredClipInfoNum)) || (StoredClipInfoNum != ClipInfoNum))
		{
			OutError = EString("Motion database baked payload clip table is invalid.");
			return FALSE;
		}
		OutData.ClipInfos.SetNum(static_cast<INT32>(StoredClipInfoNum));
		for (UINT32 ClipIndex = 0u; ClipIndex < StoredClipInfoNum; ClipIndex++)
		{
			FMotionDatabaseClipInfo& ClipInfo = OutData.ClipInfos[static_cast<INT32>(ClipIndex)];
			if ((!Reader.ReadString(ClipInfo.AnimationAssetName)) || (!Reader.ReadString(ClipInfo.ClipName))
				|| (!Reader.ReadValue(ClipInfo.ClipId)))
			{
				OutError = EString("Motion database baked payload clip table is truncated.");
				return FALSE;
			}
			const FMotionDatabaseClip& RecipeClip = InDatabase.Clips[static_cast<INT32>(ClipIndex)];
			if ((ClipInfo.AnimationAssetName != RecipeClip.AnimationAssetName)
				|| (ClipInfo.ClipName != RecipeClip.ClipName))
			{
				OutError = EString("Motion database baked payload clip metadata is stale.");
				return FALSE;
			}
		}
		if ((!Reader.ReadFloatArray(OutData.ClipDurations)) || (!Reader.ReadFloatArray(OutData.ClipStartSpeeds))
			|| (!Reader.ReadFloatArray(OutData.ClipEndSpeeds))
			|| (OutData.ClipDurations.Num() != static_cast<INT32>(ClipInfoNum))
			|| (OutData.ClipStartSpeeds.Num() != static_cast<INT32>(ClipInfoNum))
			|| (OutData.ClipEndSpeeds.Num() != static_cast<INT32>(ClipInfoNum))
			|| (!Reader.ReadValue(OutData.MaxClipSpeed)) || (!Reader.ReadValue(OutData.BakeMilliseconds))
			|| (!Reader.ReadFloatArray(OutData.FeatureMean)) || (!Reader.ReadFloatArray(OutData.FeatureInvStdDev)))
		{
			OutError = EString("Motion database baked payload statistics table is invalid.");
			return FALSE;
		}
		UINT8 bNormalized = 0u;
		if ((!Reader.ReadValue(bNormalized)) || (!Reader.ReadValue(OutData.FacingFeatureIndex))
			|| (!Reader.ReadValue(OutData.HistoryFeatureStart)) || (!Reader.ReadFloatArray(OutData.HistoryOffsets))
			|| (!Reader.ReadValue(OutData.PoseFeatureStart)) || (!Reader.ReadStringArray(OutData.PoseBoneNames))
			|| (!Reader.ReadFloatArray(OutData.PoseBoneWeights)) || (!Reader.ReadString(OutData.RootBoneName))
			|| (!Reader.ReadString(OutData.TurnBoneName)) || (!Reader.ReadValue(OutData.TurnUpAxis.x))
			|| (!Reader.ReadValue(OutData.TurnUpAxis.y)) || (!Reader.ReadValue(OutData.TurnUpAxis.z)))
		{
			OutError = EString("Motion database baked payload layout metadata is truncated.");
			return FALSE;
		}
		OutData.bFeaturesNormalized = ((bNormalized != 0u) ? TRUE : FALSE);
		if ((OutData.FacingFeatureIndex != ExpectedLayout.FacingIndex)
			|| (OutData.HistoryFeatureStart != ExpectedLayout.HistoryStart)
			|| (OutData.HistoryOffsets.Num() != ExpectedLayout.HistorySampleNum)
			|| (OutData.PoseFeatureStart != ExpectedLayout.PoseStart)
			|| (OutData.PoseBoneNames.Num() != ExpectedLayout.PoseSampleNum)
			|| (OutData.PoseBoneWeights.Num() != OutData.PoseBoneNames.Num()))
		{
			OutError = EString("Motion database baked payload feature layout metadata is stale.");
			return FALSE;
		}
		if ((OutData.FeatureMean.Num() > 0) && (OutData.FeatureMean.Num() != OutData.FeatureNum))
		{
			OutError = EString("Motion database baked payload normalization table is invalid.");
			return FALSE;
		}
		if ((OutData.FeatureInvStdDev.Num() > 0) && (OutData.FeatureInvStdDev.Num() != OutData.FeatureNum))
		{
			OutError = EString("Motion database baked payload normalization table is invalid.");
			return FALSE;
		}
		for (INT32 ClipIndex = 0; (ClipIndex < OutData.ClipInfos.Num()) && (ClipIndex < InAnimations.Num()); ClipIndex++)
		{
			const ESkeletonAnimation* Animation = InAnimations[ClipIndex];
			if (!Animation)
			{
				continue;
			}
			const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(OutData.ClipInfos[ClipIndex].ClipName);
			if ((Clip) && (Clip->ClipId != 0u) && (OutData.ClipInfos[ClipIndex].ClipId != Clip->ClipId))
			{
				OutError = EString("Motion database baked payload clip identity is stale.");
				return FALSE;
			}
		}
		FAnimMotionDatabaseSearch::RebuildSearchTables(OutData, InDatabase);
		if (OutData.Frames.Num() <= 0)
		{
			OutError = EString("Motion database baked payload has no frames.");
			return FALSE;
		}
		return TRUE;
	}

	EMotionDatabaseAsset::EMotionDatabaseAsset(const EString& InAssetPath, const EString& InAssetName
#if ENGINE_EDITOR_ONLY
		, const EString& InDebugName
#endif
	) : TBaseAsset<EAnimMotionDatabase>(InAssetPath, InAssetName
#if ENGINE_EDITOR_ONLY
		, InDebugName
#endif
	)
	{
	}

	EMotionDatabaseAsset::~EMotionDatabaseAsset()
	{
	}

	EMotionDatabaseBakedPayloadStatus EMotionDatabaseAsset::GetLastPayloadStatus() const
	{
		return LastPayloadStatus;
	}

	const EString& EMotionDatabaseAsset::GetLastPayloadError() const
	{
		return LastPayloadError;
	}

	TSharedPtr<const FMotionDatabaseBakedData> EMotionDatabaseAsset::GetCachedBakedData() const
	{
		EScopedLock Lock(BakedDataMutex);
		return CachedBakedData;
	}

	UINT32 EMotionDatabaseAsset::GetPublishSerial() const
	{
		return PublishSerial;
	}

	BOOL32 EMotionDatabaseAsset::InitResource()
	{
		if (IsInitialized())
		{
			return TRUE;
		}
		bIsInitialized = TRUE;
		return TRUE;
	}

	BOOL32 EMotionDatabaseAsset::AcquireBakedData(const ESkeleton& InSkeleton
		, const TArray<const ESkeletonAnimation*>& InAnimations
		, TSharedPtr<const FMotionDatabaseBakedData>& OutData
		, BOOL32& bOutBakedNow, FLOAT& OutBakeMilliseconds, EString& OutError) const
	{
		OutData.reset();
		bOutBakedNow = FALSE;
		OutBakeMilliseconds = 0.0f;
		OutError = EString();
		const EAnimMotionDatabase* Database = GetStoragedResource();
		if (!Database)
		{
			OutError = EString("Motion database asset has no stored resource.");
			return FALSE;
		}
		EScopedLock Lock(BakedDataMutex);
		const UINT64 Fingerprint = ComputeMotionDatabaseBakeFingerprint(*Database, InSkeleton
			, InAnimations);
		if ((CachedBakedData) && (CachedBakeResource == Database)
			&& (CachedBakeFingerprint == Fingerprint))
		{
			OutData = CachedBakedData;
			OutBakeMilliseconds = CachedBakedData->BakeMilliseconds;
			return TRUE;
		}
		const BOOL32 bHadPayload = ((Database->BakedPayloadBytes.Num() > 0) ? TRUE : FALSE);
		if (bHadPayload != FALSE)
		{
			TSharedPtr<FMotionDatabaseBakedData> PayloadData
				= EMemory::MakeShared<FMotionDatabaseBakedData>();
			if (PayloadData)
			{
				EString PayloadError;
				if (DeserializeMotionDatabaseBakedPayload(Database->BakedPayloadBytes
					, *Database, InSkeleton, InAnimations, *PayloadData, PayloadError))
				{
					CachedBakeResource = Database;
					CachedBakeFingerprint = Fingerprint;
					CachedBakedData = PayloadData;
					OutData = PayloadData;
					bOutBakedNow = FALSE;
					OutBakeMilliseconds = PayloadData->BakeMilliseconds;
					LastPayloadStatus = EMotionDatabaseBakedPayloadStatus::Valid;
					LastPayloadError = EString();
					return TRUE;
				}
				const BOOL32 bStale = ((PayloadError.Find(EString(PE_TEXT("fingerprint"))) >= 0)
					|| (PayloadError.Find(EString(PE_TEXT("layout"))) >= 0)
					|| (PayloadError.Find(EString(PE_TEXT("stale"))) >= 0)) ? TRUE : FALSE;
				LastPayloadStatus = ((bStale != FALSE)
					? EMotionDatabaseBakedPayloadStatus::Stale : EMotionDatabaseBakedPayloadStatus::Invalid);
				LastPayloadError = PayloadError;
				PE_LOG_WARN(EString(PE_TEXT("Motion database baked payload ignored: ")) + PayloadError);
			}
		}
		else
		{
			LastPayloadStatus = EMotionDatabaseBakedPayloadStatus::None;
			LastPayloadError = EString();
		}
		TSharedPtr<FMotionDatabaseBakedData> NewData
			= EMemory::MakeShared<FMotionDatabaseBakedData>();
		if (!NewData)
		{
			OutError = EString("Could not allocate Motion database baked data.");
			return FALSE;
		}
		EString BakeError;
		if (!FAnimMotionDatabaseBaker::Bake(*Database, InSkeleton, InAnimations, *NewData, BakeError))
		{
			OutError = EString("Motion database bake failed: ") + BakeError;
			return FALSE;
		}
		CachedBakeResource = Database;
		CachedBakeFingerprint = Fingerprint;
		CachedBakedData = NewData;
		OutData = NewData;
		bOutBakedNow = TRUE;
		OutBakeMilliseconds = NewData->BakeMilliseconds;
		if (bHadPayload != FALSE)
		{
			LastPayloadStatus = EMotionDatabaseBakedPayloadStatus::Rebuilt;
		}
		return TRUE;
	}

	EMotionDatabaseManager::EMotionDatabaseManager()
	{
	}

	EMotionDatabaseManager::~EMotionDatabaseManager()
	{
	}

	void EMotionDatabaseManager::Initialize()
	{
	}

	void EMotionDatabaseManager::ShutDown()
	{
		ReleaseAllAssets();
	}

	void EMotionDatabaseManager::Uninit()
	{
		ReleaseAllAssets();
	}

	void EMotionDatabaseManager::ReleaseAllAssets()
	{
		ClearMotionDatabases();
	}

	UINT32 EMotionDatabaseManager::GetCatalogVersion() const
	{
		return CatalogVersion.Load();
	}

	void EMotionDatabaseManager::AssignPublishSerial(EMotionDatabaseAsset* InAsset)
	{
		if (InAsset)
		{
			InAsset->PublishSerial = CatalogVersion.FetchAdd(1u) + 1u;
		}
	}

	void EMotionDatabaseManager::ClearMotionDatabases()
	{
		MotionDatabaseAssetManager.Clear();
	}

#if ENGINE_EDITOR_ONLY
	BOOL32 EMotionDatabaseManager::ImportMotionDatabase(const EString& InAssetName
		, const EString& InJsonFullPathName, const EString& InSavePath)
	{
		EString JsonText;
		if (!EFileHelper::ReadFileAsString(InJsonFullPathName, JsonText))
		{
			PE_LOG_WARN(EString("Motion database importer could not read '") + InJsonFullPathName + EString("'."));
			return FALSE;
		}
		EString Error;
		EAnimMotionDatabase* Database = BuildTransientMotionDatabase(JsonText, Error);
		if (!Database)
		{
			PE_LOG_WARN(EString("Motion database importer rejected '") + InJsonFullPathName + EString("': ") + Error);
			return FALSE;
		}
		delete Database;
		return SaveMotionDatabaseResource(InSavePath, InAssetName, JsonText);
	}

	BOOL32 EMotionDatabaseManager::ApplyMotionDatabaseAsset(const EMotionDatabaseAsset* InAsset
		, const EString& InJsonText, const EMotionDatabaseAsset*& OutAsset, EString& OutError
		, const TArray<UINT8>* InBakedPayload)
	{
		return BuildAndPublishMotionDatabaseAsset(InAsset, InJsonText, InBakedPayload, FALSE, OutAsset, OutError);
	}

	BOOL32 EMotionDatabaseManager::SaveMotionDatabaseAssetCopyOnWrite(const EMotionDatabaseAsset* InAsset
		, const EString& InJsonText, const EMotionDatabaseAsset*& OutAsset, EString& OutError
		, const TArray<UINT8>* InBakedPayload)
	{
		return BuildAndPublishMotionDatabaseAsset(InAsset, InJsonText, InBakedPayload, TRUE, OutAsset, OutError);
	}

	BOOL32 EMotionDatabaseManager::BuildAndPublishMotionDatabaseAsset(const EMotionDatabaseAsset* InAsset
		, const EString& InJsonText, const TArray<UINT8>* InBakedPayload, BOOL32 bInSaveToDisk
		, const EMotionDatabaseAsset*& OutAsset, EString& OutError)
	{
		OutAsset = nullptr;
		OutError = EString();
		if (!InAsset)
		{
			OutError = EString("Null motion database asset.");
			return FALSE;
		}

		EAnimMotionDatabase* NewResource = BuildTransientMotionDatabase(InJsonText, OutError);
		if (!NewResource)
		{
			return FALSE;
		}
		if (NewResource->Name.Length() <= 0u)
		{
			NewResource->Name = InAsset->GetAssetName();
		}
		if ((InBakedPayload) && (InBakedPayload->Num() > 0))
		{
			NewResource->BakedPayloadBytes = *InBakedPayload;
		}

		EMotionDatabaseAsset* FreshAsset = new EMotionDatabaseAsset(InAsset->GetAssetPath()
			, InAsset->GetAssetName(), InAsset->GetAssetName());
		if (!(FreshAsset->StorageResourceInternal([NewResource]() -> EAnimMotionDatabase*
			{
				return NewResource;
			})))
		{
			delete NewResource;
			delete FreshAsset;
			OutError = EString("Failed to build the new motion database resource.");
			return FALSE;
		}
		if (!(FreshAsset->InitResource()))
		{
			delete FreshAsset;
			OutError = EString("Motion database resource did not initialize.");
			return FALSE;
		}
		if (bInSaveToDisk != FALSE)
		{
			if (!SaveMotionDatabaseResource(FreshAsset->GetAssetPath(), FreshAsset->GetAssetName(), InJsonText
				, ((NewResource->BakedPayloadBytes.Num() > 0) ? &NewResource->BakedPayloadBytes : nullptr)))
			{
				delete FreshAsset;
				OutError = EString(PE_TEXT("Failed to write motion database asset: "))
					+ InAsset->GetAssetPath() + InAsset->GetAssetName();
				return FALSE;
			}
		}

		const EString FullPathName = FreshAsset->GetAssetFullPathName();
		AssignPublishSerial(FreshAsset);
		EMotionDatabaseAsset* OldAsset = MotionDatabaseAssetManager.Detach(FullPathName);
		if (MotionDatabaseAssetManager.Add(FullPathName, FreshAsset, FALSE) == 0u)
		{
			if (OldAsset && (MotionDatabaseAssetManager.Add(FullPathName, OldAsset, FALSE) == 0u))
			{
				MotionDatabaseAssetManager.RetireDetached(OldAsset);
			}
			delete FreshAsset;
			OutError = EString(PE_TEXT("Failed to publish motion database asset: ")) + FullPathName;
			return FALSE;
		}
		MotionDatabaseAssetManager.RetireDetached(OldAsset);
		OutAsset = FreshAsset;
		return TRUE;
	}
#endif

	BOOL32 EMotionDatabaseManager::LoadMotionDatabaseAsset(const EString& InLoadPath, const EString& InLoadName
		, const EMotionDatabaseAsset*& OutAsset)
	{
		OutAsset = nullptr;
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);
		if (EMotionDatabaseAsset* CachedAsset = MotionDatabaseAssetManager.Find(FullPathName))
		{
			OutAsset = CachedAsset;
			return TRUE;
		}

		EString Error;
		EAnimMotionDatabase* LoadedResource = LoadMotionDatabaseResource(InLoadPath, InLoadName, Error);
#if ENGINE_EDITOR_ONLY
		if (!LoadedResource)
		{
			FAssetImportSource ImportSource;
			if (EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::MOTION_DATABASE, InLoadName, ImportSource))
			{
				const EString JsonPath = ImportSource.ImportPath + ImportSource.ImportName
					+ EString(PE_TEXT(".")) + ImportSource.ImportFileType;
				if (ImportMotionDatabase(InLoadName, JsonPath, InLoadPath))
				{
					LoadedResource = LoadMotionDatabaseResource(InLoadPath, InLoadName, Error);
				}
			}
		}
#endif
		if ((!LoadedResource) || (!LoadedResource->IsResourceValid()))
		{
			delete LoadedResource;
			return FALSE;
		}

		EMotionDatabaseAsset* NewAsset = new EMotionDatabaseAsset(InLoadPath, InLoadName
#if ENGINE_EDITOR_ONLY
			, InLoadName
#endif
		);
		if (!(NewAsset->StorageResourceInternal([LoadedResource]() -> EAnimMotionDatabase*
			{
				return LoadedResource;
			})))
		{
			delete NewAsset;
			return FALSE;
		}
		if (!(NewAsset->InitResource()))
		{
			delete NewAsset;
			return FALSE;
		}
		if (MotionDatabaseAssetManager.Add(FullPathName, NewAsset, TRUE) == 0u)
		{
			delete NewAsset;
			return FALSE;
		}
		OutAsset = NewAsset;
		return TRUE;
	}

	BOOL32 EMotionDatabaseManager::RequireLoadMotionDatabaseAsset(const EString& InLoadPath, const EString& InLoadName
		, const EMotionDatabaseAsset*& OutAsset, EAssetLoadCompleteType InOnLoadComplete)
	{
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);
		if (EMotionDatabaseAsset* CachedAsset = MotionDatabaseAssetManager.Find(FullPathName))
		{
			OutAsset = CachedAsset;
			return TRUE;
		}
		OutAsset = nullptr;
		EAssetLoadManager::GetManagerSingleton()->RequestLoad(
			MakeAssetLoadRequestKey(PE_TEXT("MotionDatabase"), FullPathName),
			[InLoadPath, InLoadName]() -> BOOL32
			{
				const EMotionDatabaseAsset* LoadedAsset = nullptr;
				return EMotionDatabaseManager::GetManagerSingleton()->LoadMotionDatabaseAsset(
					InLoadPath, InLoadName, LoadedAsset);
			},
			static_cast<EAssetLoadCompleteType&&>(InOnLoadComplete));
		return FALSE;
	}

	EAnimMotionDatabase* EMotionDatabaseManager::BuildTransientMotionDatabaseResource(const EString& InJsonText
		, EString& OutError)
	{
		return BuildTransientMotionDatabase(InJsonText, OutError);
	}

	void EMotionDatabaseManager::GetLoadedAssets(TArray<const EMotionDatabaseAsset*>& OutAssets)
	{
		OutAssets.Empty();
		TArray<EMotionDatabaseAsset*> LoadedAssets;
		MotionDatabaseAssetManager.GenerateValueArray(LoadedAssets);
		for (INT32 AssetIndex = 0; AssetIndex < LoadedAssets.Num(); AssetIndex++)
		{
			if (LoadedAssets[AssetIndex])
			{
				OutAssets.Add(LoadedAssets[AssetIndex]);
			}
		}
	}

	EMotionDatabaseAsset* EMotionDatabaseManager::LoadMotionDatabaseAsset(const EString& InLoadPath
		, const EString& InLoadName)
	{
		const EMotionDatabaseAsset* LoadedAsset = nullptr;
		if (!LoadMotionDatabaseAsset(InLoadPath, InLoadName, LoadedAsset))
		{
			return nullptr;
		}
		return const_cast<EMotionDatabaseAsset*>(LoadedAsset);
	}

	EAnimMotionDatabase* EMotionDatabaseManager::LoadMotionDatabaseResource(const EString& InLoadPath
		, const EString& InLoadName, EString& OutError)
	{
		OutError = EString();
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);
		void* ReadFileMem = nullptr;
		ULONG ReadFileSize = 0u;
		if ((!EFileHelper::ReadFileAsBinary(FullPathName, ReadFileMem, ReadFileSize)) || (!ReadFileMem))
		{
			OutError = EString("Could not read motion database PAsset '") + FullPathName + EString("'.");
			return nullptr;
		}

		const BYTE* Cursor = static_cast<const BYTE*>(ReadFileMem);
		LONGLONG Remaining = static_cast<LONGLONG>(ReadFileSize);
		if (Remaining < static_cast<LONGLONG>(sizeof(UINT32) * 2u))
		{
			OutError = EString("Motion database PAsset header is truncated.");
			delete[] static_cast<CHAR*>(ReadFileMem);
			return nullptr;
		}
		const UINT32 AssetType = *reinterpret_cast<const UINT32*>(Cursor);
		Cursor += sizeof(UINT32);
		Remaining -= sizeof(UINT32);
		if (AssetType != static_cast<UINT32>(EAssetType::ASSET_TYPE_ANIM_MOTION_DATABASE))
		{
			OutError = EString("Asset is not a motion database.");
			delete[] static_cast<CHAR*>(ReadFileMem);
			return nullptr;
		}
		const UINT32 JsonLength = *reinterpret_cast<const UINT32*>(Cursor);
		Cursor += sizeof(UINT32);
		Remaining -= sizeof(UINT32);
		if ((JsonLength == 0u) || (JsonLength > MaxMotionDatabaseJsonLength)
			|| (Remaining < static_cast<LONGLONG>(JsonLength)))
		{
			OutError = EString("Motion database JSON length is invalid.");
			delete[] static_cast<CHAR*>(ReadFileMem);
			return nullptr;
		}
		TArray<CHAR> JsonBuffer;
		JsonBuffer.SetNum(static_cast<INT32>(JsonLength) + 1);
		::memcpy_s(JsonBuffer.GetData(), JsonLength, Cursor, JsonLength);
		JsonBuffer[static_cast<INT32>(JsonLength)] = '\0';
		const EString JsonText(JsonBuffer.GetData());
		TArray<UINT8> LoadedPayload;
		const LONGLONG PayloadLength = Remaining - static_cast<LONGLONG>(JsonLength);
		if ((PayloadLength > 0) && (PayloadLength <= static_cast<LONGLONG>(MaxMotionDatabasePayloadBytes)))
		{
			LoadedPayload.SetNum(static_cast<INT32>(PayloadLength));
			::memcpy_s(LoadedPayload.GetData(), static_cast<SIZE_T>(PayloadLength)
				, Cursor + JsonLength, static_cast<SIZE_T>(PayloadLength));
		}
		delete[] static_cast<CHAR*>(ReadFileMem);

		EAnimMotionDatabase* Database = BuildTransientMotionDatabase(JsonText, OutError);
		if (Database)
		{
			Database->BakedPayloadBytes = LoadedPayload;
		}
		if ((!Database) || (Database->Name.Length() <= 0u))
		{
			if (Database)
			{
				Database->Name = InLoadName;
			}
			return Database;
		}
		return Database;
	}

	BOOL32 EMotionDatabaseManager::SaveMotionDatabaseResource(const EString& InSavePath, const EString& InSaveName
		, const EString& InJsonText, const TArray<UINT8>* InBakedPayload)
	{
		const EString FullPathName = MakeAssetFullPathName(InSavePath, InSaveName);
		const UINT32 JsonLength = static_cast<UINT32>(InJsonText.Length() + 1u);
		const ULONG PayloadSize = ((InBakedPayload) ? static_cast<ULONG>(InBakedPayload->Num()) : 0u);
		const ULONG OutputSize = sizeof(UINT32) + sizeof(UINT32) + JsonLength + PayloadSize;
		BYTE* OutputMem = new BYTE[OutputSize];
		BYTE* Cursor = OutputMem;
		*reinterpret_cast<UINT32*>(Cursor) = static_cast<UINT32>(EAssetType::ASSET_TYPE_ANIM_MOTION_DATABASE);
		Cursor += sizeof(UINT32);
		*reinterpret_cast<UINT32*>(Cursor) = JsonLength;
		Cursor += sizeof(UINT32);
		::memcpy_s(Cursor, JsonLength, *InJsonText, JsonLength);
		if ((PayloadSize > 0u) && (InBakedPayload))
		{
			::memcpy_s(Cursor + JsonLength, PayloadSize, InBakedPayload->GetData(), PayloadSize);
		}
		const BOOL32 Result = EFileHelper::SaveBytesToFileAtomic(FullPathName, OutputMem, OutputSize);
		delete[] OutputMem;
		return Result;
	}


	BOOL32 EMotionDatabaseManager::AcquireMotionDatabaseAsset(const EString& InLoadPath, const EString& InLoadName
		, const EMotionDatabaseAsset*& OutAsset, TUniquePtr<TAssetLease<EMotionDatabaseAsset, EMotionDatabaseManager>>& OutLease)
	{
		OutAsset = nullptr;
		OutLease.reset();
		const EMotionDatabaseAsset* LoadedAsset = nullptr;
		if ((!LoadMotionDatabaseAsset(InLoadPath, InLoadName, LoadedAsset)) || (!LoadedAsset))
		{
			return FALSE;
		}
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);
		EMotionDatabaseAsset* RetainedAsset = MotionDatabaseAssetManager.FindAndRetain(FullPathName);
		if (!RetainedAsset)
		{
			return FALSE;
		}
		OutAsset = RetainedAsset;
		OutLease.reset(new TAssetLease<EMotionDatabaseAsset, EMotionDatabaseManager>(this, RetainedAsset));
		return TRUE;
	}

	BOOL32 EMotionDatabaseManager::AcquireMotionDatabaseLeaseByResource(const EAnimMotionDatabase* InResource
		, TUniquePtr<TAssetLease<EMotionDatabaseAsset, EMotionDatabaseManager>>& OutLease)
	{
		OutLease.reset();
		if (!InResource)
		{
			return FALSE;
		}
		TArray<EMotionDatabaseAsset*> Assets;
		MotionDatabaseAssetManager.GenerateValueArray(Assets);
		TArray<EMotionDatabaseAsset*> RetiredAssets;
		MotionDatabaseAssetManager.GenerateRetiredValueArray(RetiredAssets);
		for (INT32 RetiredIndex = 0; RetiredIndex < RetiredAssets.Num(); RetiredIndex++)
		{
			Assets.Add(RetiredAssets[RetiredIndex]);
		}
		for (INT32 Index = 0; Index < Assets.Num(); Index++)
		{
			EMotionDatabaseAsset* Asset = Assets[Index];
			if ((Asset) && (Asset->GetStoragedResource() == InResource)
				&& (MotionDatabaseAssetManager.RetainAsset(Asset)))
			{
				OutLease.reset(new TAssetLease<EMotionDatabaseAsset, EMotionDatabaseManager>(this, Asset));
				return TRUE;
			}
		}
		return FALSE;
	}

	void EMotionDatabaseManager::ReleaseAssetRetain(EMotionDatabaseAsset* InAsset)
	{
		MotionDatabaseAssetManager.ReleaseAssetRetain(InAsset);
	}
}
