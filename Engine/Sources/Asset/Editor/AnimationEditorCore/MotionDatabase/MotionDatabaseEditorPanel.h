#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>
#include <Editor/EditorUi.h>
#include <Editor/AnimationEditorCore/Preview/AnimationPreviewView.h>
#include <Editor/AnimationEditorCore/Workspace/AnimationEditorLayout.h>
#include <Editor/AnimationEditorCore/MotionDatabase/MotionDatabaseDocument.h>
#include <Editor/AnimationEditorCore/Common/TransportBar.h>
#include <Animation/MotionMatching/MotionDatabaseBake.h>

namespace PigeonEngine
{

	class ESkeletonAsset;
	class ESkeletonAnimationAsset;
	class ESkinnedMeshAsset;

	class FMotionDatabaseEditorPanel
	{
	public:
		FMotionDatabaseEditorPanel();
		~FMotionDatabaseEditorPanel();

		void Draw(FMotionDatabaseDocument& InDocument);

	private:
		void DrawToolbar(FMotionDatabaseDocument& InDocument);
		void DrawRecipe(FMotionDatabaseDocument& InDocument);
		void DrawAnalysis(FMotionDatabaseDocument& InDocument);
		void DrawPreview(FMotionDatabaseDocument& InDocument);
		void DrawDiagnostics(FMotionDatabaseDocument& InDocument);
		void DrawSource(FMotionDatabaseDocument& InDocument);

		void BindPreview(FMotionDatabaseDocument& InDocument);
		void EnsurePreviewMeshBound(FMotionDatabaseDocument& InDocument);
		void EnsurePreviewClipBound(FMotionDatabaseDocument& InDocument);
		void ApplyPreviewTransport(const FTransportInteraction& InInteraction);
		void SyncPreviewTransport(FMotionDatabaseDocument& InDocument);
		void DrawTrajectoryOverlay(FMotionDatabaseDocument& InDocument
			, const FPreviewViewportRect& InViewport);
		void SelectFrame(INT32 InFrameIndex);

		void RefreshBuffers(FMotionDatabaseDocument& InDocument);
		void RunMutation(FMotionDatabaseDocument& InDocument
			, const TFunction<BOOL32(EString&)>& InMutation, const EString& InSuccessMessage);
		void RestoreSnapshot(FMotionDatabaseDocument& InDocument, const FEditorSnapshot& InSnapshot);

		void RunBake(FMotionDatabaseDocument& InDocument);
		void RunSearch(FMotionDatabaseDocument& InDocument);
		void ClearAnalysis();

	private:
		FGrowableTextBuffer	m_NameBuffer;
		FGrowableTextBuffer	m_SkeletonBuffer;
		FGrowableTextBuffer	m_RootBoneBuffer;
		FGrowableTextBuffer	m_PelvisBoneBuffer;
		FGrowableTextBuffer	m_TurnBoneBuffer;
		FGrowableTextBuffer	m_FootBoneBuffers[2];
		FGrowableTextBuffer	m_FootLockBoneBuffers[2];
		EString				m_BufferSource;
		UINT64				m_BufferRevision = 0u;

		FGrowableTextBuffer	m_SourceBuffer;
		const FMotionDatabaseDocument*	m_SourceDocument = nullptr;
		UINT64				m_SourceRevision = 0u;

		INT32				m_SelectedClipIndex = -1;
		EString				m_StatusMessage;
		BOOL32				m_bStatusSucceeded = TRUE;
		BOOL32				m_bDraftChangedThisFrame = FALSE;

		// Bake/search diagnostics are panel-owned: they are derived data, not part of the
		// document or its undo snapshot.
		FMotionDatabaseBakedData	m_BakedData;
		BOOL32				m_bBaked = FALSE;
		EString				m_BakeError;
		EString				m_PayloadStatusMessage;
		const ESkeletonAsset*	m_BakedSkeletonAsset = nullptr;
		TArray<const ESkeletonAnimationAsset*>	m_BakedAnimationAssets;
		TArray<const ESkeletonAnimation*>		m_BakedAnimations;
		FLOAT				m_SearchVelocityX = 0.0f;
		FLOAT				m_SearchVelocityZ = 100.0f;
		FLOAT				m_SearchYawRate = 0.0f;
		INT32				m_SearchCurrentClipIndex = -1;
		FLOAT				m_SearchCurrentTime = 0.0f;
		FLOAT				m_SearchCurrentClipSpeed = 0.0f;
		BOOL32				m_bSearchAutoRole = TRUE;
		UINT32				m_SearchRoleMask = MotionDatabaseAllRoleMask;
		UINT32				m_SearchResolvedRoleMask = MotionDatabaseAllRoleMask;
		BOOL32				m_bSearchCrouched = FALSE;
		BOOL32				m_bSearchGrounded = TRUE;
		BOOL32				m_bSearchJumpPressed = FALSE;
		BOOL32				m_bSearchLanded = FALSE;
		Vector3				m_SearchFootPosition[2];
		Vector3				m_SearchFootVelocity[2];
		FMotionSearchResult	m_SearchResult;
		BOOL32				m_bSearchValid = FALSE;
		EString				m_SearchError;

		// Baked-frame preview. The view owns the scene, mesh selection and camera controls;
		// BindPreview re-targets it on skeleton/bake changes.
		FAnimationPreviewView	m_PreviewView;
		const ESkeletonAnimationAsset*	m_BoundAnimationAsset = nullptr;
		INT32				m_BoundClipIndex = -1;
		INT32				m_SelectedFrameIndex = -1;
		BOOL32				m_bShowFootContacts = TRUE;
		EString				m_PreviewError;

		// Continuous preview playback and trajectory overlay. The scene owns the clip clock;
		// the transport mirrors it and only seeks when the selected baked frame changes.
		FTransportState		m_PreviewTransport;
		BOOL32				m_bPreviewSeekPending = FALSE;
		INT32				m_PreviewBoundDatabaseClipIndex = -1;
		INT32				m_PreviewRootBoneIndex = -1;
		BOOL32				m_bShowTrajectory = TRUE;
		BOOL32				m_bShowDesiredTrajectory = TRUE;
		INT32				m_PreviewCandidateDrawNum = 3;
		FMotionSearchQuery	m_PreviewQuery;
		TArray<FLOAT>		m_PreviewRawFeatures;
		BOOL32				m_bPreviewQueryDirty = FALSE;
	};

}

#endif
