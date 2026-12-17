#include "AnimationBlendSpaceImporter.h"

#include "AnimationBlendSpaceAsset/AnimationBlendSpaceAsset.h"

#include <Development/EditorLogManager.h>
#if ENGINE_EDITOR_ONLY

void PigeonEngine::EAnimBlendSpaceImporter::CreateImportEditor(TArray<EString> InPaths)
{
	NeedUpdate = TRUE;
	bInitializeEditor = FALSE;
	Paths.Empty();
	for (UINT32 Index = 0; Index < InPaths.Num<UINT32>(); Index++)
	{
		Paths.Add(InPaths[Index].Replace("\\", "/"));
	}
}

void PigeonEngine::EAnimBlendSpaceImporter::UpdateImportEditor()
{
	if (!bInitializeEditor)
	{
		bInitializeEditor = TRUE;
	}

	ImGui::Begin("Blend Space Importer", &NeedUpdate, ImGuiWindowFlags_::ImGuiWindowFlags_None);
	{
		for (UINT32 Index = 0; Index < Paths.Num<UINT32>(); Index++)
		{
			ImGui::Text("FileName:");
			ImGui::SameLine();
			const EString FileName = EPath::GetFileNameWithExtension(Paths[Index]);
			ImGui::Text("%s", *FileName);
		}

		if (ImGui::Button("Import"))
		{
			BOOL32 bAnyImported = FALSE;
			INT32 FailedCount = 0;
			EString FailedPath;
			for (UINT32 Index = 0; Index < Paths.Num<UINT32>(); Index++)
			{
				if (EAnimBlendSpaceManager::GetManagerSingleton()->ImportBlendSpace(
					EPath::GetFileNameWithoutExtension(Paths[Index]), Paths[Index],
					EBaseSettings::ENGINE_BLEND_SPACE_PATH) != FALSE)
				{
					bAnyImported = TRUE;
				}
				else
				{
					FailedCount += 1;
					if (FailedPath.Length() <= 0u)
					{
						FailedPath = Paths[Index];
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
				PE_LOG_WARN(EString(PE_TEXT("[Blend Space Importer] Import failed for: ")) + FailedPath);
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
