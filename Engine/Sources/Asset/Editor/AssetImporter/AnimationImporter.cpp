#include "AnimationImporter.h"
#include "AnimationAsset/AnimationAsset.h"
#include <Development/EditorLogManager.h>
#if ENGINE_EDITOR_ONLY
void PigeonEngine::EAnimationImporter::CreateImportEditor(TArray<EString> InPaths)
{
	NeedUpdate = TRUE;
	bInitializeEditor = FALSE;
	Paths.Empty();
	for (UINT32 PathIndex = 0u, PathNum = InPaths.Num<UINT32>(); PathIndex < PathNum; PathIndex++)
	{
		Paths.Add(InPaths[PathIndex].Replace("\\", "/"));
	}
}

void PigeonEngine::EAnimationImporter::UpdateImportEditor()
{
	static CHAR CopyFileFolder[PigeonEngine::EPath::MAX_PATH_LENGTH] = "";
	static BOOL8 bCopyFile = FALSE;
	static BOOL8 bReduceKeys = TRUE;
	static BOOL8 bQuantizeKeys = TRUE;
	static TArray<EString> SkeletonNames;
	static INT32 SelectedSkeletonIndex = -1;
	static CHAR RootBoneName[EEngineSettings::ENGINE_BONE_NAME_LENGTH_MAX] = "";
	static CHAR ClipFilter[EEngineSettings::ENGINE_ANIMATION_CLIP_NAME_LENGTH_MAX] = "";
	static CHAR TagText[1024] = "";

	if (!bInitializeEditor)
	{
		::memset(CopyFileFolder, 0, EPath::MAX_PATH_LENGTH);
		::memset(RootBoneName, 0, EEngineSettings::ENGINE_BONE_NAME_LENGTH_MAX);
		::memset(ClipFilter, 0, EEngineSettings::ENGINE_ANIMATION_CLIP_NAME_LENGTH_MAX);
		::memset(TagText, 0, sizeof(TagText));
		bCopyFile = FALSE;
		bReduceKeys = TRUE;
		bQuantizeKeys = TRUE;
		SkeletonNames.Empty();
		SelectedSkeletonIndex = -1;

		// The imported clips belong to one of the skeleton assets the engine already knows.
		// Scanning the skeleton folder once when the importer opens keeps the UI responsive;
		// a skeleton imported afterwards is picked up by reopening the importer.
		TArray<EString> FolderPaths;
		TArray<EString> FilePaths;
		if (EFileHelper::ScanDirectory(EBaseSettings::ENGINE_SKELETON_PATH, FolderPaths, FilePaths, TRUE))
		{
			for (INT32 FileIndex = 0; FileIndex < FilePaths.Num(); FileIndex++)
			{
				if (FilePaths[FileIndex].Contains(EEngineSettings::ENGINE_ASSET_NAME_TYPE))
				{
					SkeletonNames.Add(EPath::GetFileNameWithoutExtension(FilePaths[FileIndex]));
				}
			}
		}
		// Default to "None": the importer cannot know which skeleton an animation-only FBX
		// belongs to, and a wrong hint would only produce a mismatch warning at runtime.
		SelectedSkeletonIndex = -1;
		bInitializeEditor = TRUE;
	}

	ImGui::Begin("Animation Importer", &NeedUpdate, ImGuiWindowFlags_::ImGuiWindowFlags_None);
	{
		if (GetLastImportStatus().Length() > 0u)
		{
			const ImVec4 Color = (DidLastImportSucceed() != FALSE)
				? ImVec4(0.45f, 0.85f, 0.45f, 1.0f) : ImVec4(1.0f, 0.45f, 0.35f, 1.0f);
			ImGui::TextColored(Color, "%s", *GetLastImportStatus());
		}

		for (UINT32 PathIndex = 0u, PathNum = Paths.Num<UINT32>(); PathIndex < PathNum; PathIndex++)
		{
			ImGui::Text("FileName:");
			ImGui::SameLine();
			{
				EString FileName = EPath::GetFileNameWithExtension(Paths[PathIndex]);
				ImGui::Text(*FileName);
			}
		}

		const CHAR* CurrentSkeletonLabel = (SelectedSkeletonIndex >= 0) ? *SkeletonNames[SelectedSkeletonIndex] : "None";
		if (ImGui::BeginCombo("Skeleton", CurrentSkeletonLabel))
		{
			if (ImGui::Selectable("None", (SelectedSkeletonIndex < 0)))
			{
				SelectedSkeletonIndex = -1;
			}
			for (INT32 SkeletonIndex = 0; SkeletonIndex < SkeletonNames.Num(); SkeletonIndex++)
			{
				const BOOL8 bSelected = (SelectedSkeletonIndex == SkeletonIndex);
				if (ImGui::Selectable(*SkeletonNames[SkeletonIndex], bSelected))
				{
					SelectedSkeletonIndex = SkeletonIndex;
				}
				if (bSelected)
				{
					ImGui::SetItemDefaultFocus();
				}
			}
			ImGui::EndCombo();
		}
		ImGui::PushItemWidth(250);
		ImGui::InputText("Root Bone", RootBoneName, EEngineSettings::ENGINE_BONE_NAME_LENGTH_MAX, ImGuiInputTextFlags_CharsNoBlank);
		ImGui::InputTextWithHint("Clip Filter", "Empty = all takes", ClipFilter, EEngineSettings::ENGINE_ANIMATION_CLIP_NAME_LENGTH_MAX);
		ImGui::InputTextWithHint("Tags", "Comma separated", TagText, sizeof(TagText));
		ImGui::PopItemWidth();

		ImGui::Checkbox("Reduce Keys", &bReduceKeys);
		ImGui::SameLine();
		ImGui::Checkbox("Quantize Keys", &bQuantizeKeys);
		ImGui::TextDisabled("Persistent per-asset settings belong in AssetSources.json (ReduceKeys / Quantize).");
		ImGui::Checkbox("CopyFile", &bCopyFile);
		if (bCopyFile)
		{
			ImGui::PushItemWidth(250);
			ImGui::InputText("Copy File Path", CopyFileFolder, EPath::MAX_PATH_LENGTH, ImGuiInputTextFlags_CharsNoBlank);
			ImGui::PopItemWidth();
		}

		if (ImGui::Button("Import"))
		{
			const EString SkeletonName = ((SelectedSkeletonIndex >= 0) ? SkeletonNames[SelectedSkeletonIndex] : EString());
			const EString RootBone = EString(RootBoneName);
			const EString ClipName = EString(ClipFilter);
			TArray<EString> Tags;
			{
				EString Current;
				const EString TagSource(TagText);
				for (UINT32 CharacterIndex = 0u; CharacterIndex < TagSource.Length(); CharacterIndex++)
				{
					const CHAR Character = TagSource[CharacterIndex];
					if ((Character == ',') || (Character == ';'))
					{
						const EString Clean = Current.Replace(" ", "").Replace("	", "");
						if (Clean.Length() > 0u)
						{
							Tags.Add(Clean);
						}
						Current = EString();
					}
					else
					{
						CHAR CharacterText[2] = { Character, 0 };
						Current += EString(CharacterText);
					}
				}
				const EString Clean = Current.Replace(" ", "").Replace("	", "");
				if (Clean.Length() > 0u)
				{
					Tags.Add(Clean);
				}
			}
			BOOL32 bAnyImported = FALSE;
			INT32 FailedCount = 0;
			EString FailedPath;
			for (UINT32 PathIndex = 0u, PathNum = Paths.Num<UINT32>(); PathIndex < PathNum; PathIndex++)
			{
				//Import Asset
				if (EAnimationManager::GetManagerSingleton()->ImportSkeletonAnimation(
					EPath::GetFileNameWithoutExtension(Paths[PathIndex]), Paths[PathIndex],
					EBaseSettings::ENGINE_ANIMATION_PATH, SkeletonName, RootBone, ClipName
					, (bReduceKeys != FALSE) ? TRUE : FALSE, (bQuantizeKeys != FALSE) ? TRUE : FALSE
					, Tags) != FALSE)
				{
					bAnyImported = TRUE;
				}
				else
				{
					FailedCount += 1;
					if (FailedPath.Length() <= 0u)
					{
						FailedPath = Paths[PathIndex];
					}
					PE_LOG_WARN(EString(PE_TEXT("[Animation Importer] Import failed for: ")) + Paths[PathIndex]);
				}

				//CopyFile
				if (/*Asset &&*/ bCopyFile)
				{
					EString CopyPath = EPath::Combine(EString(EBaseSettings::ENGINE_ASSET_DIRECTORY), EString(CopyFileFolder), EPath::GetFileNameWithExtension(Paths[PathIndex]));
					if (!EFileHelper::CopyFileToNewPath(Paths[PathIndex], CopyPath))
					{
						PE_LOG_WARN(EString(PE_TEXT("[Animation Importer] Could not copy source: ")) + Paths[PathIndex]);
					}
				}
			}
			if (bAnyImported != FALSE)
			{
				NotifyImportFinished();
			}
			if (FailedCount > 0)
			{
				const EString Status = EString("Imported ") + ToString(Paths.Num() - FailedCount)
					+ EString("; failed ") + ToString(FailedCount) + EString(": ") + FailedPath;
				SetImportStatus(Status, FALSE);
			}
			else
			{
				SetImportStatus(EString("Imported ") + ToString(Paths.Num()) + EString(" file(s)."), bAnyImported);
			}
			NeedUpdate = FALSE;
		}
	}
	ImGui::End();
}
#endif
