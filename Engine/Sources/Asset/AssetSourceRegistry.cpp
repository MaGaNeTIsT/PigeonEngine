#include "AssetSourceRegistry.h"

#include <Base/DataStructure/Text/Path.h>
#include <Config/EngineConfig.h>
#include <Development/EditorLogManager.h>
#include <IO/FileHelper.h>
#include <MultiThread/Mutex.h>
#include <RapidJson/Headers/JsonObject.h>
#include <cstdio>

namespace PigeonEngine
{

	namespace
	{
		TArray<FAssetSourceEntry>	GAssetSourceEntries;
		BOOL32						GAssetSourceRegistryLoaded = FALSE;
		EMutex						GAssetSourceRegistryMutex;
		TMap<EString, UINT64>		GPreviewRotationRevisions;

		static EString MakeTrailingSlashPath(const EString& InPath)
		{
			if ((InPath.Length() == 0u) || (InPath.Right(1u) == EString(PE_TEXT("/"))))
			{
				return InPath;
			}
			return (InPath + EString(PE_TEXT("/")));
		}

		static BOOL32 ParseFamily(const EString& InFamily, EAssetSourceFamilyType& OutFamily)
		{
			if (InFamily == EString(PE_TEXT("Mesh")))				{ OutFamily = EAssetSourceFamilyType::MESH; return TRUE; }
			if (InFamily == EString(PE_TEXT("SkinnedMesh")))		{ OutFamily = EAssetSourceFamilyType::SKINNED_MESH; return TRUE; }
			if (InFamily == EString(PE_TEXT("Texture2D")))			{ OutFamily = EAssetSourceFamilyType::TEXTURE_2D; return TRUE; }
			if (InFamily == EString(PE_TEXT("TextureCube")))		{ OutFamily = EAssetSourceFamilyType::TEXTURE_CUBE; return TRUE; }
			if (InFamily == EString(PE_TEXT("Skeleton")))			{ OutFamily = EAssetSourceFamilyType::SKELETON; return TRUE; }
			if (InFamily == EString(PE_TEXT("Animation")))			{ OutFamily = EAssetSourceFamilyType::ANIMATION; return TRUE; }
			if (InFamily == EString(PE_TEXT("BlendSpace")))			{ OutFamily = EAssetSourceFamilyType::BLEND_SPACE; return TRUE; }
			if (InFamily == EString(PE_TEXT("AnimGraph")))			{ OutFamily = EAssetSourceFamilyType::ANIM_GRAPH; return TRUE; }
			if (InFamily == EString(PE_TEXT("Retarget")))			{ OutFamily = EAssetSourceFamilyType::RETARGET; return TRUE; }
			if (InFamily == EString(PE_TEXT("MotionDatabase")))		{ OutFamily = EAssetSourceFamilyType::MOTION_DATABASE; return TRUE; }
			return FALSE;
		}

		static EString FormatPreviewRotation(const Quaternion& InRotation)
		{
			CHAR Buffer[128] = {};
			snprintf(Buffer, sizeof(Buffer), "[%.9g, %.9g, %.9g, %.9g]"
				, InRotation.x, InRotation.y, InRotation.z, InRotation.w);
			return EString(Buffer);
		}

		/*
		* Rewrites only the PreviewRotation member of one Skeleton entry, preserving the rest of
		* the pretty-printed AssetSources text. Re-serialising the whole CJsonObject would turn
		* the 50 KB registry into one line and create an unreadable diff.
		*/
		static BOOL32 UpdatePreviewRotationText(EString& InOutText, const EString& InSkeletonAssetName
			, const Quaternion& InRotation, EString& OutError)
		{
			const EString SourcesKey(PE_TEXT("\"Sources\""));
			const INT32 SourcesIndex = InOutText.Find(SourcesKey);
			if (SourcesIndex < 0)
			{
				OutError = EString("AssetSources has no Sources member.");
				return FALSE;
			}
			const EString SourcesTail = InOutText.Substring(SourcesIndex
				, InOutText.Length() - SourcesIndex);
			const INT32 ArrayOffset = SourcesTail.Find(EString(PE_TEXT("[")));
			if (ArrayOffset < 0)
			{
				OutError = EString("AssetSources Sources member has no array.");
				return FALSE;
			}
			const INT32 ArrayStart = SourcesIndex + ArrayOffset;
			INT32 Depth = 0;
			BOOL32 bInString = FALSE;
			BOOL32 bEscaped = FALSE;
			INT32 EntryStart = -1;
			for (INT32 Index = ArrayStart + 1; Index < static_cast<INT32>(InOutText.Length()); Index++)
			{
				const CHAR Character = InOutText[Index];
				if (bInString != FALSE)
				{
					if (bEscaped != FALSE)
					{
						bEscaped = FALSE;
					}
					else if (Character == '\\')
					{
						bEscaped = TRUE;
					}
					else if (Character == '"')
					{
						bInString = FALSE;
					}
					continue;
				}
				if (Character == '"')
				{
					bInString = TRUE;
					continue;
				}
				if (Character == '{')
				{
					if (Depth == 0)
					{
						EntryStart = Index;
					}
					Depth += 1;
					continue;
				}
				if (Character == '}')
				{
					Depth -= 1;
					if ((Depth == 0) && (EntryStart >= 0))
					{
						const EString EntryText = InOutText.Substring(EntryStart, (Index - EntryStart) + 1);
						CJsonObject Entry(EntryText);
						EString FamilyName;
						EString AssetName;
						if ((Entry.IsValid())
							&& (Entry.GetStringField(EString(PE_TEXT("Family")), FamilyName))
							&& (Entry.GetStringField(EString(PE_TEXT("Asset")), AssetName))
							&& (FamilyName == EString(PE_TEXT("Skeleton")))
							&& (AssetName == InSkeletonAssetName))
						{
							const EString RotationText = FormatPreviewRotation(InRotation);
							const INT32 RotationIndex = EntryText.Find(EString(PE_TEXT("\"PreviewRotation\"")));
							if (RotationIndex >= 0)
							{
								const EString RotationTail = EntryText.Substring(RotationIndex
									, EntryText.Length() - RotationIndex);
								const INT32 OpenOffset = RotationTail.Find(EString(PE_TEXT("[")));
								const INT32 CloseOffset = ((OpenOffset >= 0)
									? RotationTail.Find(EString(PE_TEXT("]"))) : -1);
								if ((OpenOffset < 0) || (CloseOffset < 0))
								{
									OutError = EString("Skeleton entry has a malformed PreviewRotation value.");
									return FALSE;
								}
								const INT32 OpenIndex = RotationIndex + OpenOffset;
								const INT32 CloseIndex = RotationIndex + CloseOffset;
								const INT32 AbsoluteOpen = EntryStart + OpenIndex;
								const INT32 AbsoluteClose = EntryStart + CloseIndex;
								InOutText = InOutText.Left(AbsoluteOpen) + RotationText
									+ InOutText.Right(InOutText.Length() - AbsoluteClose - 1);
								return TRUE;
							}
							const INT32 ClosingBrace = Index;
							const INT32 EntryLastNewline = EntryText.RightFind(EString(PE_TEXT("\n")));
							const INT32 InsertIndex = ((EntryLastNewline >= 0)
								? (EntryStart + EntryLastNewline) : ClosingBrace);
							INT32 LastFieldCharacter = InsertIndex - 1;
							while ((LastFieldCharacter >= EntryStart)
								&& ((InOutText[LastFieldCharacter] == ' ')
									|| (InOutText[LastFieldCharacter] == '\t')
									|| (InOutText[LastFieldCharacter] == '\r')))
							{
								LastFieldCharacter -= 1;
							}
							const BOOL32 bHasComma = ((LastFieldCharacter >= EntryStart)
								&& (InOutText[LastFieldCharacter] == ',')) ? TRUE : FALSE;
							const EString Comma = ((bHasComma != FALSE) ? EString() : EString(PE_TEXT(",")));
							InOutText = InOutText.Left(InsertIndex) + Comma
								+ EString(PE_TEXT("\n      \"PreviewRotation\": ")) + RotationText
								+ InOutText.Right(InOutText.Length() - InsertIndex);
							return TRUE;
						}
						EntryStart = -1;
					}
					continue;
				}
				if ((Character == ']') && (Depth == 0))
				{
					break;
				}
			}
			OutError = EString("No Skeleton source entry named ") + InSkeletonAssetName;
			return FALSE;
		}

		static BOOL32 IsSceneChildName(const EString& InAssetName, const EString& InPrefix)
		{			if ((InPrefix.Length() == 0u) || (InAssetName.Length() < InPrefix.Length()))
			{
				return FALSE;
			}
			if (InAssetName.Left(InPrefix.Length()) != InPrefix)
			{
				return FALSE;
			}
			// <Prefix> or <Prefix>_<suffix>; a longer unrelated name is not a child.
			return ((InAssetName.Length() == InPrefix.Length())
				|| (InAssetName[InPrefix.Length()] == EString(PE_TEXT("_"))[0u])) ? TRUE : FALSE;
		}
	}

	namespace EAssetSourceRegistry
	{
		void Clear()
		{
			EScopedLock ScopedLock(GAssetSourceRegistryMutex);
			GAssetSourceEntries.Empty();
			GAssetSourceRegistryLoaded = FALSE;
		}

		void Initialize()
		{
			EScopedLock ScopedLock(GAssetSourceRegistryMutex);
			if (GAssetSourceRegistryLoaded != FALSE)
			{
				return;
			}
			GAssetSourceRegistryLoaded = TRUE;

			const EString RegistryPath(EBaseSettings::ENGINE_ASSET_SOURCE_REGISTRY);
			EString RegistryText;
			if (!EFileHelper::ReadFileAsString(RegistryPath, RegistryText))
			{
				PE_LOG_LOG(EString(PE_TEXT("[AssetSourceRegistry] No registry at '")) + RegistryPath
					+ EString(PE_TEXT("'; level load will only use assets that are already imported.")));
				return;
			}
			CJsonObject RootObject(RegistryText);
			if (!RootObject.IsValid())
			{
				PE_LOG_ERROR(EString(PE_TEXT("[AssetSourceRegistry] Invalid JSON: ")) + RegistryPath);
				return;
			}
			TArray<CJsonObject*> SourceObjects;
			if (!RootObject.GetObjectArrayField(EString(PE_TEXT("Sources")), SourceObjects))
			{
				PE_LOG_ERROR(EString(PE_TEXT("[AssetSourceRegistry] The registry carries no Sources array: ")) + RegistryPath);
				return;
			}
			for (UINT32 SourceIndex = 0u; SourceIndex < SourceObjects.Num<UINT32>(); SourceIndex++)
			{
				CJsonObject* SourceObject = SourceObjects[SourceIndex];
				if (!SourceObject)
				{
					continue;
				}
				EString FamilyName;
				EString AssetName;
				EString SourcePath;
				EString SourceName;
				EString SourceType;
				if (!SourceObject->GetStringField(EString(PE_TEXT("Family")), FamilyName)
					|| !SourceObject->GetStringField(EString(PE_TEXT("Asset")), AssetName)
					|| !SourceObject->GetStringField(EString(PE_TEXT("Path")), SourcePath))
				{
					PE_LOG_WARN(EString(PE_TEXT("[AssetSourceRegistry] Skipping an entry without Family/Asset/Path.")));
					continue;
				}
				EAssetSourceFamilyType Family = EAssetSourceFamilyType::MESH;
				if (!ParseFamily(FamilyName, Family))
				{
					PE_LOG_WARN(EString(PE_TEXT("[AssetSourceRegistry] Unknown family '")) + FamilyName + EString(PE_TEXT("'.")));
					continue;
				}

				FAssetSourceEntry Entry;
				Entry.Family = Family;
				Entry.AssetName = AssetName;
				if (Family == EAssetSourceFamilyType::TEXTURE_CUBE)
				{
					// A cube imports six faces in one request; the entry names them in face order
					// (+X, -X, +Y, -Y, +Z, -Z) and carries one shared source folder/type.
					TArray<EString> FaceNames;
					if ((!SourceObject->GetStringArrayField(EString(PE_TEXT("Names")), FaceNames))
						|| (FaceNames.Num<UINT32>() != 6u)
						|| (!SourceObject->GetStringField(EString(PE_TEXT("Type")), SourceType)))
					{
						PE_LOG_WARN(EString(PE_TEXT("[AssetSourceRegistry] A TextureCube entry needs six Names and a Type.")));
						continue;
					}
					const EString CubePath = EString(EBaseSettings::ENGINE_ASSET_DIRECTORY) + MakeTrailingSlashPath(SourcePath);
					for (UINT32 FaceIndex = 0u; FaceIndex < 6u; FaceIndex++)
					{
						Entry.CubeSource.ImportPaths.Add(CubePath);
						Entry.CubeSource.ImportNames.Add(FaceNames[FaceIndex]);
						Entry.CubeSource.ImportFileTypes.Add(SourceType);
					}
					BOOL8 bFallbackSRGB = FALSE;
					SourceObject->GetBoolField(EString(PE_TEXT("FallbackSRGB")), bFallbackSRGB);
					Entry.CubeSource.bFallbackSRGB = (bFallbackSRGB != FALSE) ? TRUE : FALSE;
					GAssetSourceEntries.Add(Entry);
					continue;
				}
				if (!SourceObject->GetStringField(EString(PE_TEXT("Name")), SourceName)
					|| !SourceObject->GetStringField(EString(PE_TEXT("Type")), SourceType))
				{
					PE_LOG_WARN(EString(PE_TEXT("[AssetSourceRegistry] Skipping an entry without Name/Type.")));
					continue;
				}
				Entry.ImportSource.ImportPath = EString(EBaseSettings::ENGINE_ASSET_DIRECTORY) + MakeTrailingSlashPath(SourcePath);
				Entry.ImportSource.ImportName = SourceName;
				Entry.ImportSource.ImportFileType = SourceType;
				BOOL8 bCombineSubmeshes = TRUE;
				BOOL8 bOptimizeMeshes = TRUE;
				BOOL8 bFallbackSRGB = FALSE;
				BOOL8 bReduceAnimationKeys = TRUE;
				BOOL8 bQuantizeAnimationKeys = TRUE;
				SourceObject->GetBoolField(EString(PE_TEXT("CombineSubmeshes")), bCombineSubmeshes);
				SourceObject->GetBoolField(EString(PE_TEXT("OptimizeMeshes")), bOptimizeMeshes);
				SourceObject->GetBoolField(EString(PE_TEXT("FallbackSRGB")), bFallbackSRGB);
				SourceObject->GetBoolField(EString(PE_TEXT("ReduceKeys")), bReduceAnimationKeys);
				SourceObject->GetBoolField(EString(PE_TEXT("Quantize")), bQuantizeAnimationKeys);
				Entry.ImportSource.bIsCombineSubmeshes = (bCombineSubmeshes != FALSE) ? TRUE : FALSE;
				Entry.ImportSource.bIsOptimizeMeshes = (bOptimizeMeshes != FALSE) ? TRUE : FALSE;
				Entry.ImportSource.bFallbackSRGB = (bFallbackSRGB != FALSE) ? TRUE : FALSE;
				Entry.ImportSource.bReduceAnimationKeys = (bReduceAnimationKeys != FALSE) ? TRUE : FALSE;
				Entry.ImportSource.bQuantizeAnimationKeys = (bQuantizeAnimationKeys != FALSE) ? TRUE : FALSE;
				SourceObject->GetStringField(EString(PE_TEXT("OutputPrefix")), Entry.OutputPrefix);
				SourceObject->GetStringField(EString(PE_TEXT("Clip")), Entry.ImportSource.ClipName);
				SourceObject->GetStringField(EString(PE_TEXT("Skeleton")), Entry.ImportSource.SkeletonName);
				SourceObject->GetStringField(EString(PE_TEXT("RootBone")), Entry.ImportSource.RootBoneName);
				SourceObject->GetStringArrayField(EString(PE_TEXT("Tags")), Entry.ImportSource.Tags);
				INT32 QuantizeBits = 16;
				INT32 ImportBoneLODDepth = 0;
				BOOL8 bStripRootTranslation = FALSE;
				SourceObject->GetIntField(EString(PE_TEXT("QuantizeBits")), QuantizeBits);
				SourceObject->GetIntField(EString(PE_TEXT("ImportBoneLODDepth")), ImportBoneLODDepth);
				SourceObject->GetBoolField(EString(PE_TEXT("StripRootTranslation")), bStripRootTranslation);
				Entry.ImportSource.QuantizeBits = EMath::Clamp(QuantizeBits, 4, 16);
				Entry.ImportSource.ImportBoneLODDepth = EMath::Max(ImportBoneLODDepth, 0);
				Entry.ImportSource.bStripRootTranslation = (bStripRootTranslation != FALSE) ? TRUE : FALSE;
				SourceObject->GetStringField(EString(PE_TEXT("SyncMarkers")), Entry.ImportSource.SyncMarkers);
				TArray<FLOAT> PreviewRotation;
				if (SourceObject->GetFloatArrayField(EString(PE_TEXT("PreviewRotation")), PreviewRotation)
					&& (PreviewRotation.Num() == 4))
				{
					const Quaternion Rotation(PreviewRotation[0], PreviewRotation[1]
						, PreviewRotation[2], PreviewRotation[3]);
					const FLOAT Length = EMath::Sqrt((Rotation.x * Rotation.x) + (Rotation.y * Rotation.y)
						+ (Rotation.z * Rotation.z) + (Rotation.w * Rotation.w));
					if (Length > 1.0e-5f)
					{
						Entry.PreviewRotation = Quaternion::Normalize(Rotation);
						Entry.bHasPreviewRotation = TRUE;
					}
				}
				GAssetSourceEntries.Add(Entry);
			}
			PE_LOG_LOG(EString(PE_TEXT("[AssetSourceRegistry] Loaded ")) + ToString(GAssetSourceEntries.Num<UINT32>())
				+ EString(PE_TEXT(" source entries from ")) + RegistryPath);
		}

		BOOL32 IsInitialized()
		{
			EScopedLock ScopedLock(GAssetSourceRegistryMutex);
			return GAssetSourceRegistryLoaded;
		}

		const TArray<FAssetSourceEntry>& GetEntries()
		{
			Initialize();
			return GAssetSourceEntries;
		}

		BOOL32 Resolve(EAssetSourceFamilyType InFamily, const EString& InAssetName, FAssetImportSource& OutSource)
		{
			Initialize();
			for (UINT32 Index = 0u, Num = GAssetSourceEntries.Num<UINT32>(); Index < Num; Index++)
			{
				const FAssetSourceEntry& Entry = GAssetSourceEntries[Index];
				if ((Entry.Family == InFamily) && (Entry.AssetName == InAssetName))
				{
					OutSource = Entry.ImportSource;
					return TRUE;
				}
			}
			return FALSE;
		}

		BOOL32 ResolveMesh(const EString& InAssetName, FAssetImportSource& OutSource)
		{
			return Resolve(EAssetSourceFamilyType::MESH, InAssetName, OutSource);
		}

		Quaternion GetPreviewRotation(const EString& InSkeletonAssetName)
		{
			Initialize();
			for (UINT32 Index = 0u, Num = GAssetSourceEntries.Num<UINT32>(); Index < Num; Index++)
			{
				const FAssetSourceEntry& Entry = GAssetSourceEntries[Index];
				if ((Entry.Family == EAssetSourceFamilyType::SKELETON)
					&& (Entry.AssetName == InSkeletonAssetName)
					&& (Entry.bHasPreviewRotation != FALSE))
				{
					return Entry.PreviewRotation;
				}
			}
			return Quaternion::Identity();
		}

		BOOL32 ResolveTexture2D(const EString& InAssetName, FAssetImportSource& OutSource)
		{
			return Resolve(EAssetSourceFamilyType::TEXTURE_2D, InAssetName, OutSource);
		}

		BOOL32 ResolveTextureCube(const EString& InAssetName, FAssetImportCubeSource& OutSource)
		{
			Initialize();
			for (UINT32 Index = 0u, Num = GAssetSourceEntries.Num<UINT32>(); Index < Num; Index++)
			{
				const FAssetSourceEntry& Entry = GAssetSourceEntries[Index];
				if ((Entry.Family == EAssetSourceFamilyType::TEXTURE_CUBE) && (Entry.AssetName == InAssetName))
				{
					OutSource = Entry.CubeSource;
					return TRUE;
				}
			}
			return FALSE;
		}

		BOOL32 ResolveMeshSceneRoot(const EString& InAssetName, EString& OutRootName, FAssetImportSource& OutRootSource)
		{
			Initialize();
			const FAssetSourceEntry* BestEntry = nullptr;
			for (UINT32 Index = 0u, Num = GAssetSourceEntries.Num<UINT32>(); Index < Num; Index++)
			{
				const FAssetSourceEntry& Entry = GAssetSourceEntries[Index];
				if ((Entry.Family != EAssetSourceFamilyType::MESH) || (Entry.OutputPrefix.Length() == 0u))
				{
					continue;
				}
				if (!IsSceneChildName(InAssetName, Entry.OutputPrefix))
				{
					continue;
				}
				// A more specific root wins when one asset family sits inside another prefix.
				if ((!BestEntry) || (Entry.OutputPrefix.Length() > BestEntry->OutputPrefix.Length()))
				{
					BestEntry = &Entry;
				}
			}
			if (!BestEntry)
			{
				return FALSE;
			}
			OutRootName = BestEntry->AssetName;
			OutRootSource = BestEntry->ImportSource;
			return TRUE;
		}
	}

#if ENGINE_EDITOR_ONLY
		BOOL32 EAssetSourceRegistry::AddMotionDatabaseSource(const EString& InAssetName
			, const EString& InJsonText, EString& OutError)
		{
			OutError = EString();
			if (InAssetName.Length() <= 0u)
			{
				OutError = EString("Motion database asset name is empty.");
				return FALSE;
			}
			const EString RegistryPath(EBaseSettings::ENGINE_ASSET_SOURCE_REGISTRY);
			EString RegistryText;
			if (!EFileHelper::ReadFileAsString(RegistryPath, RegistryText))
			{
				OutError = EString("Could not read ") + RegistryPath;
				return FALSE;
			}
			CJsonObject Root(RegistryText);
			if (!Root.IsValid())
			{
				OutError = EString("AssetSources JSON is invalid: ") + RegistryPath;
				return FALSE;
			}
			TArray<CJsonObject*> Sources;
			if (!Root.GetObjectArrayField(EString(PE_TEXT("Sources")), Sources))
			{
				OutError = EString("AssetSources has no Sources array: ") + RegistryPath;
				return FALSE;
			}
			for (INT32 Index = 0; Index < Sources.Num(); Index++)
			{
				CJsonObject* Source = Sources[Index];
				if (!Source)
				{
					continue;
				}
				EString FamilyName;
				EString AssetName;
				Source->GetStringField(EString(PE_TEXT("Family")), FamilyName);
				Source->GetStringField(EString(PE_TEXT("Asset")), AssetName);
				if ((FamilyName == EString(PE_TEXT("MotionDatabase"))) && (AssetName == InAssetName))
				{
					for (INT32 CleanupIndex = 0; CleanupIndex < Sources.Num(); CleanupIndex++)
					{
						delete Sources[CleanupIndex];
					}
					OutError = EString("MotionDatabase source entry already exists: ") + InAssetName;
					return FALSE;
				}
			}
			const EString RelativeFolder(PE_TEXT("EngineModels/SceneModels/AnimationDatabases/"));
			const EString SourceDirectory = EString(EBaseSettings::ENGINE_ASSET_DIRECTORY) + RelativeFolder;
			if (!EFileHelper::MakeDirectory(SourceDirectory))
			{
				for (INT32 CleanupIndex = 0; CleanupIndex < Sources.Num(); CleanupIndex++)
				{
					delete Sources[CleanupIndex];
				}
				OutError = EString("Could not create MotionDatabase source directory: ") + SourceDirectory;
				return FALSE;
			}
			const EString SourceFile = SourceDirectory + InAssetName + EString(PE_TEXT(".json"));
			if (!EFileHelper::SaveBytesToFileAtomic(SourceFile, *InJsonText
				, static_cast<ULONG>(InJsonText.Length())))
			{
				for (INT32 CleanupIndex = 0; CleanupIndex < Sources.Num(); CleanupIndex++)
				{
					delete Sources[CleanupIndex];
				}
				OutError = EString("Could not write MotionDatabase recipe source: ") + SourceFile;
				return FALSE;
			}
			CJsonObject* NewSource = new CJsonObject();
			NewSource->SetStringField(EString(PE_TEXT("Family")), EString(PE_TEXT("MotionDatabase")));
			NewSource->SetStringField(EString(PE_TEXT("Asset")), InAssetName);
			NewSource->SetStringField(EString(PE_TEXT("Path")), RelativeFolder);
			NewSource->SetStringField(EString(PE_TEXT("Name")), InAssetName);
			NewSource->SetStringField(EString(PE_TEXT("Type")), EString(PE_TEXT("json")));
			Sources.Add(NewSource);
			Root.SetObjectArrayField(EString(PE_TEXT("Sources")), Sources);
			for (INT32 Index = 0; Index < Sources.Num(); Index++)
			{
				delete Sources[Index];
			}
			const EString EditedRegistryText = Root.ToString();
			if (!EFileHelper::SaveBytesToFileAtomic(RegistryPath, *EditedRegistryText
				, static_cast<ULONG>(EditedRegistryText.Length())))
			{
				OutError = EString("Could not write ") + RegistryPath;
				return FALSE;
			}
			EAssetSourceRegistry::Clear();
			EAssetSourceRegistry::Initialize();
			return TRUE;
		}

		BOOL32 EAssetSourceRegistry::UpdateAnimationSource(const EString& InAssetName
			, const FAssetImportSource& InSource, EString& OutError)
		{
			OutError = EString();
			const EString RegistryPath(EBaseSettings::ENGINE_ASSET_SOURCE_REGISTRY);
			EString RegistryText;
			if (!EFileHelper::ReadFileAsString(RegistryPath, RegistryText))
			{
				OutError = EString("Could not read ") + RegistryPath;
				return FALSE;
			}
			CJsonObject Root(RegistryText);
			if (!Root.IsValid())
			{
				OutError = EString("AssetSources JSON is invalid: ") + RegistryPath;
				return FALSE;
			}
			TArray<CJsonObject*> Sources;
			if (!Root.GetObjectArrayField(EString(PE_TEXT("Sources")), Sources))
			{
				OutError = EString("AssetSources has no Sources array: ") + RegistryPath;
				return FALSE;
			}
			BOOL32 bFound = FALSE;
			for (INT32 Index = 0; Index < Sources.Num(); Index++)
			{
				CJsonObject* Source = Sources[Index];
				if (!Source)
				{
					continue;
				}
				EString FamilyName;
				EString AssetName;
				if ((!Source->GetStringField(EString(PE_TEXT("Family")), FamilyName))
					|| (!Source->GetStringField(EString(PE_TEXT("Asset")), AssetName)))
				{
					continue;
				}
				if ((FamilyName != EString(PE_TEXT("Animation"))) || (AssetName != InAssetName))
				{
					continue;
				}
				EString RelativePath = InSource.ImportPath;
				const EString AssetDirectory(EBaseSettings::ENGINE_ASSET_DIRECTORY);
				if ((RelativePath.Length() >= AssetDirectory.Length())
					&& (RelativePath.Left(AssetDirectory.Length()) == AssetDirectory))
				{
					RelativePath = RelativePath.Right(RelativePath.Length() - AssetDirectory.Length());
				}
				Source->SetStringField(EString(PE_TEXT("Path")), RelativePath);
				Source->SetStringField(EString(PE_TEXT("Name")), InSource.ImportName);
				Source->SetStringField(EString(PE_TEXT("Type")), InSource.ImportFileType);
				Source->SetStringField(EString(PE_TEXT("Clip")), InSource.ClipName);
				Source->SetBoolField(EString(PE_TEXT("ReduceKeys")), InSource.bReduceAnimationKeys);
				Source->SetBoolField(EString(PE_TEXT("Quantize")), InSource.bQuantizeAnimationKeys);
				Source->SetStringField(EString(PE_TEXT("Skeleton")), InSource.SkeletonName);
				Source->SetStringField(EString(PE_TEXT("RootBone")), InSource.RootBoneName);
				Source->SetStringArrayField(EString(PE_TEXT("Tags")), InSource.Tags);
				Source->SetIntField(EString(PE_TEXT("QuantizeBits")), InSource.QuantizeBits);
				Source->SetIntField(EString(PE_TEXT("ImportBoneLODDepth")), InSource.ImportBoneLODDepth);
				Source->SetBoolField(EString(PE_TEXT("StripRootTranslation")), InSource.bStripRootTranslation);
				Source->SetStringField(EString(PE_TEXT("SyncMarkers")), InSource.SyncMarkers);
				bFound = TRUE;
				break;
			}
			Root.SetObjectArrayField(EString(PE_TEXT("Sources")), Sources);
			for (INT32 Index = 0; Index < Sources.Num(); Index++)
			{
				delete Sources[Index];
			}
			if (bFound == FALSE)
			{
				OutError = EString("No Animation source entry named ") + InAssetName;
				return FALSE;
			}
			const EString EditedRegistryText = Root.ToString();
			if (!EFileHelper::SaveBytesToFileAtomic(RegistryPath, *EditedRegistryText, EditedRegistryText.Length()))
			{
				OutError = EString("Could not write ") + RegistryPath;
				return FALSE;
			}
			EAssetSourceRegistry::Clear();
			EAssetSourceRegistry::Initialize();
			return TRUE;
		}

		BOOL32 EAssetSourceRegistry::UpdateSkeletonPreviewRotation(const EString& InSkeletonAssetName
			, const Quaternion& InRotation, EString& OutError)
		{
			OutError = EString();
			const FLOAT Length = EMath::Sqrt((InRotation.x * InRotation.x) + (InRotation.y * InRotation.y)
				+ (InRotation.z * InRotation.z) + (InRotation.w * InRotation.w));
			if ((!EMath::IsFinite(Length)) || (Length <= 1.0e-5f))
			{
				OutError = EString("Skeleton preview rotation is not a finite non-zero quaternion.");
				return FALSE;
			}
			const Quaternion Rotation = Quaternion::Normalize(InRotation);
			const EString RegistryPath(EBaseSettings::ENGINE_ASSET_SOURCE_REGISTRY);
			EString RegistryText;
			if (!EFileHelper::ReadFileAsString(RegistryPath, RegistryText))
			{
				OutError = EString("Could not read ") + RegistryPath;
				return FALSE;
			}
			CJsonObject Root(RegistryText);
			if (!Root.IsValid())
			{
				OutError = EString("AssetSources JSON is invalid: ") + RegistryPath;
				return FALSE;
			}
			if (!UpdatePreviewRotationText(RegistryText, InSkeletonAssetName, Rotation, OutError))
			{
				return FALSE;
			}
			CJsonObject EditedRoot(RegistryText);
			if (!EditedRoot.IsValid())
			{
				OutError = EString("Edited AssetSources JSON is invalid; file left unchanged.");
				return FALSE;
			}
			if (!EFileHelper::SaveBytesToFileAtomic(RegistryPath, *RegistryText, RegistryText.Length()))
			{
				OutError = EString("Could not write ") + RegistryPath;
				return FALSE;
			}
			GPreviewRotationRevisions[InSkeletonAssetName] += 1u;
			EAssetSourceRegistry::Clear();
			EAssetSourceRegistry::Initialize();
			return TRUE;
		}

		UINT64 EAssetSourceRegistry::GetPreviewRotationRevision(const EString& InSkeletonAssetName)
		{
			const UINT64* Revision = GPreviewRotationRevisions.FindValueAsPtr(InSkeletonAssetName);
			return (Revision ? *Revision : 0u);
		}
#endif

}	// namespace PigeonEngine
