#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>
#include <Base/DataStructure/Container/Array.h>
#include <Editor/EditorUi.h>
#include <Editor/AnimationEditorCore/BlendSpace/BlendSpaceDocument.h>
#include <Editor/AnimationEditorCore/Preview/AnimationPreviewView.h>
#include <Editor/AnimationEditorCore/Workspace/AnimationEditorLayout.h>

namespace PigeonEngine
{

	class ESkinnedMeshAsset;
	class ESkeletonAsset;

	/*
	* Dedicated blend-space editor. It owns a draft document, a 2D sample plot and a preview
	* scene bound through the normal EAnimInstance blend-space path, so axis ranges, samples
	* and sync curves can be authored and inspected without touching the JSON by hand.
	*/
	class FBlendSpaceEditorPanel
	{
	public:
		FBlendSpaceEditorPanel();
		~FBlendSpaceEditorPanel();

		void Draw(FBlendSpaceDocument& InDocument);

	private:
		void EnsureInitialized();
		void RebindPreview(FBlendSpaceDocument& InDocument);
		void ResetBuffers(const EAnimBlendSpace* InBlendSpace);
		void DrawToolbar(FBlendSpaceDocument& InDocument);
		void DrawLayout(FBlendSpaceDocument& InDocument);
		void DrawMetadata(FBlendSpaceDocument& InDocument);
		void DrawSampleList(FBlendSpaceDocument& InDocument);
		void DrawPlot(FBlendSpaceDocument& InDocument);
		void DrawPreview(FBlendSpaceDocument& InDocument);
		void DrawDiagnostics(FBlendSpaceDocument& InDocument);
		BOOL32 RunMutation(FBlendSpaceDocument& InDocument
			, const TFunction<BOOL32(EString&)>& InMutation, const EString& InSuccessMessage);
		void SetStatus(const EString& InMessage, BOOL32 bInSucceeded);

	private:
		FAnimationPreviewView		m_PreviewView;
		const EAnimBlendSpace*		m_BoundBlendSpace = nullptr;
		UINT64						m_BoundRevision = 0xFFFFFFFFFFFFFFFFull;
		EString						m_LastSkeletonName;
		FLOAT						m_PreviewX = 0.0f;
		FLOAT						m_PreviewY = 0.0f;

		INT32						m_SelectedSampleIndex = -1;
		INT32						m_DraggingSampleIndex = -1;
		BOOL32						m_bDraggingSample = FALSE;
		BOOL32						m_bDraggingPreview = FALSE;
		FLOAT						m_DragSampleX = 0.0f;
		FLOAT						m_DragSampleY = 0.0f;
		EString						m_DragSampleAssetName;
		EString						m_DragSampleClipName;
		EString						m_BufferDocumentName;
		UINT64						m_BufferRevision = 0xFFFFFFFFFFFFFFFFull;
		INT32						m_BufferSampleCount = -1;

		FGrowableTextBuffer			m_SkeletonBuffer;
		FGrowableTextBuffer			m_AnimationBuffer;
		FGrowableTextBuffer			m_AxisXBuffer;
		FGrowableTextBuffer			m_AxisYBuffer;
		FGrowableTextBuffer			m_SyncCurveBuffer;
		FGrowableTextBuffer			m_SyncCurvesBuffer;
		TArray<FGrowableTextBuffer>	m_SampleAssetBuffers;
		TArray<FGrowableTextBuffer>	m_SampleClipBuffers;
		EString						m_StatusMessage;
		BOOL32						m_bStatusSucceeded = TRUE;
	};

}

#endif

