#include "ImportManager.h"
#include "Asset/Editor/FileDialogHelper/FileDialogHelper.h"
#include <Base/DataStructure/Text/Path.h>
#include <Base/RTTI/RTTIManager.h>
#include <Development/EditorLogManager.h>
#if ENGINE_EDITOR_ONLY
//Importer
#include "MeshImporter.h"
#include "TextureImporter.h"
#include "SkeletonImporter.h"
#include "AnimationImporter.h"
#include "AnimationBlendSpaceImporter.h"
#include "AnimGraphImporter.h"
#include "AnimRetargetImporter.h"
#include "AnimationMontageImporter.h"
#include "AnimationNotifyImporter.h"

namespace PigeonEngine
{
	static void RegisterClassTypes()
	{
		PigeonEngine::RegisterClassType<PigeonEngine::EImportManager, PigeonEngine::EManagerBase>();
	}
	PE_REGISTER_CLASS_TYPE(&RegisterClassTypes);

PigeonEngine::EImportManager::EImportManager()
{

}
PigeonEngine::EImportManager::~EImportManager()
{

}

void PigeonEngine::EImportManager::Initialize()
{
}

void PigeonEngine::EImportManager::ShutDown()
{
	//delete managed data.
	for (TMap<EString, IImporter*>::TIterator Item = Importers.Begin(); Item != Importers.End(); Item++)
	{
		if (Item->second)
			delete Item->second;
	}
	bContentBrowserRefreshRequested = FALSE;
}

void PigeonEngine::EImportManager::RequestImportDialog()
{
	bShowEditor = TRUE;
}

void PigeonEngine::EImportManager::NotifyImportFinished()
{
	bContentBrowserRefreshRequested = TRUE;
}

BOOL32 PigeonEngine::EImportManager::ConsumeContentBrowserRefreshRequest()
{
	const BOOL32 bRequested = bContentBrowserRefreshRequested;
	bContentBrowserRefreshRequested = FALSE;
	return bRequested;
}

void PigeonEngine::EImportManager::EditorInit()
{
	AddImporter("Mesh", new EMeshImporter());
	AddImporter("Texture", new ETextureImporter());
	AddImporter("Skeleton", new ESkeletonImporter());
	AddImporter("Animation", new EAnimationImporter());
	AddImporter("BlendSpace", new EAnimBlendSpaceImporter());
	AddImporter("AnimGraph", new EAnimGraphImporter());
	AddImporter("Retarget", new EAnimRetargetImporter());
	AddImporter("Montage", new EAnimMontageImporter());
	AddImporter("Notify", new EAnimNotifyImporter());
}

void PigeonEngine::EImportManager::EditorUpdate()
{
	for (TMap<EString, IImporter*>::TIterator Item = Importers.Begin(); Item != Importers.End(); Item++)
	{
		Item->second->UpdateEditor();
	}
	if (bShowEditor)
	{
		ShowEditor();
	}
}

void PigeonEngine::EImportManager::AddImporter(EString FileExtension, IImporter* Importer)
{
	Importers.Add(FileExtension, Importer);
}
void PigeonEngine::EImportManager::ShowEditor()
{
	ImGui::Begin("Importer Select", &bShowEditor, ImGuiWindowFlags_::ImGuiWindowFlags_None);
	{
		if (ImportDialogStatus.Length() > 0u)
		{
			ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.35f, 1.0f), "%s", *ImportDialogStatus);
		}
		for (TMap<EString, IImporter*>::TIterator Item = Importers.Begin(); Item != Importers.End(); Item++)
		{
			if (!Item->second)
			{
				continue;
			}
			if (ImGui::Button(*Item->first, ImVec2(250, 0)))
			{
				PathSet SelectedPaths;
				SelectedPaths.buf = nullptr;
				SelectedPaths.indices = nullptr;
				SelectedPaths.count = 0u;
				const EString FilterList = Item->second->GetFileFilterList();
				const BOOL32 bPicked = OpenDialogMultiSelect(*FilterList, NULL, &SelectedPaths);
				if (bPicked != FALSE)
				{
					TArray<EString> Paths;
					for (SIZE_T PathIndex = 0u, PathNum = SelectedPaths.count; PathIndex < PathNum; PathIndex++)
					{
						const CHAR* Path = GetPath(&SelectedPaths, PathIndex);
						if (Path && (::strlen(Path) > 0u))
						{
							Paths.Add(EString(Path));
						}
					}
					FreePathSet(&SelectedPaths);
					if (Paths.Num() > 0)
					{
						ImportDialogStatus = EString();
						Item->second->CreateImportEditor(Paths);
						bShowEditor = FALSE;
					}
					else
					{
						ImportDialogStatus = EString("No files were selected.");
						PE_LOG_WARN(EString(PE_TEXT("Importer dialog returned no paths for '"))
							+ Item->first + EString(PE_TEXT("'.")));
					}
				}
				else
				{
					FreePathSet(&SelectedPaths);
					ImportDialogStatus = EString("No files selected or the dialog failed; see the Output Log.");
					bShowEditor = FALSE;
				}
			}
		}
	}
	ImGui::End();
}

}	// namespace PigeonEngine
#endif
