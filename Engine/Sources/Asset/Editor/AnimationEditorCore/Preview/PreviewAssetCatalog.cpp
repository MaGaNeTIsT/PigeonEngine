#include <Editor/AnimationEditorCore/Preview/PreviewAssetCatalog.h>

#if ENGINE_EDITOR_ONLY

#include <IO/FileHelper.h>
#include <AnimationAsset/AnimationAsset.h>
#include <MeshAsset/MeshAsset.h>
#include <SkeletonAsset/SkeletonAsset.h>
#include <Asset/AssetSourceRegistry.h>
#include <Base/DataStructure/Text/Path.h>
#include <Config/EngineConfig.h>
#include <Editor/Asset/AssetTypeUtil.h>

namespace PigeonEngine
{

	namespace
	{
		EString NormalizeDirectory(const EString& InPath)
		{
			EString Result = InPath.Replace("\\", "/");
			if ((Result.Length() > 0u) && (Result[Result.LastIndex()] != '/'))
			{
				Result += "/";
			}
			return Result;
		}

		BOOL32 IsSkinnedMesh(const EString& InPath)
		{
			void* HeaderData = nullptr;
			if (!(EFileHelper::ReadFirstNumberOfBytesInFile(InPath, HeaderData
				, sizeof(UINT32) * 2u)) || (!HeaderData))
			{
				return FALSE;
			}
			const UINT32* HeaderWords = static_cast<const UINT32*>(HeaderData);
			const BOOL32 bResult = ((HeaderWords[0] == EAssetType::ASSET_TYPE_MESH)
				&& (HeaderWords[1] == EMeshType::MESH_TYPE_SKIN)) ? TRUE : FALSE;
			delete[] static_cast<CHAR*>(HeaderData);
			return bResult;
		}
	}

	void FPreviewAssetCatalog::Refresh(const EString& InPreferredSkeleton)
	{
		MeshPaths.Empty();
		SkeletonPaths.Empty();
		PreferredMeshIndex = -1;

		EAssetSourceRegistry::Initialize();
		TArray<EString> RegisteredMeshes;
		TArray<EString> RegisteredSkeletons;
		const TArray<FAssetSourceEntry>& Entries = EAssetSourceRegistry::GetEntries();
		for (INT32 EntryIndex = 0; EntryIndex < Entries.Num(); EntryIndex++)
		{
			if (Entries[EntryIndex].Family == EAssetSourceFamilyType::SKINNED_MESH)
			{
				RegisteredMeshes.Add(Entries[EntryIndex].AssetName);
			}
			else if (Entries[EntryIndex].Family == EAssetSourceFamilyType::SKELETON)
			{
				RegisteredSkeletons.Add(Entries[EntryIndex].AssetName);
			}
		}

		TArray<EString> Folders;
		TArray<EString> Files;
		EFileHelper::ScanDirectory(NormalizeDirectory(EBaseSettings::ENGINE_MESH_PATH)
			, Folders, Files, TRUE);
		for (INT32 FileIndex = 0; FileIndex < Files.Num(); FileIndex++)
		{
			const EString Path = Files[FileIndex].Replace("\\", "/");
			if ((!Path.Contains(EEngineSettings::ENGINE_ASSET_NAME_TYPE)) || (!IsSkinnedMesh(Path)))
			{
				continue;
			}
			const EString Name = EPath::GetFileNameWithoutExtension(Path);
			if ((RegisteredMeshes.Num() > 0) && (RegisteredMeshes.Find(Path) < 0) && (RegisteredMeshes.Find(Name) < 0))
			{
				// Generated PAssets can outlive the AssetSources entry that produced them. Do not
				// expose those retired meshes in preview combos.
				continue;
			}
			MeshPaths.Add(Path);
		}
		Files.Empty();
		EFileHelper::ScanDirectory(NormalizeDirectory(EBaseSettings::ENGINE_SKELETON_PATH)
			, Folders, Files, TRUE);
		for (INT32 FileIndex = 0; FileIndex < Files.Num(); FileIndex++)
		{
			const EString Path = Files[FileIndex].Replace("\\", "/");
			if (!Path.Contains(EEngineSettings::ENGINE_ASSET_NAME_TYPE))
			{
				continue;
			}
			const EAssetType AssetType = EAssetTypeUtil::ReadTypeFromFile(Path);
			if (AssetType != EAssetType::ASSET_TYPE_SKELETON)
			{
				continue;
			}
			const EString Name = EPath::GetFileNameWithoutExtension(Path);
			if ((RegisteredSkeletons.Num() > 0) && (RegisteredSkeletons.Find(Path) < 0)
				&& (RegisteredSkeletons.Find(Name) < 0))
			{
				continue;
			}
			SkeletonPaths.Add(Path);
		}

		if (MeshPaths.Num() <= 0)
		{
			return;
		}
		PreferredMeshIndex = 0;
		if (InPreferredSkeleton.Length() > 0u)
		{
			const ESkeletonAsset* PreferredSkeletonAsset = nullptr;
			ESkeletonAssetManager::GetManagerSingleton()->LoadSkeletonAsset(
				EBaseSettings::ENGINE_SKELETON_PATH, InPreferredSkeleton, PreferredSkeletonAsset, TRUE);
			const ESkeleton* PreferredSkeleton = (PreferredSkeletonAsset
				? PreferredSkeletonAsset->GetStoragedResource() : nullptr);
			PreferredMeshIndex = ResolveMeshIndexForSkeleton(-1, PreferredSkeleton);
		}
	}

	const TArray<EString>& FPreviewAssetCatalog::GetMeshPaths()const
	{
		return MeshPaths;
	}

	const TArray<EString>& FPreviewAssetCatalog::GetSkeletonPaths()const
	{
		return SkeletonPaths;
	}

	const ESkinnedMeshAsset* FPreviewAssetCatalog::LoadMesh(INT32 InIndex)const
	{
		if ((InIndex < 0) || (InIndex >= MeshPaths.Num()))
		{
			return nullptr;
		}
		const EString Name = EPath::GetFileNameWithoutExtension(MeshPaths[InIndex]);
		const EString Directory = NormalizeDirectory(EPath::GetFileFolderPath(MeshPaths[InIndex]));
		const ESkinnedMeshAsset* Asset = nullptr;
		EMeshAssetManager::GetManagerSingleton()->LoadSkinnedMeshAsset(Directory, Name, Asset);
		return Asset;
	}

	const ESkeletonAsset* FPreviewAssetCatalog::LoadSkeleton(INT32 InIndex)const
	{
		if ((InIndex < 0) || (InIndex >= SkeletonPaths.Num()))
		{
			return nullptr;
		}
		const EString Name = EPath::GetFileNameWithoutExtension(SkeletonPaths[InIndex]);
		const EString Directory = NormalizeDirectory(EPath::GetFileFolderPath(SkeletonPaths[InIndex]));
		const ESkeletonAsset* Asset = nullptr;
		ESkeletonAssetManager::GetManagerSingleton()->LoadSkeletonAsset(Directory, Name, Asset);
		return Asset;
	}

	INT32 FPreviewAssetCatalog::FindSkeletonIndex(const TArray<EString>& InPaths, const EString& InSkeletonName)
	{
		if (InSkeletonName.Length() <= 0u)
		{
			return -1;
		}
		for (INT32 SkeletonIndex = 0; SkeletonIndex < InPaths.Num(); SkeletonIndex++)
		{
			if (EPath::GetFileNameWithoutExtension(InPaths[SkeletonIndex]) == InSkeletonName)
			{
				return SkeletonIndex;
			}
		}
		return -1;
	}

	EString FPreviewAssetCatalog::ResolveSkeletonAssetForMesh(const EString& InMeshAssetName)
	{
		EAssetSourceRegistry::Initialize();
		const TArray<FAssetSourceEntry>& Entries = EAssetSourceRegistry::GetEntries();
		EString SourcePath;
		EString SourceName;
		for (INT32 EntryIndex = 0; EntryIndex < Entries.Num(); EntryIndex++)
		{
			const FAssetSourceEntry& Entry = Entries[EntryIndex];
			if ((Entry.Family == EAssetSourceFamilyType::SKINNED_MESH)
				&& (Entry.AssetName == InMeshAssetName))
			{
				SourcePath = Entry.ImportSource.ImportPath;
				SourceName = Entry.ImportSource.ImportName;
				break;
			}
		}
		if (SourcePath.Length() <= 0u)
		{
			const EString MeshSuffix(PE_TEXT("_Mesh"));
			if ((InMeshAssetName.Length() > MeshSuffix.Length())
				&& (InMeshAssetName.Substring(InMeshAssetName.Length() - MeshSuffix.Length()
					, MeshSuffix.Length()) == MeshSuffix))
			{
				return InMeshAssetName.Substring(0, InMeshAssetName.Length() - MeshSuffix.Length())
					+ EString(PE_TEXT("_Skeleton"));
			}
			return EString();
		}
		for (INT32 EntryIndex = 0; EntryIndex < Entries.Num(); EntryIndex++)
		{
			const FAssetSourceEntry& Entry = Entries[EntryIndex];
			if ((Entry.Family == EAssetSourceFamilyType::SKELETON)
				&& (Entry.ImportSource.ImportPath == SourcePath)
				&& (Entry.ImportSource.ImportName == SourceName))
			{
				return Entry.AssetName;
			}
		}
		return EString();
	}

	BOOL32 FPreviewAssetCatalog::IsMeshCompatible(INT32 InMeshIndex, const ESkeleton* InSkeleton) const
	{
		if ((!InSkeleton) || (InMeshIndex < 0) || (InMeshIndex >= MeshPaths.Num()))
		{
			return FALSE;
		}
		const ESkinnedMeshAsset* Mesh = LoadMesh(InMeshIndex);
		if (!Mesh)
		{
			return FALSE;
		}
		const EString MeshName = EPath::GetFileNameWithoutExtension(MeshPaths[InMeshIndex]);
		const EString ExpectedSkeletonName = ResolveSkeletonAssetForMesh(MeshName);
		if (ExpectedSkeletonName.Length() > 0u)
		{
			if (ExpectedSkeletonName == InSkeleton->GetSkeletonName())
			{
				return TRUE;
			}
			const ESkeletonAsset* ExpectedSkeletonAsset = nullptr;
			if (ESkeletonAssetManager::GetManagerSingleton()->LoadSkeletonAsset(
				EBaseSettings::ENGINE_SKELETON_PATH, ExpectedSkeletonName, ExpectedSkeletonAsset, TRUE)
				&& ExpectedSkeletonAsset
				&& (ExpectedSkeletonAsset->GetStoragedResource() == InSkeleton))
			{
				return TRUE;
			}
			return FALSE;
		}
		const ESkeleton* MeshSkeleton = Mesh->GetSkeleton();
		return ((MeshSkeleton)
			&& (MeshSkeleton->GetSkeletonName() == InSkeleton->GetSkeletonName())
			&& (MeshSkeleton->GetBoneCount() == InSkeleton->GetBoneCount())) ? TRUE : FALSE;
	}

	INT32 FPreviewAssetCatalog::ResolveMeshIndexForSkeleton(INT32 InCurrentIndex, const ESkeleton* InSkeleton) const
	{
		if (!InSkeleton)
		{
			return ((InCurrentIndex >= 0) && (InCurrentIndex < MeshPaths.Num())) ? InCurrentIndex : -1;
		}
		if (IsMeshCompatible(InCurrentIndex, InSkeleton))
		{
			return InCurrentIndex;
		}
		for (INT32 MeshIndex = 0; MeshIndex < MeshPaths.Num(); MeshIndex++)
		{
			if (IsMeshCompatible(MeshIndex, InSkeleton))
			{
				return MeshIndex;
			}
		}
		return -1;
	}

	void FPreviewAssetCatalog::RefreshAnimationAssets(const EString& InSkeletonName)
	{
		AnimationAssetNames.Empty();
		if (InSkeletonName.Length() <= 0u)
		{
			return;
		}
		EAssetSourceRegistry::Initialize();
		const TArray<FAssetSourceEntry>& Entries = EAssetSourceRegistry::GetEntries();
		for (INT32 EntryIndex = 0; EntryIndex < Entries.Num(); EntryIndex++)
		{
			const FAssetSourceEntry& Entry = Entries[EntryIndex];
			if ((Entry.Family != EAssetSourceFamilyType::ANIMATION) || (Entry.AssetName.Length() <= 0u))
			{
				continue;
			}
			const ESkeletonAnimationAsset* AnimationAsset = nullptr;
			if (!EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
				EBaseSettings::ENGINE_ANIMATION_PATH, Entry.AssetName, AnimationAsset, TRUE)
				|| (!AnimationAsset) || (!AnimationAsset->GetStoragedResource()))
			{
				continue;
			}
			if (AnimationAsset->GetStoragedResource()->GetSkeletonName() == InSkeletonName)
			{
				AnimationAssetNames.Add(Entry.AssetName);
			}
		}
	}

	const TArray<EString>& FPreviewAssetCatalog::GetAnimationAssetNames() const
	{
		return AnimationAssetNames;
	}

	const ESkeletonAnimationAsset* FPreviewAssetCatalog::LoadAnimationAsset(INT32 InIndex) const
	{
		if ((InIndex < 0) || (InIndex >= AnimationAssetNames.Num()))
		{
			return nullptr;
		}
		const ESkeletonAnimationAsset* AnimationAsset = nullptr;
		if (!EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
			EBaseSettings::ENGINE_ANIMATION_PATH, AnimationAssetNames[InIndex], AnimationAsset, TRUE))
		{
			return nullptr;
		}
		return AnimationAsset;
	}

}

#endif
