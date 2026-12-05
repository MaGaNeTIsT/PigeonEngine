#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>
#include <Base/DataStructure/Container/Array.h>
#include <Editor/EditorUi.h>
#include <Editor/AnimationEditorCore/AnimGraph/AnimGraphDocument.h>
#include <Editor/AnimationEditorCore/AnimGraph/StateMachineEditorPanel.h>
#include <Editor/AnimationEditorCore/AnimGraph/AnimGraphPreviewPanel.h>

namespace PigeonEngine
{

	/*
	* Graph canvas + inspector for one FAnimGraphDocument. The panel edits the document draft
	* only; Apply/Save live on the document/workspace toolbar.
	*/
	class FAnimGraphEditorPanel
	{
	public:
		FAnimGraphEditorPanel();
		~FAnimGraphEditorPanel();
		void Draw(FAnimGraphDocument& InDocument);

	private:
		void DrawSubDocumentTabs(FAnimGraphDocument& InDocument);
		void DrawToolbar(FAnimGraphDocument& InDocument);
		void DrawLayout(FAnimGraphDocument& InDocument);
		void DrawNodeList(FAnimGraphDocument& InDocument);
		void DrawParameterList(FAnimGraphDocument& InDocument);
		void DrawCanvas(FAnimGraphDocument& InDocument);
		void DrawInspector(FAnimGraphDocument& InDocument);
		void DrawNodeInspector(FAnimGraphDocument& InDocument, const EString& InNodeName);
		void DrawParameterInspector(FAnimGraphDocument& InDocument, const EString& InParameterName);
		void DrawSourcePanel(FAnimGraphDocument& InDocument);
		void DrawDiagnostics(FAnimGraphDocument& InDocument);

		void ResetInspectorBuffers(const EAnimGraphNode* InNode);
		BOOL32 RunMutation(FAnimGraphDocument& InDocument
			, const TFunction<BOOL32(EString&)>& InMutation, const EString& InSuccessMessage);
		void SetStatus(const EString& InMessage, BOOL32 bInSucceeded);
		// Sub-document activation is a request for the next frame: the tab bar is drawn
		// before the inspector, so setting the active name directly would be cleared by the
		// still-selected Graph tab in the same frame.
		void RequestSubGraphView(const EString& InName);
		void RequestStateMachineView(const EString& InName);
		PE_NODISCARD const EAnimGraphNode* FindNode(const FAnimGraphDocument& InDocument
			, const EString& InName)const;

	private:
		ImVec2						m_GraphPan = ImVec2(0.0f, 0.0f);
		FLOAT						m_GraphZoom = 1.0f;
		FGrowableTextBuffer			m_NodeSearchBuffer;
		BOOL32						m_bSnapToGrid = FALSE;
		FLOAT						m_NodeGridSize = 20.0f;
		EString						m_PendingCenterNode;
		BOOL8						m_bGraphPanning = FALSE;
		INT32						m_GraphPanButton = -1;
		BOOL8						m_bGraphFitRequested = TRUE;
		const FAnimGraphDocument*	m_LastGraphDocument = nullptr;
		EString						m_PendingLinkSource;
		// Inspector text buffers, repopulated when the selected node changes.
		EString						m_InspectorNode;
		FGrowableTextBuffer			m_NameBuffer;
		FGrowableTextBuffer			m_ClipBuffer;
		FGrowableTextBuffer			m_AnimationBuffer;
		FGrowableTextBuffer			m_ReferenceBuffer;
		FGrowableTextBuffer			m_BlendSpaceBuffer;
		FGrowableTextBuffer			m_StateMachineBuffer;
		FGrowableTextBuffer			m_SubGraphBuffer;
		FGrowableTextBuffer			m_SlotBuffer;
		FGrowableTextBuffer			m_CurveBuffer;
		FGrowableTextBuffer			m_BoneBuffer;
		FGrowableTextBuffer			m_RetargetBuffer;
		FGrowableTextBuffer			m_MotionDatabaseBuffer;
		FGrowableTextBuffer			m_SourceSkeletonBuffer;
		FGrowableTextBuffer			m_SourceAnimationBuffer;
		FGrowableTextBuffer			m_MaskBuffer;
		FGrowableTextBuffer			m_CacheBuffer;
		// Parameter inspector.
		// SubGraph inspector: child parameter picked for the next explicit mapping.
		EString						m_PendingSubGraphChild;
		EString						m_InspectorParameter;
		FGrowableTextBuffer			m_ParameterNameBuffer;
		INT32						m_SelectedCurveBinding = -1;
		FGrowableTextBuffer			m_CurveBindingCurveBuffer;
		FGrowableTextBuffer			m_CurveBindingParameterBuffer;
		FLOAT						m_CurveBindingScale = 1.0f;
		FLOAT						m_CurveBindingOffset = 0.0f;
		FGrowableTextBuffer			m_SourceBuffer;
		const FAnimGraphDocument*	m_SourceDocument = nullptr;
		EString						m_StatusMessage;
		BOOL32						m_bStatusSucceeded = TRUE;
		EString						m_ActiveSubGraph;
		EString						m_ActiveStateMachine;
		EString						m_RequestedSubGraph;
		EString						m_RequestedStateMachine;
		EString						m_RenameTarget;
		BOOL32						m_bRenameIsSubGraph = FALSE;
		FGrowableTextBuffer			m_SubDocumentRenameBuffer;
		TUniquePtr<FAnimGraphEditorPanel>	m_SubGraphPanel;
		FStateMachineEditorPanel	m_StateMachinePanel;
		FAnimGraphPreviewPanel		m_PreviewPanel;
	};

}

#endif
