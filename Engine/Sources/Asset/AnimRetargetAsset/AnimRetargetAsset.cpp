#include "AnimRetargetAsset.h"

#include <IO/FileHelper.h>
#include <RapidJson/Headers/JsonObject.h>
#include <Asset/AssetSourceRegistry.h>
#if ENGINE_EDITOR_ONLY
#include <Development/EditorLogManager.h>
#endif

namespace PigeonEngine
{
	namespace
	{
		constexpr UINT32 MaxRetargetJsonLength = 8u * 1024u * 1024u;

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

		void ReadVector3(CJsonObject& InObject, const EString& InField, Vector3& OutValue)
		{
			TArray<FLOAT> Values;
			if (InObject.GetFloatArrayField(InField, Values) && (Values.Num() >= 3))
			{
				OutValue = Vector3(Values[0], Values[1], Values[2]);
			}
		}

		void ReadQuaternion(CJsonObject& InObject, const EString& InField, Quaternion& OutValue)
		{
			TArray<FLOAT> Values;
			if (InObject.GetFloatArrayField(InField, Values) && (Values.Num() >= 4))
			{
				const Quaternion Candidate(Values[0], Values[1], Values[2], Values[3]);
				const FLOAT LengthSquared = (Candidate.x * Candidate.x) + (Candidate.y * Candidate.y)
					+ (Candidate.z * Candidate.z) + (Candidate.w * Candidate.w);
				OutValue = (LengthSquared > 1.0e-8f)
					? Quaternion::Normalize(Candidate) : Quaternion::Identity();
			}
		}

		void ParseProfile(CJsonObject& InObject, FAnimRetargetProfile& OutProfile)
		{
			OutProfile.Reset();
			InObject.GetStringField(PE_TEXT("Skeleton"), OutProfile.SkeletonName);
			TArray<CJsonObject*> BoneObjects;
			if (InObject.GetObjectArrayField(PE_TEXT("Bones"), BoneObjects))
			{
				FJsonObjectArrayGuard Guard(BoneObjects);
				for (INT32 BoneIndex = 0; BoneIndex < BoneObjects.Num(); BoneIndex++)
				{
					CJsonObject* BoneObject = BoneObjects[BoneIndex];
					if (!BoneObject)
					{
						continue;
					}
					FAnimRetargetProfileBone Bone;
					BoneObject->GetStringField(PE_TEXT("Bone"), Bone.BoneName);
					BoneObject->GetStringField(PE_TEXT("Semantic"), Bone.Semantic);
					if (Bone.BoneName.Length() > 0u)
					{
						OutProfile.Bones.Add(Bone);
					}
				}
			}
			TArray<CJsonObject*> ChainObjects;
			if (InObject.GetObjectArrayField(PE_TEXT("Chains"), ChainObjects))
			{
				FJsonObjectArrayGuard Guard(ChainObjects);
				for (INT32 ChainIndex = 0; ChainIndex < ChainObjects.Num(); ChainIndex++)
				{
					CJsonObject* ChainObject = ChainObjects[ChainIndex];
					if (!ChainObject)
					{
						continue;
					}
					FAnimRetargetProfileChain Chain;
					ChainObject->GetStringField(PE_TEXT("Name"), Chain.Name);
					ChainObject->GetStringArrayField(PE_TEXT("Bones"), Chain.BoneNames);
					if (Chain.Name.Length() > 0u)
					{
						OutProfile.Chains.Add(Chain);
					}
				}
			}
		}

		void ParsePose(CJsonObject& InObject, FAnimRetargetPose& OutPose)
		{
			OutPose.Reset();
			InObject.GetStringField(PE_TEXT("Skeleton"), OutPose.SkeletonName);
			TArray<CJsonObject*> BoneObjects;
			if (!InObject.GetObjectArrayField(PE_TEXT("Bones"), BoneObjects))
			{
				return;
			}
			FJsonObjectArrayGuard Guard(BoneObjects);
			for (INT32 BoneIndex = 0; BoneIndex < BoneObjects.Num(); BoneIndex++)
			{
				CJsonObject* BoneObject = BoneObjects[BoneIndex];
				if (!BoneObject)
				{
					continue;
				}
				FAnimRetargetPoseBone Bone;
				BoneObject->GetStringField(PE_TEXT("Bone"), Bone.BoneName);
				if (Bone.BoneName.Length() <= 0u)
				{
					continue;
				}
				ReadVector3(*BoneObject, PE_TEXT("Position"), Bone.Transform.Position);
				ReadQuaternion(*BoneObject, PE_TEXT("Rotation"), Bone.Transform.Rotation);
				ReadVector3(*BoneObject, PE_TEXT("Scaling"), Bone.Transform.Scaling);
				OutPose.Bones.Add(Bone);
			}
		}

		void ParseBoneMap(CJsonObject& InRoot, TArray<FAnimRetargetBoneMapEntry>& OutBoneMap)
		{
			OutBoneMap.Empty();
			TArray<CJsonObject*> MapObjects;
			if (!InRoot.GetObjectArrayField(PE_TEXT("BoneMap"), MapObjects))
			{
				return;
			}
			FJsonObjectArrayGuard Guard(MapObjects);
			for (INT32 MapIndex = 0; MapIndex < MapObjects.Num(); MapIndex++)
			{
				CJsonObject* MapObject = MapObjects[MapIndex];
				if (!MapObject)
				{
					continue;
				}
				FAnimRetargetBoneMapEntry Entry;
				MapObject->GetStringField(PE_TEXT("Source"), Entry.SourceBoneName);
				MapObject->GetStringField(PE_TEXT("Target"), Entry.TargetBoneName);
				if ((Entry.SourceBoneName.Length() > 0u) && (Entry.TargetBoneName.Length() > 0u))
				{
					OutBoneMap.Add(Entry);
				}
			}
		}
	}

	EAnimRetargetAsset::EAnimRetargetAsset(const EString& InAssetPath, const EString& InAssetName
#if ENGINE_EDITOR_ONLY
		, const EString& InDebugName
#endif
	) : TBaseAsset<EAnimRetarget>(InAssetPath, InAssetName
#if ENGINE_EDITOR_ONLY
		, InDebugName
#endif
	)
	{
	}

	EAnimRetargetAsset::~EAnimRetargetAsset()
	{
	}

	BOOL32 EAnimRetargetAsset::InitResource()
	{
		if (IsInitialized())
		{
			return TRUE;
		}
		bIsInitialized = TRUE;
		return TRUE;
	}

	EAnimRetargetManager::EAnimRetargetManager()
	{
	}

	EAnimRetargetManager::~EAnimRetargetManager()
	{
	}

	void EAnimRetargetManager::Initialize()
	{
	}

	void EAnimRetargetManager::ShutDown()
	{
		ReleaseAllAssets();
	}

	void EAnimRetargetManager::Uninit()
	{
		ReleaseAllAssets();
	}

	void EAnimRetargetManager::ReleaseAllAssets()
	{
		ClearRetargets();
	}

	void EAnimRetargetManager::ClearRetargets()
	{
		RetargetAssetManager.Clear();
	}

#if ENGINE_EDITOR_ONLY
	BOOL32 EAnimRetargetManager::ImportRetarget(const EString& InAssetName
		, const EString& InJsonFullPathName, const EString& InSavePath)
	{
		EString JsonText;
		if (!(EFileHelper::ReadFileAsString(InJsonFullPathName, JsonText)))
		{
			PE_LOG_WARN(EString("Retarget importer could not read '") + InJsonFullPathName + EString("'."));
			return FALSE;
		}
		EAnimRetarget TempRetarget;
		EString Error;
		if (!BuildRetarget(TempRetarget, JsonText, Error))
		{
			PE_LOG_WARN(EString("Retarget importer rejected '") + InJsonFullPathName + EString("': ") + Error);
			return FALSE;
		}
		if (TempRetarget.Name.Length() <= 0u)
		{
			TempRetarget.Name = InAssetName;
		}
		return SaveRetargetResource(InSavePath, InAssetName, JsonText);
	}
#endif

	BOOL32 EAnimRetargetManager::LoadRetargetAsset(const EString& InLoadPath, const EString& InLoadName
		, const EAnimRetargetAsset*& OutAsset)
	{
		OutAsset = nullptr;
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);
		if (EAnimRetargetAsset* CachedAsset = RetargetAssetManager.Find(FullPathName))
		{
#if ENGINE_EDITOR_ONLY
			const EAnimRetarget* CachedResource = CachedAsset->GetStoragedResource();
			FAssetImportSource ImportSource;
			if ((CachedResource) && EAssetSourceRegistry::Resolve(
				EAssetSourceFamilyType::RETARGET, InLoadName, ImportSource))
			{
				const EString SourcePath = ImportSource.ImportPath + ImportSource.ImportName
					+ EString(PE_TEXT(".")) + ImportSource.ImportFileType;
				EString CurrentJson;
				if ((EFileHelper::ReadFileAsString(SourcePath, CurrentJson))
					&& (CurrentJson != CachedResource->SourceJson)
					&& ImportRetarget(InLoadName, SourcePath, InLoadPath))
				{
					EString RefreshError;
					EAnimRetarget* FreshResource = LoadRetargetResource(InLoadPath, InLoadName, RefreshError);
					if ((FreshResource) && (FreshResource->IsResourceValid()))
					{
						EAnimRetargetAsset* FreshAsset = new EAnimRetargetAsset(InLoadPath, InLoadName
							, InLoadName);
						if (FreshAsset->StorageResourceInternal([FreshResource]() -> EAnimRetarget*
							{
								return FreshResource;
							}))
						{
							FreshResource = nullptr;
							if (FreshAsset->InitResource())
							{
								EAnimRetargetAsset* OldAsset = RetargetAssetManager.Detach(FullPathName);
								if (RetargetAssetManager.Add(FullPathName, FreshAsset, FALSE) != 0u)
								{
									RetargetAssetManager.RetireDetached(OldAsset);
									OutAsset = FreshAsset;
									return TRUE;
								}
							}
						}
						delete FreshAsset;
					}
					if (FreshResource)
					{
						delete FreshResource;
					}
				}
			}
#endif
			OutAsset = CachedAsset;
			return TRUE;
		}
		EString Error;
		EAnimRetarget* LoadedResource = LoadRetargetResource(InLoadPath, InLoadName, Error);
#if ENGINE_EDITOR_ONLY
		FAssetImportSource ImportSource;
		const BOOL32 bHasImportSource = EAssetSourceRegistry::Resolve(
			EAssetSourceFamilyType::RETARGET, InLoadName, ImportSource);
		EString JsonPath;
		if (bHasImportSource != FALSE)
		{
			JsonPath = ImportSource.ImportPath + ImportSource.ImportName
				+ EString(PE_TEXT(".")) + ImportSource.ImportFileType;
		}
		if ((LoadedResource) && (bHasImportSource != FALSE))
		{
			EString CurrentJson;
			if ((EFileHelper::ReadFileAsString(JsonPath, CurrentJson))
				&& (CurrentJson != LoadedResource->SourceJson))
			{
				// The PAsset is an import cache of the JSON source; reimport it when the
				// authoring JSON changed so retarget pose/basis/map edits take effect.
				if (ImportRetarget(InLoadName, JsonPath, InLoadPath))
				{
					EAnimRetarget* RefreshedResource = LoadRetargetResource(InLoadPath, InLoadName, Error);
					if (RefreshedResource)
					{
						delete LoadedResource;
						LoadedResource = RefreshedResource;
						PE_LOG_LOG(EString(PE_TEXT("Retarget: reimported cached PAsset for '"))
							+ InLoadName + EString(PE_TEXT("' because its source JSON changed.")));
					}
				}
			}
		}
		else if ((!LoadedResource) && (bHasImportSource != FALSE))
		{
			if (ImportRetarget(InLoadName, JsonPath, InLoadPath))
			{
				LoadedResource = LoadRetargetResource(InLoadPath, InLoadName, Error);
			}
		}
#endif
		if ((!LoadedResource) || (!LoadedResource->IsResourceValid()))
		{
			delete LoadedResource;
			return FALSE;
		}
		EAnimRetargetAsset* NewAsset = new EAnimRetargetAsset(InLoadPath, InLoadName
#if ENGINE_EDITOR_ONLY
			, InLoadName
#endif
		);
		if (!(NewAsset->StorageResourceInternal([LoadedResource]() -> EAnimRetarget*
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
		if (RetargetAssetManager.Add(FullPathName, NewAsset, TRUE) == 0u)
		{
			delete NewAsset;
			return FALSE;
		}
		OutAsset = NewAsset;
		return TRUE;
	}

	BOOL32 EAnimRetargetManager::RequireLoadRetargetAsset(const EString& InLoadPath, const EString& InLoadName
		, const EAnimRetargetAsset*& OutAsset, EAssetLoadCompleteType InOnLoadComplete)
	{
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);
		if (EAnimRetargetAsset* CachedAsset = RetargetAssetManager.Find(FullPathName))
		{
			OutAsset = CachedAsset;
			return TRUE;
		}
		OutAsset = nullptr;
		EAssetLoadManager::GetManagerSingleton()->RequestLoad(
			MakeAssetLoadRequestKey(PE_TEXT("AnimRetarget"), FullPathName),
			[InLoadPath, InLoadName]() -> BOOL32
			{
				const EAnimRetargetAsset* LoadedAsset = nullptr;
				return EAnimRetargetManager::GetManagerSingleton()->LoadRetargetAsset(
					InLoadPath, InLoadName, LoadedAsset);
			},
			static_cast<EAssetLoadCompleteType&&>(InOnLoadComplete));
		return FALSE;
	}

	EAnimRetarget* EAnimRetargetManager::BuildTransientRetarget(const EString& InJsonText, EString& OutError)
	{
		EAnimRetarget* Retarget = new EAnimRetarget();
		if (!BuildRetarget(*Retarget, InJsonText, OutError))
		{
			delete Retarget;
			return nullptr;
		}
		return Retarget;
	}

	void EAnimRetargetManager::GetLoadedAssets(TArray<const EAnimRetargetAsset*>& OutAssets)
	{
		OutAssets.Empty();
		TArray<EAnimRetargetAsset*> LoadedAssets;
		RetargetAssetManager.GenerateValueArray(LoadedAssets);
		for (INT32 AssetIndex = 0; AssetIndex < LoadedAssets.Num(); AssetIndex++)
		{
			if (LoadedAssets[AssetIndex])
			{
				OutAssets.Add(LoadedAssets[AssetIndex]);
			}
		}
	}

	EAnimRetargetAsset* EAnimRetargetManager::LoadRetargetAsset(const EString& InLoadPath, const EString& InLoadName)
	{
		const EAnimRetargetAsset* LoadedAsset = nullptr;
		if (!LoadRetargetAsset(InLoadPath, InLoadName, LoadedAsset))
		{
			return nullptr;
		}
		return const_cast<EAnimRetargetAsset*>(LoadedAsset);
	}

	EAnimRetarget* EAnimRetargetManager::LoadRetargetResource(const EString& InLoadPath
		, const EString& InLoadName, EString& OutError)
	{
		OutError = EString();
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);
		void* ReadFileMem = nullptr;
		ULONG ReadFileSize = 0u;
		if (!(EFileHelper::ReadFileAsBinary(FullPathName, ReadFileMem, ReadFileSize)) || (!ReadFileMem))
		{
			OutError = EString("Could not read retarget PAsset '") + FullPathName + EString("'.");
			return nullptr;
		}
		const BYTE* Cursor = static_cast<const BYTE*>(ReadFileMem);
		LONGLONG Remaining = static_cast<LONGLONG>(ReadFileSize);
		if (Remaining < static_cast<LONGLONG>(sizeof(UINT32) * 2u))
		{
			OutError = EString("Retarget PAsset header is truncated.");
			delete[] static_cast<CHAR*>(ReadFileMem);
			return nullptr;
		}
		const UINT32 AssetType = *reinterpret_cast<const UINT32*>(Cursor);
		Cursor += sizeof(UINT32);
		Remaining -= sizeof(UINT32);
		if (AssetType != static_cast<UINT32>(EAssetType::ASSET_TYPE_ANIM_RETARGET))
		{
			OutError = EString("Asset is not a retarget asset.");
			delete[] static_cast<CHAR*>(ReadFileMem);
			return nullptr;
		}
		const UINT32 JsonLength = *reinterpret_cast<const UINT32*>(Cursor);
		Cursor += sizeof(UINT32);
		Remaining -= sizeof(UINT32);
		if ((JsonLength == 0u) || (JsonLength > MaxRetargetJsonLength)
			|| (Remaining < static_cast<LONGLONG>(JsonLength)))
		{
			OutError = EString("Retarget JSON length is invalid.");
			delete[] static_cast<CHAR*>(ReadFileMem);
			return nullptr;
		}
		TArray<CHAR> JsonBuffer;
		JsonBuffer.SetNum(static_cast<INT32>(JsonLength) + 1);
		::memcpy_s(JsonBuffer.GetData(), JsonLength, Cursor, JsonLength);
		JsonBuffer[static_cast<INT32>(JsonLength)] = '\0';
		const EString JsonText(JsonBuffer.GetData());
		delete[] static_cast<CHAR*>(ReadFileMem);

		EAnimRetarget* LoadedResource = new EAnimRetarget();
		if (!BuildRetarget(*LoadedResource, JsonText, OutError))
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

	BOOL32 EAnimRetargetManager::SaveRetargetResource(const EString& InSavePath
		, const EString& InSaveName, const EString& InJsonText)
	{
		const EString FullPathName = MakeAssetFullPathName(InSavePath, InSaveName);
		const UINT32 JsonLength = static_cast<UINT32>(InJsonText.Length() + 1u);
		const ULONG OutputSize = sizeof(UINT32) + sizeof(UINT32) + JsonLength;
		BYTE* OutputMem = new BYTE[OutputSize];
		BYTE* Cursor = OutputMem;
		*reinterpret_cast<UINT32*>(Cursor) = static_cast<UINT32>(EAssetType::ASSET_TYPE_ANIM_RETARGET);
		Cursor += sizeof(UINT32);
		*reinterpret_cast<UINT32*>(Cursor) = JsonLength;
		Cursor += sizeof(UINT32);
		::memcpy_s(Cursor, JsonLength, *InJsonText, JsonLength);
		const BOOL32 Result = EFileHelper::SaveBytesToFileAtomic(FullPathName, OutputMem, OutputSize);
		delete[] OutputMem;
		return Result;
	}

	BOOL32 EAnimRetargetManager::BuildRetarget(EAnimRetarget& OutRetarget
		, const EString& InJsonText, EString& OutError)
	{
		OutRetarget.Reset();
		OutError = EString();
		if (InJsonText.Length() <= 0u)
		{
			OutError = EString("Retarget JSON is empty.");
			return FALSE;
		}
		CJsonObject Root(*InJsonText);
		if (!Root.IsValid())
		{
			OutError = EString("Retarget JSON is not a valid object.");
			return FALSE;
		}
		Root.GetStringField(PE_TEXT("Name"), OutRetarget.Name);
		Root.GetStringField(PE_TEXT("SourceSkeleton"), OutRetarget.SourceSkeletonName);
		Root.GetStringField(PE_TEXT("TargetSkeleton"), OutRetarget.TargetSkeletonName);
		Root.GetStringField(PE_TEXT("TargetRootMotionBone"), OutRetarget.TargetRootMotionBoneName);
		BOOL8 bRetargetRootMotion = TRUE;
		if (Root.GetBoolField(PE_TEXT("RetargetRootMotion"), bRetargetRootMotion))
		{
			OutRetarget.bRetargetRootMotion = (bRetargetRootMotion ? TRUE : FALSE);
		}
		FLOAT RootMotionScale = 0.0f;
		if (Root.GetFloatField(PE_TEXT("RootMotionScale"), RootMotionScale))
		{
			OutRetarget.RootMotionScale = RootMotionScale;
		}
		TArray<FLOAT> ComponentBasis;
		if (Root.GetFloatArrayField(PE_TEXT("ComponentBasis"), ComponentBasis)
			&& (ComponentBasis.Num() == 4))
		{
			const Quaternion Basis(ComponentBasis[0], ComponentBasis[1], ComponentBasis[2], ComponentBasis[3]);
			const FLOAT BasisLength = EMath::Sqrt((Basis.x * Basis.x) + (Basis.y * Basis.y)
				+ (Basis.z * Basis.z) + (Basis.w * Basis.w));
			if (BasisLength > 1.0e-5f)
			{
				OutRetarget.ComponentBasis = Quaternion::Normalize(Basis);
			}
		}
		TArray<EString> ComponentPositionBones;
		if (Root.GetStringArrayField(PE_TEXT("ComponentPositionBones"), ComponentPositionBones))
		{
			OutRetarget.ComponentPositionBones = ComponentPositionBones;
		}
		BOOL8 bAdditive = FALSE;
		if (Root.GetBoolField(PE_TEXT("Additive"), bAdditive))
		{
			OutRetarget.bAdditive = (bAdditive ? TRUE : FALSE);
		}
		BOOL8 bSyncReferenceTime = FALSE;
		if (Root.GetBoolField(PE_TEXT("SyncReferenceTime"), bSyncReferenceTime))
		{
			OutRetarget.bSyncReferenceTime = (bSyncReferenceTime ? TRUE : FALSE);
		}
		Root.GetStringField(PE_TEXT("SourceReferenceClip"), OutRetarget.SourceReferenceClipName);
		Root.GetStringField(PE_TEXT("TargetReferenceAnimation"), OutRetarget.TargetReferenceAnimationAssetName);
		Root.GetStringField(PE_TEXT("TargetReferenceClip"), OutRetarget.TargetReferenceClipName);

		CJsonObject ProfileObject;
		if (Root.GetObjectField(PE_TEXT("SourceProfile"), ProfileObject))
		{
			ParseProfile(ProfileObject, OutRetarget.SourceProfile);
		}
		if (Root.GetObjectField(PE_TEXT("TargetProfile"), ProfileObject))
		{
			ParseProfile(ProfileObject, OutRetarget.TargetProfile);
		}
		CJsonObject PoseObject;
		if (Root.GetObjectField(PE_TEXT("SourceRetargetPose"), PoseObject))
		{
			ParsePose(PoseObject, OutRetarget.SourceRetargetPose);
		}
		if (Root.GetObjectField(PE_TEXT("TargetRetargetPose"), PoseObject))
		{
			ParsePose(PoseObject, OutRetarget.TargetRetargetPose);
		}
		ParseBoneMap(Root, OutRetarget.BoneMap);
		if (OutRetarget.SourceProfile.SkeletonName.Length() <= 0u)
		{
			OutRetarget.SourceProfile.SkeletonName = OutRetarget.SourceSkeletonName;
		}
		if (OutRetarget.TargetProfile.SkeletonName.Length() <= 0u)
		{
			OutRetarget.TargetProfile.SkeletonName = OutRetarget.TargetSkeletonName;
		}
		OutRetarget.SourceJson = InJsonText;
		if (!OutRetarget.IsValid())
		{
			OutError = EString("Retarget skeleton names or bone map are invalid.");
			return FALSE;
		}
		return TRUE;
	}

#if ENGINE_EDITOR_ONLY
	BOOL32 EAnimRetargetManager::ApplyRetargetAsset(const EAnimRetargetAsset* InAsset
		, const EString& InJsonText, const EAnimRetargetAsset*& OutAsset, EString& OutError)
	{
		return BuildAndPublishRetargetAsset(InAsset, InJsonText, FALSE, OutAsset, OutError);
	}

	BOOL32 EAnimRetargetManager::SaveRetargetAssetCopyOnWrite(const EAnimRetargetAsset* InAsset
		, const EString& InJsonText, const EAnimRetargetAsset*& OutAsset, EString& OutError)
	{
		return BuildAndPublishRetargetAsset(InAsset, InJsonText, TRUE, OutAsset, OutError);
	}

	BOOL32 EAnimRetargetManager::SaveRetargetAsset(const EAnimRetargetAsset* InAsset
		, const EString& InJsonText, EString& OutError)
	{
		const EAnimRetargetAsset* PublishedAsset = nullptr;
		return SaveRetargetAssetCopyOnWrite(InAsset, InJsonText, PublishedAsset, OutError);
	}

	BOOL32 EAnimRetargetManager::BuildAndPublishRetargetAsset(const EAnimRetargetAsset* InAsset
		, const EString& InJsonText, BOOL32 bInSaveToDisk
		, const EAnimRetargetAsset*& OutAsset, EString& OutError)
	{
		OutAsset = nullptr;
		OutError = EString();
		if (!InAsset)
		{
			OutError = EString("Null retarget asset.");
			return FALSE;
		}
		EAnimRetarget* NewResource = new EAnimRetarget();
		if (!BuildRetarget(*NewResource, InJsonText, OutError))
		{
			delete NewResource;
			return FALSE;
		}
		if (NewResource->Name.Length() <= 0u)
		{
			NewResource->Name = InAsset->GetAssetName();
		}
		const EString AssetPath = InAsset->GetAssetPath();
		const EString AssetName = InAsset->GetAssetName();
		EAnimRetargetAsset* FreshAsset = new EAnimRetargetAsset(AssetPath, AssetName, AssetName);
		if (!(FreshAsset->StorageResourceInternal([NewResource]() -> EAnimRetarget*
			{
				return NewResource;
			})))
		{
			delete NewResource;
			delete FreshAsset;
			OutError = EString("Failed to build the new retarget resource.");
			return FALSE;
		}
		if (!(FreshAsset->InitResource()))
		{
			delete FreshAsset;
			OutError = EString("Retarget resource did not initialize.");
			return FALSE;
		}
		if (bInSaveToDisk != FALSE)
		{
			if (!SaveRetargetResource(AssetPath, AssetName, InJsonText))
			{
				delete FreshAsset;
				OutError = EString("Failed to write retarget asset: ") + AssetPath + AssetName;
				return FALSE;
			}
		}
		const EString FullPathName = FreshAsset->GetAssetFullPathName();
		EAnimRetargetAsset* OldAsset = RetargetAssetManager.Detach(FullPathName);
		if (RetargetAssetManager.Add(FullPathName, FreshAsset, FALSE) == 0u)
		{
			if (OldAsset && (RetargetAssetManager.Add(FullPathName, OldAsset, FALSE) == 0u))
			{
				RetargetAssetManager.RetireDetached(OldAsset);
			}
			delete FreshAsset;
			OutError = EString("Failed to publish retarget asset: ") + FullPathName;
			return FALSE;
		}
		RetargetAssetManager.RetireDetached(OldAsset);
		OutAsset = FreshAsset;
		return TRUE;
	}
#endif

	BOOL32 EAnimRetargetManager::AcquireRetargetAsset(const EString& InLoadPath, const EString& InLoadName
		, const EAnimRetargetAsset*& OutAsset, TUniquePtr<TAssetLease<EAnimRetargetAsset, EAnimRetargetManager>>& OutLease)
	{
		OutAsset = nullptr;
		OutLease.reset();
		const EAnimRetargetAsset* LoadedAsset = nullptr;
		if ((!LoadRetargetAsset(InLoadPath, InLoadName, LoadedAsset)) || (!LoadedAsset))
		{
			return FALSE;
		}
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);
		EAnimRetargetAsset* RetainedAsset = RetargetAssetManager.FindAndRetain(FullPathName);
		if (!RetainedAsset)
		{
			return FALSE;
		}
		OutAsset = RetainedAsset;
		OutLease.reset(new TAssetLease<EAnimRetargetAsset, EAnimRetargetManager>(this, RetainedAsset));
		return TRUE;
	}

	BOOL32 EAnimRetargetManager::AcquireRetargetLeaseByResource(const EAnimRetarget* InResource
		, TUniquePtr<TAssetLease<EAnimRetargetAsset, EAnimRetargetManager>>& OutLease)
	{
		OutLease.reset();
		if (!InResource)
		{
			return FALSE;
		}
		TArray<EAnimRetargetAsset*> Assets;
		RetargetAssetManager.GenerateValueArray(Assets);
		TArray<EAnimRetargetAsset*> RetiredAssets;
		RetargetAssetManager.GenerateRetiredValueArray(RetiredAssets);
		for (INT32 RetiredIndex = 0; RetiredIndex < RetiredAssets.Num(); RetiredIndex++)
		{
			Assets.Add(RetiredAssets[RetiredIndex]);
		}
		for (INT32 Index = 0; Index < Assets.Num(); Index++)
		{
			EAnimRetargetAsset* Asset = Assets[Index];
			if ((Asset) && (Asset->GetStoragedResource() == InResource)
				&& (RetargetAssetManager.RetainAsset(Asset)))
			{
				OutLease.reset(new TAssetLease<EAnimRetargetAsset, EAnimRetargetManager>(this, Asset));
				return TRUE;
			}
		}
		return FALSE;
	}

	void EAnimRetargetManager::ReleaseAssetRetain(EAnimRetargetAsset* InAsset)
	{
		RetargetAssetManager.ReleaseAssetRetain(InAsset);
	}
}
