#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>
#include <Asset/AssetLoadManager.h>
#include <Editor/EditorUi.h>
#include <Editor/AnimationEditorCore/Clip/ClipDocument.h>
#include <Editor/AnimationEditorCore/Preview/AnimationPreviewView.h>
#include <Editor/AnimationEditorCore/Workspace/AnimationEditorLayout.h>
#include <Editor/AnimationEditorCore/Common/TimelineWidget.h>
#include <Editor/AnimationEditorCore/Common/TransportBar.h>

namespace PigeonEngine
{

	class ESkinnedMeshAsset;
	class ESkeletonAsset;
	struct ESkeletonAnimationClip;
	struct EBoneAnimationCurve;

	class FClipEditorPanel
	{
	public:
		FClipEditorPanel();
		~FClipEditorPanel();

		void Draw(FClipDocument& InDocument);
	private:
		void DrawToolbar(FClipDocument& InDocument);
		void DrawLayout(FClipDocument& InDocument, const FAnimationLayoutMetrics& InLayout);
		void DrawLeftPanel(FClipDocument& InDocument);
		void DrawCenter(FClipDocument& InDocument, const FAnimationLayoutMetrics& InLayout);
		void DrawPreviewArea(FClipDocument& InDocument);
		void DrawTimelineArea(FClipDocument& InDocument);
		void DrawCurveArea(FClipDocument& InDocument);
		void DrawInspector(FClipDocument& InDocument);
		void DrawNotifyInspector(FClipDocument& InDocument, INT32 InNotifyIndex);
		void DrawClipInspector(FClipDocument& InDocument);
		void DrawRootMotionInspector(FClipDocument& InDocument);
		BOOL32 CommitRootMotionProfile(FClipDocument& InDocument, const FAnimationRootMotionProfile& InProfile);
		void DrawBottomTabs(FClipDocument& InDocument);
		void DrawDiagnostics(FClipDocument& InDocument);
		void DrawSource(FClipDocument& InDocument);
		void DrawImportSettings(FClipDocument& InDocument);

		void BindPreview(FClipDocument& InDocument);
		void ApplyTransport(FClipDocument& InDocument, const FTransportInteraction& InInteraction);
		void SyncTransport(FClipDocument& InDocument);
		void BuildTimelineTracks(FClipDocument& InDocument, TArray<FTimelineTrack>& OutTracks)const;
		void RunMutation(FClipDocument& InDocument
			, const TFunction<BOOL32(EString&)>& InMutation, const EString& InSuccessMessage);
		void CommitSelectedNotify(FClipDocument& InDocument, const FAnimNotifyEvent& InNotify
			, const EString& InSuccessMessage);
		void AddNotify(FClipDocument& InDocument);
		void DeleteSelectedNotify(FClipDocument& InDocument);
		void ResetNotifyBuffers();
		void EnsureSelection(FClipDocument& InDocument);
		void ClearFloatKeySelection();
		void ClearFloatKeyDrag();
		PE_NODISCARD BOOL32 IsFloatKeySelected(INT32 InKeyIndex)const;
		PE_NODISCARD ESkeletonAnimationClip* GetSelectedClip(FClipDocument& InDocument)const;
		PE_NODISCARD FLOAT GetSelectedClipDuration(FClipDocument& InDocument)const;

	private:
		FTimelineWidget			m_Timeline;
		FTransportState			m_Transport;
		FAnimationPreviewView	m_PreviewView;
		const ESkeletonAnimationAsset* m_BoundAnimationAsset = nullptr;
		INT32					m_BoundClipIndex = -1;
		INT32					m_SelectedClipIndex = 0;
		INT32					m_SelectedCurveIndex = 0;
		INT32					m_SelectedFloatCurveIndex = -1;
		INT32					m_SelectedFloatKeyIndex = -1;
		TArray<INT32>			m_SelectedFloatKeyIndices;
		BOOL32					m_bFloatBoxSelecting = FALSE;
		BOOL32					m_bFloatBoxAdditive = FALSE;
		ImVec2					m_FloatBoxStart = ImVec2(0.0f, 0.0f);
		BOOL32					m_bFloatDragging = FALSE;
		BOOL32					m_bFloatDragMoved = FALSE;
		ImVec2					m_FloatDragStartMouse = ImVec2(0.0f, 0.0f);
		TArray<INT32>			m_FloatDragKeyIndices;
		TArray<FLOAT>			m_FloatDragBaseSeconds;
		TArray<FLOAT>			m_FloatDragBaseValues;
		const FClipDocument*	m_FloatDragDocument = nullptr;
		INT32					m_SelectedNotifyIndex = -1;
		FGrowableTextBuffer		m_FloatCurveNameBuffer;
		FGrowableTextBuffer		m_ClipTagsBuffer;
		EString					m_ClipTagsBufferSource;
		FGrowableTextBuffer		m_RootMotionBoneBuffer;
		EString					m_RootMotionBoneBufferSource;
		FAssetImportSource		m_ImportSettingsSource;
		EString					m_ImportSettingsAssetName;
		BOOL32					m_bImportSettingsLoaded = FALSE;
		FGrowableTextBuffer		m_ImportSkeletonBuffer;
		FGrowableTextBuffer		m_ImportRootBoneBuffer;
		FGrowableTextBuffer		m_ImportClipBuffer;
		FGrowableTextBuffer		m_ImportTagsBuffer;
		FGrowableTextBuffer		m_ImportSyncMarkersBuffer;
		BOOL32					m_bImportStripRootTranslation = FALSE;
		FGrowableTextBuffer		m_NotifyNameBuffer;
		FGrowableTextBuffer		m_NotifyClassBuffer;
		FGrowableTextBuffer		m_NotifyAssetBuffer;
		FGrowableTextBuffer		m_NotifyPayloadBuffer;
		EString					m_NotifyBufferSource;
		FGrowableTextBuffer		m_SourceBuffer;
		const FClipDocument*	m_SourceDocument = nullptr;
		EString					m_StatusMessage;
		BOOL32					m_bStatusSucceeded = TRUE;
	};

}

#endif
