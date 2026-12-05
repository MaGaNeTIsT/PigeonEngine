#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>
#include <Base/DataStructure/Container/Array.h>
#include <Editor/EditorUi.h>
#include <Editor/AnimationEditorCore/AnimGraph/StateMachineDocument.h>
#include <Editor/AnimationEditorCore/AnimGraph/StateMachinePreviewPanel.h>

namespace PigeonEngine
{

	/*
	* State machine document view used by the animation workspace. The panel never owns the
	* asset; it edits the document draft through FStateMachineDocument and draws the same
	* selection the inspector and graph share.
	*/
	class FStateMachineEditorPanel
	{
	public:
		void Draw(FStateMachineDocument& InDocument);
		// Embedded in an AnimGraph document: no Apply/Save toolbar; the parent owns disk/COW.
		void DrawEmbedded(FStateMachineDocument& InDocument);
	private:
		void DrawContent(FStateMachineDocument& InDocument);
		void DrawToolbar(FStateMachineDocument& InDocument);
		void DrawLayout(FStateMachineDocument& InDocument);
		void DrawLeftPanel(FStateMachineDocument& InDocument);
		void DrawGraph(FStateMachineDocument& InDocument);
		void DrawInspector(FStateMachineDocument& InDocument);
		void DrawStateInspector(FStateMachineDocument& InDocument, const EString& InStateName);
		void DrawParameterInspector(FStateMachineDocument& InDocument, const EString& InParameterName);
		void DrawTransitionInspector(FStateMachineDocument& InDocument, INT32 InTransitionIndex);
		void DrawConditions(FStateMachineDocument& InDocument, INT32 InTransitionIndex);
		void DrawBottomPanel(FStateMachineDocument& InDocument);
		void DrawDiagnostics(FStateMachineDocument& InDocument);
		void DrawSource(FStateMachineDocument& InDocument);
		void DrawParameterTable(FStateMachineDocument& InDocument);
		void DrawStateList(FStateMachineDocument& InDocument);

		void RunMutation(FStateMachineDocument& InDocument
			, const TFunction<BOOL32(EString&)>& InMutation, const EString& InSuccessMessage);
		void ResetEditorBuffers();
		PE_NODISCARD INT32 GetParameterUsageCount(const FStateMachineDocument& InDocument
			, const EString& InParameterName)const;

	private:
		FStateMachinePreviewPanel	m_PreviewPanel;
		ImVec2						m_GraphPan = ImVec2(0.0f, 0.0f);
		FLOAT						m_GraphZoom = 1.0f;
		BOOL8						m_bGraphPanning = FALSE;
		INT32						m_GraphPanButton = -1;
		BOOL8						m_bGraphFitRequested = FALSE;
		const FStateMachineDocument*	m_LastGraphDocument = nullptr;
		FGrowableTextBuffer			m_StateNameBuffer;
		EString						m_StateNameBufferSource;
		TArray<FGrowableTextBuffer>	m_ParameterNameBuffers;
		INT32						m_ParameterNameBufferCount = -1;
		FGrowableTextBuffer			m_SourceBuffer;
		const FStateMachineDocument* m_SourceDocument = nullptr;
		BOOL32						m_bBottomOpen = FALSE;
		EString						m_StatusMessage;
		BOOL32						m_bStatusSucceeded = TRUE;
	};

}

#endif
