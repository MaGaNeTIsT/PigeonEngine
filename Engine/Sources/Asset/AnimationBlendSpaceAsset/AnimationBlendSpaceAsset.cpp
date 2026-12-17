#include "AnimationBlendSpaceAsset.h"

#include <Asset/AssetSourceRegistry.h>
#include <Config/EngineConfig.h>
#include <IO/FileHelper.h>
#include <RapidJson/Headers/JsonObject.h>
#if ENGINE_EDITOR_ONLY
#include <Development/EditorLogManager.h>
#endif

namespace PigeonEngine
{

	namespace
	{
		// A blend space is a small sample table. The limit only protects the loader from a
		// corrupt length field turning into a huge allocation.
		constexpr UINT32 MaxBlendSpaceJsonLength = 8u * 1024u * 1024u;

		struct FJsonObjectArrayGuard
		{
			explicit FJsonObjectArrayGuard(TArray<CJsonObject*>& InObjects) : Objects(InObjects) {}
			~FJsonObjectArrayGuard()
			{
				for (INT32 Index = 0; Index < Objects.Num(); Index++)
				{
					delete Objects[Index];
				}
				Objects.Empty();
			}
			TArray<CJsonObject*>& Objects;
		};
	}

	EAnimBlendSpaceAsset::EAnimBlendSpaceAsset(const EString& InAssetPath, const EString& InAssetName
#if ENGINE_EDITOR_ONLY
		, const EString& InDebugName
#endif
	) : TBaseAsset<EAnimBlendSpace>(InAssetPath, InAssetName
#if ENGINE_EDITOR_ONLY
		, InDebugName
#endif
	)
	{
	}

	EAnimBlendSpaceAsset::~EAnimBlendSpaceAsset()
	{
	}

	BOOL32 EAnimBlendSpaceAsset::InitResource()
	{
		if (IsInitialized())
		{
			return TRUE;
		}
		bIsInitialized = TRUE;
		return TRUE;
	}

	EAnimBlendSpaceManager::EAnimBlendSpaceManager()
	{
	}

	EAnimBlendSpaceManager::~EAnimBlendSpaceManager()
	{
	}

	void EAnimBlendSpaceManager::Initialize()
	{
	}

	void EAnimBlendSpaceManager::ShutDown()
	{
		ReleaseAllAssets();
	}

	void EAnimBlendSpaceManager::Uninit()
	{
		ReleaseAllAssets();
	}

	void EAnimBlendSpaceManager::ReleaseAllAssets()
	{
		ClearBlendSpaces();
	}

	void EAnimBlendSpaceManager::ClearBlendSpaces()
	{
		BlendSpaceAssetManager.Clear();
	}

#if ENGINE_EDITOR_ONLY
	BOOL32 EAnimBlendSpaceManager::ImportBlendSpace(const EString& InAssetName, const EString& InJsonFullPathName
		, const EString& InSavePath)
	{
		EString JsonText;
		if (!(EFileHelper::ReadFileAsString(InJsonFullPathName, JsonText)))
		{
			PE_LOG_WARN(EString("Blend space importer could not read '") + InJsonFullPathName + EString("'."));
			return FALSE;
		}

		EAnimBlendSpace TempBlendSpace;
		EString Error;
		if (!BuildBlendSpace(TempBlendSpace, JsonText, Error))
		{
			PE_LOG_WARN(EString("Blend space importer rejected '") + InJsonFullPathName + EString("': ") + Error);
			return FALSE;
		}
		if (TempBlendSpace.Name.Length() <= 0u)
		{
			TempBlendSpace.Name = InAssetName;
		}
		return SaveBlendSpaceResource(InSavePath, InAssetName, JsonText);
	}
#endif

	const EAnimBlendSpaceAsset* EAnimBlendSpaceManager::FindBlendSpaceAsset(const EString& InLoadPath, const EString& InLoadName)
	{
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);
		return BlendSpaceAssetManager.Find(FullPathName);
	}

	BOOL32 EAnimBlendSpaceManager::LoadBlendSpaceAsset(const EString& InLoadPath, const EString& InLoadName
		, const EAnimBlendSpaceAsset*& OutAsset)
	{
		OutAsset = nullptr;
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);
		if (EAnimBlendSpaceAsset* CachedAsset = BlendSpaceAssetManager.Find(FullPathName))
		{
#if ENGINE_EDITOR_ONLY
			const EAnimBlendSpace* CachedResource = CachedAsset->GetStoragedResource();
			FAssetImportSource ImportSource;
			if ((CachedResource) && EAssetSourceRegistry::Resolve(
				EAssetSourceFamilyType::BLEND_SPACE, InLoadName, ImportSource))
			{
				const EString SourcePath = ImportSource.ImportPath + ImportSource.ImportName
					+ EString(PE_TEXT(".")) + ImportSource.ImportFileType;
				EString CurrentJson;
				if ((EFileHelper::ReadFileAsString(SourcePath, CurrentJson))
					&& (CurrentJson != CachedResource->SourceJson))
				{
					if (ImportBlendSpace(InLoadName, SourcePath, InLoadPath))
					{
						const EAnimBlendSpaceAsset* RefreshedAsset = nullptr;
						EString RefreshError;
						if (ApplyBlendSpaceAsset(CachedAsset, CurrentJson, RefreshedAsset, RefreshError)
							&& RefreshedAsset)
						{
							OutAsset = RefreshedAsset;
							return TRUE;
						}
					}
				}
			}
#endif
			OutAsset = CachedAsset;
			return TRUE;
		}

		EString Error;
		EAnimBlendSpace* LoadedResource = LoadBlendSpaceResource(InLoadPath, InLoadName, Error);
#if ENGINE_EDITOR_ONLY
		if ((!LoadedResource) || (!LoadedResource->IsResourceValid()))
		{
			FAssetImportSource ImportSource;
			if (EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::BLEND_SPACE, InLoadName, ImportSource))
			{
				const EString SourcePath = ImportSource.ImportPath + ImportSource.ImportName
					+ EString(PE_TEXT(".")) + ImportSource.ImportFileType;
				if (EAnimBlendSpaceManager::GetManagerSingleton()->ImportBlendSpace(
					InLoadName, SourcePath, InLoadPath))
				{
					delete LoadedResource;
					LoadedResource = LoadBlendSpaceResource(InLoadPath, InLoadName, Error);
				}
			}
		}
#endif
		if ((!LoadedResource) || (!LoadedResource->IsResourceValid()))
		{
			delete LoadedResource;
			return FALSE;
		}

		EAnimBlendSpaceAsset* NewAsset = new EAnimBlendSpaceAsset(InLoadPath, InLoadName
#if ENGINE_EDITOR_ONLY
			, InLoadName
#endif
		);
		if (!(NewAsset->StorageResourceInternal([LoadedResource]() -> EAnimBlendSpace*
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
		if (BlendSpaceAssetManager.Add(FullPathName, NewAsset, TRUE) == 0u)
		{
			delete NewAsset;
			return FALSE;
		}
		OutAsset = NewAsset;
		return TRUE;
	}

	BOOL32 EAnimBlendSpaceManager::RequireLoadBlendSpaceAsset(const EString& InLoadPath, const EString& InLoadName
		, const EAnimBlendSpaceAsset*& OutAsset, EAssetLoadCompleteType InOnLoadComplete)
	{
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);
		if (EAnimBlendSpaceAsset* CachedAsset = BlendSpaceAssetManager.Find(FullPathName))
		{
			OutAsset = CachedAsset;
			return TRUE;
		}
		OutAsset = nullptr;
		EAssetLoadManager::GetManagerSingleton()->RequestLoad(
			MakeAssetLoadRequestKey(PE_TEXT("AnimBlendSpace"), FullPathName),
			[InLoadPath, InLoadName]() -> BOOL32
			{
				const EAnimBlendSpaceAsset* LoadedAsset = nullptr;
				return EAnimBlendSpaceManager::GetManagerSingleton()->LoadBlendSpaceAsset(InLoadPath, InLoadName, LoadedAsset);
			},
			static_cast<EAssetLoadCompleteType&&>(InOnLoadComplete));
		return FALSE;
	}

	EAnimBlendSpace* EAnimBlendSpaceManager::BuildTransientBlendSpace(const EString& InJsonText, EString& OutError)
	{
		EAnimBlendSpace* BlendSpace = new EAnimBlendSpace();
		if (!BuildBlendSpace(*BlendSpace, InJsonText, OutError))
		{
			delete BlendSpace;
			return nullptr;
		}
		return BlendSpace;
	}

	void EAnimBlendSpaceManager::GetLoadedAssets(TArray<const EAnimBlendSpaceAsset*>& OutAssets)
	{
		OutAssets.Empty();
		TArray<EAnimBlendSpaceAsset*> LoadedAssets;
		BlendSpaceAssetManager.GenerateValueArray(LoadedAssets);
		for (INT32 AssetIndex = 0; AssetIndex < LoadedAssets.Num(); AssetIndex++)
		{
			if (LoadedAssets[AssetIndex])
			{
				OutAssets.Add(LoadedAssets[AssetIndex]);
			}
		}
	}

	EAnimBlendSpaceAsset* EAnimBlendSpaceManager::LoadBlendSpaceAsset(const EString& InLoadPath, const EString& InLoadName)
	{
		const EAnimBlendSpaceAsset* LoadedAsset = nullptr;
		if (!LoadBlendSpaceAsset(InLoadPath, InLoadName, LoadedAsset))
		{
			return nullptr;
		}
		return const_cast<EAnimBlendSpaceAsset*>(LoadedAsset);
	}

	EAnimBlendSpace* EAnimBlendSpaceManager::LoadBlendSpaceResource(const EString& InLoadPath, const EString& InLoadName
		, EString& OutError)
	{
		OutError = EString();
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);
		void* ReadFileMem = nullptr;
		ULONG ReadFileSize = 0u;
		if (!(EFileHelper::ReadFileAsBinary(FullPathName, ReadFileMem, ReadFileSize)) || (!ReadFileMem))
		{
			OutError = EString("Could not read blend space PAsset '") + FullPathName + EString("'.");
			return nullptr;
		}

		const BYTE* Cursor = static_cast<const BYTE*>(ReadFileMem);
		LONGLONG Remaining = static_cast<LONGLONG>(ReadFileSize);
		if (Remaining < static_cast<LONGLONG>(sizeof(UINT32) * 2u))
		{
			OutError = EString("Blend space PAsset header is truncated.");
			delete[] static_cast<CHAR*>(ReadFileMem);
			return nullptr;
		}

		const UINT32 AssetType = *reinterpret_cast<const UINT32*>(Cursor);
		Cursor += sizeof(UINT32);
		Remaining -= sizeof(UINT32);
		if (AssetType != static_cast<UINT32>(EAssetType::ASSET_TYPE_ANIM_BLEND_SPACE))
		{
			OutError = EString("Asset is not an animation blend space.");
			delete[] static_cast<CHAR*>(ReadFileMem);
			return nullptr;
		}

		const UINT32 JsonLength = *reinterpret_cast<const UINT32*>(Cursor);
		Cursor += sizeof(UINT32);
		Remaining -= sizeof(UINT32);
		if ((JsonLength == 0u) || (JsonLength > MaxBlendSpaceJsonLength)
			|| (Remaining < static_cast<LONGLONG>(JsonLength)))
		{
			OutError = EString("Blend space JSON length is invalid.");
			delete[] static_cast<CHAR*>(ReadFileMem);
			return nullptr;
		}

		TArray<CHAR> JsonBuffer;
		JsonBuffer.SetNum(static_cast<INT32>(JsonLength) + 1);
		::memcpy_s(JsonBuffer.GetData(), JsonLength, Cursor, JsonLength);
		JsonBuffer[static_cast<INT32>(JsonLength)] = '\0';
		const EString JsonText(JsonBuffer.GetData());
		delete[] static_cast<CHAR*>(ReadFileMem);

		EAnimBlendSpace* LoadedResource = new EAnimBlendSpace();
		if (!BuildBlendSpace(*LoadedResource, JsonText, OutError))
		{
			delete LoadedResource;
			return nullptr;
		}
		if (LoadedResource->Name.Length() <= 0u)
		{
			LoadedResource->Name = InLoadName;
		}
		return LoadedResource;
	}

	BOOL32 EAnimBlendSpaceManager::SaveBlendSpaceResource(const EString& InSavePath, const EString& InSaveName
		, const EString& InJsonText)
	{
		const EString FullPathName = MakeAssetFullPathName(InSavePath, InSaveName);
		const UINT32 JsonLength = static_cast<UINT32>(InJsonText.Length() + 1u);
		const ULONG OutputSize = sizeof(UINT32) + sizeof(UINT32) + JsonLength;
		BYTE* OutputMem = new BYTE[OutputSize];

		BYTE* Cursor = OutputMem;
		*reinterpret_cast<UINT32*>(Cursor) = static_cast<UINT32>(EAssetType::ASSET_TYPE_ANIM_BLEND_SPACE);
		Cursor += sizeof(UINT32);
		*reinterpret_cast<UINT32*>(Cursor) = JsonLength;
		Cursor += sizeof(UINT32);
		::memcpy_s(Cursor, JsonLength, *InJsonText, JsonLength);

		const BOOL32 Result = EFileHelper::SaveBytesToFileAtomic(FullPathName, OutputMem, OutputSize);
		delete[] OutputMem;
		return Result;
	}

	BOOL32 EAnimBlendSpaceManager::BuildBlendSpace(EAnimBlendSpace& OutBlendSpace, const EString& InJsonText
		, EString& OutError)
	{
		OutBlendSpace.Reset();
		OutError = EString();
		if (InJsonText.Length() <= 0u)
		{
			OutError = EString("Blend space JSON is empty.");
			return FALSE;
		}

		CJsonObject Root(*InJsonText);
		if (!Root.IsValid())
		{
			OutError = EString("Blend space JSON is not a valid object.");
			return FALSE;
		}

		Root.GetStringField(PE_TEXT("Name"), OutBlendSpace.Name);
		Root.GetStringField(PE_TEXT("Skeleton"), OutBlendSpace.SkeletonName);
		Root.GetStringField(PE_TEXT("Animation"), OutBlendSpace.AnimationAssetName);
		Root.GetStringField(PE_TEXT("AxisX"), OutBlendSpace.AxisXName);
		Root.GetStringField(PE_TEXT("AxisY"), OutBlendSpace.AxisYName);
		if (OutBlendSpace.AxisXName.Length() <= 0u)
		{
			OutBlendSpace.AxisXName = EString("X");
		}

		OutBlendSpace.MinX = -1.0f;
		OutBlendSpace.MaxX = 1.0f;
		OutBlendSpace.MinY = -1.0f;
		OutBlendSpace.MaxY = 1.0f;
		const BOOL32 bHasMinX = Root.GetFloatField(PE_TEXT("MinX"), OutBlendSpace.MinX);
		const BOOL32 bHasMaxX = Root.GetFloatField(PE_TEXT("MaxX"), OutBlendSpace.MaxX);
		const BOOL32 bHasMinY = Root.GetFloatField(PE_TEXT("MinY"), OutBlendSpace.MinY);
		const BOOL32 bHasMaxY = Root.GetFloatField(PE_TEXT("MaxY"), OutBlendSpace.MaxY);

		BOOL8 bSyncPhases = TRUE;
		if (Root.GetBoolField(PE_TEXT("Sync"), bSyncPhases))
		{
			OutBlendSpace.bSyncPhases = (bSyncPhases ? TRUE : FALSE);
		}
		EString SyncCurveNameText;
		if (Root.GetStringField(PE_TEXT("SyncCurve"), SyncCurveNameText))
		{
			OutBlendSpace.SyncCurveName = EName(SyncCurveNameText);
		}
		TArray<EString> SyncCurveNameTexts;
		if (Root.GetStringArrayField(PE_TEXT("SyncCurves"), SyncCurveNameTexts))
		{
			OutBlendSpace.SyncCurveNames.Empty();
			for (INT32 SyncIndex = 0; SyncIndex < SyncCurveNameTexts.Num(); SyncIndex++)
			{
				OutBlendSpace.SyncCurveNames.Add(EName(SyncCurveNameTexts[SyncIndex]));
			}
		}

		TArray<CJsonObject*> SampleObjects;
		if (!(Root.GetObjectArrayField(PE_TEXT("Samples"), SampleObjects)))
		{
			for (INT32 SampleIndex = 0; SampleIndex < SampleObjects.Num(); SampleIndex++)
			{
				delete SampleObjects[SampleIndex];
			}
			OutError = EString("Blend space JSON has no samples array.");
			return FALSE;
		}
		FJsonObjectArrayGuard SampleGuard(SampleObjects);
		for (INT32 SampleIndex = 0; SampleIndex < SampleObjects.Num(); SampleIndex++)
		{
			CJsonObject* SampleObject = SampleObjects[SampleIndex];
			if (!SampleObject)
			{
				continue;
			}
			EAnimBlendSpaceSample Sample;
			SampleObject->GetStringField(PE_TEXT("Animation"), Sample.AnimationAssetName);
			SampleObject->GetStringField(PE_TEXT("Clip"), Sample.ClipName);
			FLOAT Position = 0.0f;
			if (SampleObject->GetFloatField(PE_TEXT("X"), Position))
			{
				Sample.X = Position;
			}
			if (SampleObject->GetFloatField(PE_TEXT("Y"), Position))
			{
				Sample.Y = Position;
			}
			OutBlendSpace.Samples.Add(Sample);
		}
		if (OutBlendSpace.Samples.Num() <= 0)
		{
			OutError = EString("Blend space must contain at least one sample.");
			return FALSE;
		}

		// An authored range wins. Missing bounds fall back to the sample extents, which is
		// what a hand-written file usually wants; a single sample gets a unit range so the
		// axis stays usable by a gameplay parameter.
		FLOAT SampleMinX = OutBlendSpace.Samples[0].X;
		FLOAT SampleMaxX = OutBlendSpace.Samples[0].X;
		FLOAT SampleMinY = OutBlendSpace.Samples[0].Y;
		FLOAT SampleMaxY = OutBlendSpace.Samples[0].Y;
		for (INT32 SampleIndex = 1; SampleIndex < OutBlendSpace.Samples.Num(); SampleIndex++)
		{
			const EAnimBlendSpaceSample& Sample = OutBlendSpace.Samples[SampleIndex];
			SampleMinX = EMath::Min(SampleMinX, Sample.X);
			SampleMaxX = EMath::Max(SampleMaxX, Sample.X);
			SampleMinY = EMath::Min(SampleMinY, Sample.Y);
			SampleMaxY = EMath::Max(SampleMaxY, Sample.Y);
		}
		if ((!bHasMinX) || (!bHasMaxX))
		{
			if (!bHasMinX)
			{
				OutBlendSpace.MinX = SampleMinX;
			}
			if (!bHasMaxX)
			{
				OutBlendSpace.MaxX = SampleMaxX;
			}
			if (OutBlendSpace.MaxX <= OutBlendSpace.MinX)
			{
				OutBlendSpace.MinX -= 1.0f;
				OutBlendSpace.MaxX += 1.0f;
			}
		}
		if (OutBlendSpace.Is2D() && ((!bHasMinY) || (!bHasMaxY)))
		{
			if (!bHasMinY)
			{
				OutBlendSpace.MinY = SampleMinY;
			}
			if (!bHasMaxY)
			{
				OutBlendSpace.MaxY = SampleMaxY;
			}
			if (OutBlendSpace.MaxY <= OutBlendSpace.MinY)
			{
				OutBlendSpace.MinY -= 1.0f;
				OutBlendSpace.MaxY += 1.0f;
			}
		}

		OutBlendSpace.SourceJson = InJsonText;
		if (!OutBlendSpace.IsValid())
		{
			OutError = EString("Blend space samples, clip names or axis ranges are invalid.");
			return FALSE;
		}
		return TRUE;
	}

#if ENGINE_EDITOR_ONLY
	BOOL32 EAnimBlendSpaceManager::ApplyBlendSpaceAsset(const EAnimBlendSpaceAsset* InAsset
		, const EString& InJsonText, const EAnimBlendSpaceAsset*& OutAsset, EString& OutError)
	{
		return BuildAndPublishBlendSpaceAsset(InAsset, InJsonText, FALSE, OutAsset, OutError);
	}

	BOOL32 EAnimBlendSpaceManager::SaveBlendSpaceAssetCopyOnWrite(const EAnimBlendSpaceAsset* InAsset
		, const EString& InJsonText, const EAnimBlendSpaceAsset*& OutAsset, EString& OutError)
	{
		return BuildAndPublishBlendSpaceAsset(InAsset, InJsonText, TRUE, OutAsset, OutError);
	}

	BOOL32 EAnimBlendSpaceManager::SaveBlendSpaceAsset(const EAnimBlendSpaceAsset* InAsset
		, const EString& InJsonText, EString& OutError)
	{
		const EAnimBlendSpaceAsset* PublishedAsset = nullptr;
		return SaveBlendSpaceAssetCopyOnWrite(InAsset, InJsonText, PublishedAsset, OutError);
	}

	BOOL32 EAnimBlendSpaceManager::BuildAndPublishBlendSpaceAsset(const EAnimBlendSpaceAsset* InAsset
		, const EString& InJsonText, BOOL32 bInSaveToDisk
		, const EAnimBlendSpaceAsset*& OutAsset, EString& OutError)
	{
		OutAsset = nullptr;
		OutError = EString();
		if (!InAsset)
		{
			OutError = EString("Null blend space asset.");
			return FALSE;
		}

		EAnimBlendSpace* NewResource = new EAnimBlendSpace();
		if (!BuildBlendSpace(*NewResource, InJsonText, OutError))
		{
			delete NewResource;
			return FALSE;
		}
		if (NewResource->Name.Length() <= 0u)
		{
			NewResource->Name = InAsset->GetAssetName();
		}

		EAnimBlendSpaceAsset* FreshAsset = new EAnimBlendSpaceAsset(InAsset->GetAssetPath()
			, InAsset->GetAssetName(), InAsset->GetAssetName());
		if (!(FreshAsset->StorageResourceInternal([NewResource]() -> EAnimBlendSpace*
			{
				return NewResource;
			})))
		{
			delete NewResource;
			delete FreshAsset;
			OutError = EString("Failed to build the new blend space resource.");
			return FALSE;
		}
		if (!(FreshAsset->InitResource()))
		{
			delete FreshAsset;
			OutError = EString("Blend space resource did not initialize.");
			return FALSE;
		}
		if (bInSaveToDisk != FALSE)
		{
			if (!SaveBlendSpaceResource(FreshAsset->GetAssetPath(), FreshAsset->GetAssetName(), InJsonText))
			{
				delete FreshAsset;
				OutError = EString(PE_TEXT("Failed to write blend space asset: "))
					+ InAsset->GetAssetPath() + InAsset->GetAssetName();
				return FALSE;
			}
		}

		const EString FullPathName = FreshAsset->GetAssetFullPathName();
		EAnimBlendSpaceAsset* OldAsset = BlendSpaceAssetManager.Detach(FullPathName);
		if (BlendSpaceAssetManager.Add(FullPathName, FreshAsset, FALSE) == 0u)
		{
			if (OldAsset && (BlendSpaceAssetManager.Add(FullPathName, OldAsset, FALSE) == 0u))
			{
				BlendSpaceAssetManager.RetireDetached(OldAsset);
			}
			delete FreshAsset;
			OutError = EString(PE_TEXT("Failed to publish blend space asset: ")) + FullPathName;
			return FALSE;
		}
		BlendSpaceAssetManager.RetireDetached(OldAsset);
		OutAsset = FreshAsset;
		return TRUE;
	}
#endif



	BOOL32 EAnimBlendSpaceManager::AcquireBlendSpaceAsset(const EString& InLoadPath, const EString& InLoadName
		, const EAnimBlendSpaceAsset*& OutAsset, TUniquePtr<TAssetLease<EAnimBlendSpaceAsset, EAnimBlendSpaceManager>>& OutLease)
	{
		OutAsset = nullptr;
		OutLease.reset();
		const EAnimBlendSpaceAsset* LoadedAsset = nullptr;
		if ((!LoadBlendSpaceAsset(InLoadPath, InLoadName, LoadedAsset)) || (!LoadedAsset))
		{
			return FALSE;
		}
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);
		EAnimBlendSpaceAsset* RetainedAsset = BlendSpaceAssetManager.FindAndRetain(FullPathName);
		if (!RetainedAsset)
		{
			return FALSE;
		}
		OutAsset = RetainedAsset;
		OutLease.reset(new TAssetLease<EAnimBlendSpaceAsset, EAnimBlendSpaceManager>(this, RetainedAsset));
		return TRUE;
	}

	BOOL32 EAnimBlendSpaceManager::AcquireBlendSpaceLeaseByResource(const EAnimBlendSpace* InResource
		, TUniquePtr<TAssetLease<EAnimBlendSpaceAsset, EAnimBlendSpaceManager>>& OutLease)
	{
		OutLease.reset();
		if (!InResource)
		{
			return FALSE;
		}
		TArray<EAnimBlendSpaceAsset*> Assets;
		BlendSpaceAssetManager.GenerateValueArray(Assets);
		TArray<EAnimBlendSpaceAsset*> RetiredAssets;
		BlendSpaceAssetManager.GenerateRetiredValueArray(RetiredAssets);
		for (INT32 RetiredIndex = 0; RetiredIndex < RetiredAssets.Num(); RetiredIndex++)
		{
			Assets.Add(RetiredAssets[RetiredIndex]);
		}
		for (INT32 Index = 0; Index < Assets.Num(); Index++)
		{
			EAnimBlendSpaceAsset* Asset = Assets[Index];
			if ((Asset) && (Asset->GetStoragedResource() == InResource)
				&& (BlendSpaceAssetManager.RetainAsset(Asset)))
			{
				OutLease.reset(new TAssetLease<EAnimBlendSpaceAsset, EAnimBlendSpaceManager>(this, Asset));
				return TRUE;
			}
		}
		return FALSE;
	}

	void EAnimBlendSpaceManager::ReleaseAssetRetain(EAnimBlendSpaceAsset* InAsset)
	{
		BlendSpaceAssetManager.ReleaseAssetRetain(InAsset);
	}
}
