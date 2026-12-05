#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>
#include "AnimationDocumentManager.h"
#include "ClipEditorPanel.h"
#include "MontageEditorPanel.h"
#include "NotifyEditorPanel.h"
#include "SlotGroupEditorPanel.h"
#include "AnimGraphEditorPanel.h"
#include "BlendSpaceEditorPanel.h"
#include "RetargetEditorPanel.h"
#include "MotionDatabaseEditorPanel.h"

namespace PigeonEngine
{

	/*
	* Dedicated animation authoring workspace. It owns the open documents and hosts the
	* document tabs; the per-kind panels own their own layout and inspector.
	*/
	class EAnimationWorkspace
	{
	public:
		void EditorInit();
		void EditorUpdate();
		void ShutDown();
		void OpenAnimationAsset(const EString& InAssetFullPath);
		void OpenMontageAsset(const EString& InAssetFullPath);
		void OpenNotifyAsset(const EString& InAssetFullPath);
		void OpenSlotGroupAsset(const EString& InAssetFullPath);
		void OpenAnimGraphAsset(const EString& InAssetFullPath);
		void OpenBlendSpaceAsset(const EString& InAssetFullPath);
		void OpenRetargetAsset(const EString& InAssetFullPath);
		void OpenMotionDatabaseAsset(const EString& InAssetFullPath);
		PE_NODISCARD BOOL32 IsOpen()const;
		PE_NODISCARD BOOL32 IsAssetOpen(const EString& InAssetFullPath)const;

	private:
		void DrawWorkspace();
		void DrawDocumentTabs();
		void DrawCloseDocumentPopup();
		void DrawEmptyState();
		void DrawLayoutMenu(FAnimationDocument* InDocument);
		void HandlePreviewFocus(FAnimationDocument* InDocument);
		void SetWorkspaceMaximized(BOOL32 bInMaximized);

	private:
		FAnimationDocumentManager	m_Documents;
		FClipEditorPanel			m_ClipPanel;
		FMontageEditorPanel			m_MontagePanel;
		FNotifyEditorPanel			m_NotifyPanel;
		FSlotGroupEditorPanel		m_SlotGroupPanel;
		FAnimGraphEditorPanel		m_AnimGraphPanel;
		FBlendSpaceEditorPanel		m_BlendSpacePanel;
		FRetargetEditorPanel		m_RetargetPanel;
		FMotionDatabaseEditorPanel	m_MotionDatabasePanel;
		BOOL32						m_bOpen = FALSE;
		// Set only by the explicit File -> Reset Layout action. Normal startup must respect
		// the window position/size saved in ImGuiEngine.ini.
		BOOL32						m_bApplyWindowLayout = FALSE;
		EAnimationDocumentKind		m_LastActiveKind = EAnimationDocumentKind::NONE;
		BOOL32						m_bLastFocusActive = FALSE;
		BOOL32						m_bWorkspaceMaximized = FALSE;
		BOOL32						m_bFocusMaximized = FALSE;
		Vector2						m_SavedWindowPosition = Vector2::Zero();
		Vector2						m_SavedWindowSize = Vector2::Zero();
		EString						m_LastError;
	};

}

#endif
