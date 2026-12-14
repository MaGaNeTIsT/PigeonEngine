#include "MotionDatabaseAsset.h"

#include <Animation/MotionMatching/MotionDatabaseBake.h>
#include <Asset/AssetSourceRegistry.h>
#include <Base/Memory/Memory.h>
#include <Config/EngineConfig.h>
#include <IO/FileHelper.h>
#include <SkeletonAsset/SkeletonAsset.h>
#if ENGINE_EDITOR_ONLY
#include <Development/EditorLogManager.h>
#endif

namespace PigeonEngine
{

	namespace
	{
		constexpr UINT32 MaxMotionDatabaseJsonLength = 16u * 1024u * 1024u;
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
		, const EString& InJsonText, const EMotionDatabaseAsset*& OutAsset, EString& OutError)
	{
		return BuildAndPublishMotionDatabaseAsset(InAsset, InJsonText, FALSE, OutAsset, OutError);
	}

	BOOL32 EMotionDatabaseManager::SaveMotionDatabaseAssetCopyOnWrite(const EMotionDatabaseAsset* InAsset
		, const EString& InJsonText, const EMotionDatabaseAsset*& OutAsset, EString& OutError)
	{
		return BuildAndPublishMotionDatabaseAsset(InAsset, InJsonText, TRUE, OutAsset, OutError);
	}

	BOOL32 EMotionDatabaseManager::BuildAndPublishMotionDatabaseAsset(const EMotionDatabaseAsset* InAsset
		, const EString& InJsonText, BOOL32 bInSaveToDisk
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
			if (!SaveMotionDatabaseResource(FreshAsset->GetAssetPath(), FreshAsset->GetAssetName(), InJsonText))
			{
				delete FreshAsset;
				OutError = EString(PE_TEXT("Failed to write motion database asset: "))
					+ InAsset->GetAssetPath() + InAsset->GetAssetName();
				return FALSE;
			}
		}

		const EString FullPathName = FreshAsset->GetAssetFullPathName();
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
		delete[] static_cast<CHAR*>(ReadFileMem);

		EAnimMotionDatabase* Database = BuildTransientMotionDatabase(JsonText, OutError);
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
		, const EString& InJsonText)
	{
		const EString FullPathName = MakeAssetFullPathName(InSavePath, InSaveName);
		const UINT32 JsonLength = static_cast<UINT32>(InJsonText.Length() + 1u);
		const ULONG OutputSize = sizeof(UINT32) + sizeof(UINT32) + JsonLength;
		BYTE* OutputMem = new BYTE[OutputSize];
		BYTE* Cursor = OutputMem;
		*reinterpret_cast<UINT32*>(Cursor) = static_cast<UINT32>(EAssetType::ASSET_TYPE_ANIM_MOTION_DATABASE);
		Cursor += sizeof(UINT32);
		*reinterpret_cast<UINT32*>(Cursor) = JsonLength;
		Cursor += sizeof(UINT32);
		::memcpy_s(Cursor, JsonLength, *InJsonText, JsonLength);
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
